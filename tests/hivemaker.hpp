// Builds small registry hives and shell items for the tests.
#pragma once
#include <cstdint>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

typedef std::vector<uint8_t> Bytes;
inline void p16(Bytes& b, uint32_t v) { b.push_back(uint8_t(v)); b.push_back(uint8_t(v >> 8)); }
inline void p32(Bytes& b, uint32_t v) { p16(b, v); p16(b, v >> 16); }
inline void p64(Bytes& b, uint64_t v) { p32(b, uint32_t(v)); p32(b, uint32_t(v >> 32)); }
inline void ws(Bytes& b, const std::u16string& s, bool end = true) { for (char16_t c : s) p16(b, c); if (end) p16(b, 0); }
inline Bytes wstr(const std::u16string& s) { Bytes b; ws(b, s); return b; }
inline Bytes dword(uint32_t v) { Bytes b; p32(b, v); return b; }
inline Bytes list(std::vector<uint32_t> v) { Bytes b; for (uint32_t x : v) p32(b, x); p32(b, 0xFFFFFFFF); return b; }
inline void seal(Bytes& b) { b[0] = uint8_t(b.size()); b[1] = uint8_t(b.size() >> 8); p16(b, 0); }      // item size, then the list end
inline uint32_t dos(int y, int m, int d, int h, int mi, int s) { return uint32_t((y - 1980) << 9 | m << 5 | d) | uint32_t(h << 11 | mi << 5 | s / 2) << 16; }
inline uint64_t ft(int y, int m, int d, int h = 0, int mi = 0, int s = 0) {
    int64_t yy = m <= 2 ? y - 1 : y, era = yy / 400, yoe = yy - era * 400, doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    int64_t days = era * 146097 + yoe * 365 + yoe / 4 - yoe / 100 + doy - 719468;
    return uint64_t(days * 86400 + h * 3600 + mi * 60 + s + 11644473600LL) * 10000000ULL;
}
inline Bytes guidItem(const Bytes& guid) { Bytes b = {0, 0, 0x1F, 0x50}; b.insert(b.end(), guid.begin(), guid.end()); seal(b); return b; }
inline Bytes thisPc() { return guidItem({0xE0, 0x4F, 0xD0, 0x20, 0xEA, 0x3A, 0x69, 0x10, 0xA2, 0xD8, 0x08, 0x00, 0x2B, 0x30, 0x30, 0x9D}); }
inline Bytes drive(char c) { Bytes b = {0, 0, 0x2F, uint8_t(c), ':', '\\', 0}; b.resize(25); seal(b); return b; }
// folder (0x31) or file (0x32) with a version 9 0xBEEF0004 block, as Windows 10 and 11 write it
inline Bytes entry(const std::u16string& name, uint8_t type, uint32_t made, uint32_t changed, uint64_t mft, uint16_t seq) {
    Bytes b = {0, 0, type, 0};
    p32(b, 0); p32(b, changed); p16(b, type == 0x31 ? 0x10 : 0x20);
    for (char c : std::string("SHORT~1")) b.push_back(uint8_t(c));
    b.push_back(0);
    if (b.size() & 1) b.push_back(0);
    size_t at = b.size();
    Bytes x;
    p16(x, 0); p16(x, 9); p32(x, 0xBEEF0004); p32(x, made); p32(x, made); p16(x, 0x2E); p16(x, 0);
    p64(x, mft | uint64_t(seq) << 48); p64(x, 0); p16(x, 0); p32(x, 0); p32(x, 0);
    ws(x, name); p16(x, uint32_t(at));
    x[0] = uint8_t(x.size()); x[1] = uint8_t(x.size() >> 8);
    b.insert(b.end(), x.begin(), x.end());
    seal(b);
    return b;
}

struct Key {
    std::string name;
    uint64_t time = 0;
    struct Val { std::string name; uint32_t type; Bytes data; };
    std::vector<Val> vals;
    std::vector<Key> subs;
    Key& sub(const std::string& path, uint64_t t = 0) {
        size_t i = path.find('\\');
        std::string first = path.substr(0, i);
        Key* k = nullptr;
        for (auto& s : subs) if (s.name == first) k = &s;
        if (!k) { subs.push_back({}); k = &subs.back(); k->name = first; }
        if (t) k->time = t;
        return i == std::string::npos ? *k : k->sub(path.substr(i + 1), t);
    }
    Key& set(const std::string& n, uint32_t type, const Bytes& d) {
        for (auto& v : vals) if (v.name == n) { v.type = type; v.data = d; return *this; }
        vals.push_back({n, type, d});
        return *this;
    }
};

class HiveMaker {
public:
    Bytes f;                             // the finished file
    explicit HiveMaker(const Key& root) {
        f.assign(4096 + 32, 0);
        uint32_t r = write(root, 0xFFFFFFFF, "");
        while (f.size() % 4096) f.push_back(0);
        uint32_t used = end_, all = uint32_t(f.size());
        if (all - used >= 8) put32(used, all - used);     // the rest of the bin is one free cell
        memcpy(&f[0], "regf", 4); put32(4, 1); put32(8, 1); put32(20, 1); put32(24, 5); put32(32, 1); put32(36, r); put32(40, all - 4096);
        memcpy(&f[4096], "hbin", 4); put32(4096 + 8, all - 4096);
    }
    // Deletes a key the way Windows does: unlinked from its parent, every cell freed, neighbours merged.
    void erase(const std::string& path, bool parentValue) {
        for (size_t i = 0; i < keys_.size(); i++) {
            K& k = keys_[i];
            if (k.path != path) continue;
            K& up = keys_[k.parent];
            uint32_t n = get32(up.off + 4 + 20), li = get32(up.off + 4 + 28);
            for (uint32_t j = 0; j < n; j++)
                if (get32(li + 8 + j * 4) == k.off) { memmove(&f[4096 + li + 8 + j * 4], &f[4096 + li + 8 + (j + 1) * 4], (n - j - 1) * 4); break; }
            put32(4096 + up.off + 4 + 20, n - 1);
            f[4096 + li + 6] = uint8_t(n - 1);
            if (parentValue) {
                std::string name = path.substr(path.find_last_of('\\') + 1);
                uint32_t vc = get32(up.off + 4 + 36), vl = get32(up.off + 4 + 40);
                for (uint32_t j = 0; j < vc; j++) {
                    uint32_t v = get32(vl + 4 + j * 4);
                    if (std::string((char*)&f[4096 + v + 24], f[4096 + v + 6]) != name) continue;
                    memmove(&f[4096 + vl + 4 + j * 4], &f[4096 + vl + 4 + (j + 1) * 4], (vc - j - 1) * 4);
                    put32(4096 + up.off + 4 + 36, vc - 1);
                    release(v); release(get32(v + 12));
                    break;
                }
            }
            for (auto& x : keys_) if (x.path == path || x.path.compare(0, path.size() + 1, path + "\\") == 0) for (uint32_t c : x.cells) release(c);
            merge();
            return;
        }
    }
private:
    struct K { std::string path; uint32_t off; size_t parent; std::vector<uint32_t> cells; };
    std::vector<K> keys_;
    uint32_t end_ = 4096 + 32;
    size_t up_ = 0;
    uint32_t get32(uint32_t o) { uint32_t v; memcpy(&v, &f[4096 + o], 4); return v; }
    void put32(uint32_t o, uint32_t v) { memcpy(&f[o], &v, 4); }
    void release(uint32_t o) { int32_t s = int32_t(get32(o)); if (s < 0) put32(4096 + o, uint32_t(-s)); }
    void merge() {
        for (uint32_t c = 32; 4096 + c < f.size();) {
            int32_t s = int32_t(get32(c));
            uint32_t n = uint32_t(s < 0 ? -s : s);
            while (s > 0 && 4096 + c + n < f.size() && int32_t(get32(c + n)) > 0) n += get32(c + n);
            if (s > 0) put32(4096 + c, n);
            c += n;
        }
    }
    uint32_t cell(const Bytes& d) {
        uint32_t size = uint32_t((d.size() + 4 + 7) / 8 * 8), at = end_;
        f.resize(at + size, 0);
        put32(at, uint32_t(-int32_t(size)));
        if (!d.empty()) memcpy(&f[at + 4], d.data(), d.size());
        end_ = at + size;
        return at - 4096;
    }
    uint32_t write(const Key& k, uint32_t parent, const std::string& path) {
        Bytes nk = {'n', 'k', uint8_t(0x20), 0};
        p64(nk, k.time); p32(nk, 0); p32(nk, parent); p32(nk, uint32_t(k.subs.size())); p32(nk, 0); p32(nk, 0xFFFFFFFF); p32(nk, 0xFFFFFFFF);
        p32(nk, uint32_t(k.vals.size())); p32(nk, 0xFFFFFFFF); p32(nk, 0xFFFFFFFF); p32(nk, 0xFFFFFFFF);
        nk.resize(72, 0); p16(nk, uint32_t(k.name.size())); p16(nk, 0);
        for (char c : k.name) nk.push_back(uint8_t(c));
        uint32_t off = cell(nk);
        size_t me = keys_.size();
        keys_.push_back({path, off, up_, {off}});
        if (!k.vals.empty()) {
            Bytes l;
            for (auto& v : k.vals) {
                Bytes vk = {'v', 'k'};
                p16(vk, uint32_t(v.name.size()));
                bool small = v.data.size() <= 4;
                uint32_t inl = 0, data = 0;
                if (small) { if (!v.data.empty()) memcpy(&inl, v.data.data(), v.data.size()); }
                else { data = cell(v.data); keys_[me].cells.push_back(data); }
                p32(vk, uint32_t(v.data.size()) | (small ? 0x80000000u : 0)); p32(vk, small ? inl : data); p32(vk, v.type); p16(vk, 1); p16(vk, 0);
                for (char c : v.name) vk.push_back(uint8_t(c));
                uint32_t c = cell(vk);
                keys_[me].cells.push_back(c);
                p32(l, c);
            }
            uint32_t c = cell(l);
            keys_[me].cells.push_back(c);
            put32(4096 + off + 4 + 40, c);
        }
        if (!k.subs.empty()) {
            Bytes li = {'l', 'i'};
            p16(li, uint32_t(k.subs.size()));
            for (auto& s : k.subs) { up_ = me; p32(li, write(s, off, path.empty() ? s.name : path + "\\" + s.name)); }
            uint32_t c = cell(li);
            keys_[me].cells.push_back(c);
            put32(4096 + off + 4 + 28, c);
        }
        return off;
    }
};
