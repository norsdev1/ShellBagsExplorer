#include "win.hpp"
#include <winioctl.h>
#include <shlwapi.h>
#include <malloc.h>
#include <algorithm>
#include <cstring>
#include <memory>

std::wstring widen(const std::string& s) {
    if (s.empty()) return L"";
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), nullptr, 0);
    std::wstring w(n, 0);
    MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), &w[0], n);
    return w;
}

std::string narrow(const std::wstring& w) {
    if (w.empty()) return "";
    int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()), nullptr, 0, nullptr, nullptr);
    std::string s(n, 0);
    WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()), &s[0], n, nullptr, nullptr);
    return s;
}

static std::string lastError() {
    wchar_t buf[512] = {};
    FormatMessageW(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, nullptr, GetLastError(), 0, buf, 511, nullptr);
    std::string s = narrow(buf);
    while (!s.empty() && (s.back() == '\n' || s.back() == '\r' || s.back() == '.')) s.pop_back();
    return s;
}

static bool enablePrivilege(const wchar_t* name) {
    HANDLE tok;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &tok)) return false;
    TOKEN_PRIVILEGES tp = {};
    tp.PrivilegeCount = 1;
    tp.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
    bool ok = LookupPrivilegeValueW(nullptr, name, &tp.Privileges[0].Luid) &&
              AdjustTokenPrivileges(tok, FALSE, &tp, sizeof tp, nullptr, nullptr) && GetLastError() == ERROR_SUCCESS;
    CloseHandle(tok);
    return ok;
}

static bool readShared(const std::wstring& path, std::vector<uint8_t>& out) {
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                           OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER size;
    bool ok = GetFileSizeEx(h, &size) && size.QuadPart < (1LL << 31);
    if (ok) {
        out.resize(size_t(size.QuadPart));
        size_t got = 0;
        while (ok && got < out.size()) {
            DWORD n = 0;
            ok = ReadFile(h, out.data() + got, DWORD(std::min<size_t>(out.size() - got, 1 << 24)), &n, nullptr) && n;
            got += n;
        }
    }
    CloseHandle(h);
    return ok;
}

// A file held open by the system (the loaded hive) can still be opened for its attributes, which is enough to ask
// NTFS where its clusters are; those are then read from the volume.
static bool readRaw(const std::wstring& path, std::vector<uint8_t>& out, std::string& err) {
    HANDLE h = CreateFileW(path.c_str(), FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    if (h == INVALID_HANDLE_VALUE) { err = lastError(); return false; }
    LARGE_INTEGER size = {};
    if (!GetFileSizeEx(h, &size) || size.QuadPart >= (1LL << 31)) { err = "file size not available"; CloseHandle(h); return false; }
    struct Run { LONGLONG vcn, count, lcn; };
    std::vector<Run> runs;
    STARTING_VCN_INPUT_BUFFER in = {};
    std::vector<uint8_t> buf(64 * 1024);
    for (;;) {
        DWORD ret = 0;
        BOOL ok = DeviceIoControl(h, FSCTL_GET_RETRIEVAL_POINTERS, &in, sizeof in, buf.data(), DWORD(buf.size()), &ret, nullptr);
        DWORD e = ok ? 0 : GetLastError();
        if (!ok && e != ERROR_MORE_DATA) {
            if (e == ERROR_HANDLE_EOF) break;
            err = "cluster map not available (" + lastError() + ")";
            CloseHandle(h);
            return false;
        }
        auto* rp = reinterpret_cast<RETRIEVAL_POINTERS_BUFFER*>(buf.data());
        LONGLONG vcn = rp->StartingVcn.QuadPart;
        for (DWORD i = 0; i < rp->ExtentCount; i++) {
            runs.push_back({vcn, rp->Extents[i].NextVcn.QuadPart - vcn, rp->Extents[i].Lcn.QuadPart});
            vcn = rp->Extents[i].NextVcn.QuadPart;
        }
        if (ok || rp->ExtentCount == 0) break;
        in.StartingVcn.QuadPart = vcn;
    }
    CloseHandle(h);
    if (runs.empty() && size.QuadPart) { err = "file has no clusters of its own"; return false; }   // tiny files live inside the MFT

    wchar_t mount[MAX_PATH], volName[MAX_PATH];
    if (!GetVolumePathNameW(path.c_str(), mount, MAX_PATH) || !GetVolumeNameForVolumeMountPointW(mount, volName, MAX_PATH)) {
        err = "volume not found (" + lastError() + ")";
        return false;
    }
    DWORD spc, bps, fc, tc;
    if (!GetDiskFreeSpaceW(mount, &spc, &bps, &fc, &tc)) { err = lastError(); return false; }
    const LONGLONG cluster = LONGLONG(spc) * bps;
    std::wstring dev = volName;
    if (!dev.empty() && dev.back() == L'\\') dev.pop_back();      // \\?\Volume{...}
    HANDLE vol = CreateFileW(dev.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (vol == INVALID_HANDLE_VALUE) { err = "volume could not be opened (" + lastError() + ")"; return false; }

    out.assign(size_t(size.QuadPart), 0);
    const size_t chunk = 4 << 20;
    std::unique_ptr<uint8_t, decltype(&_aligned_free)> tmp((uint8_t*)_aligned_malloc(chunk, 4096), &_aligned_free);
    bool ok = tmp != nullptr;
    if (!ok) err = "out of memory";
    for (auto& r : runs) {
        if (r.lcn < 0) continue;                                     // sparse: zeros
        for (LONGLONG done = 0; ok && done < r.count * cluster;) {
            LONGLONG fileOff = r.vcn * cluster + done;
            if (fileOff >= size.QuadPart) break;
            DWORD want = DWORD(std::min<LONGLONG>(chunk, r.count * cluster - done));
            LARGE_INTEGER pos;
            pos.QuadPart = r.lcn * cluster + done;
            DWORD got = 0;
            ok = SetFilePointerEx(vol, pos, nullptr, FILE_BEGIN) && ReadFile(vol, tmp.get(), want, &got, nullptr) && got == want;
            if (!ok) { err = "volume read failed (" + lastError() + ")"; break; }
            size_t copy = size_t(std::min<LONGLONG>(want, size.QuadPart - fileOff));
            memcpy(out.data() + fileOff, tmp.get(), copy);
            done += want;
        }
        if (!ok) break;
    }
    CloseHandle(vol);
    return ok;
}

static bool readAny(const std::wstring& path, std::vector<uint8_t>& out, std::string& err) {
    if (readShared(path, out)) return true;
    DWORD e = GetLastError();
    std::string why;
    if (readRaw(path, out, why)) return true;
    SetLastError(e);
    err = lastError() + (why.empty() ? "" : "; " + why);
    return false;
}

static bool exists(const std::wstring& p) { return GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES; }

// ---------- names for src/core
static std::string systemAnsi(const uint8_t* p, size_t n) {
    int len = MultiByteToWideChar(CP_ACP, 0, (const char*)p, int(n), nullptr, 0);
    std::wstring w(size_t(std::max(0, len)), 0);
    if (len > 0) MultiByteToWideChar(CP_ACP, 0, (const char*)p, int(n), &w[0], len);
    return narrow(w);
}
// REG_EXPAND_SZ values are expanded and count as REG_SZ here
static std::wstring regText(HKEY root, const std::wstring& key, const wchar_t* value) {
    wchar_t buf[1024] = {};
    DWORD size = sizeof buf - 2;
    return RegGetValueW(root, key.c_str(), value, RRF_RT_REG_SZ, nullptr, buf, &size) == ERROR_SUCCESS ? buf : L"";
}
static std::string registryName(const std::string& guid) {
    std::wstring id = L"{" + widen(guid) + L"}";
    wchar_t buf[512] = {};
    for (const std::wstring& s : { regText(HKEY_CLASSES_ROOT, L"CLSID\\" + id, L"LocalizedString"), regText(HKEY_CLASSES_ROOT, L"CLSID\\" + id, nullptr),
                                   regText(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Explorer\\FolderDescriptions\\" + id, L"Name") }) {
        if (s.empty()) continue;
        if (s[0] != L'@') return narrow(s);
        if (SUCCEEDED(SHLoadIndirectString(s.c_str(), buf, 512, nullptr)) && buf[0]) return narrow(buf);
    }
    return "";
}
void initCore() { bags::decodeAnsi = systemAnsi; bags::lookupGuid = registryName; }

// ---------- hives
struct HiveFile { std::vector<uint8_t> data; std::vector<std::vector<uint8_t>> logs; };

static bool readFiles(const std::wstring& path, HiveFile& out, std::string& err) {
    if (!readAny(path, out.data, err)) return false;
    for (const wchar_t* ext : { L".LOG1", L".LOG2", L".LOG" }) {
        std::vector<uint8_t> log;
        std::string e;
        if (exists(path + ext) && readAny(path + ext, log, e) && !log.empty()) out.logs.push_back(std::move(log));
    }
    return true;
}
// The loaded hive as Windows has it in memory. The file on disk can be older, but still holds deleted keys.
static bool snapshot(const std::wstring& key, std::vector<uint8_t>& out) {
    wchar_t dir[MAX_PATH], file[MAX_PATH];
    if (!GetTempPathW(MAX_PATH, dir) || !GetTempFileNameW(dir, L"sbe", 0, file)) return false;
    DeleteFileW(file);                                       // RegSaveKeyEx wants to create it itself
    HKEY k;
    bool ok = false;
    if (RegOpenKeyExW(HKEY_USERS, key.c_str(), 0, KEY_READ, &k) == ERROR_SUCCESS) {
        ok = RegSaveKeyExW(k, file, nullptr, REG_LATEST_FORMAT) == ERROR_SUCCESS;
        RegCloseKey(k);
    }
    ok = ok && readShared(file, out) && out.size() > 4096 && !memcmp(out.data(), "regf", 4);
    DeleteFileW(file);
    return ok;
}

static bool openHive(const HiveFile& f, bags::Hive& h, const std::string& name, std::vector<std::string>* notes) {
    std::string err, msg;
    if (!h.load(f.data, err)) { if (notes) notes->push_back(name + ": " + err); return false; }
    if (h.dirty() && !h.applyLogs(f.logs, msg) && notes) notes->push_back(name + ": the newest changes are missing (" + msg + ")");
    return true;
}
static void readUser(UserBags& u, const HiveFile& usr, const HiveFile& nt, bool recover, bags::Result& out, std::vector<std::string>* notes) {
    bags::Hive hu, hn;
    bool haveUsr = !usr.data.empty() && openHive(usr, hu, "UsrClass.dat", notes), haveNt = !nt.data.empty() && openHive(nt, hn, "NTUSER.DAT", notes);
    if (u.folders.empty() || haveNt) u.folders = bags::userFolders(haveNt ? &hn : nullptr, narrow(u.profile));
    if (haveUsr) bags::parseHive(hu, "UsrClass.dat", u.folders, recover, out);
    if (haveNt) bags::parseHive(hn, "NTUSER.DAT", u.folders, recover, out);
}

std::vector<UserBags> loadThisPc(std::vector<std::string>& notes, std::string& err) {
    std::vector<UserBags> out;
    enablePrivilege(L"SeBackupPrivilege");
    HKEY list;
    const wchar_t* listKey = L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\ProfileList";
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, listKey, 0, KEY_READ, &list) != ERROR_SUCCESS) { err = "The user list could not be read"; return out; }
    wchar_t sid[256];
    for (DWORD i = 0, n = 256; RegEnumKeyExW(list, i, sid, &n, nullptr, nullptr, nullptr, nullptr) != ERROR_NO_MORE_ITEMS; i++, n = 256) {
        UserBags u;
        u.sid = sid;
        if (u.sid.rfind(L"S-1-5-21-", 0) != 0 && u.sid.rfind(L"S-1-12-1-", 0) != 0) continue;       // people, not services
        u.profile = regText(HKEY_LOCAL_MACHINE, std::wstring(listKey) + L"\\" + sid, L"ProfileImagePath");
        if (u.profile.empty() || !exists(u.profile)) continue;
        u.name = u.profile.substr(u.profile.find_last_of(L'\\') + 1);
        HKEY k;
        if (RegOpenKeyExW(HKEY_USERS, (u.sid + L"_Classes").c_str(), 0, KEY_READ, &k) == ERROR_SUCCESS) { u.loggedOn = true; RegCloseKey(k); }

        HiveFile usr, nt, usrNow, ntNow;
        std::string e;
        std::wstring usrPath = u.profile + L"\\AppData\\Local\\Microsoft\\Windows\\UsrClass.dat", ntPath = u.profile + L"\\NTUSER.DAT";
        bool file = readFiles(usrPath, usr, e);
        std::string e2;
        readFiles(ntPath, nt, e2);
        bool now = u.loggedOn && snapshot(u.sid + L"_Classes", usrNow.data);
        if (now) {
            if (!snapshot(u.sid, ntNow.data)) ntNow = nt;
            readUser(u, usrNow, ntNow, false, u.list, &notes);
            bags::Result older;
            if (file) { readUser(u, usr, nt, true, older, nullptr); bags::mergeDeleted(u.list, older); }
            else { u.list.facts.unread = true; notes.push_back(narrow(u.name) + ": deleted records could not be read (" + e + ")"); }
        } else if (file) readUser(u, usr, nt, true, u.list, &notes);
        else { notes.push_back(narrow(u.name) + ": UsrClass.dat could not be read (" + e + ")"); continue; }
        out.push_back(std::move(u));
    }
    RegCloseKey(list);
    std::stable_sort(out.begin(), out.end(), [](const UserBags& a, const UserBags& b) { return a.loggedOn > b.loggedOn; });
    if (out.empty()) err = notes.empty() ? "No user on this PC has ShellBags" : notes[0];
    return out;
}

std::vector<UserBags> loadCopy(const std::vector<std::wstring>& paths, std::vector<std::string>& notes, std::string& err) {
    std::vector<UserBags> out(1);
    HiveFile usr, nt;
    auto take = [&](const std::wstring& p) {
        HiveFile f;
        std::string e;
        bags::Hive h;
        if (!readFiles(p, f, e) || !h.load(f.data, e)) { notes.push_back(narrow(p) + ": " + e); return; }
        (h.find("Local Settings") || h.find("Wow6432Node") ? usr : nt) = std::move(f);     // told apart by content, a copy can have any name
    };
    for (std::wstring p : paths) {
        while (p.size() > 3 && (p.back() == L'\\' || p.back() == L'/')) p.pop_back();
        DWORD a = GetFileAttributesW(p.c_str());
        if (a == INVALID_FILE_ATTRIBUTES) { notes.push_back("Not found: " + narrow(p)); continue; }
        if (!(a & FILE_ATTRIBUTE_DIRECTORY)) { take(p); continue; }
        for (const wchar_t* n : { L"\\UsrClass.dat", L"\\NTUSER.DAT", L"\\AppData\\Local\\Microsoft\\Windows\\UsrClass.dat" }) if (exists(p + n)) take(p + n);
    }
    if (usr.data.empty() && nt.data.empty()) { err = notes.empty() ? "There is no UsrClass.dat or NTUSER.DAT here" : notes[0]; out.clear(); return out; }
    readUser(out[0], usr, nt, true, out[0].list, &notes);
    return out;
}
