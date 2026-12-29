// Shell items: the binary records a BagMRU key stores for every folder.
#pragma once
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace bags {

typedef std::vector<std::pair<std::string, std::string>> Fields;

struct Item {
    std::string kind;                    // "Folder", "Drive", "System folder", "Archive content" ...
    std::string name;
    std::string shortName;               // 8.3 name
    std::string guid;                    // system folder id, lower case, no braces
    std::string path;                    // full path, only if the item carries one itself
    uint64_t created = 0, modified = 0, accessed = 0;    // FILETIME (UTC) of the folder when it was recorded
    uint64_t mftEntry = 0;
    uint16_t mftSeq = 0;
    bool file = false;                   // a file or folder of a drive (name is one path component)
    bool userFile = false;               // lies directly in the user's profile folder
    std::vector<Item> target;            // the folder it stands for (quick access), or that was searched (kind "Search")
    Fields more;                         // everything else worth showing
};

// p points at the 2-byte item size. Never fails: what cannot be decoded becomes kind "Unknown".
Item parseItem(const uint8_t* p, size_t n);
// All items of an ID list, up to its empty terminator.
std::vector<Item> parseItemList(const uint8_t* p, size_t n);

std::string guidText(const uint8_t* p);             // lower case, no braces
const char* guidName(const std::string& guid);      // nullptr if not known
extern std::string (*lookupGuid)(const std::string& guid);      // asked for the ids guidName does not know; may be null
extern std::string (*decodeAnsi)(const uint8_t* p, size_t n);   // Latin-1 unless the Windows side sets the system code page

} // namespace bags
