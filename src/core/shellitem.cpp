#include "shellitem.hpp"
#include "hive.hpp"
#include <cctype>
#include <cstdio>

namespace bags {

static std::string latin1(const uint8_t* p, size_t n) {
    std::string s;
    for (size_t i = 0; i < n; i++)
        if (p[i] < 0x80) s += char(p[i]);
        else { s += char(0xC0 | p[i] >> 6); s += char(0x80 | (p[i] & 63)); }
    return s;
}
std::string (*decodeAnsi)(const uint8_t*, size_t) = latin1;
std::string (*lookupGuid)(const std::string&) = nullptr;

namespace {

// Bounds-checked view: reading outside of the data gives 0 or "".
struct Buf {
    const uint8_t* p; size_t n;
    bool has(size_t o, size_t len) const { return o <= n && len <= n - o; }
    uint8_t u8(size_t o) const { return has(o, 1) ? p[o] : 0; }
    uint16_t u16(size_t o) const { return has(o, 2) ? uint16_t(p[o] | p[o + 1] << 8) : 0; }
    uint32_t u32(size_t o) const { return u16(o) | uint32_t(u16(o + 2)) << 16; }
    uint64_t u64(size_t o) const { return u32(o) | uint64_t(u32(o + 4)) << 32; }
    Buf sub(size_t o, size_t len) const { return o >= n ? Buf{p, 0} : Buf{p + o, len < n - o ? len : n - o}; }
    std::string guid(size_t o) const { return has(o, 16) ? guidText(p + o) : ""; }
    size_t wlen(size_t o, size_t maxBytes = size_t(-1)) const {      // bytes before the UTF-16 terminator
        size_t l = 0;
        while (l + 2 <= maxBytes && has(o + l, 2) && u16(o + l)) l += 2;
        return l;
    }
    size_t alen(size_t o) const { size_t l = 0; while (has(o + l, 1) && p[o + l]) l++; return l; }
    std::string wide(size_t o, size_t maxBytes = size_t(-1)) const { return o < n ? utf16ToUtf8(p + o, wlen(o, maxBytes)) : ""; }
    std::string ansi(size_t o) const { return o < n ? decodeAnsi(p + o, alen(o)) : ""; }
};

const uint64_t kSecond = 10000000ULL;

uint64_t dosTime(uint32_t v) {                       // MS-DOS date and time, stored in UTC
    unsigned date = v & 0xFFFF, time = v >> 16;
    int d = date & 31, m = date >> 5 & 15, y = 1980 + (date >> 9), hh = time >> 11, mm = time >> 5 & 63, ss = (time & 31) * 2;
    static const int len[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    bool leap = y % 4 == 0 && (y % 100 != 0 || y % 400 == 0);
    if (m < 1 || m > 12 || d < 1 || d > len[m - 1] + (m == 2 && leap) || hh > 23 || mm > 59 || ss > 59) return 0;
    int64_t yy = m <= 2 ? y - 1 : y, era = yy / 400, yoe = yy - era * 400;
    int64_t doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1, doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    int64_t days = era * 146097 + doe - 719468;
    return uint64_t(days * 86400 + hh * 3600 + mm * 60 + ss + 11644473600LL) * kSecond;
}
uint64_t fileTime(uint64_t v) {                      // 0 unless it is a time between 1980 and 2100
    return v >= 119600064000000000ULL && v < 157469184000000000ULL ? v : 0;
}

void add(Item& it, const char* k, const std::string& v) { if (!v.empty()) it.more.push_back({k, v}); }
std::string hex(uint64_t v, int digits) { char b[24]; snprintf(b, sizeof b, "0x%0*llX", digits, (unsigned long long)v); return b; }
bool startsLikePath(const std::string& s) {
    return (s.size() >= 3 && isalpha((unsigned char)s[0]) && s[1] == ':' && s[2] == '\\') || (s.size() > 3 && s[0] == '\\' && s[1] == '\\' && s[2] != '?');
}
std::string attributes(uint32_t a) {
    static const struct { uint32_t bit; const char* name; } names[] = {
        {1, "read-only"}, {2, "hidden"}, {4, "system"}, {0x10, "folder"}, {0x20, "archive"}, {0x100, "temporary"}, {0x400, "link"},
        {0x800, "compressed"}, {0x1000, "offline"}, {0x2000, "not indexed"}, {0x4000, "encrypted"}};
    std::string s;
    for (auto& x : names) if (a & x.bit) s += (s.empty() ? "" : ", ") + std::string(x.name);
    return s;
}
void setGuid(Item& it, const std::string& g) {
    it.guid = g;
    const char* n = guidName(g);
    it.name = n ? n : lookupGuid ? lookupGuid(g) : "";
    if (it.name.empty()) it.name = "{" + g + "}";
}

// ---------------------------------------------------------------- property stores ("1SPS")
struct Prop { std::string set; uint32_t id; std::string name, value; uint16_t type; Buf data; };

const char* propName(const std::string& set, uint32_t id) {
    static const struct { const char* set; uint32_t id; const char* name; } t[] = {
        {"b725f130-47ef-101a-a5f1-02608c9eebac", 4, "Item type"}, {"b725f130-47ef-101a-a5f1-02608c9eebac", 10, "Display name"},
        {"b725f130-47ef-101a-a5f1-02608c9eebac", 12, "Size"}, {"b725f130-47ef-101a-a5f1-02608c9eebac", 13, "Attributes"},
        {"b725f130-47ef-101a-a5f1-02608c9eebac", 14, "Modified"}, {"b725f130-47ef-101a-a5f1-02608c9eebac", 15, "Created"},
        {"b725f130-47ef-101a-a5f1-02608c9eebac", 16, "Accessed"},
        {"28636aa6-953d-11d2-b5d6-00c04fd918d0", 5, "Computer"}, {"28636aa6-953d-11d2-b5d6-00c04fd918d0", 11, "Item class"},
        {"28636aa6-953d-11d2-b5d6-00c04fd918d0", 24, "Parsing name"}, {"28636aa6-953d-11d2-b5d6-00c04fd918d0", 25, "Folder flags"},
        {"28636aa6-953d-11d2-b5d6-00c04fd918d0", 30, "Parsing path"}, {"28636aa6-953d-11d2-b5d6-00c04fd918d0", 32, "Target"},
        {"e3e0584c-b788-4a5a-bb20-7f5a44c9acdd", 6, "Folder path"}, {"e3e0584c-b788-4a5a-bb20-7f5a44c9acdd", 7, "Folder"},
        {"f29f85e0-4ff9-1068-ab91-08002b27b3d9", 2, "Title"}, {"f29f85e0-4ff9-1068-ab91-08002b27b3d9", 4, "Author"},
        {"49691c90-7e17-101a-a91c-08002b2ecda9", 3, "Search rank"}, {"1e3ee840-bc2b-476c-8237-2acd1a839b22", 2, "Search text"},
        {"1e3ee840-bc2b-476c-8237-2acd1a839b22", 3, "Search kind"}, {"1e3ee840-bc2b-476c-8237-2acd1a839b22", 8, "Search name"},
        {"9b174b35-40ff-11d2-a27e-00c04fc30871", 2, "Free space"}, {"9b174b35-40ff-11d2-a27e-00c04fc30871", 3, "Capacity"},
        {"446d16b1-8dad-4870-a748-402ea43d788c", 104, "Volume id"}, {"ffae9db7-1c8d-43ff-818c-84403aa3732d", 100, "Source app"},
    };
    for (auto& x : t) if (x.id == id && set == x.set) return x.name;
    return nullptr;
}

std::string propValue(uint16_t type, const Buf& b) {
    switch (type) {
    case 0x02: return std::to_string(int16_t(b.u16(0)));
    case 0x03: case 0x16: return std::to_string(int32_t(b.u32(0)));
    case 0x0A: return hex(b.u32(0), 8);
    case 0x0B: return b.u16(0) ? "Yes" : "No";
    case 0x11: return std::to_string(b.u8(0));
    case 0x12: return std::to_string(b.u16(0));
    case 0x13: case 0x17: return std::to_string(b.u32(0));
    case 0x14: return std::to_string(int64_t(b.u64(0)));
    case 0x15: return std::to_string(b.u64(0));
    case 0x1F: case 0x08: return b.wide(4, size_t(b.u32(0)) * 2);
    case 0x1E: return b.sub(4, b.u32(0)).ansi(0);
    case 0x40: return b.u64(0) ? filetimeText(b.u64(0)) + (filetimeText(b.u64(0)).empty() ? "" : " UTC") : "";
    case 0x48: return "{" + b.guid(0) + "}";
    case 0x101F: {                                    // list of strings
        std::string s;
        size_t o = 4;
        for (uint32_t i = 0; i < b.u32(0) && i < 64 && b.has(o, 4); i++) {
            size_t len = size_t(b.u32(o)) * 2;
            s += (i ? "; " : "") + b.wide(o + 4, len);
            o += 4 + (len + 3) / 4 * 4;
        }
        return s;
    }
    }
    return "";
}

// Reads sheets from the start of b; used = bytes up to and including the empty sheet that ends the store.
std::vector<Prop> parseStore(const Buf& b, size_t* used = nullptr) {
    std::vector<Prop> out;
    size_t o = 0;
    while (b.has(o, 4)) {
        uint32_t size = b.u32(o);
        if (!size) { o += 4; break; }
        if (size < 24 || !b.has(o, size) || b.u32(o + 4) != 0x53505331) break;      // "1SPS"
        std::string set = b.guid(o + 8);
        bool named = set == "d5cdd505-2e9c-101b-9397-08002b2cf9ae";
        for (size_t v = o + 24; v + 9 <= o + size;) {
            uint32_t vs = b.u32(v);
            if (vs < 9 || vs > o + size - v) break;
            Prop p;
            p.set = set;
            size_t data = v + 9;
            p.id = named ? 0 : b.u32(v + 4);
            if (named) {
                p.name = b.sub(v + 9, b.u32(v + 4)).wide(0);
                data += b.u32(v + 4);
            } else if (const char* n = propName(set, p.id)) p.name = n;
            else p.name = set + "/" + std::to_string(p.id);
            p.type = b.u16(data);
            p.data = data + 4 <= v + vs ? b.sub(data + 4, v + vs - data - 4) : Buf{b.p, 0};
            p.value = propValue(p.type, p.data);
            out.push_back(p);
            v += vs;
        }
        o += size;
    }
    if (used) *used = o;
    return out;
}

// The item stands for a folder elsewhere (quick access, recent folders): take that folder's name and times.
void useTarget(Item& it, const Buf& list) {
    it.target = parseItemList(list.p, list.n);
    if (it.target.empty()) return;
    const Item& last = it.target.back();
    if (it.name.empty()) it.name = last.name;
    if (last.file) { it.created = last.created; it.modified = last.modified; it.accessed = last.accessed; it.mftEntry = last.mftEntry; it.mftSeq = last.mftSeq; }
}

void useStore(Item& it, const std::vector<Prop>& props) {
    for (auto& p : props) {
        const bool shell = p.set == "28636aa6-953d-11d2-b5d6-00c04fd918d0", storage = p.set == "b725f130-47ef-101a-a5f1-02608c9eebac";
        if (storage && p.id == 10 && !p.value.empty() && it.name.empty()) it.name = p.value;
        if (storage && p.type == 0x40) {
            uint64_t t = fileTime(p.data.u64(0));
            if (p.id == 14 && !it.modified) it.modified = t;
            if (p.id == 15 && !it.created) it.created = t;
            if (p.id == 16 && !it.accessed) it.accessed = t;
        }
        if (shell && (p.id == 30 || p.id == 24) && it.path.empty() && startsLikePath(p.value)) it.path = p.value;
        if (shell && p.id == 32) {                    // the ID list of the real folder this item stands for
            useTarget(it, p.data.sub(4, p.data.u32(0)));
            continue;
        }
        if (p.name == "AutoList") {                   // search results: a stream with the list view and the searched folder
            size_t o = 4 + (size_t(p.data.u32(0)) + 3) / 4 * 4;                      // behind the name of the stream
            Buf s = p.data.sub(o + 4, p.data.u32(o));
            if (s.guid(0) == "384ea5ae-ade1-4e8a-8a9b-7bea78fff1e9") { Buf list = s.sub(0x36, s.u16(0x34)); it.target = parseItemList(list.p, list.n); }
        }
        if (p.name == "AutolistCacheKey" && p.value.size() > 1) {      // their title and a digit
            it.kind = "Search";
            it.name = p.value.substr(0, p.value.size() - 1);
            continue;
        }
        if (p.name == "AutolistCacheTime") continue;
        if (!p.value.empty()) it.more.push_back({p.name, p.value});
    }
}

// ---------------------------------------------------------------- extension blocks (0xBEEFxxxx)
bool isBlock(const Buf& b, size_t o) {
    uint16_t size = b.u16(o);
    return size >= 8 && b.has(o, size) && (b.u32(o + 4) & 0xFFFFFF00) == 0xBEEF0000;
}
size_t findBlocks(const Buf& b, size_t from) {
    size_t last = b.u16(b.n >= 2 ? b.n - 2 : 0);      // a block ends with the offset of the first one
    if (last >= from && isBlock(b, last)) return last;
    for (size_t o = from; o + 8 <= b.n; o++) if (isBlock(b, o)) return o;
    return 0;
}
void parseBlocks(Item& it, const Buf& b, size_t o) {
    std::string seen;
    for (; o && isBlock(b, o); o += b.u16(o)) {
        Buf x = b.sub(o, b.u16(o));
        uint32_t id = x.u32(4) & 0xFF;
        uint16_t ver = x.u16(2);
        seen += (seen.empty() ? "" : ", ") + hex(0xBEEF0000u | id, 8);
        switch (id) {
        case 0x04: {
            it.created = dosTime(x.u32(8));
            it.accessed = dosTime(x.u32(12));
            size_t at = 18;
            if (ver >= 7) {
                uint64_t ref = x.u64(20);
                it.mftEntry = ref & 0xFFFFFFFFFFFFULL;
                it.mftSeq = uint16_t(ref >> 48);
                at = 36;
            }
            uint16_t localized = 0;
            if (ver >= 3) { localized = x.u16(at); at += 2; }
            if (ver >= 9) at += 4;
            if (ver >= 8) at += 4;
            std::string longName = x.wide(at);
            if (!longName.empty()) it.name = longName;
            at += x.wlen(at) + 2;
            if (localized && at + 2 < x.n) add(it, "Localized name", ver >= 7 ? x.wide(at) : x.ansi(at));
            break;
        }
        case 0x03: { const char* n = guidName(x.guid(8)); add(it, "Shell folder", n ? n : "{" + x.guid(8) + "}"); break; }
        case 0x1A: add(it, "File type", x.wide(10)); break;
        case 0x1D: add(it, "Program", x.wide(10)); break;
        case 0x25:
        case 0x26: {
            if (id == 0x26 && x.u32(8 + 4) == 0x53505331) { useStore(it, parseStore(x.sub(8, x.n))); break; }
            uint64_t a = fileTime(x.u64(12)), m = fileTime(x.u64(20)), c = id == 0x26 ? fileTime(x.u64(28)) : 0;
            if (id == 0x25) { add(it, "Time 1", filetimeText(a)); add(it, "Time 2", filetimeText(m)); }
            else { if (!it.created) it.created = a; if (!it.modified) it.modified = m; if (!it.accessed) it.accessed = c; }
            break;
        }
        case 0x10: useStore(it, parseStore(x.sub(16, x.n))); break;
        case 0x21: case 0x22: case 0x24: case 0x27: useStore(it, parseStore(x.sub(8, x.n))); break;
        }
    }
    add(it, "Extension blocks", seen);
}

// ---------------------------------------------------------------- item kinds
// size | type | 0 | file size | modified | attributes | name | blocks. Also embedded in user-file and disc items.
void fileEntry(Item& it, const Buf& b, size_t o, uint8_t type) {
    it.file = true;
    uint32_t size = b.u32(o + 4), attr = b.u16(o + 12);
    it.modified = dosTime(b.u32(o + 8));
    it.kind = (type & 1) || (attr & 0x10) ? "Folder" : "File";
    if (type & 4) it.name = b.wide(o + 14);
    else it.name = b.ansi(o + 14);
    it.shortName = it.name;
    if (size) add(it, "Size", std::to_string(size));
    add(it, "Attributes", attributes(attr));
}

bool zipDate(const Buf& b, size_t o) {                // "MM/dd/yyyy  HH:mm:ss" or "N/A" in UTF-16
    static const char* mask = "00/00/0000  00:00:00";
    if (b.u16(o) == 'N' && b.u16(o + 2) == '/' && b.u16(o + 4) == 'A' && !b.u16(o + 6)) return true;
    for (int i = 0; mask[i]; i++) {
        uint16_t c = b.u16(o + i * 2);
        if (mask[i] == '0' ? c < '0' || c > '9' : c != mask[i]) return false;
    }
    return true;
}
bool zipContent(Item& it, const Buf& b) {             // a folder inside a .zip opened in Explorer
    size_t date = zipDate(b, 0x24) ? 0x24 : zipDate(b, 0x18) ? 0x18 : 0, o = date == 0x24 ? 84 : 60;
    if (!date) return false;
    uint32_t len = b.u16(o), parent = b.u16(o + 4);
    if (!len || !b.has(o + 8, len * 2)) return false;
    it.kind = "Archive content";
    it.name = b.wide(o + 8, len * 2);
    if (parent) add(it, "Folder in archive", b.wide(o + 8 + len * 2 + 2, parent * 2));
    std::string t = b.wide(date, 40);
    if (t != "N/A") add(it, "Time in archive", t);
    return true;
}
bool archiveContent(Item& it, const Buf& b) {         // the same for .rar, .7z ... on Windows 11
    uint32_t attr = b.u32(4), len = b.u16(0x1C), parent = b.u16(0x1E);
    size_t end = 0x20 + (len + parent) * 2;
    uint64_t t = b.u64(0x10);
    if (!(attr & 0x10) || attr > 0xFFFF || !len || !b.has(end, 2) || b.u16(end) || b.wlen(0x20) != (len + parent) * 2) return false;
    if ((t && !fileTime(t)) || (parent && b.u16(end - len * 2 - 2) != '\\')) return false;
    it.kind = "Archive content";
    it.name = b.wide(0x20 + parent * 2);
    it.modified = fileTime(t);
    if (parent) add(it, "Folder in archive", b.wide(0x20, parent * 2));
    return true;
}
bool findData(Item& it, const Buf& b) {               // cloud folders keep full 64-bit times
    if (b.guid(4) != "1ca7ea69-e26a-44c9-9182-a9128722c66f" || b.n < 0x6C) return false;
    it.file = true;
    it.kind = b.u32(0x20) & 0x10 ? "Folder" : "File";
    it.created = fileTime(b.u64(0x24)); it.accessed = fileTime(b.u64(0x2C)); it.modified = fileTime(b.u64(0x34));
    it.name = b.wide(b.u16(0x18), size_t(b.u16(0x14)) * 2);
    add(it, "Attributes", attributes(b.u32(0x20)));
    return !it.name.empty();
}
bool documentDrive(Item& it, const Buf& b) {
    uint8_t t = b.u8(2);
    if (b.n < 0x2C || b.u8(3) != 0x55 || !(t == 0xFC || (t == 0xFF && b.u8(0xD1) == 5))) return false;
    size_t o = t == 0xFF ? 0x13 : 0x09;
    it.file = true;
    it.kind = t == 0xFF ? "Folder" : "File";
    it.name = b.wide(t == 0xFF ? 0xD2 : 0x29);
    it.created = fileTime(b.u64(o)); it.modified = fileTime(b.u64(o + 8)); it.accessed = fileTime(b.u64(o + 16));
    return !it.name.empty();
}
bool ftpEntry(Item& it, const Buf& b) {
    uint32_t sig = b.u32(6);
    if ((sig != 0x00030005 && sig != 0x00030009) || b.n < 0x2C) return false;
    size_t wide = 0x26 + (b.alen(0x26) + 4) / 4 * 4;
    it.kind = sig == 0x00030005 ? "FTP folder" : "FTP file";
    it.modified = fileTime(b.u64(0x16));
    it.name = b.wide(wide);
    if (it.name.empty()) it.name = b.ansi(0x26);
    return !it.name.empty();
}
bool phone(Item& it, const Buf& b) {                  // MTP: phones and cameras
    uint32_t sig = b.u32(6);
    if (sig == 0x08312006) {
        size_t names = 0x28, a = size_t(b.u32(0x1E)) * 2, d = size_t(b.u32(0x22)) * 2;
        it.kind = "Phone";
        it.name = b.wide(names, a);
        add(it, "Device path", b.wide(names + a, d));
    } else if (sig == 0x10312005) {
        size_t o = 0x36;                              // name, id and file system follow their three lengths
        uint32_t l1 = b.u32(0x26), l2 = b.u32(0x2A), l3 = b.u32(0x2E);
        it.kind = "Phone storage";
        it.name = b.wide(o, size_t(l1) * 2);
        add(it, "Storage id", b.wide(o + size_t(l1) * 2, size_t(l2) * 2));
        add(it, "File system", b.wide(o + (size_t(l1) + l2) * 2, size_t(l3) * 2));
    } else if (sig == 0x07192006) {
        size_t l1 = size_t(b.u32(0x3E)) * 2, l2 = size_t(b.u32(0x42)) * 2, l3 = size_t(b.u32(0x46)) * 2, o = 0x4A;
        it.kind = "Phone folder";
        it.modified = fileTime(b.u64(0x1A)); it.created = fileTime(b.u64(0x22));
        it.name = b.wide(o + l1, l2);
        if (it.name.empty()) it.name = b.wide(o, l1);
        add(it, "Object id", b.wide(o + l1 + l2, l3));
    } else return false;
    return !it.name.empty();
}

// Items described by properties: searches, libraries, quick access, cloud folders ...
void propertyView(Item& it, const Buf& b) {
    size_t id = b.u16(12), o = 14, used = 0;
    if (b.u32(6) == 0x0A291CF0) { id = 0; o = 10; }
    it.kind = "Other";
    std::string guid;
    if (id == 16 && b.u32(6) == 0x23FEBBEE) guid = b.guid(o);
    o += id;
    if (b.u32(o + 4) == 0x53505331) useStore(it, parseStore(b.sub(o, b.n), &used));
    if (!guid.empty() && it.name.empty()) { setGuid(it, guid); it.kind = "System folder"; }
    if (it.name.empty() && it.path.empty()) {          // some end with the id of the folder they show
        std::string g = b.guid(14 + id + b.u16(10) + 2 + 16);
        if (!g.empty() && guidName(g)) { setGuid(it, g); it.kind = "System folder"; }
    }
    size_t blocks = findBlocks(b, o + used);
    if (blocks) parseBlocks(it, b, blocks);
    if (it.name.empty()) for (auto& f : it.more) if (f.first == "Parsing name" || f.first == "Search text" || f.first == "Title") { it.name = f.second; break; }
    if (it.name.empty() && !it.path.empty()) it.name = it.path.substr(it.path.find_last_of('\\') + 1);
    if (!it.path.empty()) it.kind = "Folder";
}

void network(Item& it, const Buf& b) {
    it.kind = "Network";
    it.name = b.ansi(5);
    size_t o = 5 + b.alen(5) + 1;
    if (b.u8(4) & 0x80) { add(it, "Network", b.ansi(o)); o += b.alen(o) + 1; }
    if (b.u8(4) & 0x40) add(it, "Comment", b.ansi(o));
    if (it.name.size() > 2 && it.name[0] == '\\' && it.name[1] == '\\') it.path = it.name;
}

void uri(Item& it, const Buf& b) {
    it.kind = "Web address";
    if (!b.u16(4)) { it.name = b.wide(8); return; }
    size_t o = 14;
    if (uint64_t t = fileTime(b.u64(o))) add(it, "Connected", filetimeText(t) + " UTC");
    o += 28;
    std::string text[3];                               // host, user, password: the password is not shown
    for (auto& s : text) { uint32_t len = b.u32(o); s = b.sub(o + 4, len).ansi(0); o += 4 + size_t(len); if (o > b.n) break; }
    it.name = text[0];
    add(it, "User", text[1]);
    add(it, "Scheme", b.ansi(o));
}

const char* controlPanelCategory(uint32_t id) {
    static const char* names[] = {"All Control Panel Items", "Appearance and Personalization", "Hardware and Sound", "Network and Internet",
        "Sounds, Speech, and Audio Devices", "System and Security", "Clock and Region", "Ease of Access", "Programs", "User Accounts",
        "Security Center", "Mobile PC"};
    return id < 12 ? names[id] : nullptr;
}

std::string longestText(const Buf& b) {                // for kinds nobody documented: show the longest readable text
    std::string best;
    size_t bestLen = 3;
    for (int pass = 0; pass < 3; pass++) {             // UTF-16 at even and at odd offsets, then single bytes
        const size_t step = pass < 2 ? 2 : 1;
        for (size_t o = 3 + (pass == 1), l; o + step <= b.n; o += l + step) {      // every byte is looked at once per pass
            for (l = 0; step == 2 ? b.u16(o + l) >= 32 && b.u16(o + l) < 0x0600 : b.u8(o + l) >= 32 && b.u8(o + l) < 127; l += step) {}
            if (l / step > bestLen) { bestLen = l / step; best = step == 2 ? utf16ToUtf8(b.p + o, l) : decodeAnsi(b.p + o, l); }
        }
    }
    return best;
}
bool decode(Item& it, const Buf& b) {
    const uint8_t type = b.u8(2);
    const uint32_t sig6 = b.u32(6);
    if (b.u32(4) == 0x4D677541) {                      // "AugM": files waiting to be burned to a disc
        size_t o = 12 + size_t(b.u32(8)) * 2;
        if (o + 14 >= b.n) return false;
        fileEntry(it, b, o, b.u8(o + 2));
        parseBlocks(it, b, findBlocks(b, o + 14));
        it.kind = "Disc burning";
        it.file = false;
        return !it.name.empty();
    }
    if (sig6 == 0x46534643) {                          // "CFSF": a folder in the user's profile
        fileEntry(it, b, 10, b.u8(12));
        parseBlocks(it, b, findBlocks(b, 24));
        it.userFile = true;
        return true;
    }
    if (phone(it, b) || findData(it, b) || ftpEntry(it, b) || documentDrive(it, b) || zipContent(it, b) || archiveContent(it, b)) return true;

    const bool view = sig6 == 0xBEEBEE00 || sig6 == 0x23FEBBEE || sig6 == 0x0A291CF0 || b.u32(14 + size_t(b.u16(12)) + 4) == 0x53505331;
    if (view) { propertyView(it, b); return !it.name.empty(); }
    if (type == 0x1E && b.u16(4) == 0x1400) {          // a folder link: class id, then the ID list of its target
        useTarget(it, b.sub(0x14, b.n));
        it.kind = "Folder";
        if (!it.name.empty()) return true;
        it = Item();
    }
    if (type == 0x2E && b.n > 0x140 && b.u8(3) != 0x80) {     // a device page of the Control Panel
        it.kind = "Control Panel";
        it.name = b.wide(0x116);
        add(it, "Device", b.wide(0x12));
        if (!it.name.empty()) return true;
        it = Item();
    }
    if (type == 0x1F && b.u8(4) == 0x2F && isalpha(b.u8(13)) && b.u8(14) == ':') {      // not a system folder whose id starts with 2F
        it.kind = "Drive"; it.name = b.ansi(13); it.name.resize(it.name.size() < 2 ? it.name.size() : 2); it.name += "\\"; it.path = it.name; return true; }
    if ((type == 0x1F || type == 0x2E || type == 0x2A || type == 0x4D) && b.has(4, 16)) {
        std::string g = b.guid(4);
        size_t blocks = findBlocks(b, 20);
        if (b.n <= 0x18 || blocks || guidName(g)) {
            it.kind = "System folder";
            setGuid(it, g);
            parseBlocks(it, b, blocks);
            return true;
        }
    }
    if (type >= 0x20 && type <= 0x2F && isalpha(b.u8(3)) && b.u8(4) == ':') {
        it.kind = "Drive";
        it.name = std::string(1, char(toupper(b.u8(3)))) + ":\\";
        it.path = it.name;
        return true;
    }
    if ((type & 0x70) == 0x30) {                       // 0x31 folder, 0x32 file, 0x35/0x36 with a Unicode name, 0xB1 ...
        fileEntry(it, b, 0, type);
        parseBlocks(it, b, findBlocks(b, 14));
        if (!it.name.empty()) return true;
        it = Item();
    }
    if (type == 0x71 && b.has(14, 16)) { it.kind = "Control Panel"; setGuid(it, b.guid(b.n <= 0x16 ? 4 : 14)); return true; }
    if (type == 0x01) {
        const char* n = b.u32(4) == 0x39DE2184 ? controlPanelCategory(b.u32(8)) : nullptr;
        it.kind = "Control Panel";
        it.name = n ? n : b.u32(4) == 0x39DE2184 ? "Category " + std::to_string(b.u32(8)) : "";
        if (!it.name.empty()) return true;
    }
    if (type == 0x61) { uri(it, b); return !it.name.empty(); }
    if (b.u32(4) == 0xC001B000) { it.kind = "Web address"; it.name = b.wide(0x18, b.u32(0x14)); return !it.name.empty(); }
    if (type == 0x4C) { it.kind = "Network"; it.name = b.wide(0x1E, size_t(b.u16(0x1C)) * 2); return !it.name.empty(); }
    if ((b.u16(2) == 0x6364 || b.u16(2) == 0x6365) && b.wlen(4)) { it.kind = "History"; it.name = b.wide(4); return true; }     // "dc", "ec": Explorer's history folder
    if ((type & 0x70) == 0x40) { network(it, b); return !it.name.empty(); }
    return false;
}

} // namespace

std::string guidText(const uint8_t* p) {
    char s[40];
    snprintf(s, sizeof s, "%02x%02x%02x%02x-%02x%02x-%02x%02x-%02x%02x-%02x%02x%02x%02x%02x%02x", p[3], p[2], p[1], p[0], p[5], p[4], p[7], p[6],
             p[8], p[9], p[10], p[11], p[12], p[13], p[14], p[15]);
    return s;
}

Item parseItem(const uint8_t* p, size_t n) {
    Buf b{p, n < 0xFFFF ? n : 0xFFFF};                // an item cannot be longer than its 16-bit size
    size_t size = b.u16(0);
    if (size >= 3 && size < b.n) b.n = size;
    Item it;
    if (!decode(it, b)) {
        it = Item();
        it.kind = "Unknown";
        if (size_t o = findBlocks(b, 4)) parseBlocks(it, b, o);
        if (it.name.empty()) it.name = longestText(b);
        if (!it.name.empty()) it.kind = "Other";
        else it.name = "(type " + hex(b.u8(2), 2) + ")";
    }
    add(it, "Item type", hex(b.u8(2), 2));
    return it;
}

std::vector<Item> parseItemList(const uint8_t* p, size_t n) {
    static thread_local int depth = 0;                 // a damaged list can hold itself
    std::vector<Item> out;
    if (depth > 3) return out;
    depth++;
    Buf b{p, n};
    for (size_t o = 0; b.u16(o) >= 3 && b.has(o, b.u16(o)) && out.size() < 256; o += b.u16(o)) out.push_back(parseItem(p + o, b.u16(o)));
    depth--;
    return out;
}

} // namespace bags
