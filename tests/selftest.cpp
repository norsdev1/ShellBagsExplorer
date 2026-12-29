// Checks for src/core on hives made by hivemaker.hpp.
#include "../src/core/bags.hpp"
#include "hivemaker.hpp"
#include <chrono>
#include <cstdio>
#include <random>
using namespace bags;

static int fails = 0;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); fails++; } } while (0)

static const std::string BASE = "Local Settings\\Software\\Microsoft\\Windows\\Shell";
static Key sample() {
    Key r; r.name = "root"; r.time = ft(2026, 1, 1);
    Key& m = r.sub(BASE + "\\BagMRU", ft(2026, 12, 20, 10));
    m.set("NodeSlot", 4, dword(1)).set("MRUListEx", 3, list({1, 0})).set("0", 3, thisPc()).set("1", 3, entry(u"Oyun Klasörü", 0x31, dos(2026, 5, 1, 9, 30, 0), dos(2026, 5, 2, 9, 30, 0), 1234, 7));
    m.sub("1", ft(2026, 12, 19)).set("NodeSlot", 4, dword(2)).set("MRUListEx", 3, list({}));
    m.sub("0", ft(2026, 12, 18)).set("NodeSlot", 4, dword(3)).set("MRUListEx", 3, list({0})).set("0", 3, drive('C'));
    Key& c = m.sub("0\\0", ft(2026, 12, 17)); c.time = ft(2026, 12, 17);
    c.set("MRUListEx", 3, list({1, 0})).set("0", 3, entry(u"cheats", 0x31, dos(2026, 11, 1, 12, 0, 0), dos(2026, 11, 2, 12, 0, 2), 0x1234567890AB, 3))
        .set("1", 3, entry(u"menu.zip", 0x32, dos(2026, 11, 3, 1, 2, 4), dos(2026, 11, 3, 1, 2, 4), 99, 2));
    c.sub("0", ft(2026, 12, 16)).set("NodeSlot", 4, dword(4)).set("MRUListEx", 3, list({0})).set("0", 3, entry(u"loader", 0x31, 0, 0, 100, 1));
    c.sub("0\\0", 0).set("NodeSlot", 4, dword(5)).set("MRUListEx", 3, list({})).time = ft(2026, 12, 15);
    c.sub("1", ft(2026, 12, 14)).set("NodeSlot", 4, dword(6)).set("MRUListEx", 3, list({}));
    r.sub(BASE + "\\BagMRU\\0").time = ft(2026, 12, 18);
    r.sub(BASE + "\\Bags\\2\\Shell\\{5C4F28B5-F869-4E84-8E60-F11DB97C5CC7}", ft(2026, 12, 21)).set("LogicalViewMode", 4, dword(1)).set("IconSize", 4, dword(16));
    Bytes icons(16, 0);
    for (auto& e : {entry(u"silinen.exe", 0x32, dos(2026, 3, 3, 3, 3, 4), 0, 5, 5), entry(u"Oyun Klasörü", 0x31, 0, 0, 1234, 7)}) {
        p32(icons, 10); p32(icons, 20);
        icons.insert(icons.end(), e.begin(), e.end() - 2);
    }
    p64(icons, 0); p16(icons, 0);
    r.sub(BASE + "\\Bags\\1\\Desktop", ft(2026, 12, 1)).set("ItemPos1920x1080x96(1)", 3, icons);
    r.sub(BASE + "\\Bags\\77\\Shell", ft(2026, 12, 1));
    return r;
}
static Result read(const Bytes& f, bool recover = true) {
    Hive h; std::string err; Result r;
    CHECK(h.load(f, err));
    parseHive(h, "UsrClass.dat", userFolders(nullptr, "C:\\Users\\nors"), recover, r);
    return r;
}
static const Entry* at(const Result& r, const std::string& shown) { for (auto& e : r.entries) if (e.shown == shown) return &e; return nullptr; }

int main() {
    const std::string BAGMRU = BASE + "\\BagMRU";
    {   // the whole tree
        Result r = read(HiveMaker(sample()).f);
        CHECK(r.facts.found && r.facts.folders == 6 && r.facts.recovered == 0 && r.facts.missing == 0 && r.facts.orphanBags == 1);
        const Entry* e = at(r, "C:\\Users\\nors\\Desktop\\Oyun Klasörü");
        CHECK(e && e->item.kind == "Folder" && e->mru == 0 && e->nodeSlot == 2);
        CHECK(e && e->opened == ft(2026, 12, 21) && e->openedWhy == "its view settings were saved" && e->firstOpened == ft(2026, 12, 19));
        CHECK(e && e->item.created == ft(2026, 5, 1, 9, 30) && e->item.modified == ft(2026, 5, 2, 9, 30) && e->item.mftEntry == 1234 && e->item.mftSeq == 7);
        e = at(r, "C:\\cheats");
        CHECK(e && e->opened == ft(2026, 12, 16) && !e->firstOpened && e->children == 1 && e->mru == 1 && e->item.mftEntry == 0x1234567890AB);
        CHECK(at(r, "C:\\cheats\\loader") && r.entries[at(r, "C:\\cheats\\loader")->parent].shown == "C:\\cheats");
        CHECK(at(r, "C:\\menu.zip") && at(r, "C:\\menu.zip")->item.kind == "Archive");
        CHECK(at(r, "C:\\") && at(r, "C:\\")->nodeSlot == -1);
        e = at(r, "C:\\Users\\nors\\Desktop\\silinen.exe");
        CHECK(e && e->seenOnly && !e->opened && e->item.kind == "File");
        int same = 0;
        for (auto& x : r.entries) same += x.shown == "C:\\Users\\nors\\Desktop\\Oyun Klasörü";
        CHECK(same == 1);                                    // an icon of an opened folder is not listed again
        for (size_t i = 0; i < r.entries.size(); i++) CHECK(r.entries[i].parent < int(i));
    }
    {   // one folder deleted, with the folder inside it
        HiveMaker h(sample());
        h.erase(BAGMRU + "\\0\\0\\0", true);
        Result r = read(h.f), plain = read(h.f, false);
        CHECK(!at(plain, "C:\\cheats") && plain.facts.recovered == 0 && plain.facts.missing == 1);     // MRUListEx still names it
        const Entry* e = at(r, "C:\\(name lost)");
        CHECK(e && e->recovered && e->opened == ft(2026, 12, 16));
        e = at(r, "C:\\(name lost)\\loader");
        CHECK(e && e->recovered && e->firstOpened == ft(2026, 12, 15) && e->item.mftEntry == 100);
        CHECK(!r.facts.rootDeleted);
        e = at(r, "(parent lost)\\cheats");                   // its name was in a value of the key above, which still exists
        CHECK(e && e->recovered && e->item.mftEntry == 0x1234567890AB && e->path.empty());
        CHECK(r.facts.recovered == 3);
        // the same with a clean snapshot as the main list
        Result main = plain;
        mergeDeleted(main, r);
        CHECK(at(main, "C:\\(name lost)\\loader") && main.facts.recovered == 3 && main.facts.folders == plain.facts.folders);
        Result older = read(HiveMaker(sample()).f);
        main = plain;
        mergeDeleted(main, older);
        CHECK(at(main, "C:\\cheats\\loader") && at(main, "C:\\cheats\\loader")->recovered && main.entries[at(main, "C:\\cheats\\loader")->parent].shown == "C:\\cheats");
    }
    {   // the whole BagMRU deleted, as cleaners do
        HiveMaker h(sample());
        h.erase(BAGMRU, false);
        Result r = read(h.f);
        CHECK(!r.facts.found && r.facts.rootDeleted && r.facts.folders == 0 && r.facts.recovered == 6);
        for (const char* p : {"C:\\cheats", "C:\\cheats\\loader", "C:\\menu.zip", "C:\\Users\\nors\\Desktop\\Oyun Klasörü"}) {
            bool ok = false;
            for (auto& e : r.entries) ok = ok || (e.shown == p && e.recovered && e.opened);
            CHECK(ok);
        }
        CHECK(at(r, "C:\\cheats") && at(r, "C:\\cheats")->opened == ft(2026, 12, 16));
        Result main = read(h.f, false);                      // a saved icon of a folder must not hide its deleted record
        mergeDeleted(main, r);
        CHECK(main.facts.recovered == 6);
        CHECK(at(r, "C:\\menu.zip") && at(r, "C:\\menu.zip")->opened == ft(2026, 12, 17));      // the newest one on the drive
    }
    {   // user folders that were moved, mapped drives
        Key k; k.name = "root";
        k.sub("Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\User Shell Folders").set("Desktop", 2, wstr(u"D:\\Masa")).set("Personal", 2, wstr(u"%USERPROFILE%\\OneDrive\\Belgeler"));
        k.sub("Network\\Z");
        Hive h; std::string err;
        CHECK(h.load(HiveMaker(k).f, err));
        FolderMap m = userFolders(&h, "C:\\Users\\nors");
        CHECK(m["desktop"] == "D:\\Masa" && m["d3162b92-9365-467a-956b-92703aca08af"] == "C:\\Users\\nors\\OneDrive\\Belgeler" && m.count("net:z"));
    }
    {   // search results: a property store with the title and, in a stream, the searched folder
        auto prop = [](const std::u16string& name, uint32_t type, const Bytes& value) {
            Bytes b;
            p32(b, uint32_t(9 + name.size() * 2 + 2 + 4 + value.size())); p32(b, uint32_t(name.size() * 2 + 2)); b.push_back(0); ws(b, name); p32(b, type);
            b.insert(b.end(), value.begin(), value.end());
            return b;
        };
        Bytes where, item = thisPc();
        where.assign(item.begin(), item.end() - 2);
        item = drive('C'); where.insert(where.end(), item.begin(), item.end() - 2);
        item = entry(u"FiveM", 0x31, 0, 0, 9, 9); where.insert(where.end(), item.begin(), item.end());
        Bytes s = {0xAE, 0xA5, 0x4E, 0x38, 0xE1, 0xAD, 0x8A, 0x4E, 0x8A, 0x9B, 0x7B, 0xEA, 0x78, 0xFF, 0xF1, 0xE9};
        s.resize(0x34, 0); p16(s, uint32_t(where.size())); s.insert(s.end(), where.begin(), where.end());
        Bytes stream;
        p32(stream, 30); ws(stream, u"prop4294967295"); p16(stream, 0); p32(stream, uint32_t(s.size())); stream.insert(stream.end(), s.begin(), s.end());
        Bytes key, title = wstr(u"FiveM İçindeki Arama Sonuçları0");
        p32(key, uint32_t(title.size() / 2)); key.insert(key.end(), title.begin(), title.end());
        Bytes sheet = {'1', 'S', 'P', 'S', 0x05, 0xD5, 0xCD, 0xD5, 0x9C, 0x2E, 0x1B, 0x10, 0x93, 0x97, 0x08, 0x00, 0x2B, 0x2C, 0xF9, 0xAE};
        for (auto& p : {prop(u"AutoList", 0x42, stream), prop(u"AutolistCacheKey", 0x1F, key)}) sheet.insert(sheet.end(), p.begin(), p.end());
        p32(sheet, 0);
        Bytes b = {0, 0, 0x1F, 0, 0, 0, 0xD5, 0xDF, 0xA3, 0x23};
        p16(b, uint32_t(sheet.size() + 4)); p16(b, 4); p32(b, 0); p32(b, uint32_t(sheet.size() + 4)); b.insert(b.end(), sheet.begin(), sheet.end()); p32(b, 0);
        seal(b);
        Key k = sample();
        k.sub(BAGMRU).set("2", 3, b);
        Result r = read(HiveMaker(k).f);
        const Entry* e = at(r, "FiveM İçindeki Arama Sonuçları  (C:\\FiveM)");
        CHECK(e && e->item.kind == "Search" && e->item.name == "FiveM İçindeki Arama Sonuçları" && e->path.empty());
        CHECK(e && e->item.more[0].first == "Searched in" && e->item.more[0].second == "C:\\FiveM");
    }
    {   // damaged hives and items must neither crash nor hang
        std::mt19937 rnd(7);
        Bytes good = HiveMaker(sample()).f;
        for (int i = 0; i < 3000; i++) {
            Bytes b = good;
            for (int j = 0; j < 1 + i % 40; j++) b[4096 + rnd() % (b.size() - 4096)] = uint8_t(rnd());
            Hive h; std::string err; Result r;
            if (h.load(b, err)) parseHive(h, "x", userFolders(&h, ""), true, r);
        }
        for (int i = 0; i < 200000; i++) {
            Bytes b = i & 1 ? entry(u"abc", 0x31, 1, 1, 1, 1) : Bytes(rnd() % 200);
            if (i & 1) for (int j = 0; j < 6; j++) b[2 + rnd() % (b.size() - 2)] = uint8_t(rnd());
            else for (auto& c : b) c = uint8_t(rnd());
            if (b.size() > 2) b[1] = 0;
            CHECK(!parseItem(b.data(), b.size()).kind.empty());
        }
    }
    {   // damaged data that used to take seconds or for ever
        auto start = std::chrono::steady_clock::now();
        Bytes text(4 << 20, 'A');                            // a huge value full of text, with no size
        text[0] = text[1] = 0;
        CHECK(!parseItem(text.data(), text.size()).kind.empty());
        Key k; k.name = "root";
        for (int i = 0; i < 200; i++) k.sub("k" + std::to_string(i));
        HiveMaker h(k);                                      // a subkey list that lists itself
        uint32_t root, list;
        memcpy(&root, &h.f[36], 4); memcpy(&list, &h.f[4096 + root + 4 + 28], 4);
        h.f[4096 + list + 4] = 'r';
        for (int i = 0; i < 200; i++) memcpy(&h.f[4096 + list + 8 + i * 4], &list, 4);
        read(h.f);
        CHECK(std::chrono::steady_clock::now() - start < std::chrono::seconds(30));      // it was hours; the limit only has to tell those apart
    }
    puts(fails ? "FAILED" : "all checks passed");
    return fails != 0;
}
