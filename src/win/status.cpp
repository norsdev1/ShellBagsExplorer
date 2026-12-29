#include "win.hpp"
#include <algorithm>

static uint64_t ftU(const FILETIME& f) { return uint64_t(f.dwHighDateTime) << 32 | f.dwLowDateTime; }
// The records keep times in steps of two seconds.
static bool sameTime(uint64_t a, uint64_t b) { return a && b && (a > b ? a - b : b - a) <= 30000000ULL; }
static const DWORD SHARE = FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE;

// Asks NTFS for the folder with the recorded file number, wherever it is now. "" if it no longer exists.
static std::wstring findById(const std::wstring& root, const bags::Item& it) {
    HANDLE vol = CreateFileW(root.c_str(), FILE_READ_ATTRIBUTES, SHARE, nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    if (vol == INVALID_HANDLE_VALUE) return L"";
    FILE_ID_DESCRIPTOR id = {};
    id.dwSize = sizeof id;
    id.Type = FileIdType;
    id.FileId.QuadPart = LONGLONG(it.mftEntry | uint64_t(it.mftSeq) << 48);
    HANDLE h = OpenFileById(vol, &id, FILE_READ_ATTRIBUTES, SHARE, nullptr, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT);
    CloseHandle(vol);
    if (h == INVALID_HANDLE_VALUE) return L"";
    std::wstring path;
    BY_HANDLE_FILE_INFORMATION fi;
    // another drive can have the same letter now, and the same number for something else: the creation time must match too
    if (GetFileInformationByHandle(h, &fi) && sameTime(ftU(fi.ftCreationTime), it.created)) {
        std::wstring buf(4096, 0);
        DWORD n = GetFinalPathNameByHandleW(h, &buf[0], DWORD(buf.size()), VOLUME_NAME_DOS);
        if (n && n < buf.size()) { path = buf.substr(0, n); if (path.compare(0, 4, L"\\\\?\\") == 0) path = path.substr(4); }
    }
    CloseHandle(h);
    return path;
}

FolderCheck checkFolder(const bags::Entry& e, const bags::FolderMap& folders) {
    FolderCheck c;
    const std::string& p = e.path;
    if (p.size() < 3 || !isalpha((unsigned char)p[0]) || p[1] != ':') return c;        // system folder, phone, network share ...
    std::wstring root = std::wstring(1, wchar_t(p[0])) + L":\\";
    UINT type = GetDriveTypeW(root.c_str());
    if (type == DRIVE_REMOTE || folders.count(std::string("net:") + char(tolower((unsigned char)p[0])))) return c;
    wchar_t fs[32] = {};
    if (type <= DRIVE_NO_ROOT_DIR || !GetVolumeInformationW(root.c_str(), nullptr, 0, nullptr, nullptr, nullptr, fs, 32)) { c.status = ST_OFFLINE; return c; }

    const bags::Item& it = e.item;
    const bool id = it.mftEntry && it.mftSeq && !_wcsicmp(fs, L"NTFS");
    HANDLE h = CreateFileW((L"\\\\?\\" + widen(p)).c_str(), FILE_READ_ATTRIBUTES, SHARE, nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        DWORD err = GetLastError();
        if (err != ERROR_FILE_NOT_FOUND && err != ERROR_PATH_NOT_FOUND && err != ERROR_INVALID_NAME) { c.status = ST_ONDISK; return c; }     // there, but not for us
        c.status = ST_DELETED;
        if (id) c.now = findById(root, it);
        if (!c.now.empty() && c.now.find(L"$Recycle.Bin") == std::wstring::npos && c.now.find(L"$RECYCLE.BIN") == std::wstring::npos) c.status = ST_MOVED;
        return c;
    }
    c.status = ST_ONDISK;
    BY_HANDLE_FILE_INFORMATION fi;
    if (GetFileInformationByHandle(h, &fi)) {
        c.created = ftU(fi.ftCreationTime);
        c.modified = ftU(fi.ftLastWriteTime);
        uint64_t now = uint64_t(fi.nFileIndexHigh) << 32 | fi.nFileIndexLow;
        if (id && now != (it.mftEntry | uint64_t(it.mftSeq) << 48) && it.created && !sameTime(c.created, it.created)) {
            c.status = ST_RECREATED;
            c.now = findById(root, it);
        }
    }
    CloseHandle(h);
    return c;
}
