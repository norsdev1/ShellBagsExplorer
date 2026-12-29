// Windows side: reading the registry hives of every user, and what became of the folders.
#pragma once
#ifndef UNICODE
#define UNICODE
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <string>
#include <vector>
#include "../core/bags.hpp"

std::wstring widen(const std::string& s);
std::string narrow(const std::wstring& s);

struct UserBags {
    std::wstring name, sid, profile;
    bool loggedOn = false;                                  // its hives are loaded now
    bags::FolderMap folders;
    bags::Result list;
};

// acquire.cpp
void initCore();                                            // system code page and folder names for src/core
std::vector<UserBags> loadThisPc(std::vector<std::string>& notes, std::string& err);
// Copied hives: files, or a folder that holds UsrClass.dat and/or NTUSER.DAT.
std::vector<UserBags> loadCopy(const std::vector<std::wstring>& paths, std::vector<std::string>& notes, std::string& err);

// status.cpp
enum Status { ST_NONE, ST_ONDISK, ST_RECREATED, ST_MOVED, ST_DELETED, ST_OFFLINE };    // ST_NONE: nothing to look for on a drive
struct FolderCheck {
    Status status = ST_NONE;
    std::wstring now;                                       // where the recorded folder is now, if it is somewhere else
    uint64_t created = 0, modified = 0;                     // of the folder that is at the path now
};
FolderCheck checkFolder(const bags::Entry& e, const bags::FolderMap& folders);
