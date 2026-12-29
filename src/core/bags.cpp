#include "bags.hpp"
#include <algorithm>
#include <cstring>
#include <set>

namespace bags {

static uint32_t u32(const std::vector<uint8_t>& d, size_t o = 0) {
    return o + 4 <= d.size() ? uint32_t(d[o]) | uint32_t(d[o + 1]) << 8 | uint32_t(d[o + 2]) << 16 | uint32_t(d[o + 3]) << 24 : 0;
}
static std::string lower(std::string s) { for (auto& c : s) if (c >= 'A' && c <= 'Z') c += 32; return s; }
static bool isNumber(const std::string& s) { return !s.empty() && s.size() < 7 && s.find_first_not_of("0123456789") == std::string::npos; }
static const HiveValue* get(const std::vector<HiveValue>& v, const char* name) {
    for (auto& x : v) if (lower(x.name) == lower(name)) return &x;
    return nullptr;
}
static const HiveValue* get(std::vector<HiveValue>&&, const char*) = delete;      // the result would point into a dead list
// A file that was opened like a folder is an archive, or one of Windows' library and search files (.library-ms ...).
static void openedAsFolder(Item& it) {
    if (it.kind == "File") it.kind = it.name.size() > 3 && it.name.compare(it.name.size() - 3, 3, "-ms") == 0 ? "Library" : "Archive";
}
static std::string join(const std::string& a, const std::string& b) { return a.empty() ? b : a.back() == '\\' ? a + b : a + "\\" + b; }

FolderMap userFolders(const Hive* nt, const std::string& profile) {
    std::string home = profile.empty() ? "%USERPROFILE%" : profile;
    FolderMap m;
    // default place, registry name of the setting that can move it, system folder ids
    static const struct { const char* dir; const char* setting; const char* ids[4]; } t[] = {
        {"Desktop", "Desktop", {"b4bfcc3a-db2c-424c-b029-7fe99a87c641"}},
        {"Downloads", "{374DE290-123F-4565-9164-39C4925E467B}", {"374de290-123f-4565-9164-39c4925e467b", "088e3905-0323-4b02-9826-5d99428e115f", "7d83ee9b-2244-4e70-b1f5-5393042af1e4"}},
        {"Documents", "Personal", {"d3162b92-9365-467a-956b-92703aca08af", "a8cdff1c-4878-43be-b5fd-f8091c1c60d0", "450d8fba-ad25-11d0-98a8-0800361b1103", "fdd39ad0-238f-46af-adb4-6c85480369c7"}},
        {"Pictures", "My Pictures", {"24ad3ad4-a569-4530-98e1-ab02f9417aa8", "3add1653-eb32-4cb0-bbd7-dfa0abb5acca", "33e28130-4e1e-4676-835a-98395c3bc3bb"}},
        {"Music", "My Music", {"3dfdf296-dbec-4fb4-81d1-6a3438bcf4de", "1cf1260c-4dd0-4ebb-811f-33c572699fde", "4bd8d571-6d19-48d3-be97-422220080e43"}},
        {"Videos", "My Video", {"f86fa3ab-70d2-4fc7-9c99-fcbf05467f3a", "a0953c92-50dc-43bf-be83-3742fed03c9c", "18989b1d-99b5-455b-841c-ab7c74e4ddfc"}},
        {"3D Objects", "{31C0DD25-9439-4F12-BF41-7FF4EDA38722}", {"0db7e03f-fc29-4dc6-9020-ff41b59e513a", "31c0dd25-9439-4f12-bf41-7ff4eda38722"}},
        {"Saved Games", "{4C5C32FF-BB9D-43B0-B5B4-2D72E54EAAA4}", {"4c5c32ff-bb9d-43b0-b5b4-2d72e54eaaa4"}},
        {"AppData\\Roaming", "AppData", {"3eb685db-65f9-4cf6-a03a-e3ef65729f3d"}},
        {"AppData\\Local", "Local AppData", {"f1b32785-6fba-4fcf-9d55-7b8e7f157091"}},
    };
    std::vector<HiveValue> set;
    if (nt) {
        if (uint32_t k = nt->find("Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\User Shell Folders")) set = nt->values(k);
        if (uint32_t k = nt->find("Network")) {                 // mapped network drives, by letter
            HiveKey hk;
            for (uint32_t s : nt->subkeys(k)) if (nt->key(s, hk) && hk.name.size() == 1) m["net:" + lower(hk.name)] = "1";
        }
        std::vector<HiveValue> one;
        if (uint32_t k = nt->find("Software\\Microsoft\\OneDrive")) one = nt->values(k);
        if (auto* v = get(one, "UserFolder")) m["018d5c66-4533-4307-9b53-224de2ed1fe6"] = m["a52bba46-e9e1-435f-b3d9-28daa648c0f6"] = v->text();
    }
    for (auto& x : t) {
        std::string path = home + "\\" + x.dir;
        if (auto* v = get(set, x.setting)) {
            std::string s = v->text();
            if (lower(s).compare(0, 13, "%userprofile%") == 0) s = home + s.substr(13);
            if (!s.empty()) path = s;
        }
        for (const char* id : x.ids) if (id) m[id] = path;
        if (!strcmp(x.dir, "Desktop")) m["desktop"] = path;
    }
    for (const char* id : {"59031a47-3f72-44a7-89c5-5595fe6b30ee", "5e6c858f-0e22-4760-9afe-ea3317b67173", "f3ce0f7c-4901-4acc-8648-d5d44b04ef8f"}) m[id] = home;
    m["home"] = home;
    return m;
}

namespace {

struct Walker {
    Hive& h;
    const std::string source;
    const FolderMap& folders;
    Result& out;
    std::vector<Entry>& es;
    std::map<uint32_t, int> byKey;       // key offset -> the folder that key belongs to
    std::map<std::string, int> byPath;   // shown path -> entry
    std::map<int, uint32_t> bagKeys;     // slot -> Bags\<slot>
    std::set<int> usedSlots;

    std::string folder(const char* id) const { auto i = folders.find(id); return i == folders.end() ? "" : i->second; }

    std::string targetPath(const std::vector<Item>& list) const {
        std::string path;
        for (auto& t : list) {
            if (!t.path.empty()) path = t.path;
            else if (!t.guid.empty()) path = folder(t.guid.c_str());
            else if (t.userFile) path = join(folder("home"), t.name);
            else path = t.file && !path.empty() ? join(path, t.name) : "";
        }
        return path;
    }
    void place(Entry& e) const {
        const Entry* p = e.parent >= 0 ? &es[e.parent] : nullptr;
        Item& it = e.item;
        std::string target = targetPath(it.target);
        if (it.kind == "Search" && !it.target.empty()) {
            if (target.empty()) target = it.target.back().name;
            it.more.insert(it.more.begin(), {"Searched in", target});
            e.shown = it.name + "  (" + target + ")";
            return;
        }
        if (!it.path.empty()) e.path = it.path;
        else if (!target.empty()) { e.path = target; it.kind = "Folder"; }
        else if (!it.guid.empty()) e.path = folder(it.guid.c_str());
        else if (it.userFile) e.path = join(folder("home"), it.name);
        else if (it.file && !p) e.path = join(folder("desktop"), it.name);
        else if (it.file && p && !p->path.empty() && p->item.kind != "Archive") e.path = join(p->path, it.name);
        else if (it.kind == "Network" && p && p->path.compare(0, 2, "\\\\") == 0) e.path = join(p->path, it.name);
        e.shown = !e.path.empty() ? e.path : p ? join(p->shown, it.name) : it.name;
    }
    int push(Entry e) {
        if (e.parent >= 0) es[e.parent].children++;
        int i = int(es.size());
        byPath.insert({lower(e.shown), i});
        es.push_back(std::move(e));
        return i;
    }

    static void used(Entry& e, uint64_t t, const char* why) { if (t > e.opened) { e.opened = t; e.openedWhy = why; } }

    void readBag(Entry& e, uint32_t bag) {
        HiveKey k;
        for (uint32_t s : h.subkeys(bag)) {
            if (!h.key(s, k)) continue;
            std::vector<uint32_t> keys = h.subkeys(s);
            keys.push_back(s);
            for (uint32_t v : keys) {
                if (!h.key(v, k)) continue;
                bool any = false;
                for (auto& x : h.values(v)) {
                    if (x.type == 4 && (x.name == "LogicalViewMode" || x.name == "Mode")) any = true;
                    if (x.type == 4 && x.name == "LogicalViewMode") {
                        static const char* n[] = {"", "Details", "Tiles", "Icons", "List", "Content"};
                        uint32_t m = u32(x.data);
                        e.view.push_back({"View", m > 0 && m < 6 ? n[m] : std::to_string(m)});
                    }
                    if (x.type == 4 && (x.name == "IconSize" || x.name.compare(0, 6, "WinPos") == 0)) e.view.push_back({x.name, std::to_string(int32_t(u32(x.data)))});
                    if (x.name == "SniffedFolderType") e.view.push_back({"Folder content", x.text()});
                }
                if (any && k.lastWrite > e.viewSaved) e.viewSaved = k.lastWrite;
            }
        }
    }

    // Icon positions: 16 bytes, then x, y and a shell item for every icon that was in the view.
    void readIcons(uint32_t bag, int parent, const std::string& key) {
        HiveKey k;
        for (uint32_t s : h.subkeys(bag)) {
            if (!h.key(s, k)) continue;
            std::string group = key + "\\" + k.name;
            std::vector<uint32_t> keys = h.subkeys(s);
            keys.push_back(s);
            for (uint32_t v : keys) {
                if (!h.key(v, k)) continue;
                for (auto& x : h.values(v)) {
                    if (x.name.compare(0, 7, "ItemPos") != 0) continue;
                    for (size_t o = 0x18; o + 2 <= x.data.size();) {
                        size_t size = x.data[o] | x.data[o + 1] << 8;
                        if (size < 3 || o + size > x.data.size()) break;
                        Entry e;
                        e.parent = parent;
                        e.item = parseItem(&x.data[o], size);
                        e.raw.assign(x.data.begin() + o, x.data.begin() + o + size);
                        o += size + 8;
                        if (!e.item.file) continue;
                        place(e);
                        if (byPath.count(lower(e.shown))) continue;
                        e.source = source;
                        e.key = v == s ? group : group + "\\" + k.name;
                        e.value = x.name;
                        e.viewSaved = k.lastWrite;
                        e.seenOnly = true;
                        push(std::move(e));
                    }
                }
            }
        }
    }

    // One entry for every numbered value of a BagMRU key.
    void walk(uint32_t key, int parent, const std::string& path, int depth) {
        HiveKey k;
        if (depth > 100 || es.size() > 200000 || !h.key(key, k) || byKey.count(key)) return;
        byKey[key] = parent;
        auto vals = h.values(key);
        std::map<int, int> mru;
        if (auto* m = get(vals, "MRUListEx"))
            for (size_t o = 0; o + 4 <= m->data.size() && u32(m->data, o) != 0xFFFFFFFF; o += 4) mru.insert({int(u32(m->data, o) & 0xFFFFFF), int(o / 4)});
        std::map<std::string, uint32_t> subs;
        HiveKey sk;
        for (uint32_t s : h.subkeys(key)) if (h.key(s, sk)) subs[sk.name] = s;

        std::set<int> have;
        std::vector<std::pair<uint32_t, int>> next;
        for (auto& v : vals) {
            if (!isNumber(v.name) || v.data.size() < 3) continue;
            int slot = atoi(v.name.c_str());
            have.insert(slot);
            Entry e;
            e.parent = parent;
            e.item = parseItem(v.data.data(), v.data.size());
            openedAsFolder(e.item);
            if (e.item.kind == "Other" && parent >= 0) for (const char* k : {"Control Panel", "Network"}) if (es[parent].item.kind == k || es[parent].item.name == k) e.item.kind = k;
            e.source = source; e.key = path; e.value = v.name; e.raw = v.data;
            if (mru.count(slot)) e.mru = mru[slot];
            if (e.mru == 0) used(e, k.lastWrite, "newest entry in its parent folder's list");
            auto s = subs.find(v.name);
            if (s != subs.end() && h.key(s->second, sk)) {
                e.keyWrite = sk.lastWrite;
                bool inner = false;
                for (auto& x : h.values(s->second)) {
                    if (x.name == "NodeSlot" && x.type == 4) e.nodeSlot = int(u32(x.data));
                    inner = inner || isNumber(x.name);
                }
                if (!inner) e.firstOpened = sk.lastWrite;
                used(e, sk.lastWrite, inner ? "a folder inside it was opened" : "first opened");
            }
            place(e);
            if (e.nodeSlot > 0) {
                usedSlots.insert(e.nodeSlot);
                auto b = bagKeys.find(e.nodeSlot);
                if (b != bagKeys.end()) { readBag(e, b->second); used(e, e.viewSaved, "its view settings were saved"); }
            }
            int id = push(std::move(e));
            if (s != subs.end()) next.push_back({s->second, id});
        }
        int gaps = 0;
        for (auto& m : mru) gaps += !have.count(m.first);
        for (int i = 0, end = have.empty() ? 0 : *have.rbegin(); i < end; i++) gaps += !have.count(i) && !mru.count(i);
        if (gaps) { out.facts.missing += gaps; out.facts.gaps.push_back(path); }
        for (auto& n : next) walk(n.first, n.second, path + "\\" + es[n.second].value, depth + 1);
    }

    void live(const std::string& base) {
        uint32_t shell = h.find(base);
        if (!shell) return;
        bagKeys.clear(); usedSlots.clear();
        uint32_t root = h.find(base + "\\BagMRU"), bagsKey = h.find(base + "\\Bags");
        HiveKey k;
        if (bagsKey) for (uint32_t b : h.subkeys(bagsKey)) if (h.key(b, k) && isNumber(k.name)) bagKeys[atoi(k.name.c_str())] = b;
        const auto shellVals = h.values(shell);
        if (auto* v = get(shellVals, "BagMRU Size")) out.facts.limit = int(u32(v->data));
        size_t first = es.size();
        int rootSlot = 1;
        if (root) {
            if (base[0] == 'L') out.facts.found = true;       // the main list, in UsrClass.dat; NTUSER.DAT only has a small one
            const auto rootVals = h.values(root);
            if (auto* v = get(rootVals, "NodeSlot")) rootSlot = int(u32(v->data));
            walk(root, -1, base + "\\BagMRU", 0);
        }
        size_t last = es.size();
        if (bagKeys.count(rootSlot)) readIcons(bagKeys[rootSlot], -1, base + "\\Bags\\" + std::to_string(rootSlot));
        for (size_t i = first; i < last; i++) {
            int slot = es[i].nodeSlot;
            if (slot > 0 && slot != rootSlot && bagKeys.count(slot)) readIcons(bagKeys[slot], int(i), base + "\\Bags\\" + std::to_string(slot));
        }
        if (root) for (auto& b : bagKeys) out.facts.orphanBags += b.first != rootSlot && !usedSlots.count(b.first);
    }

    // ---------- deleted keys
    std::map<uint32_t, HiveKey> dead;
    std::set<uint32_t> busy;

    static bool isBagKey(const HiveKey& k, const std::vector<HiveValue>& v) {
        return (isNumber(k.name) || k.name == "BagMRU") && (get(v, "NodeSlot") || get(v, "NodeSlots") || get(v, "MRUListEx"));
    }
    // The folder a deleted key belongs to; -1 for a BagMRU root, -2 if it cannot be a BagMRU key.
    int owner(uint32_t off, int depth = 0) {
        auto known = byKey.find(off);
        if (known != byKey.end()) return known->second;
        auto d = dead.find(off);
        if (d == dead.end() || depth > 100 || !busy.insert(off).second) return -2;
        const HiveKey k = d->second;
        auto vals = h.values(off);
        if (!isBagKey(k, vals)) return -2;
        if (k.name == "BagMRU") {
            for (auto& v : vals) if (isNumber(v.name)) { out.facts.rootDeleted = true; break; }
            return byKey[off] = -1;
        }
        int up = owner(k.parent, depth + 1);
        Entry e;
        e.recovered = true;
        e.source = source;
        e.keyWrite = k.lastWrite;
        e.parent = up < 0 ? -1 : up;
        e.key = up >= 0 ? es[up].key + "\\" + es[up].value : "BagMRU";
        e.value = k.name;
        bool inner = false;
        for (auto& v : vals) {
            if (v.name == "NodeSlot") e.nodeSlot = int(u32(v.data));
            inner = inner || isNumber(v.name);
        }
        if (!inner) e.firstOpened = k.lastWrite;
        // its name is a value of the parent key, which may be gone or already used by another folder
        std::vector<HiveValue> pv;
        if (dead.count(k.parent)) pv = h.values(k.parent);
        const HiveValue* own = get(pv, k.name.c_str());
        if (own && own->data.size() >= 3) { e.item = parseItem(own->data.data(), own->data.size()); e.raw = own->data; }
        else { e.item.kind = "Unknown"; e.item.name = "(name lost)"; }
        openedAsFolder(e.item);
        used(e, k.lastWrite, inner ? "a folder inside it was opened" : "first opened");
        return byKey[off] = addDead(std::move(e));
    }
    int addDead(Entry e) {
        place(e);
        bool lost = e.raw.empty();
        auto same = byPath.find(lower(e.shown));
        if (same != byPath.end() && !lost && !es[same->second].seenOnly) {     // an older copy of something already listed
            Entry& o = es[same->second];
            if (o.recovered) {
                if (e.opened > o.opened) { o.opened = e.opened; o.openedWhy = e.openedWhy; }
                if (e.firstOpened) o.firstOpened = e.firstOpened;
                if (e.nodeSlot > 0) o.nodeSlot = e.nodeSlot;
                o.keyWrite = std::max(o.keyWrite, e.keyWrite);
            }
            return same->second;
        }
        std::string at = lower(e.shown);
        int i = push(std::move(e));
        byPath[at] = i;                      // from now on this one, not a saved icon of the same folder
        return i;
    }
    // Values that no key lists any more: the name of a folder that was removed on its own. Nothing tells which list it was in.
    void loose() {
        std::set<uint32_t> listed;
        for (auto& d : dead) for (auto& v : h.values(d.first)) listed.insert(v.offset);
        auto same = [](const Entry& a, const Entry& b) { return a.item.mftEntry == b.item.mftEntry && a.item.created == b.item.created && lower(a.item.name) == lower(b.item.name); };
        for (auto& v : h.deletedValues()) {
            if (!isNumber(v.name) || listed.count(v.offset) || v.data.size() < 5) continue;
            if (size_t(v.data[0] | v.data[1] << 8) + 2 != v.data.size()) continue;       // a BagMRU value holds exactly one item
            Entry e;
            e.item = parseItem(v.data.data(), v.data.size());
            if (!e.item.file || !(e.item.created || e.item.mftEntry)) continue;
            if (std::any_of(es.begin(), es.end(), [&](const Entry& x) { return !x.seenOnly && same(x, e); })) continue;     // an older copy
            openedAsFolder(e.item);
            e.recovered = true;
            e.source = source; e.key = "BagMRU"; e.value = v.name; e.raw = v.data;
            e.shown = "(parent lost)\\" + e.item.name;
            push(std::move(e));
        }
    }
    void deleted() {
        for (auto& k : h.deletedKeys()) dead[k.offset] = k;
        for (auto& d : dead) {
            busy.clear();
            int own = owner(d.first);
            if (own == -2) continue;
            const auto vals = h.values(d.first);
            const HiveValue* order = get(vals, "MRUListEx");
            for (auto& v : vals) {
                if (!isNumber(v.name) || v.data.size() < 3) continue;
                Entry e;
                e.recovered = true;
                e.parent = own;
                e.source = source;
                e.key = own >= 0 ? es[own].key + "\\" + es[own].value : "BagMRU";
                e.value = v.name; e.raw = v.data;
                if (order && order->data.size() >= 8 && u32(order->data) == uint32_t(atoi(v.name.c_str()))) {
                    e.mru = 0;
                    used(e, d.second.lastWrite, "newest entry in its parent folder's list");
                }
                e.item = parseItem(v.data.data(), v.data.size());
                openedAsFolder(e.item);
                if (e.item.kind == "Unknown") continue;          // most likely reused space
                addDead(std::move(e));
            }
        }
        loose();
    }
};

void summarize(Result& r) {
    Facts& f = r.facts;
    f.folders = f.recovered = 0;
    f.oldest = f.newest = f.newestDeleted = 0;
    for (auto& e : r.entries) {
        if (e.seenOnly) continue;
        uint64_t t = e.opened;
        if (e.recovered) { f.recovered++; f.newestDeleted = std::max(f.newestDeleted, t); continue; }
        f.folders++;
        for (uint64_t x : {e.opened, e.keyWrite, e.viewSaved}) if (x) f.oldest = f.oldest ? std::min(f.oldest, x) : x;
        f.newest = std::max(f.newest, t);
    }
}

} // namespace

void parseHive(Hive& hive, const std::string& source, const FolderMap& folders, bool recover, Result& out) {
    Walker w{hive, source, folders, out, out.entries, {}, {}, {}, {}, {}, {}};
    for (const char* base : {"Local Settings\\Software\\Microsoft\\Windows\\Shell", "Local Settings\\Software\\Microsoft\\Windows\\ShellNoRoam",
                             "Wow6432Node\\Local Settings\\Software\\Microsoft\\Windows\\Shell", "Software\\Microsoft\\Windows\\Shell",
                             "Software\\Microsoft\\Windows\\ShellNoRoam"})
        w.live(base);
    if (recover) w.deleted();
    summarize(out);
}

void mergeDeleted(Result& main, const Result& older) {
    std::map<std::string, int> have;
    for (size_t i = 0; i < main.entries.size(); i++) if (!main.entries[i].seenOnly) have.insert({lower(main.entries[i].shown), int(i)});
    std::vector<int> to(older.entries.size(), -1);
    for (size_t i = 0; i < older.entries.size(); i++) {
        Entry e = older.entries[i];
        auto h = have.find(lower(e.shown));
        if (h != have.end()) { to[i] = h->second; continue; }
        if (e.seenOnly && !e.recovered) continue;
        e.parent = e.parent >= 0 ? to[e.parent] : -1;
        e.recovered = true;
        e.children = 0;
        if (e.parent >= 0) main.entries[e.parent].children++;
        to[i] = int(main.entries.size());
        have[lower(e.shown)] = to[i];
        main.entries.push_back(std::move(e));
    }
    main.facts.rootDeleted = main.facts.rootDeleted || older.facts.rootDeleted;
    summarize(main);
}

} // namespace bags
