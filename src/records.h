// Records and leaderboards: the best lap for every track x car x session (race, qualifying, time
// trial), with the date, the conditions, the car and the driver. Saved to records.sav: a small
// versioned file with a checksum -- a damaged file is put aside (records.bad) and the game starts a
// fresh table instead of failing. These are lap records, not the career: deleting a career keeps them.
#pragma once
#include <cstdint>

enum RecSession { REC_RACE = 0, REC_QUALI, REC_TT, REC_SESSIONS };
extern const char* const REC_SESSION_NAME[REC_SESSIONS];

struct LapRecord {
    char track[16];             // TRACKS[].id
    char car[24];               // CARS[].id
    uint8_t session = 0, wet = 0, cls = 0, pad = 0;
    float time = 0;             // seconds
    int date = 0;               // yyyymmdd
    char driver[24];
};

namespace records {
static const int MAX = 1500;
void load();                    // once at start; a bad file is moved to records.bad
bool save();
void clear();                   // (tests)
// a lap: returns 0 nothing new, 1 a personal best for this car here, 2 also the best of its class here
int submit(const char* track, const char* car, int cls, int session, bool wet, float time, const char* driver);
const LapRecord* best(const char* track, const char* car, int session);
const LapRecord* bestClass(const char* track, int cls, int session);
// the table for one track and session: the best entry of each car, quickest first
int table(const char* track, int session, int cls, const LapRecord** out, int max);
int count();
int today();                    // yyyymmdd (local time)
const char* path();             // records.sav
}
