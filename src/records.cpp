#include "records.h"
#include <cstdio>
#include <cstring>
#include <ctime>
#include <vector>
#include <algorithm>

const char* const REC_SESSION_NAME[REC_SESSIONS] = {"Race", "Qualifying", "Time trial"};

namespace {
std::vector<LapRecord> table_;
bool loaded = false;
const uint32_t MAGIC = 0x52524D45;     // 'EMRR'
const int VERSION = 1;

uint32_t crc32(const void* data, size_t n, uint32_t c = 0) {
    const uint8_t* p = (const uint8_t*)data;
    c = ~c;
    for (size_t i = 0; i < n; i++) {
        c ^= p[i];
        for (int k = 0; k < 8; k++) c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1u)));
    }
    return ~c;
}
void copyStr(char* dst, const char* src, size_t n) { snprintf(dst, n, "%s", src ? src : ""); }
bool same(const LapRecord& r, const char* track, const char* car, int session) {
    return r.session == session && !strcmp(r.track, track) && (!car || !strcmp(r.car, car));
}
}   // namespace

namespace records {

const char* path() { return "records.sav"; }

int today() {
    time_t t = time(nullptr);
    struct tm* lt = localtime(&t);
    return lt ? (lt->tm_year + 1900) * 10000 + (lt->tm_mon + 1) * 100 + lt->tm_mday : 0;
}

void clear() { table_.clear(); loaded = true; }
int count() { return (int)table_.size(); }

void load() {
    loaded = true;
    table_.clear();
    FILE* f = fopen(path(), "rb");
    if (!f) return;
    uint32_t magic = 0, n = 0, crc = 0; int version = 0;
    bool ok = fread(&magic, 4, 1, f) == 1 && magic == MAGIC && fread(&version, 4, 1, f) == 1 && version == VERSION &&
              fread(&n, 4, 1, f) == 1 && n <= (uint32_t)MAX;
    std::vector<LapRecord> in;
    if (ok) {
        in.resize(n);
        ok = (n == 0 || fread(in.data(), sizeof(LapRecord), n, f) == n) && fread(&crc, 4, 1, f) == 1 &&
             crc == crc32(in.data(), n * sizeof(LapRecord), n);
    }
    fclose(f);
    if (!ok) {
        // damaged or from an unknown version: a copy kept aside (records.bad), a fresh table
        // (copied with fopen, not renamed: on the Vita and the PC only fopen / remove know the save folder)
        if (FILE* in = fopen(path(), "rb")) {
            if (FILE* o = fopen("records.bad", "wb")) {
                char buf[4096]; size_t k;
                while ((k = fread(buf, 1, sizeof buf, in)) > 0) fwrite(buf, 1, k, o);
                fclose(o);
            }
            fclose(in);
        }
        remove(path());
        return;
    }
    for (auto& r : in) {        // (strings ended, times sane)
        r.track[sizeof r.track - 1] = 0; r.car[sizeof r.car - 1] = 0; r.driver[sizeof r.driver - 1] = 0;
        if (r.time > 5 && r.time < 3600 && r.session < REC_SESSIONS) table_.push_back(r);
    }
}

bool save() {
    FILE* f = fopen(path(), "wb");
    if (!f) return false;
    uint32_t n = (uint32_t)table_.size(), crc = crc32(table_.data(), n * sizeof(LapRecord), n);
    int version = VERSION;
    bool ok = fwrite(&MAGIC, 4, 1, f) == 1 && fwrite(&version, 4, 1, f) == 1 && fwrite(&n, 4, 1, f) == 1 &&
              (n == 0 || fwrite(table_.data(), sizeof(LapRecord), n, f) == n) && fwrite(&crc, 4, 1, f) == 1;
    ok = fclose(f) == 0 && ok;
    return ok;      // (a half-written file fails its checksum on the next start: put aside, not trusted)
}

const LapRecord* best(const char* track, const char* car, int session) {
    if (!loaded) load();
    for (auto& r : table_) if (same(r, track, car, session)) return &r;     // (one entry per track x car x session)
    return nullptr;
}

const LapRecord* bestClass(const char* track, int cls, int session) {
    if (!loaded) load();
    const LapRecord* b = nullptr;
    for (auto& r : table_) if (r.cls == cls && same(r, track, nullptr, session) && (!b || r.time < b->time)) b = &r;
    return b;
}

int submit(const char* track, const char* car, int cls, int session, bool wet, float time, const char* driver) {
    if (!loaded) load();
    if (!track || !car || time <= 5 || time >= 3600 || session < 0 || session >= REC_SESSIONS) return 0;
    const LapRecord* cb = bestClass(track, cls, session);
    bool classBest = !cb || time < cb->time;
    LapRecord* mine = nullptr;
    for (auto& r : table_) if (same(r, track, car, session)) mine = &r;
    if (mine && time >= mine->time) return 0;
    if (!mine) {
        if ((int)table_.size() >= MAX) return 0;
        table_.push_back(LapRecord());
        mine = &table_.back();
    }
    LapRecord& r = *mine;
    copyStr(r.track, track, sizeof r.track); copyStr(r.car, car, sizeof r.car); copyStr(r.driver, driver, sizeof r.driver);
    r.session = (uint8_t)session; r.wet = wet ? 1 : 0; r.cls = (uint8_t)cls; r.time = time; r.date = today();
    save();
    return classBest ? 2 : 1;
}

int table(const char* track, int session, int cls, const LapRecord** out, int max) {
    if (!loaded) load();
    int n = 0;
    for (auto& r : table_) if (same(r, track, nullptr, session) && (cls < 0 || r.cls == cls) && n < max) out[n++] = &r;
    std::sort(out, out + n, [](const LapRecord* a, const LapRecord* b) { return a->time < b->time; });
    return n;
}

}   // namespace records
