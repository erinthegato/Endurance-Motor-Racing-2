#include "sound.h"
#include "endian.h"
#include <cstring>
#include <cstdio>
#include <cstdlib>
#include <vector>
#include <string>
#include <cmath>

// The PC and the PS3 mix in higher quality (EMR_HQ_MIX): cubic interpolation everywhere a sound is
// played at another rate (the engines, their overrun layer, the music, the effects and voices),
// equal-power panning, smooth distance muffling; the effects and voices are unpacked to plain 16-bit
// samples as they load ('ADP1' / 'ULW1': the same samples, decoded once, so they can be interpolated).
// The Vita keeps the cheaper mix (linear, packed in memory).
#if defined(PLATFORM_DESKTOP) || PLATFORM_PS3 || defined(EMR_HQ_MIX_FORCE)   // (FORCE: the tests)
#define EMR_HQ_MIX 1
#else
#define EMR_HQ_MIX 0
#endif
// The recordings are steady high-rev loops (22050 Hz mono). Like the Unity game, each is treated
// as being at 72 % of the way from idle to the rev limit, and played faster or slower to follow the revs.
namespace {
// data: the file as loaded (16-bit samples, or an 'ADP1' file: then adp points at its IMA ADPCM codes,
// kept packed and decoded as it plays -- a quarter of the memory). step: source samples per output sample.
// ('ULW1': 8-bit mu-law, for voice and sharp sounds -- half the memory)
struct Clip { const char* name = nullptr; int16_t* data = nullptr; int len = 0; const uint8_t* adp = nullptr, *ulaw = nullptr; float step = 0.5f; };
// cubic (Hermite) between y1 and y2 at t (0..1), y0 and y3 their neighbours
inline float herm(float y0, float y1, float y2, float y3, float t) {
    float c1 = 0.5f * (y2 - y0), c2 = y0 - 2.5f * y1 + 2.0f * y2 - 0.5f * y3, c3 = 0.5f * (y3 - y0) + 1.5f * (y1 - y2);
    return ((c3 * t + c2) * t + c1) * t + y1;
}
int16_t ULAW[256];                      // mu-law code -> sample (built once)
void ulawTable() {
    for (int i = 0; i < 256; i++) {
        int c = ~i & 0xFF, e = (c >> 4) & 7, m = c & 15;
        int v = (((m << 3) + 0x84) << e) - 0x84;
        ULAW[i] = (int16_t)((c & 0x80) ? -v : v);
    }
}
const int MAX_CLIPS = 16;   // engine loops (the 2025 grid has one per team)
Clip clips[MAX_CLIPS];
int clipCount = 0;

struct Voice {
    volatile int clip = -1;
    volatile float rate = 1;      // source samples per output sample
    volatile float vol = 0, pan = 0;
    volatile bool muffled = false;
    volatile float dull = -1;     // 0..1 continuous muffling (the PC: by distance); -1 = `muffled`
    float pos = 0, curVol = 0, lp = 0, lp2 = 0;
    volatile int clipOff = -1;    // the off-throttle (overrun) loop, if the car has one
    volatile float offMix = 0;    // 0 on the throttle .. 1 off it
    float posOff = 0, curOff = 0;
    int mixClip = -1, mixOff = -1;  // (audio thread) the clips pos / posOff belong to: a new clip starts at 0
};
Voice voices[1 + sound::OPPONENT_VOICES];
volatile float master = 0.9f;
volatile float volMusic = 0.7f, volEngine = 0.8f, volSfx = 0.8f, volRadio = 0.9f;

// ---------------- streamed menu music (IMA ADPCM, 22050 Hz stereo, see tools/music/adpcm_enc.c)
const int RING = 65536;                 // frames (about 3 s)
int16_t ring[RING * 2];
volatile int ringW = 0, ringR = 0;      // writer: main thread, reader: audio thread
float ringFrac = 0;
// emptying the ring (a new song): the main thread can't move ringR (the audio thread owns it), so it
// asks: the audio thread skips to flushPos (the end of the old song) before its next buffer
volatile int flushPos = 0;
volatile unsigned flushReq = 0, flushSeen = 0;
void ringFlush() { flushPos = ringW; __sync_synchronize(); flushReq = flushReq + 1; }
int ringReadPos() { return flushReq != flushSeen ? flushPos : ringR; }   // (main thread) where playback is
volatile float musicGain = 0, musicTarget = 0;
#define MUSIC_VOL (volMusic * 1.07f)
// PA speakers: the music (mono, speaker-tone) goes into a 1 s history; each speaker reads it back delayed
const int HIST = 65536;              // 1.48 s at 44100 Hz
float hist[HIST]; int histW = 0;
float hpX = 0, hpY = 0, lpY = 0;     // speaker tone filters
struct Tap { volatile float gain = 0, pan = 0, delay = 0.01f, dull = 0; float g = 0, d = 0.01f, p = 0, lp = 0; };
Tap taps[4];
std::vector<std::string> mFiles, mNames;
std::vector<int> mHist;                 // the songs played, latest last (for "previous song")
int mBackTo = -1;                       // the song to go back to next
std::vector<int> mEra;                  // per track: the era it belongs to (-1: every era)
int mCurEra = -1;                       // the era picked in the menus (-1: not known yet)
std::vector<int> mOrder; int mPos = -1, mLast = -1;
FILE* mFile = nullptr; uint32_t mFrames = 0, mDone = 0;
int mCh = 2;                             // 1 = mono file (playlist), 2 = stereo (podium / intro)
int mState[2][2];                       // predictor, index per channel
double mStart = 0;
bool mOn = false, mLoaded = false;
std::string mForce;
bool mOnce = false;                     // the forced piece plays once (intro)                     // play this file (podium) instead of the shuffled playlist
volatile bool mDirect = false;          // straight to the speakers / headphones, no PA effect
volatile float mFullT = 0; float mFullG = 0;   // time skip: plain mono music at full level (target, glide)

// ---------------- one-shot sounds (pit crew, thunder, radio) and the rain loop, DATA/sfx/*.raw
const int MAX_SFX = 160;
Clip sfx[MAX_SFX]; int sfxCount = 0;
struct Shot { volatile int clip = -1; volatile float vol = 0, pan = 0; volatile bool loop = false; float pos = 0, g = 0;
              int decAt = -1, decClip = -1, dec[2] = {0, 0}, cur = 0;    // ADPCM: decoded up to sample decAt (audio thread)
              // a start (or stop) asked by the main thread, taken up by the audio thread before its next
              // buffer: only the audio thread moves pos / g / the decoder, so a new sound never inherits
              // the position of the one it replaces (and is cut off at once, or read past its end)
              volatile int reqClip = -1; volatile float reqG = 0; volatile bool reqLoop = false;
              volatile unsigned req = 0, seen = 0; };
Shot shots[8];                          // 0..3 effects, 4 radio, 5 rain loop, 6 crowd loop, 7 a voice in the garage (the setup engineer)
// freeing the effects while the audio thread mixes: it skips them while sfxHold is set, and
// mixBusy says it is in the middle of reading them
volatile bool sfxHold = false;
volatile int mixBusy = 0;
void startShot(Shot& s, int clip, float g, float vol, float pan, bool loop) {
    s.reqClip = clip; s.reqG = g; s.reqLoop = loop; s.vol = vol; s.pan = pan;
    __sync_synchronize();
    s.req = s.req + 1;
}
int shotClip(const Shot& s) { return s.req != s.seen ? s.reqClip : s.clip; }   // (main thread) playing or about to

const int STEP[89] = {7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45, 50, 55, 60, 66, 73, 80, 88, 97, 107, 118, 130, 143, 157, 173, 190, 209, 230, 253, 279, 307, 337, 371, 408, 449, 494, 544, 598, 658, 724, 796, 876, 963, 1060, 1166, 1282, 1411, 1552, 1707, 1878, 2066, 2272, 2499, 2749, 3024, 3327, 3660, 4026, 4428, 4871, 5358, 5894, 6484, 7132, 7845, 8630, 9493, 10442, 11487, 12635, 13899, 15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794, 32767};
const int IDXT[16] = {-1, -1, -1, -1, 2, 4, 6, 8, -1, -1, -1, -1, 2, 4, 6, 8};

inline int decodeNibble(int* st, int code) {
    int step = STEP[st[1]], vd = step >> 3;
    if (code & 4) vd += step;
    if (code & 2) vd += step >> 1;
    if (code & 1) vd += step >> 2;
    st[0] += (code & 8) ? -vd : vd;
    if (st[0] > 32767) st[0] = 32767;
    if (st[0] < -32768) st[0] = -32768;
    st[1] += IDXT[code]; if (st[1] < 0) st[1] = 0; if (st[1] > 88) st[1] = 88;
    return st[0];
}

// a music file's header (8 numbers, little-endian in the file) -> this machine's numbers
void musicHeader(uint32_t* h) { for (int i = 0; i < 8; i++) h[i] = endian::fromFile32(h[i]); }

// Settings > Sound > Music: the songs switched off (by file name; applied once the playlist is read)
std::vector<char> mOff; std::string mOffList;
void applyOff() {
    mOff.assign(mFiles.size(), 0);
    for (size_t i = 0; i < mFiles.size(); i++) {
        const std::string& f = mFiles[i];
        size_t p = mOffList.find(f);
        if (p != std::string::npos && (p == 0 || mOffList[p - 1] == ' ') && (p + f.size() == mOffList.size() || mOffList[p + f.size()] == ' ')) mOff[i] = 1;
    }
}

void loadPlaylist() {
    mLoaded = true;
    int size = 0;
    char* p = (char*)sys::loadFile("DATA/music/playlist.txt", &size);
    if (!p) return;
    std::string all(p, size);
    sys::freeFile(p);
    size_t a = 0;
    while (a < all.size()) {
        size_t e = all.find('\n', a); if (e == std::string::npos) e = all.size();
        std::string line = all.substr(a, e - a);
        size_t t = line.find('\t');
        // file <tab> name [<tab> class: hyper or gt3]: a song with a class plays only in that class (the
        // Formula Legends tags still work: hybrid / ge -> Hypercar, 90s / v8 -> LMGT3). hq: the headquarters'
        // piece, listed and previewable here, but left out of the shuffle (it plays there, game.cpp)
        if (t != std::string::npos) {
            std::string rest = line.substr(t + 1), era;
            size_t t2 = rest.find('\t');
            if (t2 != std::string::npos) { era = rest.substr(t2 + 1); rest = rest.substr(0, t2); }
            while (!era.empty() && (era.back() == '\r' || era.back() == ' ')) era.pop_back();
            while (!rest.empty() && rest.back() == '\r') rest.pop_back();
            static const char* ERA_TAG[6] = {"hyper", "gt3", "hybrid", "ge", "90s", "v8"};
            static const int ERA_OF[6] = {ERA_HYPER, ERA_GT3, ERA_HYPER, ERA_HYPER, ERA_GT3, ERA_GT3};
            int e = -1; for (int k = 0; k < 6; k++) if (era == ERA_TAG[k]) e = ERA_OF[k];
            if (era == "hq") e = sound::MUSIC_HQ;
            if (era == "title") e = sound::MUSIC_TITLE;
            mFiles.push_back(line.substr(0, t)); mNames.push_back(rest); mEra.push_back(e);
        }
        a = e + 1;
    }
    applyOff();
    srand((unsigned)(sys::timeSec() * 1000003.0));
}

// next track: shuffled order, every track once before any repeats, never the same one twice in a row
void openNext() {
    if (mFile) { fclose(mFile); mFile = nullptr; }
    int n = (int)mFiles.size();
    if (!n) return;
    if (!mForce.empty()) {
        std::string path = "DATA/music/" + mForce;
        mFile = fopen(path.c_str(), "rb");
        uint32_t h[8];
        if (mFile && (fread(h, 4, 8, mFile) != 8 || (musicHeader(h), h[0] != 0x31554D45u))) { fclose(mFile); mFile = nullptr; }
        if (mFile && h[2] != 1 && h[2] != 2) { fclose(mFile); mFile = nullptr; }
        if (mFile) { mFrames = h[3]; mCh = (int)h[2]; mDone = 0; mStart = sys::timeSec(); }
        return;
    }
    int k;
    if (mBackTo >= 0 && mBackTo < n) { k = mBackTo; mBackTo = -1; }
    else {
    if (mOrder.empty() || mPos + 1 >= (int)mOrder.size()) {
        // the songs for every era, plus those of the era picked in the menus
        // (the songs switched off in Settings > Sound > Music left out; every song off: no music)
        mOrder.clear();
        auto on = [&](int i) { return (i >= (int)mOff.size() || !mOff[i]) && mEra[i] != sound::MUSIC_HQ && mEra[i] != sound::MUSIC_TITLE; };
        for (int i = 0; i < n; i++) if (on(i) && (mEra[i] == -1 || mEra[i] == mCurEra)) mOrder.push_back(i);
        if (mOrder.empty()) for (int i = 0; i < n; i++) if (on(i)) mOrder.push_back(i);
        if (mOrder.empty()) { mPos = -1; return; }
        int m = (int)mOrder.size();
        for (int i = m - 1; i > 0; i--) { int j = rand() % (i + 1); int t = mOrder[i]; mOrder[i] = mOrder[j]; mOrder[j] = t; }
        if (m > 1 && mOrder[0] == mLast) { int t = mOrder[0]; mOrder[0] = mOrder[1]; mOrder[1] = t; }
        mPos = 0;
    } else mPos++;
    k = mOrder[mPos];
    }
    mHist.push_back(k);
    if (mHist.size() > 40) mHist.erase(mHist.begin());
    mLast = k;
    std::string path = "DATA/music/" + mFiles[k];
    mFile = fopen(path.c_str(), "rb");
    if (!mFile) return;
    uint32_t h[8];
    if (fread(h, 4, 8, mFile) != 8 || (musicHeader(h), h[0] != 0x31554D45u) || (h[2] != 1 && h[2] != 2)) { fclose(mFile); mFile = nullptr; return; }
    mFrames = h[3]; mCh = (int)h[2]; mDone = 0;
    mStart = sys::timeSec();
}


int sfxFor(const char* name) {
    for (int i = 0; i < sfxCount; i++) if (!strcmp(sfx[i].name, name)) return i;
    if (sfxCount >= MAX_SFX) return -1;
    char path[96];
    snprintf(path, sizeof path, "DATA/sfx/%s.raw", name);
    int size = 0;
    void* p = sys::loadFile(path, &size);
    if (!p) return -1;
#if EMR_SWAP
    endian::fixRaw(p, size, true);
#endif
    Clip& c = sfx[sfxCount];
    c.name = name; c.data = (int16_t*)p; c.len = size / 2; c.adp = c.ulaw = nullptr; c.step = 0.5f;
    bool adp = size >= 12 && !memcmp(p, "ADP1", 4), mu = size >= 12 && !memcmp(p, "ULW1", 4), pcm = size >= 12 && !memcmp(p, "PCM1", 4);
    if (adp || mu || pcm) {
        uint32_t rate, n; memcpy(&rate, (char*)p + 4, 4); memcpy(&n, (char*)p + 8, 4);
        if ((int)(adp ? (n + 1) / 2 : (mu ? n : n * 2)) > size - 12 || rate < 4000 || rate > 48000) { sys::freeFile(p); return -1; }
        c.len = (int)n; c.step = rate / 44100.0f;
        if (mu && ULAW[0] == 0) ulawTable();
        if (pcm) memmove(p, (char*)p + 12, (size_t)n * 2);         // ('PCM1': 16-bit samples at their own rate)
        else if (EMR_HQ_MIX) {
            // unpacked once to 16-bit samples (the same sound; now it can be interpolated as it plays)
            int16_t* d = (int16_t*)malloc((size_t)n * 2 + 16);
            if (!d) { sys::freeFile(p); return -1; }
            const uint8_t* q = (const uint8_t*)p + 12;
            if (mu) for (uint32_t i = 0; i < n; i++) d[i] = ULAW[q[i]];
            else { int st[2] = {0, 0}; for (uint32_t i = 0; i < n; i++) d[i] = (int16_t)decodeNibble(st, (q[i >> 1] >> ((i & 1) * 4)) & 15); }
            sys::freeFile(p);
            c.data = d;
        } else (adp ? c.adp : c.ulaw) = (const uint8_t*)p + 12;
    }
    __sync_synchronize();           // (the clip is complete before the audio thread can see it)
    return sfxCount++;
}

int clipFor(const char* name) {
    for (int i = 0; i < clipCount; i++) if (!strcmp(clips[i].name, name)) return i;
    if (clipCount >= MAX_CLIPS) return -1;
    char path[96];
    snprintf(path, sizeof path, "DATA/audio/%s.raw", name);
    int size = 0;
    void* p = sys::loadFile(path, &size);
    if (!p) return -1;
#if EMR_SWAP
    endian::fixRaw(p, size, true);
#endif
    clips[clipCount].name = name; clips[clipCount].data = (int16_t*)p; clips[clipCount].len = size / 2;
    __sync_synchronize();           // (the clip is complete before the audio thread can see it)
    return clipCount++;
}

// the race engineer ducks the rest: while a radio call plays, engines, effects and music drop to
// DUCK_LEVEL (about -9 dB), coming down in ~60 ms and back up over ~0.4 s after the call
const float DUCK_LEVEL = 0.35f;
float duckG = 1;

// the engines' room (setRoom): three short reflections off the garage's walls and roof, fed back a little,
// left and right crossed so it opens out round you. Smoothed, so walking out of the garage fades it
volatile float roomWant = 0;
float roomCur = 0;
const int ECHO_N = 8192;                 // (more than the longest tap)
float echoL[ECHO_N], echoR[ECHO_N]; int echoW = 0;
void mix(int16_t* out, int frames) {
    static float buf[2048 * 2], rbuf[2048 * 2];
    if (frames > 2048) frames = 2048;
    memset(buf, 0, frames * 2 * sizeof(float));
    memset(rbuf, 0, frames * 2 * sizeof(float));
    for (auto& v : voices) {
        int ci = v.clip;
        if (ci < 0 || ci >= clipCount) continue;
        const Clip& c = clips[ci];
        if (ci != v.mixClip) { v.mixClip = ci; v.pos = 0; }
        int co = v.clipOff;
        if (co < 0 || co >= clipCount) co = -1;
        if (co != v.mixOff) { v.mixOff = co; v.posOff = 0; }
        float rate = v.rate, target = v.vol, pan = v.pan;
        if (target < 0.0005f && v.curVol < 0.0005f) { v.curVol = 0; continue; }   // silent: skip the work
        bool muff = v.muffled;
        float eng = volEngine * 1.25f;
#if EMR_HQ_MIX
        // the PC, the PS3: equal-power panning (no dip in the middle), distance muffling that grows smoothly
        float gl = sqrtf(0.5f * (1 - pan)) * 1.41421f, gr = sqrtf(0.5f * (1 + pan)) * 1.41421f;
        float dl = v.dull;
        float lpk = dl >= 0 ? 1.0f - 0.85f * clampf(dl, 0, 1) : (muff ? 0.25f : 1.0f);
#else
        float gl = 1 - (pan > 0 ? pan : 0), gr = 1 + (pan < 0 ? pan : 0);
#endif
        for (int i = 0; i < frames; i++) {
            v.curVol += (target - v.curVol) * 0.002f;
            int a = (int)v.pos; float t = v.pos - a;
            int b = a + 1; if (b >= c.len) b = 0;
#if EMR_HQ_MIX
            // cubic (Hermite) between four samples: less grit when the loop is pitched up and down
            int a0 = a > 0 ? a - 1 : c.len - 1, b1 = b + 1 >= c.len ? 0 : b + 1;
            float s = herm(c.data[a0], c.data[a], c.data[b], c.data[b1], t) * (1.0f / 32768.0f);
#else
            float s = (c.data[a] * (1 - t) + c.data[b] * t) * (1.0f / 32768.0f);
#endif
            if (co >= 0) {
                // the overrun layer, crossfaded in as the throttle closes (equal power)
                v.curOff += (v.offMix - v.curOff) * 0.0015f;
                const Clip& o = clips[co];
                int a2 = (int)v.posOff; float t2 = v.posOff - a2;
                int b2 = a2 + 1; if (b2 >= o.len) b2 = 0;
#if EMR_HQ_MIX
                int a20 = a2 > 0 ? a2 - 1 : o.len - 1, b21 = b2 + 1 >= o.len ? 0 : b2 + 1;
                float s2 = herm(o.data[a20], o.data[a2], o.data[b2], o.data[b21], t2) * (1.0f / 32768.0f);
#else
                float s2 = (o.data[a2] * (1 - t2) + o.data[b2] * t2) * (1.0f / 32768.0f);
#endif
                float m = v.curOff;
                s = s * sqrtf(1 - m) + s2 * sqrtf(m);
                v.posOff += rate;
                if (v.posOff >= o.len) v.posOff -= o.len;
            }
            // a muffled engine (heard from inside the cockpit / far away) loses its fizz
#if EMR_HQ_MIX
            if (lpk < 0.999f) { v.lp += (s - v.lp) * lpk; v.lp2 += (v.lp - v.lp2) * lpk; s = v.lp2; }   // (two poles: a softer roll-off)
#else
            if (muff) { v.lp += (s - v.lp) * 0.25f; s = v.lp; }
#endif
            s *= v.curVol * eng;
            buf[i * 2] += s * gl; buf[i * 2 + 1] += s * gr;
            v.pos += rate;
            if (v.pos >= c.len) v.pos -= c.len;
        }
    }
    // the engines' room (setRoom): taps at ~31, ~53 and ~77 ms, the echo fed back at 0.5
    {
        float want = roomWant;
        if (want > 0.001f || roomCur > 0.001f) {
            const int D1 = 1367, D2 = 2337, D3 = 3396;   // samples at 44100 Hz
            for (int i = 0; i < frames; i++) {
                roomCur += (want - roomCur) * 0.0002f;
                int w = echoW;
                float eL = echoL[(w - D1 + ECHO_N) % ECHO_N] * 0.60f + echoR[(w - D2 + ECHO_N) % ECHO_N] * 0.42f + echoL[(w - D3 + ECHO_N) % ECHO_N] * 0.30f;
                float eR = echoR[(w - D1 + ECHO_N) % ECHO_N] * 0.60f + echoL[(w - D2 + ECHO_N) % ECHO_N] * 0.42f + echoR[(w - D3 + ECHO_N) % ECHO_N] * 0.30f;
                float inL = buf[i * 2], inR = buf[i * 2 + 1];
                echoL[w] = inL + eL * 0.50f; echoR[w] = inR + eR * 0.50f;
                echoW = (w + 1) % ECHO_N;
                // (the dry engine a touch quieter in the room, so the echo adds body rather than just level)
                float dry = 1.0f - 0.18f * roomCur;
                buf[i * 2] = inL * dry + eL * roomCur; buf[i * 2 + 1] = inR * dry + eR * roomCur;
            }
        } else if (roomCur != 0) { roomCur = 0; memset(echoL, 0, sizeof echoL); memset(echoR, 0, sizeof echoR); }
    }
    // one-shots and loops (DATA/sfx: ADP1 files, packed in memory -- radio 11025 Hz, the rest 22050 Hz)
    mixBusy = 1;
    __sync_synchronize();               // (mixBusy is seen before sfxHold is read: see freeEffects)
    for (int si = 0; si < 8 && !sfxHold; si++) {
        Shot& sh = shots[si];
        unsigned rq = sh.req;
        if (rq != sh.seen) {
            __sync_synchronize();
            sh.clip = sh.reqClip; sh.pos = 0; sh.g = sh.reqG; sh.loop = sh.reqLoop; sh.decClip = -1; sh.decAt = -1;
            sh.seen = rq;
        }
        int ci = sh.clip;
        if (ci < 0 || ci >= sfxCount) continue;
        const Clip& c = sfx[ci];
        float target = sh.vol, pan = sh.pan;
        float gl = sqrtf(0.5f * (1 - pan)), gr = sqrtf(0.5f * (1 + pan));
        float shotVol = (si == 4 || si == 7 ? volRadio : volSfx) * 1.2f;
        for (int i = 0; i < frames; i++) {
            sh.g += (target - sh.g) * 0.003f;
            int a = (int)sh.pos;
            if (a >= c.len) {
                if (sh.loop) { sh.pos -= c.len; a = (int)sh.pos; }
                else { sh.clip = -1; break; }
            }
            int smp;
#if EMR_HQ_MIX
            if (!c.adp && !c.ulaw) {
                // cubic between the samples either side (looped clips wrap; the ends are held)
                float t = sh.pos - a;
                int a0 = a - 1, a2 = a + 1, a3 = a + 2;
                if (sh.loop) { if (a0 < 0) a0 += c.len; if (a2 >= c.len) a2 -= c.len; if (a3 >= c.len) a3 -= c.len; }
                else { if (a0 < 0) a0 = 0; if (a2 >= c.len) a2 = c.len - 1; if (a3 >= c.len) a3 = c.len - 1; }
                float v = herm(c.data[a0], c.data[a], c.data[a2], c.data[a3], t);
                float* dst = si == 4 || si == 7 ? rbuf : buf;
                float x = v * (1.0f / 32768.0f) * sh.g * shotVol;
                dst[i * 2] += x * gl; dst[i * 2 + 1] += x * gr;
                sh.pos += c.step;
                continue;
            }
#endif
            if (c.adp) {
                // packed: decode forward to sample a (from the start again after a loop or a new clip)
                if (sh.decClip != ci || a < sh.decAt) { sh.decClip = ci; sh.decAt = -1; sh.dec[0] = sh.dec[1] = 0; sh.cur = 0; }
                while (sh.decAt < a) { sh.decAt++; sh.cur = decodeNibble(sh.dec, (c.adp[sh.decAt >> 1] >> ((sh.decAt & 1) * 4)) & 15); }
                smp = sh.cur;
            } else smp = c.ulaw ? ULAW[c.ulaw[a]] : c.data[a];
            float x = smp * (1.0f / 32768.0f) * sh.g * shotVol;
            float* dst = si == 4 || si == 7 ? rbuf : buf; // (the radio and the voice are mixed apart: not ducked)
            dst[i * 2] += x * gl; dst[i * 2 + 1] += x * gr;
            sh.pos += c.step;
        }
    }
    // menu / session music: 22050 Hz ring -> 44100 Hz, made mono and speaker-toned, then played back
    // through up to 4 PA speakers, each with its own delay (distance), level and direction
    {
        unsigned fr = flushReq;
        if (fr != flushSeen) { __sync_synchronize(); ringR = flushPos; ringFrac = 0; flushSeen = fr; }
        int wSnap = ringW;              // what the main thread has decoded so far ...
        __sync_synchronize();           // ... and its samples (written before ringW) are seen
        float tgt = musicTarget;
        bool live = !(musicGain < 0.001f && tgt == 0);
        for (int i = 0; i < frames && live; i++) {
            musicGain += (tgt - musicGain) * 0.00005f;
            float mono = 0, sL = 0, sR = 0;
            int r = ringR;
            int avail = (wSnap - r + RING) % RING;
            if (avail >= 3) {
                int r2 = (r + 1) % RING;
#if EMR_HQ_MIX
                int r0 = (r + RING - 1) % RING, r3 = (r + 2) % RING;
                float l = herm(ring[r0 * 2], ring[r * 2], ring[r2 * 2], ring[r3 * 2], ringFrac);
                float rr = herm(ring[r0 * 2 + 1], ring[r * 2 + 1], ring[r2 * 2 + 1], ring[r3 * 2 + 1], ringFrac);
#else
                float l = ring[r * 2] * (1 - ringFrac) + ring[r2 * 2] * ringFrac;
                float rr = ring[r * 2 + 1] * (1 - ringFrac) + ring[r2 * 2 + 1] * ringFrac;
#endif
                sL = l * (1.0f / 32768.0f); sR = rr * (1.0f / 32768.0f);
                mono = (l + rr) * 0.5f * (1.0f / 32768.0f);
                ringFrac += 0.5f;
                if (ringFrac >= 1) { ringFrac -= 1; ringR = r2; }
            }
            // speaker tone: high-pass ~170 Hz, low-pass ~5 kHz
            hpY = 0.976f * (hpY + mono - hpX); hpX = mono;
            lpY += (hpY - lpY) * 0.51f;
            // time skip: crossfade (~1.5 s) from the PA speakers to the plain mono music at its full level
            mFullG += (mFullT - mFullG) * 0.000015f;
            if (mFullG > 0.001f) {
                float full = mono * fmaxf(musicGain, mFullG) * MUSIC_VOL * mFullG;
                buf[i * 2] += full; buf[i * 2 + 1] += full;
            }
            if (mDirect) {
                // podium: the music straight to the speakers, in stereo
#if EMR_HQ_MIX
                buf[i * 2] += sL * musicGain * MUSIC_VOL;
                buf[i * 2 + 1] += sR * musicGain * MUSIC_VOL;
#else
                int r0 = (ringR + RING - 1) % RING;
                buf[i * 2] += ring[r0 * 2] * (1.0f / 32768.0f) * musicGain * MUSIC_VOL;
                buf[i * 2 + 1] += ring[r0 * 2 + 1] * (1.0f / 32768.0f) * musicGain * MUSIC_VOL;
#endif
            }
            hist[histW] = mDirect ? 0 : lpY * musicGain * MUSIC_VOL * 1.6f * (1 - mFullG);
            for (auto& t : taps) {
                t.g += (t.gain - t.g) * 0.0003f;
                if (t.g < 0.0005f && t.gain == 0) continue;
                t.d += clampf(t.delay - t.d, -0.00002f, 0.00002f);    // distance changes glide (a little Doppler)
                t.p += (t.pan - t.p) * 0.0003f;
                float ds = t.d * 44100.0f;
                float pos = (float)histW - ds;
                while (pos < 0) pos += HIST;
                int a = (int)pos; float f = pos - a; int b = (a + 1) % HIST;
                float x = hist[a] * (1 - f) + hist[b] * f;
                float k = 0.9f - 0.8f * t.dull;                   // far / muffled speakers lose more treble
                t.lp += (x - t.lp) * k;
                float gl = sqrtf(0.5f * (1 - t.p)), gr = sqrtf(0.5f * (1 + t.p));
                buf[i * 2] += t.lp * t.g * gl; buf[i * 2 + 1] += t.lp * t.g * gr;
            }
            histW = (histW + 1) % HIST;
        }
    }
    mixBusy = 0;
    float m = master;
    bool talking = ((shots[4].clip >= 0 && shots[4].vol > 0) || (shots[7].clip >= 0 && shots[7].vol > 0)) && volRadio > 0;
    float duckTo = talking ? DUCK_LEVEL : 1.0f;
    for (int i = 0; i < frames * 2; i++) {
        if ((i & 1) == 0) duckG += (duckTo - duckG) * (duckTo < duckG ? 0.00038f : 0.000057f);   // 44.1 kHz frames
        float x = (buf[i] * duckG + rbuf[i]) * m;
        // soft limiter
        x = x / (1 + fabsf(x) * 0.6f);
        out[i] = (int16_t)(clampf(x, -1, 1) * 32000);
    }
}
}

namespace sound {

// the race music comes in its own pack on the Vita (EnduranceMotorRacing2-music.zip): is it there?
bool musicPackMissing() {
    static int state = -1;
    if (state < 0) {
        if (!mLoaded) loadPlaylist();
        state = 0;
        if (!mFiles.empty()) {
            FILE* f = fopen(("DATA/music/" + mFiles[0]).c_str(), "rb");
            if (f) fclose(f); else state = 1;
        }
    }
    return state == 1;
}

void init() { audio::start(mix); }
void shutdown() {
    audio::stop();
    for (int i = 0; i < clipCount; i++) sys::freeFile(clips[i].data);
    clipCount = 0;
    for (int i = 0; i < sfxCount; i++) sys::freeFile(sfx[i].data);
    sfxCount = 0;
}
void setVoice(int i, const CarDef* car, float rpm, float volume, float pan, bool muffled, float throttle, float doppler, float dull) {
    if (i < 0 || i > OPPONENT_VOICES) return;
    Voice& v = voices[i];
    if (!car) { v.vol = 0; return; }
    int c = clipFor(car->sound);
    v.clip = c;                     // (a new clip starts from its beginning: the audio thread sees to it)
    // "<sound>_off": the overrun loop (kept names: the clip table holds the pointer)
    {
        static char offNames[8][40]; static const char* offOf[8]; static int nOff = 0;
        const char* key = nullptr;
        for (int k = 0; k < nOff; k++) if (offOf[k] == car->sound) key = offNames[k];
        if (!key && nOff < 8) { offOf[nOff] = car->sound; snprintf(offNames[nOff], 40, "%s_off", car->sound); key = offNames[nOff++]; }
        static const char* missing[8]; static int nMiss = 0;
        bool known = false; for (int k = 0; k < nMiss; k++) if (missing[k] == key) known = true;
        int co = -1;
        if (key && !known) { co = clipFor(key); if (co < 0 && nMiss < 8) missing[nMiss++] = key; }
        v.clipOff = co;
        v.offMix = clampf(1 - throttle * 1.6f, 0, 1);
    }
    float ref = car->idleRpm + (car->maxRpm - car->idleRpm) * 0.72f;
    v.rate = clampf(rpm / ref, 0.3f, 1.6f) * clampf(doppler, 0.6f, 1.5f) * (22050.0f / 44100.0f);
    v.vol = volume; v.pan = clampf(pan, -1, 1); v.muffled = muffled; v.dull = dull;
}
void silence() { for (auto& v : voices) v.vol = 0; }

void musicCut() { mOn = false; musicTarget = 0; musicGain = 0; }
bool quiet() {
    if (mOn || musicGain > 0.001f) return false;
    for (auto& v : voices) if (v.vol > 0.001f) return false;
    for (auto& s : shots) if (shotClip(s) >= 0 && s.vol > 0.001f) return false;
    return true;
}

void musicEnable(bool on) {
    if (!mLoaded) loadPlaylist();
    if (on && !mOn) {
        // back on: empty the buffer and start a fresh random track
        ringFlush();
        openNext();
        musicGain = 0;
    }
    mOn = on;
    musicTarget = on ? 1.0f : 0.0f;
}

void update() {
    if (!mOn || mFiles.empty()) return;
    // keep ~3 s decoded ahead; each block is 2048 frames
    static uint8_t blk[8 + 2048];
    for (int guard = 0; guard < 8; guard++) {
        int free = RING - 1 - (ringW - ringR + RING) % RING;
        if (free < 2048) break;
        size_t bsz = (size_t)mCh * (4 + 1024);
        if (!mFile || mDone >= mFrames || fread(blk, 1, bsz, mFile) != bsz) {
            if (mOnce && !mForce.empty()) { if (mFile) { fclose(mFile); mFile = nullptr; } mDone = mFrames; return; }
            openNext(); if (!mFile) return; continue;
        }
        int ch = mCh;
        for (int c = 0; c < ch; c++) { int16_t p; memcpy(&p, blk + c * 4, 2); p = endian::fromFile16(p); mState[c][0] = p; mState[c][1] = blk[c * 4 + 2] > 88 ? 88 : blk[c * 4 + 2]; }
        int n = (int)(mFrames - mDone < 2048 ? mFrames - mDone : 2048);
        int w = ringW;
        const uint8_t* data = blk + ch * 4;
        for (int i = 0; i < n; i++) {
            for (int c = 0; c < ch; c++) {
                uint8_t b = data[c * 1024 + i / 2];
                ring[w * 2 + c] = (int16_t)decodeNibble(mState[c], (i & 1) ? (b >> 4) : (b & 15));
            }
            if (ch == 1) ring[w * 2 + 1] = ring[w * 2];      // mono: same sample both sides
            w = (w + 1) % RING;
        }
        __sync_synchronize();          // the samples before the new end (the audio thread reads them on another core)
        ringW = w;
        mDone += n;
    }
}

const char* musicForced() { return mForce.c_str(); }
const char* nowPlaying() {
    if (!mFile || !mForce.empty()) return "";   // (nothing playing, or a fixed piece: intro, headquarters, podium)
    return mLast >= 0 && mLast < (int)mNames.size() ? mNames[mLast].c_str() : "";
}
float trackTime() { return (float)(sys::timeSec() - mStart); }

void setSpeaker(int i, float gain, float pan, float delaySec, float dull) {
    if (i < 0 || i > 3) return;
    taps[i].gain = clampf(gain, 0, 1.2f); taps[i].pan = clampf(pan, -1, 1);
    taps[i].delay = clampf(delaySec, 0.001f, 1.4f); taps[i].dull = clampf(dull, 0, 1);
}

float musicLevel() { return musicGain; }
bool musicWanted() { return musicTarget > 0; }
void speakerState(int i, float* gain, float* pan, float* dull) {
    if (i < 0 || i > 3) { *gain = *pan = *dull = 0; return; }
    *gain = taps[i].gain; *pan = taps[i].pan; *dull = taps[i].dull;
}

void paddockSpeakers() {
    // standing in the paddock: a speaker close on the left, one further away on the right,
    // and the main straight's PA echoing back from across the circuit
    setSpeaker(0, 0.85f, -0.55f, 12.0f / 343, 0.0f);
    setSpeaker(1, 0.55f, 0.7f, 30.0f / 343, 0.15f);
    setSpeaker(2, 0.28f, 0.1f, 95.0f / 343, 0.45f);
    setSpeaker(3, 0.14f, -0.3f, 190.0f / 343, 0.7f);
}
void setRoom(float wet) { roomWant = wet < 0 ? 0 : (wet > 1 ? 1 : wet); }
float roomLevel() { return roomWant; }
void setMaster(float m) { master = m; }
void setVolumes(float music, float engine, float sfx, float radio) { volMusic = music; volEngine = engine; volSfx = sfx; volRadio = radio; }

static struct { char name[24]; int n; } playLog[16]; static int playLogN = 0;
int playedCount(const char* prefix) {
    int n = 0, L = (int)strlen(prefix);
    for (int i = 0; i < playLogN; i++) if (!strncmp(playLog[i].name, prefix, L)) n += playLog[i].n;
    return n;
}

void play(const char* name, float vol, float pan) {
    {   // (counted for the tests: a few names, no allocation)
        int i = 0; while (i < playLogN && strcmp(playLog[i].name, name)) i++;
        if (i == playLogN && playLogN < 16) { snprintf(playLog[i].name, sizeof playLog[i].name, "%s", name); playLog[i].n = 0; playLogN++; }
        if (i < playLogN) playLog[i].n++;
    }
    int c = sfxFor(name);
    if (c < 0) return;
    // the free slot, or the one closest to its end
    int best = 0; float most = -1;
    for (int i = 0; i < 4; i++) {
        const Shot& sh = shots[i];
        if (sh.req != sh.seen) continue;                  // (started this frame)
        int cur = sh.clip;
        if (cur < 0 || cur >= sfxCount) { best = i; most = 2; break; }
        float done = sh.pos / (float)sfx[cur].len;
        if (done > most) { most = done; best = i; }
    }
    startShot(shots[best], c, vol, vol, clampf(pan, -1, 1), false);
}
bool radio(const char* name) {
    char full[48]; snprintf(full, sizeof full, "radio_%s", name);
    static char keep[128][48]; static int nk = 0;
    // the clip table keeps the name pointer: hold the strings
    const char* key = nullptr;
    for (int i = 0; i < nk; i++) if (!strcmp(keep[i], full)) key = keep[i];
    if (!key && nk < 128) { strcpy(keep[nk], full); key = keep[nk++]; }
    if (!key) return false;
    int c = sfxFor(key);
    if (c < 0) return false;
    startShot(shots[4], c, 1, 1, 0, false);
    return true;
}
bool radioBusy() { return shotClip(shots[4]) >= 0; }
// a voice in the garage (DATA/sfx/<name>.raw, not radio-filtered): its own channel, so it never cuts the radio off
bool voice(const char* name) {
    static char keep[64][48]; static int nk = 0;
    const char* key = nullptr;
    for (int i = 0; i < nk; i++) if (!strcmp(keep[i], name)) key = keep[i];
    if (!key && nk < 64 && strlen(name) < 47) { strcpy(keep[nk], name); key = keep[nk++]; }
    if (!key) return false;
    int c = sfxFor(key);
    if (c < 0) return false;
    startShot(shots[7], c, 1, 1, 0, false);
    return true;
}
bool voiceBusy() { return shotClip(shots[7]) >= 0; }
void loop(int slot, const char* name, float vol) {
    Shot& s = shots[slot == 0 ? 5 : 6];
    if (!name || vol <= 0.001f) {
        s.vol = 0;
        if (s.g < 0.001f && shotClip(s) >= 0) startShot(s, -1, 0, 0, 0, false);   // faded out: free it
        return;
    }
    int c = sfxFor(name);
    if (c < 0) return;
    if (shotClip(s) != c) startShot(s, c, 0, vol, 0, true);
    else { s.vol = vol; s.pan = 0; }
}
void musicDirect(bool on) { mDirect = on; }
void musicFull(float target) { mFullT = target < 0 ? 0 : (target > 1 ? 1 : target); }
void musicFile(const char* file, bool once) {
    mOnce = once;
    // a fixed piece (intro / podium) instead of the playlist; nullptr = back to the playlist
    if (!mLoaded) loadPlaylist();
    mForce = file ? file : "";
    ringFlush();
    mOn = false;
    musicEnable(true);
    if (file) musicGain = 1;        // no fade-in: the intro is timed to the music
}
float musicPos() {
    int avail = (ringW - ringReadPos() + RING) % RING;
    return ((float)mDone - avail) / 22050.0f;
}
void musicEra(int era) {
    if (era == mCurEra) return;
    mCurEra = era;
    mOrder.clear(); mPos = -1;          // a new shuffle with this era's songs from the next song on
}
// (the test build only: step the playlist to sample which songs come up; the game itself never skips)
void testNextSong() {
    if (!mOn || mFiles.empty() || !mForce.empty()) return;
    ringFlush();
    openNext();
}
int musicCount() { if (!mLoaded) loadPlaylist(); return (int)mFiles.size(); }
const char* musicName(int i) { return i >= 0 && i < (int)mNames.size() ? mNames[i].c_str() : ""; }
int musicClass(int i) { return i >= 0 && i < (int)mEra.size() ? mEra[i] : -1; }
bool musicOn(int i) { return i < 0 || i >= (int)mOff.size() || !mOff[i]; }
bool musicOnFile(const char* file) {
    if (!mLoaded) loadPlaylist();
    for (size_t i = 0; file && i < mFiles.size(); i++) if (mFiles[i] == file) return musicOn((int)i);
    return true;                                                 // (not in the playlist: nothing switches it off)
}
void musicSetOn(int i, bool on) {
    if (i < 0 || i >= (int)mOff.size()) return;
    mOff[i] = on ? 0 : 1;
    mOffList.clear();
    for (size_t k = 0; k < mOff.size(); k++) if (mOff[k]) { if (!mOffList.empty()) mOffList += ' '; mOffList += mFiles[k]; }
    mOrder.clear(); mPos = -1;                                 // a new shuffle without it
    // switched off while it plays: on to the next one now
    if (!on && mOn && mForce.empty() && mLast == i) { ringFlush(); openNext(); }
    if (on && mOn && mForce.empty() && !mFile) { ringFlush(); openNext(); }   // (everything was off)
}
const char* musicOffList() { return mOffList.c_str(); }
void musicSetOffList(const char* list) { mOffList = list ? list : ""; if (mLoaded) { applyOff(); mOrder.clear(); mPos = -1; } }
void musicPreview(int i) {   // play this song now (the music menu), then the shuffle carries on
    if (!mLoaded) loadPlaylist();
    if (i < 0 || i >= (int)mFiles.size() || !mForce.empty()) return;
    mBackTo = i; ringFlush(); openNext();
}
void stopEffects() { for (auto& s : shots) if (shotClip(s) >= 0) startShot(s, -1, 0, 0, 0, false); }
int freeEffects() {
    sfxHold = true;
    __sync_synchronize();
    double t0 = sys::timeSec();
    while (mixBusy && sys::timeSec() - t0 < 0.25) {}        // let a mix in progress finish (one buffer, ~10 ms)
    int kb = 0;
    for (auto& s : shots) { s.vol = 0; s.g = 0; s.clip = -1; s.reqClip = -1; s.req = s.seen; }   // (nothing pending either)
    for (int i = 0; i < sfxCount; i++) { kb += (sfx[i].adp ? sfx[i].len / 2 : (sfx[i].ulaw ? sfx[i].len : sfx[i].len * 2)) / 1024; sys::freeFile(sfx[i].data); sfx[i] = Clip(); }
    for (auto& s : shots) { s.decClip = -1; s.decAt = -1; }
    sfxCount = 0;
    sfxHold = false;
    return kb;
}
void musicPodium(bool on) {
    if (!mLoaded) loadPlaylist();
    mForce = on ? "podium.emu" : "";
    mOnce = false;
    mDirect = on;
    ringFlush();
    mOn = false;
    musicEnable(true);
}
}
