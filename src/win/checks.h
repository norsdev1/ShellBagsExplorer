// "ShellBags Bypass" checks: signs that the ShellBags were deleted, cleaned or kept from recording.
#pragma once
#include "common.h"
#include <aclapi.h>
#include <sddl.h>

struct Check { int status = 0; std::wstring name, result, detail; };   // status: 0 OK, 1 FAIL, 2 WARN
struct UserFacts { std::wstring name, sid, profile; bags::Facts f; };  // one for every user who is logged on
static const ULONGLONG DAY = 864000000000ULL;                          // in FILETIME units
static const wchar_t* SHELL_KEY = L"\\Local Settings\\Software\\Microsoft\\Windows\\Shell";

static ULONGLONG WindowsInstallTime() {   // a big Windows update counts as an install too
    DWORD t = 0, sz = sizeof t;
    return RegGetValueW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion", L"InstallDate", RRF_RT_REG_DWORD, nullptr, &t, &sz) == ERROR_SUCCESS && t ? (t + 11644473600ULL) * 10000000ULL : 0;
}
static ULONGLONG Now() { FILETIME f; GetSystemTimeAsFileTime(&f); return FtToU(f); }
static ULONGLONG CreatedTime(const std::wstring& file) {
    WIN32_FILE_ATTRIBUTE_DATA a{};
    return GetFileAttributesExW(file.c_str(), GetFileExInfoStandard, &a) ? FtToU(a.ftCreationTime) : 0;
}
// a later user makes a result worse, never better
static void Raise(Check& c, int status, const std::wstring& result) {
    if (c.result.empty() || (status && !c.status) || (status == 1 && c.status != 1)) { c.status = status; c.result = result; }
}
static std::wstring Head(const std::vector<UserFacts>& us, const UserFacts& u) { return us.size() > 1 ? u.name + L"\n" : L""; }

static Check MissingCheck(const std::vector<UserFacts>& us) {
    Check c; c.name = L"ShellBags missing";
    for (auto& u : us) {
        c.detail += Head(us, u) + Fmt(L"Folders on record: %d\n", u.f.folders);
        if (!u.f.found) { Raise(c, 1, L"BagMRU is missing"); c.detail += L"The BagMRU key does not exist. Windows makes it as soon as a folder is opened.\n"; }
        else Raise(c, 0, L"No");
    }
    return c;
}
static Check DeletedCheck(const std::vector<UserFacts>& us) {
    Check c; c.name = L"ShellBags deleted";
    for (auto& u : us) {
        if (u.f.unread) { Raise(c, 2, L"Could not check"); c.detail += Head(us, u) + L"The registry file could not be read, so deleted records cannot be seen.\n"; continue; }
        c.detail += Head(us, u) + Fmt(L"Deleted records that could be recovered: %d\n", u.f.recovered);
        if (u.f.newestDeleted) c.detail += L"Newest of them was last used: " + FmtTime(u.f.newestDeleted) + L"\n";
        bool many = u.f.recovered > 10 && u.f.recovered * 4 > u.f.folders;
        if (u.f.rootDeleted) {
            Raise(c, 1, L"BagMRU was deleted");
            c.detail += L"An older BagMRU key with folders in it lies in the deleted part of the registry:\nthe whole list was deleted and Windows started a new one.\n";
        } else if (many) {
            Raise(c, 2, Fmt(L"%d records deleted", u.f.recovered));
            c.detail += L"Search for \"recovered\" to see them. Windows also removes records by itself.\n";
        } else Raise(c, 0, L"No");
    }
    return c;
}
static Check GapCheck(const std::vector<UserFacts>& us) {
    Check c; c.name = L"Missing entries";
    for (auto& u : us) {
        if (u.f.missing) Raise(c, 2, Fmt(L"%d missing", u.f.missing)); else Raise(c, 0, L"No");
        c.detail += Head(us, u) + (u.f.missing ? Fmt(L"%d numbers are missing from the lists. Single folders may have been removed from:\n", u.f.missing) : L"The numbers in all lists are complete.\n");
        for (size_t i = 0; i < u.f.gaps.size() && i < 30; i++) c.detail += L"    " + widen(u.f.gaps[i]) + L"\n";
        c.detail += Fmt(L"View settings without a folder: %d\n", u.f.orphanBags);
    }
    return c;
}
static Check HistoryCheck(const std::vector<UserFacts>& us, ULONGLONG installed) {
    Check c; c.name = L"Record history";
    for (auto& u : us) {
        c.detail += Head(us, u) + Fmt(L"Folders on record: %d\n", u.f.folders) + L"Oldest record: " + FmtTime(u.f.oldest) + L"\nWindows installed: " + (installed ? FmtTime(installed) : L"unknown") + L"\n";
        bool old = !installed || Now() > installed + 14 * DAY;      // a fresh Windows has few records anyway
        bool few = old && u.f.folders < 20, late = installed && u.f.oldest > installed + 14 * DAY;
        Raise(c, few || late ? 2 : 0, few ? Fmt(L"Only %d folders", u.f.folders) : late ? L"Starts late" : L"Normal");
        if (few || late) c.detail += L"\nA Windows that has been in use for a while normally has many folders on record,\nthe oldest from around the day it was installed. Older records may have been removed.\n";
    }
    return c;
}
static Check StoppedCheck(const std::vector<UserFacts>& us) {
    Check c; c.name = L"Recording stopped";
    for (auto& u : us) {
        bool stale = !u.f.newest || Now() > u.f.newest + 7 * DAY;
        Raise(c, stale ? 2 : 0, stale ? L"No new records" : L"No");
        c.detail += Head(us, u) + L"Newest record: " + FmtTime(u.f.newest) + L"\n";
        if (stale) c.detail += L"\nNo folder was recorded in the last 7 days. The PC was not used, or recording is blocked.\n";
    }
    return c;
}
static Check LimitCheck(const std::vector<UserFacts>& us) {
    Check c; c.name = L"Folder limit (BagMRU Size)";
    for (auto& u : us) {
        c.detail += Head(us, u);
        if (u.f.limit < 0) { Raise(c, 0, L"Default"); c.detail += L"The limit was not changed.\n"; continue; }
        bool low = u.f.limit < 1000;
        Raise(c, low ? 1 : 0, Fmt(L"%d folders", u.f.limit));
        c.detail += Fmt(L"BagMRU Size = %d\n", u.f.limit);
        if (low) c.detail += L"Windows only remembers this many folders and drops the older ones.\n";
    }
    return c;
}
// Can the user still write to the key? Taking that away stops the recording without any other trace.
static Check AccessCheck(const std::vector<UserFacts>& us) {
    Check c; c.name = L"Recording blocked";
    for (auto& u : us) {
        c.detail += Head(us, u);
        for (const wchar_t* sub : { L"", L"\\BagMRU", L"\\Bags" }) {
            std::wstring path = u.sid + L"_Classes" + SHELL_KEY + sub;
            HKEY k;
            LONG e = RegOpenKeyExW(HKEY_USERS, path.c_str(), 0, READ_CONTROL, &k);
            if (e == ERROR_FILE_NOT_FOUND) continue;                      // the first check tells about that
            DWORD size = 0;
            ACCESS_MASK mask = 0;
            bool known = false;
            PSID sid = nullptr;
            if (e == ERROR_SUCCESS) {
                RegGetKeySecurity(k, DACL_SECURITY_INFORMATION, nullptr, &size);
                std::vector<BYTE> sd(size + 1);
                BOOL has = FALSE, def = FALSE; PACL acl = nullptr;
                if (RegGetKeySecurity(k, DACL_SECURITY_INFORMATION, sd.data(), &size) == ERROR_SUCCESS && GetSecurityDescriptorDacl(sd.data(), &has, &acl, &def) && ConvertStringSidToSidW(u.sid.c_str(), &sid)) {
                    TRUSTEE_W t{};
                    BuildTrusteeWithSidW(&t, sid);
                    if (!has || !acl) { known = true; mask = KEY_ALL_ACCESS; }      // no list: everybody may do everything
                    else known = GetEffectiveRightsFromAclW(acl, &t, &mask) == ERROR_SUCCESS;
                }
                if (sid) LocalFree(sid);
                RegCloseKey(k);
            }
            const bool blocked = e == ERROR_ACCESS_DENIED || (known && (mask & (KEY_SET_VALUE | KEY_CREATE_SUB_KEY)) != (KEY_SET_VALUE | KEY_CREATE_SUB_KEY));
            if (blocked) Raise(c, 1, L"No write access");
            else if (!known) Raise(c, 2, L"Could not check");
            else Raise(c, 0, L"No");
            c.detail += std::wstring(blocked ? L"The user may not write to " : known ? L"The user may write to " : L"Could not check ") + (*sub ? sub + 1 : L"Shell") + L"\n";
        }
        if (c.result.empty()) Raise(c, 2, L"Could not check");
    }
    return c;
}
static Check ReplacedCheck(const std::vector<UserFacts>& us) {
    Check c; c.name = L"UsrClass.dat replaced";
    for (auto& u : us) {
        ULONGLONG usr = CreatedTime(u.profile + L"\\AppData\\Local\\Microsoft\\Windows\\UsrClass.dat"), nt = CreatedTime(u.profile + L"\\NTUSER.DAT");
        bool late = usr && nt && usr > nt + 3 * DAY;
        Raise(c, late || !usr ? 2 : 0, !usr ? L"Could not check" : late ? L"Newer than the user" : L"No");
        c.detail += Head(us, u) + L"UsrClass.dat created: " + FmtTime(usr) + L"\nNTUSER.DAT created: " + FmtTime(nt) + L"\n";
        if (late) c.detail += L"\nBoth files are made when the user logs on for the first time. A newer UsrClass.dat\nmeans the old one was deleted, or Windows replaced a damaged one.\n";
    }
    return c;
}

static std::vector<Check> RunChecks(const std::vector<UserFacts>& us) {
    if (us.empty()) { Check c; c.status = 2; c.name = L"ShellBags"; c.result = L"Could not check"; c.detail = L"No logged-on user was found."; return { c }; }
    ULONGLONG installed = WindowsInstallTime();
    return { MissingCheck(us), DeletedCheck(us), GapCheck(us), HistoryCheck(us, installed), StoppedCheck(us), LimitCheck(us), AccessCheck(us), ReplacedCheck(us) };
}
