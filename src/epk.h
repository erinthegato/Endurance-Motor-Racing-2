// EMR HD's data pack (tools/make_vpk.py --pack): the game's many data files as one, so the Vita
// installs the game quickly (installing is slow per file, and the pack is stored, not zipped, so
// nothing is unzipped while installing either). Each file inside is as it was, or packed as 'FLZ1'
// (a zlib stream, which sys::loadFile unpacks as it already did for files on the memory card).
//   'EPK1', u32 count, u32 index bytes, then the index: per file u32 offset, u32 size, u16 path length,
//   the path (app0-relative: "HD/models/x.emm", "DATA/sfx/y.raw"); then the files' bytes. Files that
//   are byte-for-byte the same share one copy (two index entries, one offset).
#pragma once
#include <cstdint>
#include <cstring>
#include <string>
#include <unordered_map>

namespace epk {
struct Entry { uint32_t off, size; };
// read(offset, buffer, bytes) returns the bytes read
template <class ReadFn>
bool parse(ReadFn read, std::unordered_map<std::string, Entry>& out) {
    uint8_t h[12];
    if (read(0, h, 12) != 12 || memcmp(h, "EPK1", 4) != 0) return false;
    uint32_t count, ib;
    memcpy(&count, h + 4, 4); memcpy(&ib, h + 8, 4);
    if (ib > (16u << 20)) return false;
    std::string idx(ib, '\0');
    if (ib && read(12, &idx[0], ib) != (long)ib) return false;
    size_t p = 0;
    for (uint32_t i = 0; i < count; i++) {
        if (p + 10 > idx.size()) return false;
        Entry e; uint16_t n;
        memcpy(&e.off, &idx[p], 4); memcpy(&e.size, &idx[p + 4], 4); memcpy(&n, &idx[p + 8], 2);
        p += 10;
        if (p + n > idx.size()) return false;
        out[idx.substr(p, n)] = e;
        p += n;
    }
    return true;
}
}  // namespace epk
