// Turns a user's registry hives into the list of folders opened in Explorer and in file dialogs.
#pragma once
#include <map>
#include "hive.hpp"
#include "shellitem.hpp"

namespace bags {

struct Entry {
    int parent = -1;                     // index of the folder it was opened from; always smaller than its own index
    Item item;
    std::string shown;                   // full path, or the way to it in Explorer if it is not on a drive
    std::string path;                    // real path, "" for system folders, phones, archive contents ...
    std::string source, key;             // hive and registry key
    std::string value;                   // value name inside that key
    std::vector<uint8_t> raw;
    Fields view;                         // saved view settings
    uint64_t opened = 0;                 // newest time the folder is known to have been used
    std::string openedWhy;
    uint64_t firstOpened = 0;            // only known while no folder inside it was opened
    uint64_t keyWrite = 0, viewSaved = 0;
    int mru = -1, nodeSlot = -1, children = 0;
    bool recovered = false;              // found in deleted parts of the hive
    bool seenOnly = false;               // not opened: an icon whose position was saved in a folder view (mostly the desktop)
};

struct Facts {                           // for the bypass checks
    bool found = false;                  // there is a BagMRU key
    int folders = 0, recovered = 0, missing = 0, orphanBags = 0, limit = -1;
    bool unread = false;                 // the deleted parts could not be read
    bool rootDeleted = false;            // an older BagMRU root lies in the deleted parts
    uint64_t oldest = 0, newest = 0, newestDeleted = 0;
    std::vector<std::string> gaps;       // keys with missing entries
};

typedef std::map<std::string, std::string> FolderMap;    // system folder id, "desktop" or "home" -> real path; "net:z" for a mapped drive Z:

struct Result { std::vector<Entry> entries; Facts facts; };

// profile: the user's folder, used for %USERPROFILE%; nt may be null; may stay "%USERPROFILE%" for copied hives.
FolderMap userFolders(const Hive* nt, const std::string& profile);
void parseHive(Hive& hive, const std::string& source, const FolderMap& folders, bool recover, Result& out);
// Adds what only the second result has, as recovered entries.
void mergeDeleted(Result& main, const Result& older);

} // namespace bags
