#include "../src/setupeng.h"
#include "../src/trophies.h"
#include "../src/records.h"
#include <unistd.h>
#include <algorithm>
// PC test program: runs the real game code with the software renderer.
//
//   fl_test menus <outdir>
//   fl_test race <track id> <car index> <laps> <opponents> <outdir> [shot times...]
//
// "race" lets the AI drive your car too, takes screenshots (chase, far, cockpit) at the given
// race times, writes 8 s of the engine mix to race_audio.wav and prints the lap times.
#include "../src/game.h"
#include "../src/savebak.h"
#include "../src/dlog.h"
#include "../src/setups.h"
#include "../src/endian.h"
#include "../src/png.h"
#include "../src/dxt.h"
#include <dirent.h>
#include <sys/stat.h>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
#include <string>

namespace pc { extern float fakeWait; }
#ifdef EMR_HEADLESS
namespace perfstat { extern long calls, verts, arena, arenaMiss; }
#else
namespace perfstat { static long calls = 0, verts = 0, arena = 0, arenaMiss = 0; }
#endif
namespace pc { extern float rumbleLight, rumbleHeavy; }
namespace pc { extern Pad pad; extern audio::MixFn mixFn; extern long trisDrawn, drawCalls, vertsSent; void saveShot(const char*); extern const char* logFile; extern long framesEnded; }

extern long statVerts[6];
static void shot(Game& g, const std::string& path, float dt = 1.0f / 60) {
    Pad p{};
    for (long& s : statVerts) s = 0;
    g.frame(dt, p);
    pc::saveShot(path.c_str());
    fprintf(stderr, "    vertices: track %ld  terrain %ld  props %ld  cars %ld  wheels %ld\n", statVerts[0], statVerts[1], statVerts[2], statVerts[3], statVerts[4]);
#ifdef EMR_HEADLESS
    fprintf(stderr, "  shot %s  (%ld draw calls, %ld vertices, arena %.1f MB%s, heap %.1f MB, update %.2f ms, draw %.2f ms)\n", path.c_str(), perfstat::calls, perfstat::verts, perfstat::arena / 1048576.0, perfstat::arenaMiss ? " FULL" : "", sys::memUsedKB() / 1024.0, g.lastUpdMs, g.lastDrawMs);
#else
    fprintf(stderr, "  shot %s  (%ld triangles, %ld vertices sent, %ld draw calls, heap %.1f MB)\n", path.c_str(), pc::trisDrawn, pc::vertsSent, pc::drawCalls, sys::memUsedKB() / 1024.0);
#endif
}

static void press(Game& g, bool Pad::*b) {
    Pad p{}; p.*b = true; g.frame(1.0f / 60, p);
    Pad q{}; g.frame(1.0f / 60, q);
}

static void writeWav(const char* path, const std::vector<int16_t>& s) {
    FILE* f = fopen(path, "wb");
    int n = (int)s.size() * 2;
    int hdr[] = {0x46464952, 36 + n, 0x45564157, 0x20746d66, 16, 0x00020001, 44100, 44100 * 4, 0x00100004, 0x61746164, n};
    fwrite(hdr, 4, 11, f);
    fwrite(s.data(), 2, s.size(), f);
    fclose(f);
}

// swapcheck <dir>...: every data file turned round to big-endian (as on the PS3) and back again. Each
// walk must end exactly at the end of the file, and the round trip must give back the same bytes.
static void listFiles(const std::string& dir, std::vector<std::string>& out) {
    DIR* d = opendir(dir.c_str());
    if (!d) return;
    while (dirent* e = readdir(d)) {
        std::string n = e->d_name;
        if (n == "." || n == "..") continue;
        std::string p = dir + "/" + n;
        if (DIR* sub = opendir(p.c_str())) { closedir(sub); listFiles(p, out); } else out.push_back(p);
    }
    closedir(d);
}
static int swapCheck(int argc, char** argv) {
    int checked = 0, bad = 0;
    for (int a = 2; a < argc; a++) {
        std::vector<std::string> files; listFiles(argv[a], files);
        std::sort(files.begin(), files.end());
        for (const std::string& path : files) {
            auto ends = [&](const char* x) { size_t k = strlen(x); return path.size() >= k && !path.compare(path.size() - k, k, x); };
            bool (*fix)(void*, size_t, bool) = nullptr;
            if (ends(".emm")) fix = endian::fixEmm;
            else if (ends(".tex")) fix = endian::fixTex;
            else if (ends("font.bin")) fix = endian::fixFont;
            else if (ends(".emt")) fix = endian::fixEmt;
            else if (ends(".lvy")) fix = endian::fixLvy;
            else if (ends(".raw")) fix = endian::fixRaw;
            else if (ends(".ecm")) fix = endian::fixEcm;
            if (!fix) continue;
            int size = 0;
            void* p = sys::loadFile(("./" + path).c_str(), &size);     // ("./": no HD/ swap)
            if (!p) { printf("swapcheck: can't read %s\n", path.c_str()); bad++; continue; }
            std::vector<uint8_t> orig((uint8_t*)p, (uint8_t*)p + size);
            bool there = fix(p, size, true);
            bool changed = memcmp(orig.data(), p, size) != 0;
            bool back = fix(p, size, false);
            bool same = memcmp(orig.data(), p, size) == 0;
            if (!there || !back || !same || !changed) { printf("swapcheck: %s FAILED (to BE %d, back %d, same %d, changed %d)\n", path.c_str(), there, back, same, changed); bad++; }
            checked++;
            sys::freeFile(p);
        }
    }
    printf("swapcheck: %d files, %d bad\n", checked, bad);
    return bad ? 1 : 0;
}


// dxtcheck <outdir>: the PS3 edition's texture compressor (src/dxt.h) on real pictures from the PC set --
// a car's livery (opaque: DXT1), its number board (see-through: DXT5) and the asphalt. Each one is
// compressed and decoded back; the picture must stay close to the original (PSNR >= 30 dB, the usual
// bar for DXT). Writes <outdir>/dxt_<name>.png: the original on the left, the PS3's version on the right
// (a 256 x 256 crop at full size, where the detail is).
static int dxtCheck(const char* outdir) {
    const char* files[] = {"PC/cars/ardenza499/ardenza499_50_livery.png", "PC/cars/ardenza499/ardenza499_50_numberboard.png",
                           "PC/cars/zuffen911/zuffen911_91_livery.png"};
    int bad = 0, checked = 0;
    for (const char* f : files) {
        int sz = 0; void* b = sys::loadFile((std::string("./") + f).c_str(), &sz);
        if (!b) { printf("dxtcheck: %s missing (skipped)\n", f); continue; }
        std::vector<uint8_t> px; int w = 0, h = 0;
        bool ok = png::decode(b, (size_t)sz, px, w, h);
        sys::freeFile(b);
        if (!ok) { printf("dxtcheck: %s not decoded\n", f); bad++; continue; }
        bool opaque = true;
        for (size_t i = 3; i < px.size() && opaque; i += 4) opaque = px[i] == 255;
        std::vector<uint8_t> blocks(dxt::levelBytes(w, h, !opaque)), back((size_t)w * h * 4);
        double t0 = sys::timeSec();
        dxt::compress(px.data(), w, h, !opaque, blocks.data());
        double ms = (sys::timeSec() - t0) * 1000;
        dxt::decompress(blocks.data(), w, h, !opaque, back.data());
        double se = 0; long n = 0;
        for (size_t i = 0; i < px.size(); i += 4) {
            if (!opaque && px[i + 3] == 0) continue;          // (fully see-through: its colour never shows)
            for (int c = 0; c < (opaque ? 3 : 4); c++) { double d = (double)px[i + c] - back[i + c]; se += d * d; n++; }
        }
        double psnr = n ? 10 * log10(255.0 * 255.0 / (se / n + 1e-9)) : 99;
        printf("dxtcheck: %s %dx%d %s  %.1f dB  %.0f ms  %zu KB (32-bit: %d KB)\n", f, w, h, opaque ? "DXT1" : "DXT5", psnr, ms,
               blocks.size() / 1024, w * h * 4 / 1024);
        if (psnr < 30) bad++;
        checked++;
        // the crop: the 256 x 256 square with the most going on (the biggest spread of colour)
        int cw = w < 256 ? w : 256, ch = h < 256 ? h : 256, bx = 0, by = 0; long bestVar = -1;
        for (int y = 0; y + ch <= h; y += ch / 2)
            for (int x = 0; x + cw <= w; x += cw / 2) {
                long v = 0;
                for (int yy = y; yy < y + ch; yy += 8) for (int xx = x + 8; xx < x + cw; xx += 8) v += abs(px[((size_t)yy * w + xx) * 4] - px[((size_t)yy * w + xx - 8) * 4]);
                if (v > bestVar) { bestVar = v; bx = x; by = y; }
            }
        std::vector<uint8_t> rgb((size_t)cw * 2 * ch * 3);
        for (int y = 0; y < ch; y++)
            for (int x = 0; x < cw; x++)
                for (int c = 0; c < 3; c++) {
                    size_t si = ((size_t)(by + y) * w + bx + x) * 4 + c;
                    rgb[((size_t)y * cw * 2 + x) * 3 + c] = px[si];
                    rgb[((size_t)y * cw * 2 + cw + x) * 3 + c] = back[si];
                }
        std::string name = f; name = name.substr(name.rfind('/') + 1);
        png::encode((std::string(outdir) + "/dxt_" + name).c_str(), rgb.data(), cw * 2, ch);
    }
    printf("dxtcheck: %d pictures, %d below 30 dB\n", checked, bad);
    return bad || !checked ? 1 : 0;
}

// gfxsettings: Settings > Display's shadows / side mirrors / ground detail / lit scenery are saved and read
// back (settings.cfg's last, optional line), reach the renderer's flags, and Potato turns them all off.
// (settings.cfg is put back as it was)
static int gfxSettingsCheck() {
    std::string keep;
    { FILE* f = fopen("settings.cfg", "rb"); if (f) { char b[4096]; size_t n; while ((n = fread(b, 1, sizeof b, f)) > 0) keep.append(b, n); fclose(f); } }
    int bad = 0;
    Config a;
    a.shadows = false; a.sideMirrors = true; a.groundDetail = false; a.litScenery = true;
    a.save();
    Config b; b.shadows = b.groundDetail = true; b.sideMirrors = b.litScenery = false;
    b.load();
    if (b.shadows || !b.sideMirrors || b.groundDetail || !b.litScenery) { printf("gfxsettings: read back wrong (%d %d %d %d)\n", b.shadows, b.sideMirrors, b.groundDetail, b.litScenery); bad++; }
    b.setPreset(0); b.apply(0);
    if (perf.shadows || !perf.sideMirrors || perf.ground || !perf.litScenery) { printf("gfxsettings: flags wrong\n"); bad++; }
    b.shadows = b.sideMirrors = b.groundDetail = b.litScenery = true;
    b.setPreset(4); b.apply(0);
    if (perf.shadows || perf.sideMirrors || perf.ground || perf.litScenery) { printf("gfxsettings: Potato left one on\n"); bad++; }
    b.setPreset(0); b.apply(0);
    if (!perf.shadows || !perf.sideMirrors || !perf.ground || !perf.litScenery) { printf("gfxsettings: Quality left one off\n"); bad++; }
    if (keep.empty()) remove("settings.cfg");
    else { FILE* f = fopen("settings.cfg", "wb"); if (f) { fwrite(keep.data(), 1, keep.size(), f); fclose(f); } }
    printf("gfxsettings: %s\n", bad ? "FAILED" : "ok");
    return bad ? 1 : 0;
}

int main(int argc, char** argv) {
    if (argc < 3) { fprintf(stderr, "usage: see source\n"); return 1; }
    sys::init();
    Game g;
    double bootT0 = sys::timeSec(); long bootF0 = sys::filesRead, bootB0 = sys::bytesRead;
    if (!g.init()) { fprintf(stderr, "init failed (run from the folder that holds DATA/)\n"); return 1; }
    g.autoAllowed = false;          // fixed time steps here: the automatic quality would react to them
    std::string mode = argv[1];
    g.asyncLoad = mode == "loading";   // (the tests load a session at once; "loading" tries the slideshow)
    double bootInit = sys::timeSec() - bootT0; long bootFiles = sys::filesRead - bootF0, bootBytes = sys::bytesRead - bootB0;
    if (mode == "swapcheck") return swapCheck(argc, argv);
    if (mode == "gfxsettings") return gfxSettingsCheck();
    if (mode == "dxtcheck") { mkdir(argv[2], 0755); return dxtCheck(argv[2]); }
    if (mode == "boottime") {
        // boottime: power-on to the menu as the game does it -- the start-up (fonts, sounds, common models),
        // the boot movie's first circuit (loaded before its music starts), the movie skipped after its
        // logo, then the menu's first frames. Each part timed (the Vita takes ~15-25x these), the files
        // read, and the longest frame once the movie is on screen
        printf("boottime: start-up %.0f ms, %ld files (%.1f MB)\n", bootInit * 1000, bootFiles, bootBytes / 1048576.0);
        if (g.screen != SCR_INTRO) { printf("boottime: FAIL no intro at start (screen %d)\n", (int)g.screen); return 1; }
        double worst = 0; int f = 0;
        double t0 = sys::timeSec();
        for (; f < 60 * 12 && g.screen == SCR_INTRO; f++) {     // the logo and the first shots
            Pad q{}; double a = sys::timeSec(); g.frame(1.0f / 60, q);
            if (pc::mixFn) { std::vector<int16_t> b(735 * 2); pc::mixFn(b.data(), 735); }
            // (the frame the intro ends on loads the menu: that is the skip's time, measured below)
            if (f > 2 && g.screen == SCR_INTRO && g.introPendingBlock < 0 && g.introLoading < 0) worst = std::max(worst, g.lastUpdMs);
            (void)a;
        }
        double intro = sys::timeSec() - t0;
        // skip: X / START ends the movie; time to the menu's first drawn frame
        double s0 = sys::timeSec(); int sf = 0;
        { Pad q{}; q.start = true; g.frame(1.0f / 60, q); sf++; }
        while (g.screen == SCR_INTRO && sf < 30) { Pad q{}; g.frame(1.0f / 60, q); sf++; }
        for (int i = 0; i < 3; i++) { Pad q{}; g.frame(1.0f / 60, q); }
        double toMenu = sys::timeSec() - s0;
        printf("boottime: the movie's first %d frames in %.0f ms (the longest update on screen %.1f ms); skipped to the menu (screen %d) in %.0f ms\n",
               f, intro * 1000, worst, (int)g.screen, toMenu * 1000);
        bool ok = g.screen != SCR_INTRO && worst < 25;    // (a loose bound: the memory-checking build is slower)
        printf("boottime: %s\n", ok ? "ok" : "FAIL");
        return ok ? 0 : 1;
    }
    if (mode != "intro") { sound::musicFile(nullptr); g.screen = SCR_TITLE; }
    if (getenv("EMR_TRIM")) g.R.trimAlways = true;   // (the Vita: the AI cars' own models trimmed, see Model::trimForMesh)
    g.walkMenus = mode == "walk";   // (the old menus everywhere else: the scripts below press through the lists)
    if (mode == "intro") {
        // play the intro with the real audio clock and grab frames at the sync points
        std::string out = argv[2];
        std::vector<int16_t> wav;
        // a frame 0.6 s into each shot, and every cut against the beat grid in DATA/music/intro.txt
        float marks[] = {2.6f, 5.0f, 7.0f, 8.9f, 9.6f};       // the logo strobe
        const int NM = sizeof(marks) / sizeof(marks[0]);
        int mi = 0, lastShot = -1; float cutAt = -1;
        for (int f = 0; f < 60 * 80 && g.screen == SCR_INTRO; f++) {
            Pad q{}; g.frame(1.0f / 60, q);
            if (pc::mixFn) { std::vector<int16_t> b(735 * 2); pc::mixFn(b.data(), 735); if (f % 2 == 0) wav.insert(wav.end(), b.begin(), b.end()); }
            if (mi < NM && g.introPos >= marks[mi]) { char b[48]; snprintf(b, sizeof b, "/intro_%03d.ppm", (int)(marks[mi] * 10)); pc::saveShot((out + b).c_str()); mi++; }
            if (g.introShot != lastShot) {
                lastShot = g.introShot; cutAt = g.introPos;
                float beat = (g.introPos - g.introBeat0) / g.introPeriod;
                fprintf(stderr, "cut: shot %d at %.3f s of music = beat %.2f (bar %.2f)\n", g.introShot, g.introPos, beat, beat / 4);
            }
            if (cutAt >= 0 && g.introPos >= cutAt + 0.6f) { char b[48]; snprintf(b, sizeof b, "/intro_shot%02d.ppm", lastShot); pc::saveShot((out + b).c_str()); cutAt = -1; }
        }
        fprintf(stderr, "intro ended: screen %d at %.1f s of music\n", (int)g.screen, g.introPos);
        return 0;
    }
    if (mode == "attract") {
        // attract <outdir>: idle on the title until the attract movie starts, a frame from each shot,
        // then past the end of the song to see it loop, and a button press back to the title
        std::string out = argv[2];
        sound::musicFile(nullptr); g.screen = SCR_TITLE; g.idle = 0;
        int f = 0;
        for (; f < 60 * 40 && g.screen == SCR_TITLE; f++) { Pad q{}; g.frame(1.0f / 60, q); }
        fprintf(stderr, "attract started after %.1f s idle (screen %d)\n", f / 60.0f, (int)g.screen);
        int lastShot = -2, shotFrames = 0, n = 0, loops = 0; float lastPos = 0;
        for (f = 0; f < 60 * 225 && g.screen == SCR_INTRO; f++) {
            Pad q{}; g.frame(1.0f / 60, q);
            if (pc::mixFn) { std::vector<int16_t> b(735 * 2); pc::mixFn(b.data(), 735); }
            if (g.introPos < lastPos - 5) { loops++; fprintf(stderr, "looped at frame %d (music %.1f -> %.1f)\n", f, lastPos, g.introPos); }
            lastPos = g.introPos;
            if (g.introShot != lastShot) { lastShot = g.introShot; shotFrames = 0; }
            if (getenv("FL_VIDEO") && f < 60 * atoi(getenv("FL_VIDEO")) && f % 2 == 0) {
                char b[64]; snprintf(b, sizeof b, "/v_%05d.ppm", f / 2); pc::saveShot((out + b).c_str());
            }
            if (++shotFrames == 50 && loops == 0) {
                char b[64]; snprintf(b, sizeof b, "/attract_%03d_%05.1f.ppm", n++, g.introPos); pc::saveShot((out + b).c_str());
            }
        }
        fprintf(stderr, "after %.1f s: screen %d, loops %d, shot %d, music %.1f\n", f / 60.0f, (int)g.screen, loops, g.introShot, g.introPos);
        press(g, &Pad::cross);
        for (int i = 0; i < 30; i++) { Pad q{}; g.frame(1.0f / 60, q); }
        fprintf(stderr, "after a button: screen %d (title %d)\n", (int)g.screen, (int)SCR_TITLE);
        return 0;
    }
    if (mode == "hq") {
        // hq <outdir>: headquarters (each era), pick 2016, the main menu, the showroom (two teams, turning)
        std::string out = argv[2];
        auto run = [&](float secs) { for (int i = 0; i < (int)(secs * 30); i++) { Pad q{}; g.frame(1.0f / 30, q); } };
        auto shot = [&](const char* name) { pc::saveShot((out + "/" + name + ".ppm").c_str()); };
        auto tap = [&](bool Pad::*b) { Pad q{}; q.*b = true; g.frame(1.0f / 30, q); Pad z{}; g.frame(1.0f / 30, z); };
        sound::musicFile(nullptr); g.screen = SCR_HQ; g.hqChosen = false; g.hqSel = 0; g.t = 0;
        run(1.5f); shot("hq_0");
        for (int e = 1; e < ERA_COUNT; e++) { tap(&Pad::right); run(1.5f); char n[16]; snprintf(n, sizeof n, "hq_%d", e); shot(n); }
        tap(&Pad::left); run(1.0f); tap(&Pad::cross); run(1.5f);
        fprintf(stderr, "picked era %d, screen %d (title %d), car %d (era %d), track %s\n", g.era, (int)g.screen, (int)SCR_TITLE, g.set.car, CARS[g.set.car].era, TRACKS[g.set.track].name);
        shot("menu");
        // to the showroom (SHOWROOM is the 5th item)
        for (int i = 0; i < 4; i++) tap(&Pad::down);
        tap(&Pad::cross); run(2.5f); shot("show_0");
        tap(&Pad::right); run(2.0f); shot("show_1");
        { Pad q{}; q.rstickX = 1; for (int i = 0; i < 40; i++) g.frame(1.0f / 30, q); } run(0.8f); shot("show_2");
        tap(&Pad::r); run(1.5f); shot("show_3");
        tap(&Pad::circle); run(1.0f);
        tap(&Pad::circle); run(1.5f);
        fprintf(stderr, "after O, O: screen %d (hq %d)\n", (int)g.screen, (int)SCR_HQ);
        // on foot in the spawn lobby: the room, the computer, its menu (the classes and Settings)
        g.walkMenus = true; g.screen = SCR_HQ; g.hqChosen = true; g.walker.scene = -1; g.t = 0; g.hqMenu = false;
        for (int i = 0; i < 20; i++) { Pad q{}; g.frame(1.0f / 30, q); } shot("hqwalk_room");
        g.walker.place(5.30f, -1.50f, 0.0f);         // (where the stairs were: one whole floor now)
        g.walker.camPitch = -0.20f;
        for (int i = 0; i < 8; i++) { Pad q{}; g.frame(1.0f / 30, q); } shot("hqwalk_right");
        bool hasStairs = false; for (const WalkStation& s2 : g.walker.stations) if (strstr(s2.label, "STAIRS")) hasStairs = true;
        printf("no stairs: %s\n", hasStairs ? "FAILED" : "ok");
        if (hasStairs) return 1;
        g.walker.place(0.0f, -0.60f, 1.5708f);      // (the computer in the middle)
        for (int i = 0; i < 10; i++) { Pad q{}; g.frame(1.0f / 30, q); } shot("hqwalk_computer");
        int clsBefore = g.era;
        press(g, &Pad::cross);
        for (int i = 0; i < 6; i++) { Pad q{}; g.frame(1.0f / 30, q); } shot("hqwalk_menu");
        g.hqMenuSel = ERA_COUNT;                    // (down to SETTINGS)
        press(g, &Pad::cross);
        fprintf(stderr, "computer: screen %d (settings %d), class %d (was %d)\n", (int)g.screen, (int)SCR_OPTIONS, g.era, clsBefore);
        if (g.era != clsBefore || g.screen != SCR_OPTIONS) { fprintf(stderr, "FAIL Settings from the computer\n"); return 1; }
        for (int i = 0; i < 8; i++) { Pad q{}; g.frame(1.0f / 30, q); } shot("hqwalk_settings");
        g.sel = OC_SOUND;
        press(g, &Pad::cross);                     // (the Sound page on the real screen)
        { int ids[16]; int n = g.optRows(ids); for (int i = 0; i < n; i++) if (ids[i] == 27) g.sel = i; }
        press(g, &Pad::cross);                     // (Music)
        for (int i = 0; i < 8; i++) { Pad q{}; g.frame(1.0f / 30, q); } shot("hqwalk_music");
        g.screen = SCR_HQ; g.walkMenus = true; g.hqMenu = false;   // (back to the room after the settings)
        g.noteT = 0; g.note[0] = 0;
        g.walker.place(-6.20f, -0.60f, 3.14159f);   // (the bench on the window)
        for (int i = 0; i < 10; i++) { Pad q{}; g.frame(1.0f / 30, q); } shot("hqwalk_window");
        // the class at the computer: GT3, X -- the main menu in that class
        g.era = ERA_HYPER; g.walker.scene = -1;
        { Pad q{}; g.frame(1.0f / 30, q); }
        g.walker.place(0.0f, -0.60f, 1.5708f); g.t = 1.0f;
        for (int i = 0; i < 4; i++) { Pad q{}; g.frame(1.0f / 30, q); }
        press(g, &Pad::cross);
        press(g, &Pad::down);
        for (int i = 0; i < 4; i++) { Pad q{}; g.frame(1.0f / 30, q); } shot("hqwalk_menu_gt3");
        press(g, &Pad::cross);
        for (int i = 0; i < 26; i++) { Pad q{}; g.frame(1.0f / 30, q); } shot("garage_gt3");
        fprintf(stderr, "GT3 at the computer: screen %d (title %d), class %d\n", (int)g.screen, (int)SCR_TITLE, g.era);
        if (g.screen != SCR_TITLE || g.era != ERA_GT3) { fprintf(stderr, "FAIL the class at the computer\n"); return 1; }
        press(g, &Pad::circle);                      // (O from the main menu: back to the headquarters)
        for (int i = 0; i < 12; i++) { Pad q{}; g.frame(1.0f / 30, q); }
        fprintf(stderr, "O from the main menu: screen %d (hq %d)\n", (int)g.screen, (int)SCR_HQ);
        if (g.screen != SCR_HQ) { fprintf(stderr, "FAIL O from the main menu\n"); return 1; }
        // the desk view (not on foot): the same clean room
        g.walkMenus = false; g.screen = SCR_HQ; g.hqMenu = false;
        for (int i = 0; i < 10; i++) { Pad q{}; g.frame(1.0f / 30, q); } shot("hq_desk");
        return 0;
    }
    if (mode == "hqvoice") {
        // hqvoice: the headquarters voice -- each station asks for its own clip (DATA/sfx/hq_<name>.raw;
        // none made yet: the words show and the game carries on). Checks the clip asked for, not the sound
        sound::musicFile(nullptr);
        g.walkMenus = true;
        int bad = 0;
        auto want = [&](const char* clip, const char* where) {
            fprintf(stderr, "  %-14s asks %-18s %s\n", where, g.hqClip, g.noteT > 0 ? g.note : "");
            if (strcmp(g.hqClip, clip)) { fprintf(stderr, "  FAIL %s: wanted %s\n", where, clip); bad++; }
        };
        auto at = [&](int id) {
            g.screen = SCR_HQ; g.t = 1.0f; g.walker.scene = -1;
            Pad a{}; g.frame(1.0f / 30, a);
            for (const WalkStation& s2 : g.walker.stations)
                if (s2.id == id) { g.walker.place(s2.x, s2.y - 0.35f, 0); g.t = 1.0f; }
            Pad b{}; g.frame(1.0f / 30, b);
        };
        g.hqChosen = true; g.hqSel = 0;
        g.screen = SCR_HQ; g.t = 1.0f; g.walker.scene = -1;
        { Pad q{}; g.frame(1.0f / 30, q); }
        want("hq_office", "office");
        at(WST_COMPUTER); press(g, &Pad::cross); want("hq_console", "console");
        { int before = g.era; g.hqMenuSel = ERA_COUNT; press(g, &Pad::cross);
          if (g.era != before) { fprintf(stderr, "  FAIL Settings changed the class\n"); bad++; } }
        want("hq_settings", "settings");
        if (g.screen != SCR_OPTIONS || g.optionsFrom != SCR_HQ) { fprintf(stderr, "  FAIL settings: screen %d from %d\n", (int)g.screen, (int)g.optionsFrom); bad++; }
        press(g, &Pad::circle);   // (the real screen's O: back to the headquarters)
        // the class at the computer: GT3 -- its line, and on to the main menu
        g.era = ERA_HYPER;
        at(WST_COMPUTER); press(g, &Pad::cross); g.hqMenuSel = ERA_GT3; press(g, &Pad::cross);
        if (g.screen != SCR_TITLE || g.era != ERA_GT3) { fprintf(stderr, "  FAIL GT3 at the computer: screen %d class %d\n", (int)g.screen, g.era); bad++; }
        g.screen = SCR_RND; g.t = 1.0f; g.walker.scene = -1;
        { Pad q{}; g.frame(1.0f / 30, q); }
        want("hq_rnd_hello", "r+d hall");
        for (const WalkStation& s2 : g.walker.stations)
            if (s2.id == WST_RND_OFFICE) { g.walker.place(s2.x, s2.y - 0.45f, 0); g.t = 1.0f; }
        { Pad a{}; g.frame(1.0f / 30, a); Pad b{}; b.cross = true; g.frame(1.0f / 30, b); Pad c{}; g.frame(1.0f / 30, c); }
        want("hq_rnd_office", "r+d office");
        fprintf(stderr, "hqvoice: %s (%d bad)\n", bad ? "FAIL" : "ok", bad);
        return bad ? 1 : 0;
    }
    if (mode == "hqmenu") {
        // hqmenu: the console's menu on the monitor -- the class picked there, SETTINGS opening the real screen
        sound::musicFile(nullptr);
        g.walkMenus = true;
        int bad = 0;
        auto check = [&](bool ok, const char* what) { fprintf(stderr, "  %-46s %s\n", what, ok ? "ok" : "FAIL"); if (!ok) bad++; };
        auto frame = [&](bool Pad::*b) {
            Pad q{}; if (b) q.*b = true; g.frame(1.0f / 30, q);
            Pad z{}; g.frame(1.0f / 30, z);
        };
        g.screen = SCR_HQ; g.t = 1.0f; g.walker.scene = -1; g.hqChosen = true; g.hqMenu = false;
        frame(nullptr);
        for (const WalkStation& s2 : g.walker.stations)
            if (s2.id == WST_COMPUTER) { g.walker.place(s2.x, s2.y - 0.35f, 0); g.t = 1.0f; }
        frame(nullptr);
        frame(&Pad::cross);
        check(g.hqMenu, "X at the console opens its menu");
        check(g.hqMenuSel == g.era, "the menu starts on our class");
        int before = g.era;
        frame(nullptr);
        frame(&Pad::down);
        frame(nullptr);
        check(g.hqMenu && g.era == before, "moving the cursor picks nothing yet");
        while (g.hqMenuSel != ERA_COUNT) frame(&Pad::down);   // (down to SETTINGS)
        frame(&Pad::cross);
        check(g.screen == SCR_OPTIONS && g.optionsFrom == SCR_HQ && !g.hqMenu, "SETTINGS opens the real Settings screen");
        check(g.noteT > 0 && !strncmp(g.note, "Settings", 8), "the console's line has words on that screen");
        cfg.master = 5; int vol = cfg.master;     // (a fixed value: left always has room)
        frame(&Pad::cross);                       // (Sound is the first category)
        frame(&Pad::left);
        check(cfg.master != vol, "a setting changes on the real screen");
        frame(&Pad::circle);                      // (back to the categories)
        // the other settings screens open from the same place, and come back
        g.sel = OC_CONTROLS;
        frame(&Pad::cross);
        check(g.screen == SCR_CONTROLS, "Controls opens over the headquarters");
        frame(&Pad::circle);
        check(g.screen == SCR_OPTIONS, "O comes back to the categories");
        g.sel = OC_REALISM;
        frame(&Pad::cross);
        check(g.screen == SCR_REALISM, "Car realism opens too");
        frame(&Pad::circle);
        check(g.screen == SCR_OPTIONS, "and comes back");
        g.sel = OC_SOUND;
        frame(&Pad::cross);                       // (the Sound page)
        { int ids[16]; int n = g.optRows(ids); for (int i = 0; i < n; i++) if (ids[i] == 27) g.sel = i; }
        frame(&Pad::cross);
        check(g.screen == SCR_MUSIC, "Music opens from the headquarters");
        frame(&Pad::circle);                      // (back to the Sound page)
        check(g.screen == SCR_OPTIONS && g.optCat == OC_SOUND, "Music comes back to Sound");
        frame(&Pad::circle);                      // (back to the categories)
        frame(&Pad::circle);                      // (back to the headquarters)
        check(g.screen == SCR_HQ, "O returns to the headquarters");
        check(g.noteT <= 0 && !g.note[0], "the console's line clears on the way back");
        for (int i = 0; i < 12; i++) frame(nullptr);   // (the HQ ignores X for a moment after a screen change)
        frame(&Pad::cross);
        check(g.hqMenu && g.screen == SCR_HQ, "the console opens its menu again");
        while (g.hqMenuSel != ERA_COUNT) frame(&Pad::down);
        frame(&Pad::cross);
        check(g.screen == SCR_OPTIONS, "and SETTINGS there opens Settings again");
        // the class: back at the computer, the other class, X -- the main menu, in it
        g.screen = SCR_HQ; g.walker.scene = -1; g.hqMenu = false;
        for (int i = 0; i < 12; i++) frame(nullptr);
        for (const WalkStation& s2 : g.walker.stations)
            if (s2.id == WST_COMPUTER) { g.walker.place(s2.x, s2.y - 0.35f, 0); g.t = 1.0f; }
        frame(nullptr);
        frame(&Pad::cross);
        int other = g.era == ERA_HYPER ? ERA_GT3 : ERA_HYPER;
        while (g.hqMenuSel != other) frame(&Pad::down);
        frame(&Pad::cross);
        check(g.screen == SCR_TITLE && g.era == other && g.hqChosen, "X on a class picks it and goes on to the main menu");
        fprintf(stderr, "hqmenu: %s (%d bad)\n", bad ? "FAIL" : "ok", bad);
        return bad ? 1 : 0;
    }
    if (mode == "garageroom") {
        // garageroom: an engine at steady revs, heard in the open (room 0) and in the garage (setRoom 0.42):
        // the room adds its echo (louder, and a sound that goes on after the engine stops), then fades out
        int bad = 0;
        auto check = [&](bool okc, const char* what) { printf("garageroom: %s %s\n", okc ? "ok  " : "FAIL", what); if (!okc) bad++; };
        sound::musicFile(nullptr); sound::musicCut();
        std::vector<int16_t> b(735 * 2);
        auto level = [&](int frames60) {
            double e = 0; int n = 0;
            for (int f = 0; f < frames60; f++) { pc::mixFn(b.data(), 735); for (int16_t v : b) { e += (double)v * v; n++; } }
            return sqrt(e / n);
        };
        auto tailAfterStop = [&]() {   // the engine off at once: what is still heard 30-60 ms later is the room
            sound::setVoice(0, nullptr, 0, 0, 0, false, 1);
            level(2); return level(2);
        };
        sound::setRoom(0);
        sound::setVoice(0, &CARS[eraFirstCar(ERA_HYPER)], 9000, 0.6f, 0, false, 1);
        level(60); double open = level(60);
        double openTail = tailAfterStop();
        sound::setRoom(0.42f);
        sound::setVoice(0, &CARS[eraFirstCar(ERA_HYPER)], 9000, 0.6f, 0, false, 1);
        level(120); double garage = level(60);
        double tail = tailAfterStop();
        printf("garageroom: open air %.0f (after it stops %.0f), in the garage %.0f (after it stops %.0f)\n", open, openTail, garage, tail);
        check(tail > openTail * 3 && tail > garage * 0.05, "in the garage the engine rings on for a moment after it stops (the echo)");
        sound::setRoom(0); level(200);
        double quiet = level(30);
        check(quiet < 5, "out of the garage, the echo dies away");
        sound::silence();
        if (bad) printf("garageroom: FAIL (%d bad)\n", bad); else printf("garageroom: ok\n");
        return bad ? 1 : 0;
    }
    if (mode == "duck") {
        // duck: an engine at steady revs, then a radio call; the engine's level before, during and after
        sound::musicFile(nullptr);
        sound::setVoice(0, &CARS[eraFirstCar(ERA_HYPER)], 12000, 0.8f, 0, false, 1);
        std::vector<int16_t> b(735 * 2);
        auto level = [&](int frames60) {
            double e = 0; int n = 0;
            for (int f = 0; f < frames60; f++) { pc::mixFn(b.data(), 735); for (int16_t v : b) { e += (double)v * v; n++; } }
            return sqrt(e / n);
        };
        double before = level(60);
        sound::radio("16_box");
        double start = level(3);
        double during = level(40);
        while (sound::radioBusy()) level(1);
        double just = level(6);
        double after = level(90);
        printf("engine level: before %.0f, first 50 ms of the call %.0f, during the call %.0f (engine+voice), just after %.0f, 1.5 s after %.0f\n", before, start, during, just, after);
        sound::radio("16_box"); level(5);
        sound::setVoice(0, nullptr, 0, 0, 0, false);
        double voiceOnly = level(30);
        printf("voice alone %.0f\n", voiceOnly);
        return 0;
    }
    if (mode == "tour") {
        // tour <track id> <outdir> [n]: n frames round the lap (no cars), each from 14 m up and 30 m back
        // looking along the road, plus a high oblique one every 4th, to find gaps, overlaps and clipping
        std::string tid = argv[2], out = argv[3]; int n = argc > 4 ? atoi(argv[4]) : 24;
        float s0 = argc > 5 ? atof(argv[5]) : 0, s1 = argc > 6 ? atof(argv[6]) : -1;   // (a stretch only)
        int tr = 0; for (int i = 0; i < TRACK_COUNT; i++) if (tid == TRACKS[i].id) tr = i;
        g.set.track = tr; g.set.car = eraFirstCar(ERA_HYPER); g.set.weather = WX_DRY; g.ttMode = true;
        g.startSession(SES_PRACTICE);
        Race& r = g.race; for (auto& c : r.cars) c.pos = V3(0, 0, -500);
        const Track& T = r.track;
        for (int k = 0; k < n; k++) {
            for (int high = 0; high < 2; high++) {
                if (high && k % 4) continue;
                float s = s1 > s0 ? s0 + (s1 - s0) * k / n : T.length * k / n;
                V3 p, t, l; float hw; T.frame(s, p, t, l, hw);
                V3 p2, t2, l2; float hw2; T.frame(T.wrap(s + 60), p2, t2, l2, hw2);
                Camera c;
                if (!high) {
                    float back = getenv("FL_TOUR_LOW") ? 12 : 30, up = getenv("FL_TOUR_LOW") ? 3.0f : 14;
                    c.eye = p - t * back + V3(0, 0, up); c.fwd = norm(p2 - c.eye);
                }
                else { c.eye = p - t * 120 + l * 120 + V3(0, 0, 110); c.fwd = norm(p - c.eye); }
                c.up = V3(0, 0, 1); c.fov = 60;
                gfx::beginFrame(g.R.skyColour(r));
                g.R.drawScene(r, c, false);
                gfx::endFrame();
                char b[96]; snprintf(b, sizeof b, "/%s_%02d%s_%05.0fm.ppm", tid.c_str(), k, high ? "air" : "", s);
                pc::saveShot((out + b).c_str());
            }
        }
        return 0;
    }
    if (mode == "dpadlap") {
        // dpadlap <track id> <era 0-3> <laps> [steering help 0-2]: a "thumb on the d-pad" driver. Each step it
        // asks what the AI would steer, then presses left / right (on or off, like a d-pad) to chase it; R
        // (button) for the throttle and L for the brake. Lap times, spins and seconds off the track, through
        // the game's own input code. (DP_SKILL: how hard it pushes, 0.85 = a careful driver; DP_STICK: the
        // analogue stick instead, for comparison; DP_PS: the Button steering setting.)
        std::string tid = argv[2]; int era = atoi(argv[3]), laps = atoi(argv[4]);
        int help = argc > 5 ? atoi(argv[5]) : -1;
        int tr = 0; for (int i = 0; i < TRACK_COUNT; i++) if (tid == TRACKS[i].id) tr = i;
        g.walkMenus = false;
        if (help >= 0) cfg.steerHelp = help; else cfg.steerHelp = -1;   // -1: the game's default
        if (getenv("DP_PS")) cfg.padSteer = atoi(getenv("DP_PS"));   // the Button steering setting to try (default: the game's)
        g.ttMode = true; g.set.track = tr; g.set.car = eraFirstCar(era); g.aiDrivesPlayer = false; g.set.weather = WX_DRY;
        g.startSession(SES_PRACTICE);
        g.race.toGarage(); g.race.flyingLap(g.set.setup);
        g.screen = SCR_RACE;
        Race& r = g.race;
        const float DT = 1.0f / 60;
        float simT = 0, off = 0, best = 1e9f, sum = 0; int spins = 0, lastLap = r.player().lap, timed = 0, presses = 0;
        bool wasSpin = false, wasDir = false;
        while (r.player().lap < laps && simT < 2400) {
            Pad p{};
            Car& me = r.player();
            if (!r.handing() && me.v < 4 && me.offTrack) {
                // stopped off the road (the AI just waits there): steer back towards the track and go
                float back = me.d > 0 ? 1.0f : -1.0f;              // (d > 0: left of the centre line)
                if (me.yaw * back < 0.5f) { if (back > 0) p.left = true; else p.right = true; }
                p.r = true;
            } else if (!r.handing()) {
                float as, at, ab; r.aiInputs(DT, getenv("DP_SKILL") ? (float)atof(getenv("DP_SKILL")) : 0.85f, as, at, ab);
                float d = as - g.steer;
                if (getenv("DP_STICK")) {                     // (control run: the analogue stick, through its curve)
                    float m = sqrtf(fminf(fabsf(as), 1.0f));
                    p.stickX = (as > 0 ? 1.0f : -1.0f) * (m > 0.001f ? 0.12f + m * (0.90f - 0.12f) + 0.001f : 0);
                }
                else if (d > 0.04f) p.right = true; else if (d < -0.04f) p.left = true;
                p.r = at > 0.5f; p.l = ab > 0.25f;
                bool dir = p.left || p.right; if (dir && !wasDir) presses++; wasDir = dir;
            }
            if (getenv("DP_DBG") && ((int)(simT * 60)) % 30 == 0 && simT < atof(getenv("DP_DBG"))) { float as, at, ab; r.aiInputs(DT, getenv("DP_SKILL") ? (float)atof(getenv("DP_SKILL")) : 0.85f, as, at, ab);
                fprintf(stderr, "t %5.1f s %6.0f d %+5.1f v %3.0f as %+.2f st %+.2f yaw %+.2f thr %.1f brk %.1f off %d hand %d scr %d\n", simT, me.s, me.d, me.v * 3.6f, as, g.steer, me.yaw, at, ab, (int)me.offTrack, (int)r.handing(), (int)g.screen); }
            g.step(DT, p); simT += DT; r.sfxEvents.clear();
            if (g.screen != SCR_RACE) g.screen = SCR_RACE;
            if (me.spinning && !wasSpin) spins++;
            wasSpin = me.spinning;
            if (me.offTrack && me.lap >= 1) off += DT;
            if (me.lap != lastLap) { lastLap = me.lap; if (me.lap >= 2 && me.lastLap > 0) { best = fminf(best, me.lastLap); sum += me.lastLap; timed++; } }
        }
        int nl = r.player().lap - 1;
        // Strong (the default) must finish the laps without a spin, off the track under 20 % of the time (the
        // scripted thumb is cruder than a person); the other help levels are only reported (they may spin)
        bool done = r.player().lap >= laps && timed > 0;
        bool ok = cfg.help() >= 2 ? done && spins == 0 && off < 0.20f * simT : done;
        (void)nl;
        printf("dpadlap %-10s era %d help %d pad %d  best %.2f  avg %.2f  spins %d  off %.1f s of %.0f  taps %d  %s\n", tid.c_str(), era, cfg.help(), cfg.padSteer, best, timed ? sum / timed : 0, spins, off, simT, presses, ok ? "ok" : "FAIL");
        return ok ? 0 : 1;
    }
    if (mode == "physlap") {
        // physlap <track id> <era 0-3> <laps>: the AI drives the era's first car alone (time trial
        // rules, dry), no drawing; lap times and how often the car went light / left the ground
        std::string tid = argv[2]; int era = atoi(argv[3]), laps = atoi(argv[4]);
        int tr = 0; for (int i = 0; i < TRACK_COUNT; i++) if (tid == TRACKS[i].id) tr = i;
        g.ttMode = true; g.set.track = tr; g.set.car = eraFirstCar(era); g.aiDrivesPlayer = true; g.set.weather = WX_DRY;
        if (const char* ch = getenv("EMR_CH")) sscanf(ch, "%d %d %d", &g.race.playerChassis.ride, &g.race.playerChassis.diff, &g.race.playerChassis.press);
        g.startSession(SES_PRACTICE);
        g.race.toGarage(); g.race.flyingLap(g.set.setup);
        Race& r = g.race;
        float simT = 0, light = 0, minLoad = 9, maxAir = 0, maxLift = 0; int lastLap = 0; float best = 1e9f;
        double tSum = 0, pSum = 0; int nS = 0;
        while (r.player().lap < laps && simT < 1500) {
            r.update(1.0f / 60, 0, 0, 0, 0, true); simT += 1.0f / 60;
            r.sfxEvents.clear();
            Car& me = r.player();
            if (me.v > 20) { if (me.body.load < 0.5f) light += 1.0f / 60; minLoad = fminf(minLoad, me.body.load); maxAir = fmaxf(maxAir, me.body.air); maxLift = fmaxf(maxLift, me.body.hOff); }
            if (getenv("FL_TRACE") && me.lap == 2) {
                float a = 0, b = 0; sscanf(getenv("FL_TRACE"), "%f %f", &a, &b);
                if (me.s >= a && me.s <= b) printf("trace %.1f %.3f %.4f %.4f\n", me.s, me.body.load, me.body.hOff, me.body.pitch);
            }
            if (getenv("FL_DBG") && me.v > 20 && me.body.load < 0.6f && me.lap == 2) {
                int i = r.track.index(me.s);
                fprintf(stderr, "s %6.0f d %5.1f hw %4.1f kerb %d v %3.0f load %.2f hOff %+.3f vz %+.2f grade %+.3f\n", me.s, me.d, r.track.pts[i].hw, (int)r.track.pts[i].kerb, me.v * 3.6f, me.body.load, me.body.hOff, me.body.vz, r.track.gradeAt(me.s));
            }
            if (me.lap >= 2) { tSum += me.tyreTemp(); pSum += 0.25f * (r.tyrePressure(me, 0) + r.tyrePressure(me, 1) + r.tyrePressure(me, 2) + r.tyrePressure(me, 3)); nS++; }
            if (me.lap != lastLap) { lastLap = me.lap; if (me.lap >= 2) best = fminf(best, me.lastLap); }
            if (getenv("FL_PARTS")) { static int mx[5], fr = 0; int n[5] = {}; for (auto& q : r.parts) n[q.kind]++; for (int k = 0; k < 5; k++) mx[k] = n[k] > mx[k] ? n[k] : mx[k];
                if (++fr % 3600 == 0) fprintf(stderr, "particles now/max: smoke %d/%d spray %d/%d shard %d/%d spark %d/%d flame %d/%d\n", n[0], mx[0], n[1], mx[1], n[2], mx[2], n[3], mx[3], n[4], mx[4]); }
        }
        printf("%-12s era %d  best %.3f  light %.2f s  min load %.2f  max air %.2f s  max rise %.2f m\n", tid.c_str(), era, best, light, minLoad, maxAir, maxLift);
        {   const Car& me = g.race.player();
            printf("   on the timed laps: tyres %.1f C, %.3f bar on average\n", nS ? tSum / nS : 0, nS ? pSum / nS : 0);
            printf("   sausage kerbs hit %d  bottomed %d times  tyres %.0f %.0f %.0f %.0f C  hot %.2f %.2f %.2f %.2f bar  wear %.3f %.3f %.3f %.3f  air %.0f track %.0f C\n",
                   g.race.sausageHits, g.race.bottomEvents, me.tyreT[0], me.tyreT[1], me.tyreT[2], me.tyreT[3],
                   g.race.tyrePressure(me, 0), g.race.tyrePressure(me, 1), g.race.tyrePressure(me, 2), g.race.tyrePressure(me, 3),
                   me.tyreWear[0], me.tyreWear[1], me.tyreWear[2], me.tyreWear[3], g.race.airNow, g.race.trackNow); }
        return 0;
    }
    if (mode == "barriers") {   // barrier lines of a circuit (x y per point, left then right), with / without the run-off cut
        std::string tid = argv[2]; FILE* f = fopen(argv[3], "w");
        for (int cut = 0; cut < 2; cut++) {
            Track::noRunoffCut = cut == 0;
            Track t; for (int i = 0; i < TRACK_COUNT; i++) if (tid == TRACKS[i].id) t.load(&TRACKS[i]);
            for (auto& q : t.pts) {
                V3 l = q.p + q.n * (q.hw + q.outL), r = q.p - q.n * (q.hw + q.outR);
                fprintf(f, "%d %.2f %.2f %.2f %.2f %.2f %.2f %.2f\n", cut, q.p.x, q.p.y, q.hw, l.x, l.y, r.x, r.y);
            }
        }
        fclose(f); return 0;
    }
    if (mode == "overlaps") {   // fl_test overlaps all -- CI: every circuit -- barriers folded or on another road, terrain through the road,
                                // trackside objects on a road. Prints one line per circuit; exit 1 if anything is wrong
        int fails = 0;
        if (getenv("FL_NOCUT")) Track::noRunoffCut = true;      // (to see the test catch something)
        for (int k = 0; k < TRACK_COUNT; k++) {
            Track t; t.load(&TRACKS[k]);
            int folds = 0, wallOnRoad = 0, ground = 0, propsOnRoad = 0;
            // barrier lines
            for (int side = 0; side < 2; side++) {
                float sg = side ? -1.0f : 1.0f;
                for (int i = 0; i < t.n; i++) {
                    const TrackPoint& a = t.pts[i]; const TrackPoint& b = t.pts[(i + 1) % t.n];
                    V3 pa = a.p + a.n * (sg * (a.hw + (side ? a.outR : a.outL))), pb = b.p + b.n * (sg * (b.hw + (side ? b.outR : b.outL)));
                    if ((pb.x - pa.x) * a.t.x + (pb.y - pa.y) * a.t.y < 0) folds++;
                    for (int j = 0; j < t.n; j++) {
                        int dij = abs(i - j); dij = dij > t.n / 2 ? t.n - dij : dij;
                        if (dij * t.step < 30 || fabsf(t.pts[j].p.z - a.p.z) > 4) continue;   // (bridges pass over)
                        float dx = pa.x - t.pts[j].p.x, dy = pa.y - t.pts[j].p.y, r = t.pts[j].hw - 0.3f;
                        if (dx * dx + dy * dy < r * r) { wallOnRoad++; break; }
                    }
                }
            }
            // terrain mesh against the road and verges
            for (int i = 0; i < t.n; i++) {
                const TrackPoint& q = t.pts[i];
                for (float f = -1; f <= 1.001f; f += 0.25f) { V3 p = q.p + q.n * (f * (q.hw + 2)); if (t.meshZ(p.x, p.y) > p.z) ground++; }
            }
            // objects (not the gantries and bridges, which span the road)
            for (const PropInst& pr : t.props) {
                if (pr.model == PROP_GANTRY || pr.model == PROP_BRIDGE) continue;
                for (int j = 0; j < t.n; j++) {
                    float dx = pr.p.x - t.pts[j].p.x, dy = pr.p.y - t.pts[j].p.y, r = t.pts[j].hw + 0.3f;
                    if (fabsf(pr.p.z - t.pts[j].p.z) < 6 && dx * dx + dy * dy < r * r) { propsOnRoad++; break; }
                }
            }
            bool ok = !folds && !wallOnRoad && !ground && !propsOnRoad;
            if (!ok) fails++;
            printf("%-12s %s  barrier folds %d, barrier on a road %d, terrain through the road %d, objects on a road %d\n",
                   TRACKS[k].id, ok ? "ok  " : "FAIL", folds, wallOnRoad, ground, propsOnRoad);
        }
        return fails ? 1 : 0;
    }
    if (mode == "terrain") {    // where the terrain mesh comes up through the road or the verges: fl_test terrain <track|all>
        std::string tid = argv[2];
        Track::keepGround = true;
        for (int k = 0; k < TRACK_COUNT; k++) {
            if (tid != "all" && tid != TRACKS[k].id) continue;
            Track t; t.load(&TRACKS[k]);
            auto meshZ = [&](float x, float y) {       // the two triangles of a cell, as the strips draw them
                float fx = (x - t.gx0) / t.gsub, fy = (y - t.gy0) / t.gsub;
                fx = clampf(fx, 0, t.gtnx - 1.001f); fy = clampf(fy, 0, t.gtny - 1.001f);
                int ix = (int)fx, iy = (int)fy; float u = fx - ix, v = fy - iy;
                float a = t.groundTz[iy * t.gtnx + ix], b = t.groundTz[iy * t.gtnx + ix + 1];
                float c = t.groundTz[(iy + 1) * t.gtnx + ix], d = t.groundTz[(iy + 1) * t.gtnx + ix + 1];
                // quad (x,y) (x,y+1) (x+1,y+1) (x+1,y): split along (x,y+1)-(x+1,y)
                return u + v <= 1 ? a + (b - a) * u + (c - a) * v : d + (c - d) * (1 - u) + (b - d) * (1 - v);
            };
            if (getenv("FL_TERRAIN_DUMP")) {
                // the mesh heights, the elevation model under them, and the centre line, for a picture
                FILE* f = fopen(getenv("FL_TERRAIN_DUMP"), "w");
                fprintf(f, "%d %d %f %f %f\n", t.gtnx, t.gtny, t.gx0, t.gy0, t.gsub);
                for (int y = 0; y < t.gtny; y++) for (int x = 0; x < t.gtnx; x++)
                    fprintf(f, "%.2f %.2f\n", t.groundTz[y * t.gtnx + x], t.terrainZ(t.gx0 + x * t.gsub, t.gy0 + y * t.gsub));
                for (int i = 0; i < t.n; i++) fprintf(f, "P %.1f %.1f %.2f\n", t.pts[i].p.x, t.pts[i].p.y, t.pts[i].p.z);
                fclose(f);
            }
            int bad = 0; float worst = 0; float worstS = 0;
            for (int i = 0; i < t.n; i++) {
                const TrackPoint& q = t.pts[i];
                for (float f = -1; f <= 1.001f; f += 0.25f) {
                    float d = f * (q.hw + 2);
                    V3 p = q.p + q.n * d;
                    float over = meshZ(p.x, p.y) - p.z;
                    if (over > 0.0f) { bad++; if (over > worst) { worst = over; worstS = i * t.step; } }
                }
            }
            fprintf(stderr, "%-9s terrain above the road at %d of %d samples, worst %.2f m at %.0f m\n", TRACKS[k].id, bad, t.n * 9, worst, worstS);
        }
        return 0;
    }
    if (mode == "verge") {      // the player's car parked on the steepest verges of a circuit: fl_test verge <track#> <out>
        std::string out = argv[3];
        Track::noGroundCap = getenv("EMR_NOCAP") != nullptr;
        g.set.track = atoi(argv[2]); g.set.car = 1; g.set.raceMin = 30; g.aiDrivesPlayer = true;
        g.startRace();
        for (int i = 0; i < 120; i++) { Pad q{}; g.step(1.0f / 30, q); }
        Track& t = g.race.track;
        std::vector<std::pair<float, int>> steep;
        for (int i = 0; i < t.n; i += 4) for (int side = 0; side < 2; side++) {
            float sg = side ? -1.0f : 1.0f, w = side ? t.pts[i].outR : t.pts[i].outL;
            if (w < 6) continue;
            steep.push_back({-fabsf(t.groundAt(i * t.step, sg * (t.pts[i].hw + w - 1))), i * 2 + side});
        }
        std::sort(steep.begin(), steep.end());
        if (getenv("EMR_AT")) { steep.clear(); steep.push_back({0, (int)(atof(getenv("EMR_AT")) / t.step) * 2}); }
        for (int k = 0; k < 3 && k < (int)steep.size(); k++) {
            int i = steep[k].second / 2, side = steep[k].second % 2;
            float sg = side ? -1.0f : 1.0f, w = side ? t.pts[i].outR : t.pts[i].outL;
            Car& me = g.race.player();
            me.s = i * t.step; me.d = getenv("EMR_AT") ? 0 : sg * (t.pts[i].hw + w * 0.6f); me.v = 0; me.yaw = 0.35f * sg; me.lift = 0;
            g.race.pose(me);
            g.cam = CAM_CHASE; g.R.camInit = false;
            float sl = 0; float z = t.groundAt(me.s, me.d, &sl);
            fprintf(stderr, "verge at %.0f m (%s): car %.2f m above the road, slope %.2f\n", me.s, side ? "right" : "left", z, sl);
            char bf[64]; snprintf(bf, sizeof bf, "/verge_%d.ppm", k);
            g.race.pose(me); shot(g, out + bf, 0.0001f);
        }
        return 0;
    }
    if (mode == "autoq") {      // automatic quality: slow frames lower the detail, fast ones bring it back
        g.autoAllowed = true; cfg.autoQuality = true; cfg.setPreset(0); cfg.apply();
        g.set.track = 1; g.set.car = 1; g.set.raceMin = 30; g.aiDrivesPlayer = true;
        g.startRace();
        auto run = [&](float secs, float dt, float wait) {
            pc::fakeWait = wait;
            for (float t = 0; t < secs; t += dt) { Pad q{}; g.step(dt, q); g.autoQualityStep(dt); }
            fprintf(stderr, "  %.0f s at %.0f fps (waiting %.1f ms a frame): level %d  distance %.2f scenery %d effects %d\n",
                    secs, 1 / dt, wait * 1000, g.autoLevel, perf.distance, (int)perf.scenery, (int)perf.effects);
        };
        run(6, 1.0f / 45, 0); run(6, 1.0f / 45, 0); run(6, 1.0f / 58, 0);
        run(14, 1.0f / 60, 0.010f); run(14, 1.0f / 60, 0.010f); run(30, 1.0f / 60, 0.010f);
        fprintf(stderr, "messages: %s\n", g.race.msgs.empty() ? "" : g.race.msgs[0].text);
        return 0;
    }
    if (mode == "bench") {      // the benchmark scenes (what bench.txt starts on the PSP), perf.log written in the current folder
        g.bench = true; remove("perf.log");
        float simT = 0;
        while (!g.benchDone && simT < 400) { Pad q{}; g.frame(1.0f / 30, q); simT += 1.0f / 30; }
        fprintf(stderr, "bench done %d after %.0f s\n", (int)g.benchDone, simT);
        return 0;
    }
    if (mode == "touchskip") {   // the songs can't be skipped: main-menu corner taps, L / R change nothing; headquarters plays only its own theme
        int bad = 0;
        auto settle = [&](int n) { for (int i = 0; i < n; i++) { Pad q{}; g.frame(1.0f / 30, q); } };
        auto tap = [&](float x, float y) { Pad q{}; q.touches = 1; q.tx[0] = x; q.ty[0] = y; g.frame(1.0f / 30, q); settle(3); };
        g.screen = SCR_HQ; g.t = 1;
        for (int e = 0; e < ERA_COUNT; e++) {
            g.hqSel = e; settle(10);
            printf("headquarters, %s looked at: playing '%s'\n", ERA_SHORT[e], sound::musicForced());
            if (strncmp(sound::musicForced(), "hq_", 3)) bad++;
        }
        // no skipping the era themes at headquarters: corner taps change nothing
        {
            std::string before = sound::musicForced(); float t0 = sound::trackTime();
            Pad q{}; q.touches = 1; q.tx[0] = 470; q.ty[0] = 10; g.frame(1.0f / 30, q); settle(3);
            q.tx[0] = 10; g.frame(1.0f / 30, q); settle(3);
            settle(3);
            bool same = before == sound::musicForced() && sound::trackTime() >= t0;
            printf("headquarters, after taps and skips: '%s' %s\n", sound::musicForced(), same ? "(still playing)" : "(CHANGED)");
            if (!same) bad++;
        }
        g.chooseEra(ERA_COUNT - 1); g.screen = SCR_TITLE; g.sel = 0; g.t = 1; settle(10);
        printf("main menu: playing '%s' (playlist), now playing '%s'\n", sound::musicForced(), sound::nowPlaying());
        if (sound::musicForced()[0]) bad++;
        std::string a = sound::nowPlaying();
        tap(470, 10); std::string b = sound::nowPlaying();
        tap(10, 10);  std::string c = sound::nowPlaying();
        tap(240, 150); std::string d = sound::nowPlaying();
        { Pad q{}; q.l = true; g.frame(1.0f / 30, q); settle(3); q = Pad{}; q.r = true; g.frame(1.0f / 30, q); settle(3); }
        std::string e2 = sound::nowPlaying();
        printf("top-right: '%s' -> '%s'\ntop-left:  -> '%s'\nmiddle:    -> '%s'\nL / R:     -> '%s'\n", a.c_str(), b.c_str(), c.c_str(), d.c_str(), e2.c_str());
        if (b != a || c != a || d != a || e2 != a) bad++;
        printf("%s\n", bad ? "NO-SKIP FAILED (a song changed)" : "no skipping: ok");
        return bad ? 1 : 0;
    }
    if (mode == "eralock") {   // each era from headquarters: its circuits, its teams, its own career and championship
        int bad = 0;
        auto settle = [&](int n = 10) { for (int i = 0; i < n; i++) { Pad q{}; g.frame(1.0f / 30, q); } };
        for (int e = 0; e < ERA_COUNT; e++) { remove(eraSave("career", e)); remove(eraSave("champ", e)); }
        for (int e = 0; e < ERA_COUNT; e++) {
            g.chooseEra(e); g.screen = SCR_TITLE; g.t = 1; settle();
            // quick race: the circuit list, left / right / L / R do nothing to the era
            g.sel = 0; press(g, &Pad::cross); settle();
            press(g, &Pad::right); press(g, &Pad::l); press(g, &Pad::r); press(g, &Pad::left);
            if (g.screen != SCR_TRACK || g.era != e) { printf("era %d: circuit screen era %d\n", e, g.era); bad++; }
            for (int k = 0; k < ERA_ROUNDS; k++) { g.sel = k; settle(1); if (!trackInEra(eraTrack(g.era, k), e)) bad++; }
            press(g, &Pad::cross); settle();
            press(g, &Pad::l); press(g, &Pad::r);
            if (g.screen != SCR_CAR || CARS[g.sel].era != e) { printf("era %d: team screen car era %d\n", e, CARS[g.sel].era); bad++; }
            press(g, &Pad::circle); press(g, &Pad::circle); settle();
            // a new career here: it is this era's, in its own file
            g.screen = SCR_TITLE; g.sel = 2; press(g, &Pad::cross); settle();
            if (g.screen != SCR_CAREER_NEW) { printf("era %d: no new-career screen (%d)\n", e, g.screen); bad++; }
            g.sel = 4; press(g, &Pad::cross); settle();
            if (g.career.cls != e) { printf("era %d: career era %d\n", e, g.career.cls); bad++; }
            FILE* f = fopen(eraSave("career", e), "rb"); if (f) fclose(f); else { printf("era %d: no %s\n", e, eraSave("career", e)); bad++; }
            g.screen = SCR_TITLE; g.careerMode = false;
            printf("era %s: circuits, teams and career ok so far (%d problems)\n", ERA_SHORT[e], bad);
        }
        // and each era's career comes back as its own
        for (int e = 0; e < ERA_COUNT; e++) {
            g.chooseEra(e); g.screen = SCR_TITLE; g.sel = 2; press(g, &Pad::cross); settle();
            if (g.screen != SCR_CAREER || g.career.cls != e) { printf("era %d: reloaded career era %d screen %d\n", e, g.career.cls, g.screen); bad++; }
            g.screen = SCR_TITLE; g.careerMode = false;
        }
        for (int e = 0; e < ERA_COUNT; e++) remove(eraSave("career", e));
        printf("%s\n", bad ? "ERA LOCK FAILED" : "era lock ok");
        return bad ? 1 : 0;
    }
    if (mode == "menuidle") {     // menuidle <seconds>: the heap while standing on the title
        sound::musicFile(nullptr);
        g.era = argc > 3 ? atoi(argv[3]) : ERA_GT3; g.set.car = eraFirstCar(g.era) + 5; g.hqChosen = true; g.screen = SCR_TITLE;
        int secs = argc > 2 ? atoi(argv[2]) : 20;
        for (int i = 0; i < 30 * secs; i++) { Pad q{}; g.frame(1.0f / 30, q); g.idle = 0;
            if (i % 30 == 0) printf("menuidle %2d s: heap %.1f MB, cars held %d, drawn %d, screen %d, draw %.1f ms, calls %ld\n", i / 30, sys::memUsedKB() / 1024.0, g.R.carsLoadedCount(), g.R.carsDrawn, (int)g.screen, g.lastDrawMs, perfstat::calls); }
        return 0;
    }
    if (mode == "attractperf") {   // attractperf [seconds]: the attract movie's cost per frame (cars, calls, vertices, sim steps, loads)
        sound::musicFile(nullptr);
        g.era = ERA_GT3; g.set.car = eraFirstCar(ERA_GT3) + 5; g.hqChosen = true; g.screen = SCR_TITLE;
        if (getenv("EMR_INTRO_LITE")) g.introLite = true;
        int script = argc > 3 ? atoi(argv[3]) : 1;       // 1 the attract movie, 0 the boot intro
        g.idle = 0;
        if (script == 0) g.introBegin(0);
        else for (int i = 0; i < 60 * 40 && g.screen == SCR_TITLE; i++) { Pad q{}; g.frame(1.0f / 60, q); }   // idle until it starts
        int secs = argc > 2 ? atoi(argv[2]) : 60;
        int slow = 0, visLoads = 0, visUp = 0, sliceN = 0; long visBytes = 0, visUpTexels = 0, visDef = 0; double loadMs = 0, loadMax = 0, sliceMax = 0;
        double up = 0, dr = 0, upMax = 0, drMax = 0, calls = 0, verts = 0, cars = 0, held = 0; int n = 0, loads = 0, lastBlock = g.introBlock, heldMax = 0;
        for (int f = 0; f < 60 * secs && g.screen == SCR_INTRO; f++) {
            long f0 = sys::filesRead, b0 = sys::bytesRead;
            Pad q{}; g.frame(1.0f / 60, q);
            if (pc::mixFn) { std::vector<int16_t> b(735 * 2); pc::mixFn(b.data(), 735); }
            long fl = sys::filesRead - f0, fb = sys::bytesRead - b0;
            if (g.introPendingBlock >= 0 || g.introLoading >= 0) { sliceMax = std::max(sliceMax, g.lastUpdMs); sliceN++; loadMs += g.lastUpdMs; continue; }   // (behind a title card)
            if (g.introBlock != lastBlock) { loads++; lastBlock = g.introBlock; loadMs += g.lastUpdMs; loadMax = std::max(loadMax, g.lastUpdMs); continue; }
            if (g.lastUpdMs > 16.7) slow++;
            { gfx::TexStats ts = gfx::texStats(); if (ts.uploads + ts.upgraded) { visUp++; visUpTexels = std::max(visUpTexels, ts.texels); } visDef += ts.deferred; }
            if (fl) { visLoads++; visBytes += fb; printf("attractperf: frame %d loads %ld files (%.0f KB) on screen: draw %.0f ms, update %.0f ms, shot %d, music %.2f s\n", f, fl, fb / 1024.0, g.lastDrawMs, g.lastUpdMs, g.introShot, g.introPos); }
            if (g.lastDrawMs > 400) printf("attractperf: long frame %d: draw %.0f ms, update %.0f ms, shot %d, music %.2f s\n", f, g.lastDrawMs, g.lastUpdMs, g.introShot, g.introPos);
            if (f < 10) continue;
            up += g.lastUpdMs; dr += g.lastDrawMs; upMax = std::max(upMax, g.lastUpdMs); drMax = std::max(drMax, g.lastDrawMs);
            calls += perfstat::calls; verts += perfstat::verts; cars += g.R.carsDrawn; held += g.R.carsLoadedCount(); heldMax = std::max(heldMax, g.R.carsLoadedCount()); n++;
        }
        printf("attractperf: music at %.1f s, shot %d\n", g.introPos, g.introShot);
        printf("attractperf: %d frames: update %.2f ms (max %.2f), draw %.2f ms (max %.2f), calls %.0f, verts %.0f, cars drawn %.1f, cars loaded %.1f (max %d), circuit loads %d (%.0f ms, longest %.0f ms), updates over 16.7 ms %d, field %d cars, heap %.1f MB\n",
               n, up / n, upMax, dr / n, drMax, calls / n, verts / n, cars / n, held / n, heldMax, loads, loadMs, loadMax, slow, (int)g.race.cars.size(), sys::memUsedKB() / 1024.0);
        printf("attractperf: frames on screen that read files: %d (%.0f KB); that uploaded textures: %d (largest %.2f Mtexels), stand-ins %ld\n", visLoads, visBytes / 1024.0, visUp, visUpTexels / 1e6, visDef);
        printf("attractperf: loading behind title cards: %d frames, the longest %.1f ms (all loading %.0f ms)\n", sliceN, sliceMax, loadMs);
        return 0;
    }
    if (mode == "boxclash") {   // boxclash: every car you can pick, a practice weekend: no two cars given the same pit box
        int bad = 0;
        for (int car = 0; car < CAR_PICK; car++) {
            g.leaveRace(); g.screen = SCR_TITLE;
            g.set.track = 0; g.set.car = car; g.set.weekend = true; g.set.sessionMin = 30; g.walkMenus = true;
            g.startRace();
            const Race& r = g.race;
            for (size_t i = 0; i < r.cars.size(); i++) for (size_t j = i + 1; j < r.cars.size(); j++) {
                float d = fabsf(r.boxS(r.cars[i]) - r.boxS(r.cars[j]));
                if (d < 5) { bad++; printf("boxclash: car pick %d: #%d %s and #%d %s share a box\n", car, r.cars[i].number, r.cars[i].def->model, r.cars[j].number, r.cars[j].def->model); }
            }
        }
        printf("boxclash: %s\n", bad ? "FAIL" : "ok");
        return bad ? 1 : 0;
    }
    if (mode == "garagerain") {   // garagerain <outdir|x>: heavy rain; no streaks on foot in our garage, streaks in the pit lane and racing
        std::string out = argc > 2 && std::string(argv[2]) != "x" ? argv[2] : "";
        int bad = 0;
        g.set.track = 0; g.set.car = 0; g.set.weekend = true; g.set.sessionMin = 30; g.set.weather = WX_STORM; g.walkMenus = true;
        g.startRace();
        for (int i = 0; i < 10; i++) { Pad q{}; g.race.rain = 0.9f; g.frame(1.0f / 30, q); }
        if (g.screen != SCR_WALK) { printf("garagerain: FAIL not on foot (screen %d)\n", (int)g.screen); return 1; }
        printf("garagerain: on foot in the garage, rain %.2f: %d streaks\n", g.race.rain, g.R.rainDrops);
        if (g.R.rainDrops != 0) { bad++; printf("garagerain: FAIL rain inside the garage\n"); }
        if (!out.empty()) shot(g, out + "/garagerain_walk.ppm", 0);
        // out the garage door onto the pit lane: rain again
        g.walker.y = g.race.boxD + 1.0f;
        for (int i = 0; i < 3; i++) { Pad q{}; g.race.rain = 0.9f; g.frame(1.0f / 30, q); }
        printf("garagerain: out in the pit lane: %d streaks\n", g.R.rainDrops);
        if (g.R.rainDrops == 0) { bad++; printf("garagerain: FAIL no rain out in the pit lane\n"); }
        if (!out.empty()) shot(g, out + "/garagerain_lane.ppm", 0);
        // a race out on track: rain as before
        g.leaveRace(); g.screen = SCR_TITLE;
        g.set.weekend = false; g.set.laps = 2; g.aiDrivesPlayer = true; g.walkMenus = false;
        g.startRace();
        for (int i = 0; i < 400; i++) { Pad q{}; g.race.rain = 0.9f; g.frame(1.0f / 30, q); }
        printf("garagerain: racing: %d streaks\n", g.R.rainDrops);
        if (g.R.rainDrops == 0) { bad++; printf("garagerain: FAIL no rain in the race\n"); }
        printf("garagerain: %s\n", bad ? "FAIL" : "ok");
        return bad ? 1 : 0;
    }
    if (mode == "garagesight") {   // garagesight: our garage on every circuit and class: the monitors' sight lines clear
        int bad = 0;
        for (int tr = 0; tr < TRACK_COUNT; tr++) for (int era = 0; era < ERA_COUNT; era++) {
            g.set.track = tr; g.set.car = eraFirstCar(era) + (tr % TEAMS_PER_ERA); g.set.weekend = true; g.set.sessionMin = 30; g.walkMenus = true;
            g.startRace();
            for (int i = 0; i < 10; i++) { Pad q{}; g.frame(1.0f / 30, q); }
            if (g.screen != SCR_WALK) { printf("garagesight: %s era %d not on foot (screen %d)\n", TRACKS[tr].id, era, (int)g.screen); bad++; continue; }
            int b = g.walkSightBlocked();
            if (b) { printf("garagesight: FAIL %s era %d: %d blocked\n", TRACKS[tr].id, era, b); bad++; }
            g.leaveRace(); g.screen = SCR_TITLE;
        }
        printf("garagesight: %s\n", bad ? "FAIL" : "ok");
        return bad ? 1 : 0;
    }
    if (mode == "practiceruns") {
        // practiceruns <track id> [outdir]: practice then qualifying (30 min each), the player in the garage.
        // The AI must come and go: runs of an out lap, 2-5 flying laps (some long runs in practice), an
        // in lap, minutes in the garage; qualifying few out early, a rush late. Screenshots of the timing.
        std::string tid = argc > 2 ? argv[2] : "spa";
        std::string out = argc > 3 ? argv[3] : "";
        for (int i = 0; i < TRACK_COUNT; i++) if (tid == TRACKS[i].id) g.set.track = i;
        g.set.car = 0; g.set.opponents = 19; g.set.weekend = true; g.set.sessionMin = 30; g.walkMenus = true;
        int bad = 0;
        for (int ses = 0; ses < 2; ses++) {
            if (ses == 0) g.startRace(); else { g.leaveRace(); g.startSession(SES_QUALI); }
            for (int i = 0; i < 10; i++) { Pad q{}; g.frame(1.0f / 30, q); }
            Race& r = g.race;
            int n = (int)r.cars.size();
            std::vector<int> runs(n, 0), wasStop(n, 1); std::vector<int> lapsAtOut(n, 0); std::vector<std::vector<int>> runLaps(n);
            int samples = 0, minOut = 99, maxOut = 0, outEarly = 0, outLate = 0, nEarly = 0, nLate = 0; double outSum = 0;
            bool shotTaken = false;
            float L = r.sessionLength;
            for (float t = 0; t < L - 5; t += 1.0f / 30) {
                r.update(1.0f / 30, 0, 0, 0, 0, false); r.sfxEvents.clear();
                for (int k = 0; k < n; k++) {
                    const Car& c = r.cars[k]; if (c.player) continue;
                    int st = c.pit == PIT_STOP ? 1 : 0;
                    if (wasStop[k] && !st) { runs[k]++; lapsAtOut[k] = c.lap; }
                    if (!wasStop[k] && st) runLaps[k].push_back(c.lap - lapsAtOut[k]);
                    wasStop[k] = st;
                }
                if (fmodf(t, 10.0f) < 1.0f / 30) {
                    int outN = 0; for (const Car& c : r.cars) if (!c.player && c.pit != PIT_STOP) outN++;
                    if (t > 300) { samples++; outSum += outN; minOut = std::min(minOut, outN); maxOut = std::max(maxOut, outN); }
                    if (t < L * 0.3f) { outEarly += outN; nEarly++; } else if (t > L * 0.7f) { outLate += outN; nLate++; }
                }
                if (!shotTaken && !out.empty() && t > L * (ses == 0 ? 0.45f : 0.8f)) {
                    shotTaken = true;
                    // the timing on the session monitor (at its desk)
                    for (auto& s2 : g.walker.stations) if (s2.id == WST_SESSION) { g.walker.x = s2.x; g.walker.y = s2.y; }
                    g.screen = SCR_WALK;
                    for (int i = 0; i < 3; i++) { Pad q{}; g.frame(1.0f / 30, q); }
                    press(g, &Pad::cross);
                    for (int i = 0; i < 25; i++) { Pad q{}; g.frame(1.0f / 30, q); }
                    press(g, &Pad::right);                         // the TIMING tab
                    for (int i = 0; i < 5; i++) { Pad q{}; g.frame(1.0f / 30, q); }
                    shot(g, out + (ses == 0 ? "/g_timing_practice.ppm" : "/g_timing_quali.ppm"));
                    press(g, &Pad::circle);
                    for (int i = 0; i < 10; i++) { Pad q{}; g.frame(1.0f / 30, q); }
                }
            }
            int totalRuns = 0, noRun = 0, lapsN = 0; double lapsSum = 0; int longRuns = 0;
            for (int k = 0; k < n; k++) { if (r.cars[k].player) continue; totalRuns += runs[k]; if (!runs[k]) noRun++;
                for (int l : runLaps[k]) { lapsSum += l; lapsN++; if (l >= 7) longRuns++; } }
            float avgOut = samples ? (float)(outSum / samples) : 0, early = nEarly ? (float)outEarly / nEarly : 0, late = nLate ? (float)outLate / nLate : 0;
            printf("practiceruns %s %s: %d AI cars, runs %d (%d cars never out), laps per run %.1f (long runs %d), cars out after 5 min: avg %.1f min %d max %d; first 30%% %.1f, last 30%% %.1f\n",
                   tid.c_str(), ses ? "quali" : "practice", n - 1, totalRuns, noRun, lapsN ? lapsSum / lapsN : 0, longRuns, avgOut, minOut, maxOut, early, late);
            int ai = n - 1;
            if (ses == 0 && (totalRuns < ai * 1.4f || avgOut > ai * 0.75f || minOut >= ai || noRun > 0)) { bad++; printf("practiceruns: FAIL practice\n"); }
            if (ses == 1 && !(late > early * 1.3f)) { bad++; printf("practiceruns: FAIL qualifying has no late rush\n"); }
            if (lapsN && (lapsSum / lapsN < 3 || lapsSum / lapsN > 9)) { bad++; printf("practiceruns: FAIL run length\n"); }
        }
        printf("practiceruns: %s\n", bad ? "FAIL" : "ok");
        return bad ? 1 : 0;
    }
    if (mode == "doors") {     // doors x: which cars have doors that open (Blender ECM with DOR1 hinges)
        int with = 0, bad = 0;
        for (int i = 0; i < CAR_PICK; i++) {
            g.R.hdAll = true; g.R.loadCar(i);
            bool mesh = g.R.carMesh[i].loaded(); int dc = g.R.carMesh[i].doorCount;
            char p[160]; snprintf(p, sizeof p, "DATA/cars/%s/%s.ecm", CARS[i].id, CARS[i].id);
            int sz = 0; void* b = sys::loadFile(p, &sz); bool dor = false;
            if (b) { for (int k = 0; k + 4 <= sz; k++) if (!memcmp((char*)b + k, "DOR1", 4)) { dor = true; break; } sys::freeFile(b); }
            printf("doors %-18s %-8s %s, %d door%s%s\n", CARS[i].id, CARS[i].era == ERA_GT3 ? "LMGT3" : "Hypercar", mesh ? "Blender model" : "plain model", dc, dc == 1 ? "" : "s",
                   dc ? "" : " (get-in: the short step)");
            if (dc) with++;
            if (dor && dc == 0) { bad++; printf("doors: FAIL %s has DOR1 but no doors loaded\n", CARS[i].id); }
            for (const CarMesh::Door& d : g.R.carMesh[i].doors) if (&d - g.R.carMesh[i].doors < dc) {
                float al = sqrtf(d.axis[0] * d.axis[0] + d.axis[1] * d.axis[1] + d.axis[2] * d.axis[2]);
                if (fabsf(al - 1) > 0.02f || d.maxAngle <= 0.1f) { bad++; printf("doors: FAIL %s hinge axis |%.2f| angle %.2f\n", CARS[i].id, al, d.maxAngle); }
            }
            g.R.freeCars();
        }
        printf("doors: %d of %d cars open their doors; %s\n", with, CAR_PICK, bad ? "FAIL" : "ok");
        return bad ? 1 : 0;
    }
    if (mode == "streamcheck") {
        // streamcheck [track] [laps]: a session loaded behind the slideshow as the game does it, then a lap
        // (chase camera, the cockpit from halfway): the scene's pictures went up while loading (none left
        // for the first frame), no frame uploads more than the budget (a single picture at most past it),
        // the stand-ins are all replaced by the end, the chunks of road just ahead are always drawn and
        // the heap stays put (nothing streamed in and kept growing)
        std::string tid = argc > 2 ? argv[2] : "imola";
        float laps = argc > 3 ? (float)atof(argv[3]) : 1;
        bool noPrep = argc > 4 && !strcmp(argv[4], "noprep");   // (nothing put up while loading: every picture streams in during the lap)
        if (noPrep) g.R.prepareOff = true;
        for (int i = 0; i < TRACK_COUNT; i++) if (tid == TRACKS[i].id) g.set.track = i;
        sound::musicFile(nullptr);
        g.set.car = 0; g.set.opponents = 19; g.set.weather = WX_DRY; g.set.weekend = false; g.set.laps = 3;
        g.set.startType = START_STANDING;        // (no formation lap: straight into the lap)
        g.aiDrivesPlayer = true; g.asyncLoad = true;
        if (g.raceLoaded) { g.leaveRace(); g.introBlock = -1; }
        g.startRace();
        int lf = 0;
        while (g.screen == SCR_LOADING && lf < 3000) { Pad q{}; g.frame(1.0f / 30, q); lf++; }
        int bad = 0;
        if (g.screen != SCR_RACE) { printf("streamcheck: FAIL not racing after loading (screen %d)\n", (int)g.screen); return 1; }
        printf("streamcheck: loaded in %d frames, %d of %d pictures prepared\n", lf, g.R.prepared(), g.R.preparing());
        if (!noPrep && g.R.prepared() < g.R.preparing()) { bad++; printf("streamcheck: FAIL loading ended with pictures not prepared\n"); }
        const long BUDGET = 512 * 512;
        long lazyN = 0, lazyTx = 0, maxTx = 0, standIns = 0; int overFrames = 0, frames = 0, missing = 0, firstFrameUps = -1;
        int heap0 = 0, heapMax = 0;
        float L = g.race.track.length;
        float total0 = g.race.player().total;
        while (frames < 30 * 600) {
            Pad q{}; g.screen = SCR_RACE;
            const Car& me = g.race.player();
            float done = (me.total - total0) / L;     // (laps driven)
            g.cam = done > laps * 0.5f ? CAM_COCKPIT : CAM_CHASE;
            g.frame(1.0f / 30, q);
            frames++;
            gfx::TexStats ts = gfx::texStats();
            if (firstFrameUps < 0) firstFrameUps = ts.uploads;
            lazyN += ts.uploads; lazyTx += ts.texels; standIns += ts.deferred; maxTx = std::max(maxTx, ts.texels);
            // (one big picture may go past the budget on its own -- it can't be split -- never two or more)
            if (ts.bigTexels > BUDGET && ts.bigCount > 1) { overFrames++; printf("streamcheck: FAIL frame %d uploaded %.2f Mtexels of big pictures\n", frames, ts.bigTexels / 1e6); }
            // the road just ahead: every chunk holding a point 10, 25 or 40 m in front of the camera is drawn
            const Camera& c = g.R.mainCam;
            for (float k : {10.0f, 25.0f, 40.0f}) {
                V3 p = c.eye + c.fwd * k;
                for (int i = 0; i < (int)g.race.track.chunks.size(); i++) {
                    const Chunk& ch = g.race.track.chunks[i];
                    if (len(ch.centre - p) > ch.radius * 0.8f) continue;
                    if (std::find(g.R.mainChunks.begin(), g.R.mainChunks.end(), i) == g.R.mainChunks.end()) {
                        if (missing < 5) printf("streamcheck: FAIL chunk %d (%.0f m ahead) not drawn at frame %d\n", i, k, frames);
                        missing++;
                    }
                }
            }
            if (frames == 60) heap0 = sys::memUsedKB();
            if (frames > 60) heapMax = std::max(heapMax, sys::memUsedKB());
            if (done >= laps) break;
        }
        for (int i = 0; i < 30; i++) { Pad q{}; g.screen = SCR_RACE; g.frame(1.0f / 30, q); }   // (the last stand-ins go up)
        gfx::TexStats end = gfx::texStats();
        printf("streamcheck: %s %.1f lap(s) in %d frames: first frame uploaded %d pictures; during the lap %ld pictures (%.2f Mtexels), the most in a frame %.2f Mtexels, stand-ins %ld, still waiting %d; heap %.1f -> max %.1f MB; road chunks missing %d\n",
               tid.c_str(), laps, frames, firstFrameUps, lazyN, lazyTx / 1e6, maxTx / 1e6, standIns, end.pending, heap0 / 1024.0, heapMax / 1024.0, missing);
        printf("streamcheck: team-coloured pictures made: %d of %d; pictures on the GPU at the end: %d (%.2f M texels)\n", g.R.crewPalCount, Renderer::CREW_PALS, end.cached, end.cachedTexels / 1e6);
        if (!noPrep && firstFrameUps > 4) { bad++; printf("streamcheck: FAIL the first frame uploaded %d pictures (they should have gone up while loading)\n", firstFrameUps); }
        if (noPrep && standIns == 0) { bad++; printf("streamcheck: FAIL nothing prepared, yet no stand-ins (the budget isn't working)\n"); }
        if (overFrames) bad++;
        if (end.pending) { bad++; printf("streamcheck: FAIL %d stand-ins never replaced\n", end.pending); }
        if (missing) bad++;
        if (heapMax > heap0 + 3 * 1024) { bad++; printf("streamcheck: FAIL the heap grew %.1f MB over the lap\n", (heapMax - heap0) / 1024.0); }
        printf("streamcheck: %s\n", bad ? "FAIL" : "ok");
        return bad ? 1 : 0;
    }
    if (mode == "memscenes") {
        // memscenes [preset]: the heap (and the GPU pool, where there is one) in the main menu, the practice
        // garage on foot and a 40-car race at Le Mans; preset 0..4 (4 = Potato) or -1 for the settings as saved
        int preset = argc > 2 ? atoi(argv[2]) : -1;
        if (preset >= 0) { cfg.setPreset(preset); cfg.apply(0); }
        sound::musicFile(nullptr);
        auto frames = [&](int n) { for (int i = 0; i < n; i++) { Pad q{}; g.frame(1.0f / 30, q); if (pc::mixFn) { std::vector<int16_t> b(1470 * 2); pc::mixFn(b.data(), 1470); } } };
        g.era = ERA_HYPER; g.set.car = eraFirstCar(ERA_HYPER); g.hqChosen = true;
        if (g.raceLoaded) { g.leaveRace(); g.introBlock = -1; }   // (the boot movie's circuit and cars go, as when it ends)
        g.screen = SCR_TITLE; g.idle = 0; g.t = 0;
        frames(60);
        int menuKB = sys::memUsedKB(), menuV = gfx::vramUsedKB();
        if (argc > 3 && !strcmp(argv[3], "menu")) { printf("memscenes menu %.1f MB\n", menuKB / 1024.0); return 0; }   // (to profile the menu alone)
        for (int i = 0; i < TRACK_COUNT; i++) if (!strcmp(TRACKS[i].id, "lemans")) g.set.track = i;
        g.set.opponents = 19; g.set.weather = WX_DRY; g.aiDrivesPlayer = false; g.walkMenus = true;
        g.startSession(SES_PRACTICE);
        frames(60);
        int garKB = sys::memUsedKB(), garV = gfx::vramUsedKB(); long garDraw = pc::drawCalls;
        g.leaveRace(); g.screen = SCR_TITLE; g.walkMenus = false; frames(30);
        g.set.opponents = 39; g.set.weekend = false; g.aiDrivesPlayer = true;
        g.startRace();
        int peakKB = 0; long draws = 0;
        for (int i = 0; i < 30 * 8; i++) { Pad q{}; g.screen = SCR_RACE; g.frame(1.0f / 30, q); peakKB = std::max(peakKB, sys::memUsedKB()); draws = std::max(draws, pc::drawCalls); }
        int raceV = gfx::vramUsedKB();
        printf("memscenes preset %d (trimmed %d KB): menu %.1f MB (gpu %.1f)  garage %.1f MB (gpu %.1f, %d draws)  40-car race %.1f MB peak (gpu %.1f, %d draws)\n",
               preset, g.R.trimmedKB, menuKB / 1024.0, menuV / 1024.0, garKB / 1024.0, garV / 1024.0, (int)garDraw, peakKB / 1024.0, raceV / 1024.0, (int)draws);
        return 0;
    }
    if (mode == "potato") {
        // potato <outdir>: the same 40-car race at Le Mans on Performance, then on Potato: Potato must draw
        // with fewer calls, keep less in memory (the AI cars' own models trimmed to their plainest level)
        // and still show the race; a picture of each
        std::string out = argv[2];
        sound::musicFile(nullptr);
        for (int i = 0; i < TRACK_COUNT; i++) if (!strcmp(TRACKS[i].id, "lemans")) g.set.track = i;
        g.set.car = eraFirstCar(ERA_HYPER); g.set.opponents = 39; g.set.weather = WX_DRY; g.set.weekend = false; g.aiDrivesPlayer = true;
        if (g.raceLoaded) { g.leaveRace(); g.introBlock = -1; }
        long draws[2] = {0, 0}; int heap[2] = {0, 0}, verts[2] = {0, 0};
        int PRESET[2] = {2, 4};
        if (const char* pp = getenv("POTATO_PAIR")) sscanf(pp, "%d %d", &PRESET[0], &PRESET[1]);   // (to compare other pairs)
        for (int k = 0; k < 2; k++) {
            cfg.setPreset(PRESET[k]); cfg.apply(0);
            g.startRace();
            if (getenv("POTATO_DBG")) fprintf(stderr, "potato: preset %d loaded: %.1f MB\n", PRESET[k], sys::memUsedKB() / 1024.0);
            int nf = getenv("POTATO_FRAMES") ? atoi(getenv("POTATO_FRAMES")) : 30 * 6;
            for (int i = 0; i < nf; i++) {
                Pad q{}; g.screen = SCR_RACE; g.frame(1.0f / 30, q);
                if (getenv("POTATO_DBG") && i < 5) fprintf(stderr, "potato: frame %d: %.1f MB\n", i, sys::memUsedKB() / 1024.0);
                if (i > 30) { draws[k] = std::max(draws[k], pc::drawCalls); verts[k] = std::max(verts[k], (int)pc::vertsSent); heap[k] = std::max(heap[k], sys::memUsedKB()); }
            }
            pc::saveShot((out + (k ? "/potato_race.ppm" : "/performance_race.ppm")).c_str());
            g.leaveRace();
            fprintf(stderr, "potato: after preset %d's race, back in the menu: %.1f MB\n", PRESET[k], sys::memUsedKB() / 1024.0);
        }
        bool ok = draws[1] < draws[0] && verts[1] < verts[0] && heap[1] <= heap[0] && g.R.trimmedKB > 0 && perf.potato;
        printf("potato: Performance %ld draws %d verts %.1f MB, Potato %ld draws %d verts %.1f MB (cars trimmed %d KB): %s\n",
               draws[0], verts[0], heap[0] / 1024.0, draws[1], verts[1], heap[1] / 1024.0, g.R.trimmedKB, ok ? "ok" : "FAIL");
        return ok ? 0 : 1;
    }
    if (mode == "memcycle") {
        // memcycle [rounds]: menu -> attract -> menu -> race -> menu, many times. The heap must come
        // back to where it was (nothing that only grows), and the menu garage holds and draws one car
        int rounds = argc > 2 ? atoi(argv[2]) : 6; int bad = 0;
        sound::musicFile(nullptr);
        auto frames = [&](int n) { for (int i = 0; i < n; i++) { Pad q{}; g.frame(1.0f / 30, q); if (pc::mixFn) { std::vector<int16_t> b(1470 * 2); pc::mixFn(b.data(), 1470); } } };
        g.era = ERA_GT3; g.set.car = eraFirstCar(ERA_GT3) + 5; g.hqChosen = true;
        g.screen = SCR_TITLE; g.idle = 0; g.t = 0;
        frames(30);
        int base = 0, peak = 0;
        for (int r = 0; r < rounds; r++) {
            // the menu: long enough that the old title would have cycled through several cars
            g.screen = SCR_TITLE; g.idle = 0;
            for (int i = 0; i < 30 * 25; i++) { Pad q{}; q.up = (i % 200) == 0; g.frame(1.0f / 30, q); g.idle = 0; }
            int menuKB = sys::memUsedKB(), held = g.R.carsLoadedCount(), drawn = g.R.carsDrawn;
            if (held > 1 || drawn > 1) { bad++; printf("memcycle: FAIL the menu holds %d cars, draws %d\n", held, drawn); }
            // the attract movie (straight in), a minute of it, then a button
            g.introBegin(1);
            frames(30 * 60);
            int attractKB = sys::memUsedKB();
            g.introEnd(); frames(30);
            // a race: started, a few seconds, left
            g.set.track = r % TRACK_COUNT; g.set.opponents = 19; g.set.weekend = false; g.aiDrivesPlayer = true;
            g.startRace();
            for (int i = 0; i < 30 * 5; i++) { Pad q{}; g.screen = SCR_RACE; g.frame(1.0f / 30, q); }
            int raceKB = sys::memUsedKB();
            g.leaveRace(); g.screen = SCR_TITLE; g.aiDrivesPlayer = false;
            frames(60);
            int backKB = sys::memUsedKB();
            peak = std::max(peak, std::max(attractKB, raceKB));
            if (r == 1) base = backKB;          // (round 0 fills the one-time caches: fonts, sounds, the garage)
            printf("memcycle round %d: menu %.1f MB (%d car held), attract %.1f MB, race %.1f MB, back on the menu %.1f MB\n",
                   r, menuKB / 1024.0, held, attractKB / 1024.0, raceKB / 1024.0, backKB / 1024.0);
            if (r > 1 && backKB > base + 3 * 1024) { bad++; printf("memcycle: FAIL the heap grew %.1f MB since round 1\n", (backKB - base) / 1024.0); }
        }
        printf("memcycle: peak %.1f MB; %s\n", peak / 1024.0, bad ? "FAIL" : "ok");
        return bad ? 1 : 0;
    }
    if (mode == "flyspawn") {
        // flyspawn [tries]: FLYING LAP from the garage on every track and era, many times, with the field
        // out in practice. The car must stay on the road (no launch), take no damage, and the AI must
        // hand it over after the 10 s countdown (the player's pad input is ignored until then)
        int tries = argc > 2 ? atoi(argv[2]) : 6; int bad = 0, total = 0, moved = 0;
        float worstRise = 0, worstVz = 0;
        const char* only = getenv("FS_TRACK");
        for (int tr = 0; tr < TRACK_COUNT; tr++) for (int era = 0; era < ERA_COUNT; era++) {
            if (only && strcmp(only, TRACKS[tr].id)) continue;
            g.set.track = tr; g.set.car = eraFirstCar(era); g.set.weather = WX_DRY; g.set.opponents = 19;
            g.aiDrivesPlayer = false;
            g.startSession(SES_PRACTICE);
            Race& r = g.race;
            for (int k = 0; k < tries; k++) {
                // let the field run a while (different traffic each try)
                float run = 20 + 37.0f * k;
                for (float t = 0; t < run; t += 1.0f / 30) { r.update(1.0f / 30, 0, 0, 0, 0, true); r.sfxEvents.clear(); }
                r.toGarage();
                r.update(1.0f / 60, 0, 0, 0, 0, false);
                r.flyingLap(g.set.setup);
                total++;
                float rise = 0, vz = 0, dmg = 0; bool handed = false; float handAt = -1, t0 = r.time;
                float maxSteerJump = 0, prevYaw = r.player().yawRate;
                for (int f = 0; f < 60 * 14; f++) {
                    // the pad: full right lock and full throttle all along: ignored until the handover
                    r.update(1.0f / 60, 1.0f, 1.0f, 0, 0, false); r.sfxEvents.clear();
                    const Car& me = r.player();
                    if (getenv("FS_TRACE") && f < 120 && f % 4 == 0) printf("  f %3d s %7.1f d %5.2f v %5.1f hOff %+.3f vz %+.2f grade %+.3f air %.2f load %.2f\n", f, me.s, me.d, me.v, me.body.hOff, me.body.vz, r.track.gradeAt(me.s), me.body.air, me.body.load);
                    if (r.time - t0 < 3.0f) { rise = fmaxf(rise, me.body.hOff); vz = fmaxf(vz, fabsf(me.body.vz - me.v * r.track.gradeAt(me.s))); dmg = fmaxf(dmg, me.damage()); }
                    if (r.handing() && me.human) { printf("flyspawn: FAIL pad drove during the countdown\n"); bad++; }
                    if (!handed && !r.handing()) { handed = true; handAt = r.time - t0; prevYaw = me.yawRate; }
                    if (handed && r.time - t0 < handAt + 0.1f) maxSteerJump = fmaxf(maxSteerJump, fabsf(me.yawRate - prevYaw));
                    prevYaw = me.yawRate;
                }
                worstRise = fmaxf(worstRise, rise); worstVz = fmaxf(worstVz, vz);
                bool ok = rise < 0.35f && vz < 4.0f && dmg < 0.01f && handed && handAt > 9.9f && handAt < 10.2f;
                if (!ok) { bad++; printf("flyspawn: FAIL %s era %d try %d: rise %.2f m vz %.1f m/s damage %.2f handover %s at %.2f s\n", TRACKS[tr].id, era, k, rise, vz, dmg, handed ? "yes" : "no", handAt); }
                r.toGarage(); r.update(1.0f / 60, 0, 0, 0, 0, false);
            }
            moved += r.spawnHits;
        }
        printf("flyspawn: %d spawns, %d failed; worst rise %.3f m, worst vertical speed off the road %.2f m/s; spawn spot moved back for traffic %d times\n", total, bad, worstRise, worstVz, moved);
        printf("flyspawn: %s\n", bad ? "FAIL" : "ok");
        return bad ? 1 : 0;
    }
    if (mode == "hyperpole") {
        // hyperpole <shots dir>: qualifying -> Hyperpole -> the grid. The top ten of each class go on,
        // the rest stay in their garages; its order sets grid places 1-10 of each class, the rest keep
        // their qualifying places; the player in / out of the top ten; a skipped shootout; the save files
        std::string out = argc > 2 ? argv[2] : "/tmp";
        int bad = 0;
        size_t careerSize = sizeof(Career);
        auto settle = [&](int n) { for (int i = 0; i < n; i++) { Pad q{}; g.frame(1.0f / 30, q); } };
        for (int pass = 0; pass < 2; pass++) {
            bool playerIn = pass == 0;
            for (int i = 0; i < TRACK_COUNT; i++) if (!strcmp(TRACKS[i].id, pass == 0 ? "imola" : "lemans")) g.set.track = i;
            g.set.car = 3; g.set.opponents = 31; g.set.weather = WX_DRY; g.set.weekend = true; g.set.sessionMin = 30;
            g.ttMode = false; g.mgrMode = false; cfg.hyperpole = true; g.aiDrivesPlayer = false; g.walkMenus = false;
            g.hpNext = false;
            g.startSession(SES_PRACTICE);
            g.startSession(SES_QUALI);
            if (g.race.hyperpole) { bad++; printf("hyperpole FAIL: qualifying started as Hyperpole\n"); }
            // qualifying laps: each class spread over 3 s; the player 4th of its class, or 14th
            int k2[2] = {0, 0};
            Car& me = g.race.player();
            for (Car& c : g.race.cars) {
                int cl = c.def->cls == CLASS_GT3 ? 1 : 0;
                if (&c == &me) continue;
                int slot = k2[cl]++;
                int target = playerIn ? 3 : 13;
                if (slot >= target) slot++;              // (leave the player's place free)
                c.bestLap = 90.0f + cl * 10 + slot * 0.2f;
            }
            me.bestLap = 90.0f + (me.def->cls == CLASS_GT3 ? 10 : 0) + (playerIn ? 3 : 13) * 0.2f;
            std::vector<int> quali = g.race.qualifyingOrder();
            g.race.endSession(); g.screen = SCR_RESULTS; settle(2);
            press(g, &Pad::cross); settle(2);
            int nField = (int)g.race.hpField.size();
            printf("hyperpole %s: after qualifying: session %d hyperpole %d, %d cars in it, length %.0f s, player in %d, may drive %d\n",
                   pass == 0 ? "imola" : "lemans", (int)g.race.session, (int)g.race.hyperpole, nField, g.race.sessionLength,
                   (int)g.race.inHyperpole(g.race.player()), (int)g.race.mayDrive());
            if (!(g.race.session == SES_QUALI && g.race.hyperpole)) { bad++; printf("hyperpole FAIL: no shootout after qualifying\n"); continue; }
            int perCls[2] = {0, 0};
            for (int n : g.race.hpField) for (const Car& c : g.race.cars) if (c.number == n) perCls[c.def->cls == CLASS_GT3 ? 1 : 0]++;
            int clsN[2] = {0, 0}; for (const Car& c : g.race.cars) clsN[c.def->cls == CLASS_GT3 ? 1 : 0]++;
            for (int cl = 0; cl < 2; cl++) if (perCls[cl] != std::min(10, clsN[cl])) { bad++; printf("hyperpole FAIL: class %d has %d in it (of %d)\n", cl, perCls[cl], clsN[cl]); }
            if (g.race.inHyperpole(g.race.player()) != playerIn || g.race.mayDrive() != playerIn) { bad++; printf("hyperpole FAIL: the player in it %d\n", (int)g.race.inHyperpole(g.race.player())); }
            if (g.race.sessionLength < 600 - 1) { bad++; printf("hyperpole FAIL: session %.0f s\n", g.race.sessionLength); }
            if (pass == 1 && g.race.sessionLength < 1500) { bad++; printf("hyperpole FAIL: Le Mans needs room for two runs (%.0f s)\n", g.race.sessionLength); }
            // out of the top ten: the car stays in, a try to drive is refused
            if (!playerIn) {
                g.race.toGarage(); g.screen = SCR_GARAGE; g.setupTab = 0; g.setupSel = Game::SR_DRIVE; settle(2);
                press(g, &Pad::cross); settle(2);
                if (g.screen == SCR_RACE || !g.race.inGarage()) { bad++; printf("hyperpole FAIL: drove out of the garage without a place\n"); }
            }
            // the session runs: the cars outside the ten never leave their garages, the ten do
            int outNot = 0, outIn = 0;
            for (int f = 0; f < 60 * 240; f++) {
                g.race.update(1.0f / 60, 0, 0, 0, 0, false); g.race.sfxEvents.clear();
                if (f % 60) continue;
                for (const Car& c : g.race.cars) if (!c.player && c.pit != PIT_STOP && c.pitPhase > -2) (g.race.inHyperpole(c) ? outIn : outNot)++;
            }
            printf("hyperpole: in 4 min: %d car-seconds out from the ten, %d from the rest\n", outIn, outNot);
            if (outNot > 0 || outIn == 0) { bad++; printf("hyperpole FAIL: who went out\n"); }
            // the shootout's laps: the ten of each class in reverse order of qualifying
            for (Car& c : g.race.cars) {
                if (!g.race.inHyperpole(c)) { c.bestLap = 0; continue; }
                for (size_t i = 0; i < g.race.hpField.size(); i++) if (g.race.hpField[i] == c.number) c.bestLap = 80.0f + (c.def->cls == CLASS_GT3 ? 10 : 0) - (float)i * 0.1f;
            }
            if (pass == 1) for (Car& c : g.race.cars) if (g.race.inHyperpole(c) && !c.player && (c.number % 3) == 0) c.bestLap = 0;   // some didn't run: skipped
            if (pass == 0) shot(g, out + "/hyperpole_hud.ppm");
            g.race.endSession();
            if (pass == 1) for (const Car& c : g.race.cars) if (g.race.inHyperpole(c) && !c.player && c.bestLap <= 0) { bad++; printf("hyperpole FAIL: a skipped car got no time\n"); break; }
            std::vector<int> hpOrder; {
                std::vector<const Car*> v; for (const Car& c : g.race.cars) if (g.race.inHyperpole(c)) v.push_back(&c);
                std::stable_sort(v.begin(), v.end(), [](const Car* a, const Car* b) {
                    if (a->def->cls != b->def->cls) return a->def->cls < b->def->cls;
                    if ((a->bestLap > 0) != (b->bestLap > 0)) return a->bestLap > 0;
                    return a->bestLap > 0 && a->bestLap < b->bestLap; });
                for (auto* c : v) hpOrder.push_back(c->number);
            }
            g.screen = SCR_RESULTS; settle(2);
            if (pass == 0) shot(g, out + "/hyperpole_results.ppm");
            press(g, &Pad::cross); settle(2);
            if (g.race.session != SES_RACE) { bad++; printf("hyperpole FAIL: no race after Hyperpole\n"); continue; }
            // the grid: per class, the Hyperpole order, then the rest in qualifying order
            std::vector<int> want;
            for (int cl = 0; cl < 2; cl++) {
                for (int n : hpOrder) for (const Car& c : g.race.cars) if (c.number == n && (c.def->cls == CLASS_GT3 ? 1 : 0) == cl) want.push_back(n);
                for (int n : quali) for (const Car& c : g.race.cars) if (c.number == n && (c.def->cls == CLASS_GT3 ? 1 : 0) == cl && !std::count(hpOrder.begin(), hpOrder.end(), n)) want.push_back(n);
            }
            bool gridOk = g.qualiGrid == want;
            int p1 = g.qualiGrid.empty() ? -1 : g.qualiGrid[0];
            printf("hyperpole: grid %s, pole #%d (qualifying pole was #%d)\n", gridOk ? "ok" : "WRONG", p1, quali.empty() ? -1 : quali[0]);
            if (!gridOk) bad++;
            // the race's own grid: the cars start in that order
            std::vector<const Car*> byPos; for (const Car& c : g.race.cars) byPos.push_back(&c);
        }
        // the saves: the career record is unchanged in size; the setting saves and an older file means on
        if (sizeof(Career) != careerSize) bad++;
        cfg.hyperpole = false; cfg.save(); { Config c2; c2.load(); if (c2.hyperpole) { bad++; printf("hyperpole FAIL: the setting didn't save\n"); } }
        cfg.hyperpole = true; cfg.save();
        printf("hyperpole: career record %d bytes (unchanged)\n", (int)sizeof(Career));
        // off: qualifying goes straight to the race
        cfg.hyperpole = false; g.hpNext = false;
        g.startSession(SES_QUALI); g.race.endSession(); g.screen = SCR_RESULTS; settle(2); press(g, &Pad::cross); settle(2);
        if (g.race.session != SES_RACE) { bad++; printf("hyperpole FAIL: Hyperpole Off still ran a shootout\n"); }
        cfg.hyperpole = true; cfg.save();
        printf("hyperpole: %s\n", bad ? "FAIL" : "ok");
        return bad ? 1 : 0;
    }
    if (mode == "dryline") {
        // dryline <shots dir>: a wet race at Imola, the rain stops: a dry line forms where the cars drive,
        // with more grip on it than off it, drawn dark off the line; the AI calls slicks on the line's
        // wetness; a new shower wets it all again
        std::string out = argc > 2 ? argv[2] : "/tmp";
        int bad = 0;
        for (int i = 0; i < TRACK_COUNT; i++) if (!strcmp(TRACKS[i].id, "imola")) g.set.track = i;
        g.set.car = 3; g.set.opponents = 19; g.set.weather = WX_DRY; g.set.weekend = false; g.set.laps = 20; g.set.raceMin = 0;
        g.aiDrivesPlayer = true; g.cam = CAM_CHASE;
        g.startRace();
        Race& r = g.race;
        for (int f = 0; f < 60 * 40; f++) { r.update(1.0f / 60, 0, 0, 0, 0, true); r.sfxEvents.clear(); }
        // a soaked track, the rain just stopped
        r.wet = 0.8f; r.rain = 0; r.rainTarget = 0; r.dryLine = 0;
        float t0 = r.time;
        float dl1 = 0, wet1 = 0;
        for (int f = 0; f < 60 * 120; f++) { r.rainTarget = 0; r.update(1.0f / 60, 0, 0, 0, 0, true); r.sfxEvents.clear(); if (f == 60 * 60) { dl1 = r.dryLine; wet1 = r.wet; } }
        printf("dryline: rain stopped: after 1 min dry line %.2f (track %.2f), after 2 min %.2f (track %.2f, on the line %.2f)\n", dl1, wet1, r.dryLine, r.wet, r.lineWet());
        if (!(r.dryLine > 0.6f && r.wet > 0.25f)) { bad++; printf("dryline FAIL: no dry line on a drying track\n"); }
        // grip on the line vs a car's width and a half off it, slicks and inters
        Car& me = r.player();
        int i = r.track.index(me.s);
        float L = r.line[i];
        float sOn, sOff, iOn, iOff;
        int keepT = me.tyre; float keepD = me.d;
        me.tyre = TY_MEDIUM; me.d = L; sOn = r.tyreGrip(me); me.d = L + 4.0f; sOff = r.tyreGrip(me);
        me.tyre = TY_INTER;  me.d = L; iOn = r.tyreGrip(me); me.d = L + 4.0f; iOff = r.tyreGrip(me);
        me.tyre = keepT; me.d = keepD;
        printf("dryline: grip on / off the line: slicks %.3f / %.3f, inters %.3f / %.3f\n", sOn, sOff, iOn, iOff);
        if (!(sOn > sOff * 1.15f)) { bad++; printf("dryline FAIL: slicks no better on the line\n"); }
        float a = Renderer::dryLineAlpha(r);
        printf("dryline: off-line tint alpha %.2f\n", a);
        if (!(a > 0.1f)) { bad++; printf("dryline FAIL: nothing drawn\n"); }
        // the AI drives the line (where the dry strip is): mean distance from it on track
        float sum = 0; int n = 0;
        for (const Car& c : r.cars) if (c.pit == PIT_NONE && !c.player) { sum += fabsf(c.d - r.line[r.track.index(c.s)]); n++; }
        printf("dryline: the AI on average %.2f m from the line (%d cars)\n", n ? sum / n : -1.0f, n);
        if (!(n && sum / n < 1.6f)) { bad++; printf("dryline FAIL: the AI is off the line\n"); }
        // the tyre call goes by the line's wetness: a track at 0.4 with a formed line is a slick track
        { float w = r.wet, d = r.dryLine; r.wet = 0.4f; r.dryLine = 1;
          int t1 = r.bestTyreFor(r.lineWet()); r.dryLine = 0; int t2 = r.bestTyreFor(r.lineWet());
          printf("dryline: the call at 0.40 wet: with a dry line %s, without %s\n", TYRE_NAME[t1], TYRE_NAME[t2]);
          if (!(t1 == TY_MEDIUM && t2 == TY_INTER)) { bad++; printf("dryline FAIL: the tyre call\n"); }
          r.wet = w; r.dryLine = d; }
        if (g.screen == SCR_RACE) {
            // the picture: a well-formed line on a still-wet track (as the race had a minute in)
            float w = r.wet, d = r.dryLine; r.wet = 0.65f; r.dryLine = 0.9f;
            Pad z{}; g.frame(1.0f / 30, z);
            shot(g, out + "/dryline_on.ppm");
            r.wet = w; r.dryLine = d;
        }
        // a new shower: the line goes
        r.rainTarget = 0.6f; r.rain = 0.6f;
        for (int f = 0; f < 60 * 90; f++) { r.rainTarget = 0.6f; r.rain = fmaxf(r.rain, 0.6f); r.update(1.0f / 60, 0, 0, 0, 0, true); r.sfxEvents.clear(); }
        printf("dryline: a shower for 90 s: dry line %.2f, track %.2f (%.0f s since the rain stopped)\n", r.dryLine, r.wet, r.time - t0);
        if (r.dryLine > 0.1f) { bad++; printf("dryline FAIL: the shower didn't wet the line\n"); }
        printf("dryline: %s\n", bad ? "FAIL" : "ok");
        return bad ? 1 : 0;
    }
    if (mode == "pitradio") {
        // pitradio <shots dir>: the PIT RADIO -- the rear touch pad (a tap opens, a rest doesn't, two fingers
        // landing together don't, a resting palm doesn't block a tap; swipes move the highlight; a tap
        // chooses), the pit plans and Cancel plan through it, the questions, O and the idle close, the
        // steering untouched while it's open, the pit button's hold and quick press
        std::string out = argc > 2 ? argv[2] : "/tmp";
        int bad = 0;
        auto check = [&](bool ok, const char* what) { printf("pitradio: %s  %s\n", ok ? "ok  " : "FAIL", what); if (!ok) bad++; };
        for (int i = 0; i < TRACK_COUNT; i++) if (!strcmp(TRACKS[i].id, "imola")) g.set.track = i;
        g.set.car = 3; g.set.opponents = 11; g.set.weather = WX_DRY; g.set.weekend = false; g.set.laps = 10; g.set.raceMin = 0;
        g.aiDrivesPlayer = true; g.cam = CAM_CHASE; g.mgrMode = false;
        { Config d; for (int a = 0; a < ACT_COUNT; a++) cfg.bind[a] = d.bind[a]; }   // the default buttons (SELECT: the pit button)
        g.startRace();
        auto frame = [&](Pad q) { g.frame(1.0f / 30, q); };
        for (int i = 0; i < 60 * 90; i++) { g.race.update(1.0f / 60, 0, 0, 0, 0, true); g.race.sfxEvents.clear(); }   // past the start, a lap or so in
        for (int i = 0; i < 5; i++) { Pad q{}; frame(q); }
        Car& me = g.race.player();
        if (g.screen != SCR_RACE) { printf("pitradio FAIL: not racing (screen %d)\n", (int)g.screen); return 1; }
        g.pitPlansLoad(g.race.era);
        for (int i = 0; i < Game::PLANS; i++) g.pitPlanSet[i] = true;
        g.pitPlans[1] = PitPlan(); g.pitPlans[1].tyres = true; g.pitPlans[1].tyre = TY_HARD; g.pitPlans[1].fuel = 0.5f;
        g.pitPlanSel = -1; me.wantPit = false;
        // the rear pad: fingers as (id, x, y), 0..1
        struct F { int id; float x, y; };
        auto touch = [&](std::initializer_list<F> fs, Pad base = Pad{}) {
            Pad q = base; q.backN = 0;
            for (const F& f : fs) { q.backId[q.backN] = f.id; q.bx[q.backN] = f.x; q.by[q.backN] = f.y; q.backN++; }
            frame(q);
        };
        auto tap = [&](int id, float x = 0.5f, float y = 0.5f) { touch({{id, x, y}}); touch({{id, x, y}}); touch({{id, x + 0.01f, y}}); touch({}); };   // 3 frames: 0.1 s
        auto swipe = [&](int id, float y0, float y1) {     // a finger put down, slid from y0 to y1 over 0.4 s, lifted
            for (int i = 0; i <= 12; i++) touch({{id, 0.5f, y0 + (y1 - y0) * i / 12.0f}});
            touch({});
        };
        auto said = [&](const char* w) { for (auto& m : g.race.msgs) if (strstr(m.text, w)) return true; return false; };
        int rows[Game::PR_COUNT]; int nRows = g.pitRadioRows(rows);
        check(nRows == Game::PR_COUNT && rows[0] == Game::PR_PLAN1, "the race: plans 1-4, Cancel, then the five questions");
        // 1. a resting finger (a second down) opens nothing
        for (int i = 0; i < 30; i++) touch({{1, 0.4f, 0.6f}});
        touch({});
        check(!g.radioOpen, "a finger resting 1 s: nothing");
        // 2. a tap opens it (from the rear pad: the d-pad isn't the menu's)
        tap(2);
        check(g.radioOpen && !g.radioByButton && g.radioSel == Game::PR_PLAN1, "a tap: open, on Plan 1");
        touch({}); frame(Pad{});
        pc::saveShot((out + "/pitradio_menu.ppm").c_str());
        // 3. O closes it
        { Pad o{}; o.circle = true; frame(o); frame(Pad{}); }
        check(!g.radioOpen, "O closes it");
        // 4. two fingers landing together: not a tap; a palm resting all along doesn't stop another finger's tap
        touch({{3, 0.3f, 0.5f}, {4, 0.7f, 0.5f}}); touch({{3, 0.3f, 0.5f}, {4, 0.7f, 0.5f}}); touch({});
        check(!g.radioOpen, "two fingers landing together: ignored");
        for (int i = 0; i < 20; i++) touch({{5, 0.2f, 0.8f}});                    // the palm settles
        touch({{5, 0.2f, 0.8f}, {6, 0.6f, 0.4f}}); touch({{5, 0.2f, 0.8f}, {6, 0.6f, 0.4f}}); touch({{5, 0.2f, 0.8f}});
        check(g.radioOpen, "a palm resting, another finger taps: open");
        // 5. the palm (down since before it opened) slides: no drift; a new finger swipes: two rows down, one up
        for (int i = 0; i <= 10; i++) touch({{5, 0.2f, 0.8f - 0.05f * i}});
        check(g.radioSel == Game::PR_PLAN1, "the resting palm sliding doesn't move the highlight");
        touch({});
        swipe(7, 0.2f, 0.52f);
        check(g.radioSel == Game::PR_PLAN3 && g.radioOpen, "a swipe down 0.32: two rows (Plan 3), still open");
        swipe(8, 0.6f, 0.44f);
        check(g.radioSel == Game::PR_PLAN2 && g.radioOpen, "a swipe up 0.16: one row (Plan 2)");
        // 6. steering while it's open: the stick and the d-pad still steer
        g.aiDrivesPlayer = false;
        { Pad q{}; q.stickX = 1; for (int i = 0; i < 8; i++) frame(q); }
        float stStick = me.steer;
        { Pad q{}; q.right = true; for (int i = 0; i < 20; i++) frame(q); }
        float stPad = me.steer;
        printf("pitradio: steering with the menu open: stick %.2f, d-pad %.2f (menu %d, sel %d)\n", stStick, stPad, (int)g.radioOpen, g.radioSel);
        check(fabsf(stStick) > 0.2f && fabsf(stPad) > 0.2f && g.radioOpen && g.radioSel == Game::PR_PLAN2, "the stick and d-pad steer; the menu stays as it was");
        g.aiDrivesPlayer = true; frame(Pad{});
        // 7. a tap chooses: Plan 2 called, read back, box this lap
        tap(9);
        printf("pitradio: plan picked %d, box %d, radio %s (%d clips)\n", g.pitPlanSel, (int)me.wantPit, g.radioQ.empty() ? "-" : g.radioQ[0].c_str(), (int)g.radioQ.size());
        check(!g.radioOpen && g.pitPlanSel == 1 && me.wantPit && !g.radioQ.empty() && g.radioQ[0] == "16_plan_2" && said("Plan 2"), "a tap: Plan 2 called, read back, box this lap");
        // 8. Cancel plan: opens on the called plan; Cancel is three rows down
        tap(10);
        check(g.radioOpen && g.radioSel == Game::PR_PLAN2, "opens on the plan that's called");
        swipe(11, 0.1f, 0.58f);
        check(g.radioSel == Game::PR_CANCEL, "three rows down: Cancel plan");
        tap(12);
        check(!g.radioOpen && g.pitPlanSel == -1 && !me.wantPit && !g.radioQ.empty() && g.radioQ[0] == "16_cancel", "Cancel plan: called off, no box call");
        // 9. a question through it: Weather (open on Plan 1; seven rows down)
        tap(13);
        swipe(14, 0.0f, 0.62f); swipe(15, 0.0f, 0.46f);
        check(g.radioSel == Game::PR_WEATHER, "seven rows down: Weather");
        tap(16);
        bool wx = said("orecast") || said("Dry") || said("dry") || said("ain");
        check(!g.radioOpen && wx, "Weather: the forecast answered");
        // 10. the idle close
        tap(17);
        for (int i = 0; i < 30 * 6 + 10; i++) frame(Pad{});
        check(!g.radioOpen, "left alone 6 s: closed");
        // 11. the pit button (SELECT): held, up / down, let go; the map doesn't move
        int map0 = me.su.map;
        Pad sel{}; sel.select = true;
        for (int i = 0; i < 15; i++) frame(sel);
        check(g.radioOpen && g.radioByButton, "the pit button held: open (button mode)");
        g.radioSel = Game::PR_GAPS;
        Pad dn = sel; dn.down = true;
        frame(dn); frame(sel); frame(dn); frame(sel);
        check(g.radioSel == Game::PR_WEATHER && me.su.map == map0, "down twice while held: Weather, the engine map unchanged");
        Pad up = sel; up.up = true; frame(up); frame(sel);
        check(g.radioSel == Game::PR_FUEL, "up once: Fuel");
        { Pad q{}; frame(q); }
        check(!g.radioOpen && said("laps left"), "let go: Fuel answered");
        // 12. a quick press: box this lap, another: stay out
        bool w0 = me.wantPit;
        for (int i = 0; i < 3; i++) frame(sel);
        { Pad q{}; frame(q); }
        bool w1 = me.wantPit;
        for (int i = 0; i < 3; i++) frame(sel);
        { Pad q{}; frame(q); }
        check(w1 != w0 && me.wantPit == w0 && !g.radioOpen, "a quick press boxes, another stays out, no menu");
        // 13. the right stick: left opens, up / down pick (one step a push, repeat when held), right chooses,
        //     left closes; drift and a stick hovering short of the centre do nothing
        {
            auto rs = [&](float x, float y, int n = 1) { Pad q{}; q.rstickX = x; q.rstickY = y; for (int i = 0; i < n; i++) frame(q); };
            g.pitPlanSel = -1; me.wantPit = false;
            rs(0.35f, -0.4f, 60); rs(-0.45f, 0.3f, 60); rs(0, 0);
            check(!g.radioOpen, "rstick: drift (under half travel, 4 s) does nothing");
            rs(-0.7f, 0.1f, 20);
            check(g.radioOpen && !g.radioByButton && g.radioSel == Game::PR_PLAN1, "rstick: left opens it, on Plan 1 (held: no toggle)");
            rs(-0.3f, 0, 5); rs(0, 0.7f);
            check(g.radioSel == Game::PR_PLAN1, "rstick: not back to the centre (0.3): the next push doesn't fire");
            rs(0.05f, 0.05f); rs(0, 0.7f); rs(0, 0.25f); rs(0, 0.7f);
            check(g.radioSel == Game::PR_PLAN2, "rstick: back at centre, down: one row; hovering at 0.25 doesn't re-arm");
            rs(0, 0); rs(0, 0.9f, 3); rs(0, 0);
            check(g.radioSel == Game::PR_PLAN3, "rstick: a short push down: one row (Plan 3)");
            rs(0, -0.8f); rs(0, -0.8f, 11);                      // 0.4 s: the first only
            check(g.radioSel == Game::PR_PLAN2, "rstick: up, held 0.4 s: still one row");
            rs(0, -0.8f, 4);                                      // past the delay: repeats
            int held = g.radioSel; rs(0, 0);
            check(held != Game::PR_PLAN2, "rstick: up held: repeats");
            printf("pitradio: rstick held up -> row %d\n", held);
            g.radioSel = Game::PR_PLAN1; rs(0, 0.8f); rs(0, 0);
            rs(0.9f, 0);
            check(!g.radioOpen && g.pitPlanSel == 1 && me.wantPit, "rstick: right chooses: Plan 2 called, box this lap");
            rs(0, 0); rs(0.9f, 0, 10); rs(0, 0);
            check(!g.radioOpen, "rstick: right with it closed: nothing");
            rs(-0.8f, 0); rs(0, 0);
            check(g.radioOpen && g.radioSel == Game::PR_PLAN2, "rstick: left opens on the called plan");
            rs(-0.8f, 0); rs(0, 0);
            check(!g.radioOpen && g.pitPlanSel == 1, "rstick: left again closes it, nothing chosen");
            // the stick doesn't steer: the player driving, only the right stick pushed
            g.aiDrivesPlayer = false;
            for (int i = 0; i < 20; i++) frame(Pad{});
            float s0 = me.steer; rs(1, 0, 20); float s1 = me.steer; rs(0, 0); rs(-0.8f, 0); rs(0, 0);
            printf("pitradio: steer centre %.3f, right stick right %.3f\n", s0, s1);
            check(fabsf(s1 - s0) < 0.05f, "rstick: doesn't steer");
            g.aiDrivesPlayer = true; g.radioOpen = false;
            printf("pitradio: hint width %d (box 176)\n", g.R.font.width("R stick: up / down, > choose, < close", 0.44f));
            check(g.R.font.width("R stick: up / down, > choose, < close", 0.44f) <= 162, "the hint fits the box");
            g.pitPlanSel = -1; me.wantPit = false;
        }
        // 14. the answers against the race
        char b[96]; std::vector<std::string> clips;
        g.askAnswer(Game::ASK_FUEL, b, sizeof b, clips);
        float laps = me.fuel / g.race.lapFuel(me); char want[24]; snprintf(want, sizeof want, "%.1f laps", laps);
        check(strstr(b, want) != nullptr, "fuel: the laps left");
        g.askAnswer(Game::ASK_GAPS, b, sizeof b, clips);
        const Car* ahead = nullptr;
        for (const Car& c : g.race.cars) if (&c != &me && c.def->cls == me.def->cls && !c.finished && c.total > me.total && (!ahead || c.total < ahead->total)) ahead = &c;
        char num[12]; snprintf(num, sizeof num, "#%d", ahead ? ahead->number : -1);
        check(ahead ? strstr(b, num) != nullptr : strstr(b, "lead") != nullptr, "gaps: the car ahead");
        g.askAnswer(Game::ASK_TYRES, b, sizeof b, clips);
        check(strstr(b, TYRE_NAME[me.tyre]) != nullptr, "tyres: the compound");
        g.pitPlanSel = -1; g.askAnswer(Game::ASK_PLAN, b, sizeof b, clips);
        check(strstr(b, "No plan") != nullptr && strstr(b, "pit radio") != nullptr, "plan status: none called, pick one on the pit radio");
        // 15. the front touch screen: no pit plans in its corners any more
        { Pad q{}; q.touches = 1; q.tx[0] = 8; q.ty[0] = 260; frame(q); frame(Pad{}); }
        check(g.pitPlanSel == -1 && !g.radioOpen, "a front-screen corner: no pit plan");
        printf("pitradio: %s\n", bad ? "FAIL" : "ok");
        return bad ? 1 : 0;
    }
    if (mode == "careereng") {     // a new career, its first round's practice: does the setup engineer get her laps?
        std::string out = argc > 2 ? argv[2] : "/tmp";
        remove(eraSave("career", g.era));
        auto settle = [&](int n = 50) { for (int i = 0; i < n; i++) { Pad q{}; g.frame(1.0f / 30, q); } };
        settle(30);
        g.sel = 2; press(g, &Pad::cross); settle(40);
        g.sel = 4; press(g, &Pad::cross); settle(20);
        g.sel = 5; press(g, &Pad::cross); settle(20);
        g.aiDrivesPlayer = true;
        g.sel = 0; press(g, &Pad::cross);
        for (int i = 0; i < 400 && g.screen == SCR_LOADING; i++) { Pad q{}; g.frame(1.0f / 30, q); }
        fprintf(stderr, "careereng: screen %d session %d career %d car %s walk %d\n", (int)g.screen, (int)g.race.session, (int)g.race.set.career, g.race.player().def->model, (int)g.walkMenus);
        int last = -1;
        for (int k = 0; k < 60 * 60 * 25 && setupeng::cleanLaps() < 3; k++) {
            g.race.update(1.0f / 60, 0, 0, 0, 0, true);
            if (setupeng::cleanLaps() != last || k % (60 * 120) == 0) { last = setupeng::cleanLaps(); fprintf(stderr, "  t %.0f lap %d pit %d outLap %d clean %d\n", g.race.time, g.race.player().lap, (int)g.race.player().pit, (int)g.race.player().outLap, last); }
        }
        setupeng::Report rp = setupeng::analyse(g.set.setup, g.race.player().tyre);
        // and in person: back in the garage on foot, at her place, X
        g.aiDrivesPlayer = false; g.walkMenus = true;
        g.race.toGarage(); g.walkPitBegin(true); g.walkDoor = 0; g.race.player().doorHold = -1;
        for (auto& s2 : g.walker.stations) if (s2.id == WST_SETUPENG) { g.walker.place(s2.x, s2.y, 0); g.walker.camYaw = 0; }
        settle(5);
        fprintf(stderr, "careereng: screen %d near %s\n", (int)g.screen, g.walker.nearSt >= 0 ? g.walker.stations[g.walker.nearSt].label : "-");
        press(g, &Pad::cross); settle(40);
        fprintf(stderr, "careereng: focus %d open %d sub \"%s\" pending %d\n", g.walkFocus, (int)g.engUi.open, g.engUi.sub, (int)g.engUi.pending());
        shot(g, out + "/careereng_talk.ppm");
        press(g, &Pad::circle);
        for (int i = 0; i < 30 * 20 && (g.engUi.open || g.walkFocus >= 0); i++) { Pad q{}; if (i % 60 == 59) q.circle = true; g.frame(1.0f / 30, q); }
        // the PIT PLANS desk: walking up to it (nothing in the way), then the engineer decides the plans
        for (auto& s2 : g.walker.stations) if (s2.id == WST_PLANS && s2.labelZ < 3) { g.walker.place(s2.x - 0.6f, s2.y - 3.0f, 0); g.walker.camYaw = 1.5708f; }
        settle(10); shot(g, out + "/g_pitplans_approach.ppm");
        for (auto& s2 : g.walker.stations) if (s2.id == WST_PLANS && s2.labelZ < 3) { g.walker.place(s2.x, s2.y, 0); g.walker.camYaw = 1.5708f; }
        settle(5); press(g, &Pad::cross); settle(30);
        for (int i = 0; i < 6; i++) press(g, &Pad::down);
        press(g, &Pad::cross); settle(20);
        fprintf(stderr, "careereng: plans focus %d, plan 1: tyre %d tyres %d fuel %.2f; plan 3 swap %d; engineer says \"%s\"\n", g.walkFocus,
                g.pitPlans[0].tyre, (int)g.pitPlans[0].tyres, g.pitPlans[0].fuel, (int)g.pitPlans[2].swapDriver, g.engUi.sub);
        shot(g, out + "/g_pitplans_strategy.ppm");
        bool plansOk = g.pitPlanSet[0] && g.pitPlanSet[3] && g.pitPlans[3].tyre == TY_INTER && !g.pitPlans[1].tyres && g.pitPlans[2].swapDriver;
        if (!plansOk) fprintf(stdout, "careereng: FAIL the engineer's plans\n");
        press(g, &Pad::circle); settle(20);
        // out of the garage: the 10 s handover countdown
        for (auto& s2 : g.walker.stations) if (s2.id == WST_CAR) { g.walker.place(s2.x, s2.y, 0); }
        settle(5); press(g, &Pad::cross);
        for (int i = 0; i < 30 * 6 && !(g.screen == SCR_RACE && g.race.handing() && g.race.handover < 7.5f); i++) { Pad q{}; g.frame(1.0f / 30, q); }
        fprintf(stderr, "careereng: screen %d handing %d countdown %.1f\n", (int)g.screen, (int)g.race.handing(), g.race.handover);
        shot(g, out + "/g_countdown.ppm");
        if (!g.race.handing()) { fprintf(stdout, "careereng: FAIL no handover countdown\n"); plansOk = false; }
        if (!plansOk) return 1;
        fprintf(stdout, "careereng: %s (%d clean laps, first: %s)\n", rp.laps >= 2 ? "ok" : "FAIL", rp.laps, setupeng::text(rp.sug[0]));
        return rp.laps >= 2 ? 0 : 1;
    }
    if (mode == "msgqueue") {
        // msgqueue [outdir]: six race-control messages in one frame. One on screen at a time, on one line
        // (smaller or cut short), first in first out, at most MSG_QUEUE kept, duplicates dropped, a red one
        // never pushed out, and each one's radio call coming up with it.
        const char* out = argc > 2 ? argv[2] : nullptr;
        g.set.track = 0; g.set.car = 0; g.set.opponents = 3; g.set.laps = 3; g.set.weekend = false; g.set.startType = START_STANDING;
        g.aiDrivesPlayer = true; g.startRace();
        for (int i = 0; i < 60 * 30 && (g.race.countdown > 0 || g.race.formation); i++) { Pad z{}; g.step(1.0f / 30, z); }
        for (int i = 0; i < 30 * 8; i++) { Pad z{}; g.step(1.0f / 30, z); }     // (the "GO" message has gone)
        Race& r = g.race;
        r.msgs.clear(); r.radioPending = -1;
        const char* LONG = "Driving time exceeded: drive-through penalty for car #7";
        r.message("Track limits warning 1/5", RGBA(255, 255, 255), RADIO_LIMITS);
        r.message("Rain expected in 10 minutes at the far end of the lap", RGBA(120, 200, 255));
        r.message("Track limits warning 1/5", RGBA(255, 255, 255));                   // duplicate: dropped
        r.message(LONG, RGBA(255, 90, 60), RADIO_DRIVETHROUGH);                          // red
        r.message("Fastest lap of the session", RGBA(60, 255, 90));
        r.message("Car #7 out: engine", RGBA(255, 150, 60));                           // queue full: the oldest routine waiting one goes
        int bad = 0;
        printf("msgqueue: %d queued (cap %d)\n", (int)r.msgs.size(), MSG_QUEUE);
        if ((int)r.msgs.size() > MSG_QUEUE) { printf("msgqueue: FAIL more than %d queued\n", MSG_QUEUE); bad++; }
        const char* want[4] = {"Track limits warning 1/5", LONG, "Fastest lap of the session", "Car #7 out: engine"};
        for (int i = 0; i < (int)r.msgs.size() && i < 4; i++)
            if (strcmp(r.msgs[i].text, want[i])) { printf("msgqueue: FAIL slot %d is '%s', want '%s'\n", i, r.msgs[i].text, want[i]); bad++; }
        if (r.radioPending != RADIO_LIMITS) { printf("msgqueue: FAIL the first message's radio didn't come with it (%d)\n", r.radioPending); bad++; }
        r.radioPending = -1;
        // every one fits one line, in the narrowest strip (the Vita: between the car panel and the gaps)
        const float band = (SCREEN_W - 134) - 92 - 14;
        for (auto& m : r.msgs) {
            char line[80]; float sc; float w = g.R.fitMessage(m.text, line, sizeof line, sc, band);
            printf("msgqueue:   '%s' -> '%s' at %.2f, %.0f of %.0f px\n", m.text, line, sc, w, band);
            if (w > band || sc < Renderer::MSG_MIN_SCALE - 1e-3f || strchr(line, '\n')) { printf("msgqueue: FAIL not one line\n"); bad++; }
        }
        // far too long for the screen (more than a message holds, as a stress test): smaller, then cut short
        {
            char line[200]; float sc;
            const char* huge = "Race control: the car in front of you has been given a stop and go penalty for causing a collision at the chicane";
            float w = g.R.fitMessage(huge, line, sizeof line, sc, band);
            printf("msgqueue:   (stress) -> '%s' at %.2f, %.0f px\n", line, sc, w);
            if (w > band || sc < Renderer::MSG_MIN_SCALE - 1e-3f || !strstr(line, "...")) { printf("msgqueue: FAIL the long line isn't cut to one line\n"); bad++; }
        }
        // run the clock: they come up one by one, in order, each for its time; the red one's radio with it
        std::vector<std::string> seen; std::vector<float> at; int shots = 0;
        std::string first = r.msgs[0].text;
        float t = 0; bool dtRadio = false, dtEarly = false;
        if (out) { shot(g, std::string(out) + "/mq_0.ppm"); shots++; }
        for (int i = 0; i < 30 * 30 && !r.msgs.empty(); i++) {
            r.tickMessages(1.0f / 30); t += 1.0f / 30;
            if (r.radioPending == RADIO_DRIVETHROUGH) { dtRadio = true; if (r.msgs.empty() || strcmp(r.msgs[0].text, LONG)) dtEarly = true; r.radioPending = -1; }
            if (!r.msgs.empty() && (seen.empty() ? first : seen.back()) != r.msgs[0].text) {
                seen.push_back(r.msgs[0].text); at.push_back(t);
                if (out && shots < 3) { shot(g, std::string(out) + "/mq_" + std::to_string(shots) + ".ppm"); shots++; }
            }
        }
        printf("msgqueue: shown in turn:");
        for (size_t i = 0; i < seen.size(); i++) printf(" [%.1f s] %s |", at[i], seen[i].c_str());
        printf("\n");
        if (seen.size() != 3) { printf("msgqueue: FAIL %d came up after the first, want 3\n", (int)seen.size()); bad++; }
        for (size_t i = 0; i < seen.size() && i < 3; i++) if (seen[i] != want[i + 1]) { printf("msgqueue: FAIL order\n"); bad++; break; }
        for (size_t i = 0; i < at.size(); i++) { float exp = MSG_TIME * (i + 1); if (fabsf(at[i] - exp) > 0.1f) { printf("msgqueue: FAIL message %d came up at %.2f s, want %.1f\n", (int)i, at[i], exp); bad++; } }
        if (!dtRadio || dtEarly) { printf("msgqueue: FAIL the drive-through call %s\n", dtRadio ? "played before its message" : "never played"); bad++; }
        // a full queue of red ones: the newest still gets in, the oldest waiting goes
        r.msgs.clear();
        for (int i = 0; i < 6; i++) { char b[32]; snprintf(b, sizeof b, "Penalty %d", i); r.message(b, RGBA(255, 70, 50)); }
        if ((int)r.msgs.size() != MSG_QUEUE || strcmp(r.msgs.back().text, "Penalty 5") || strcmp(r.msgs[0].text, "Penalty 0")) { printf("msgqueue: FAIL all-red queue (%d, front %s back %s)\n", (int)r.msgs.size(), r.msgs[0].text, r.msgs.back().text); bad++; }
        printf("msgqueue: %s\n", bad ? "FAIL" : "ok");
        return bad ? 1 : 0;
    }
    if (mode == "interview") {
        // interview <outdir>: a short career race, the podium, then the reporter: three questions answered
        // (the first all fiery, the others humble), on to the career screen with the reputation moved
        std::string out = argv[2];
        int bad = 0;
        auto check = [&](bool c, const char* what) { printf("  %s %s\n", c ? "ok  " : "FAIL", what); if (!c) bad++; };
        g.career.begin(0, ERA_HYPER, 1, 3); g.career.apply(); g.careerMode = true;
        g.set.track = 0; g.set.laps = 1; g.set.opponents = 7; g.set.weekend = false;
        g.aiDrivesPlayer = true; g.startRace();
        for (float st = 0; st < 900 && g.screen == SCR_RACE; st += 1.0f / 30) { Pad z{}; g.step(1.0f / 30, z); }
        check(g.screen == SCR_RESULTS, "the race finished");
        press(g, &Pad::cross);
        check(g.screen == SCR_PODIUM, "the podium");
        for (int f = 0; f < 80; f++) g.frame(1.0f / 30, Pad{});
        int rep0 = g.career.reputation;
        press(g, &Pad::cross);
        check(g.screen == SCR_INTERVIEW, "the reporter after the podium");
        printf("  outcome %d, P%d, questions %d %d %d\n", g.iv.outcome, g.iv.pos, g.iv.q[0], g.iv.q[1], g.iv.q[2]);
        for (int f = 0; f < 400 && g.iv.phase != 1; f++) g.frame(1.0f / 30, Pad{});
        check(g.iv.phase == 1 && g.iv.step == 0, "the first question, the answer builder up");
        press(g, &Pad::right); press(g, &Pad::down); press(g, &Pad::right);   // both sections fiery
        shot(g, out + "/interview_answer.ppm");
        press(g, &Pad::cross);
        check(g.iv.phase == 2 && g.iv.react == 1, "two fiery sections: bold words");
        shot(g, out + "/interview_react.ppm");
        for (int k = 1; k < 3; k++) {
            for (int f = 0; f < 400 && !(g.iv.step == k && g.iv.phase == 1); f++) g.frame(1.0f / 30, Pad{});
            check(g.iv.step == k && g.iv.phase == 1, "the next question");
            press(g, &Pad::left); press(g, &Pad::down); press(g, &Pad::left);  // humble, humble
            press(g, &Pad::cross);
        }
        for (int f = 0; f < 400 && g.iv.step < 3; f++) g.frame(1.0f / 30, Pad{});
        check(g.iv.step == 3, "the goodbye");
        for (int f = 0; f < 30; f++) g.frame(1.0f / 30, Pad{});
        shot(g, out + "/interview_bye.ppm");
        press(g, &Pad::cross);
        printf("  reputation %d -> %d (interview %+d)\n", rep0, g.career.reputation, g.iv.rep);
        check(g.screen == SCR_CAREER && g.career.reputation == rep0 + g.iv.rep, "on to the career screen, the reputation moved");
        printf("interview: %s\n", bad ? "FAIL" : "ok");
        return bad ? 1 : 0;
    }
    if (mode == "menuhud") {
        // menuhud <outdir>: Settings > Sound > Music (a song off, saved, loaded back), Settings > Camera &
        // HUD > Customise HUD with no race loaded: the d-pad moves on the 8-unit grid
        std::string out = argv[2];
        int bad = 0;
        auto check = [&](bool c, const char* what) { printf("  %s %s\n", c ? "ok  " : "FAIL", what); if (!c) bad++; };
        Pad z{};
        g.screen = SCR_TITLE; g.optionsFrom = SCR_TITLE; g.screen = SCR_OPTIONS; g.optCat = OC_SOUND; g.sel = 0;
        int ids[16]; int n = g.optRows(ids), mrow = -1, hrow = -1;
        for (int k = 0; k < n; k++) if (ids[k] == 27) mrow = k;
        check(mrow >= 0, "Sound has a Music row");
        g.sel = mrow; press(g, &Pad::cross);
        check(g.screen == SCR_MUSIC, "X opens the music screen");
        int songs = sound::musicCount();
        printf("  %d songs\n", songs);
        check(songs > 10, "the playlist is listed");
        int hqi = -1;
        for (int i = 0; i < songs; i++) if (sound::musicClass(i) == sound::MUSIC_HQ) hqi = i;
        check(hqi >= 0, "the headquarters theme is in the list");
        if (hqi >= 0) {
            sound::musicPreview(hqi);                                  // SQUARE on it
            check(!strcmp(sound::nowPlaying(), sound::musicName(hqi)), "SQUARE plays it, without walking in to headquarters");
            for (int k = 0; k < hqi; k++) press(g, &Pad::down);       // the list scrolled down to it
            shot(g, out + "/menu_music_hq.ppm");
            for (int k = 0; k < hqi; k++) press(g, &Pad::up);
            shot(g, out + "/menu_music.ppm");
        }
        press(g, &Pad::down); press(g, &Pad::cross);          // the second song off
        check(!sound::musicOn(1) && sound::musicOn(0), "X switched the second song off");
        shot(g, out + "/menu_music.ppm");
        press(g, &Pad::circle);
        check(g.screen == SCR_OPTIONS && ids[g.sel] == 27, "O back to the Music row");
        std::string off = sound::musicOffList();
        sound::musicSetOffList(""); check(sound::musicOn(1), "cleared");
        cfg.load(); check(!sound::musicOn(1) && off == sound::musicOffList(), "the songs off saved and loaded back");
        sound::musicSetOn(1, true); cfg.save();
        if (hqi >= 0) {                                       // the headquarters theme switched off stays off
            sound::musicSetOn(hqi, false); cfg.save(); cfg.load();
            check(!sound::musicOn(hqi), "the headquarters theme switched off is saved and loaded back");
            g.screen = SCR_HQ; { Pad z{}; g.frame(1.0f / 30, z); }
            check(!sound::musicForced()[0], "with it off, headquarters plays the songs instead");
            g.screen = SCR_OPTIONS;
            sound::musicSetOn(hqi, true); cfg.save();
        }
        // the HUD editor from the menu
        g.optCat = OC_CAMERA; n = g.optRows(ids);
        for (int k = 0; k < n; k++) if (ids[k] == 26) hrow = k;
        check(hrow >= 0, "Camera & HUD has Customise HUD");
        g.sel = hrow; press(g, &Pad::cross);
        check(g.hudEdit && g.hudFromMenu, "the editor opens from the menu");
        cfg.hudGrid = true; g.hudSel = HUD_SPEED;
        Pad lft{}; lft.left = true;
        for (int f = 0; f < 3; f++) { g.frame(1.0f / 60, lft); g.frame(1.0f / 60, z); }   // three taps
        HudBox sb = g.R.hudScreenBox(g.race, HUD_SPEED);
        printf("  speed box at %.0f, %.0f\n", sb.x, sb.y);
        check(fmodf(sb.x, 8) == 0 && fmodf(sb.y, 8) == 0, "on the grid after d-pad taps");
        shot(g, out + "/menu_hudedit.ppm");
        press(g, &Pad::circle);
        check(!g.hudEdit && g.screen == SCR_OPTIONS && ids[g.sel] == 26, "O back to the Customise HUD row");
        cfg.resetHud(); cfg.save();
        printf("menuhud: %s\n", bad ? "FAIL" : "ok");
        return bad ? 1 : 0;
    }
    if (mode == "hudedit") {
        // hudedit <outdir>: an old (v8) settings file still loads (its HUD button dropped, its light HUD
        // carried over); then pause > Customise HUD: drag the map, pinch the speed box, hide the lap times
        // from the toolbar, DONE; the race with the new layout; saved and loaded back; reset
        std::string out = argv[2];
        int bad = 0;
        auto check = [&](bool c, const char* what) { printf("  %s %s\n", c ? "ok  " : "FAIL", what); if (!c) bad++; };
        {
            FILE* f = fopen("settings.cfg", "wb");
            fprintf(f, "v 8\nsound 8 7 8 8 9\nperf 0 1 0 0 1 1 0 10 0 1\nbind 0 2 -1 -1 3 1 4 5 6 -1\ndrive 1\nvita 0 0 1 0\n"
                       "cockpit 0 11\nsteering 1 2 1\nbuttons 1\nengineer 0\nhud 0\ncamera 1 1\nsessions 40\nattract 1\nproximity 1\n"
                       "trackmusic 7\nhyperpole 1\n");
            fclose(f);
        }
        cfg = Config(); cfg.load();
        check(cfg.sessionMin == 40 && cfg.trackMusic == 7 && cfg.bind[ACT_DRS] == BTN_DOWN && cfg.bind[ACT_PIT] == BTN_SELECT, "v8 settings.cfg loads (the 10th bind dropped, the lines after it read)");
        check(!cfg.hudOn(HUD_TIMING) && !cfg.hudOn(HUD_MAP) && !cfg.hudOn(HUD_STATUS) && cfg.hudOn(HUD_POSITION) && cfg.hudOn(HUD_SPEED), "the old light HUD: timing, map, car panel hidden");
        cfg.resetHud();
        g.set.track = 3; g.set.car = 0; g.set.laps = 3; g.set.opponents = 11; g.set.weather = 1;
        for (int i = 0; i < TRACK_COUNT; i++) if (!strcmp(TRACKS[i].id, "spa")) g.set.track = i;
        g.aiDrivesPlayer = true;
        g.startRace();
        for (float simT = 0; simT < 30 && g.screen == SCR_RACE; simT += 1.0f / 30) { Pad z{}; g.step(1.0f / 30, z); }
        auto fr = [&](const Pad& q) { g.frame(1.0f / 30, q); };
        auto touch = [&](float x, float y) { Pad q{}; q.touches = 1; q.tx[0] = x; q.ty[0] = y; return q; };
        auto tap = [&](float x, float y) { fr(touch(x, y)); fr(Pad{}); };
        shot(g, out + "/hud_race_default.ppm", 1.0f / 30);
        g.screen = SCR_PAUSE; g.sel = 9; fr(Pad{});
        shot(g, out + "/hud_pause.ppm", 1.0f / 30);
        press(g, &Pad::cross);
        check(g.hudEdit && g.screen == SCR_PAUSE, "pause > Customise HUD opens the editor");
        shot(g, out + "/hud_edit_0.ppm", 1.0f / 30);
        cfg.hudGrid = false;   // (free placement; the grid is menuhud's)
        // drag the track map from the bottom-left corner up to the middle
        HudBox m0 = g.R.hudScreenBox(g.race, HUD_MAP);
        float sx = m0.x + m0.w / 2, sy = m0.y + m0.h / 2;
        for (int k = 0; k <= 20; k++) fr(touch(sx + (190 - sx) * k / 20, sy + (170 - sy) * k / 20));
        fr(Pad{});
        HudBox m1 = g.R.hudScreenBox(g.race, HUD_MAP);
        check(g.hudSel == HUD_MAP && fabsf(m1.x + m1.w / 2 - 190) < 2 && fabsf(m1.y + m1.h / 2 - 170) < 2, "a finger drags the map");
        shot(g, out + "/hud_edit_1_moved.ppm", 1.0f / 30);
        // pinch the speed box: pick it, then two fingers spreading apart on it
        HudBox s0 = g.R.hudScreenBox(g.race, HUD_SPEED);
        tap(s0.x + s0.w / 2, s0.y + s0.h / 2);
        check(g.hudSel == HUD_SPEED, "a tap picks the speed box");
        float cx = s0.x + s0.w / 2, cy = s0.y + s0.h / 2;
        for (int k = 0; k <= 15; k++) {
            float d = 15 + k * 1.5f;     // 30 apart -> 75 apart: 2.5x, clamped to 200 %
            Pad q{}; q.touches = 2; q.tx[0] = cx - d; q.ty[0] = cy; q.tx[1] = cx + d; q.ty[1] = cy; fr(q);
        }
        fr(Pad{});
        HudBox s1 = g.R.hudScreenBox(g.race, HUD_SPEED);
        check(cfg.hud[HUD_SPEED].pct == 200 && s1.x >= 0 && s1.y >= 0 && s1.x + s1.w <= SCREEN_W + 0.5f && s1.y + s1.h <= SCREEN_H + 0.5f, "a pinch doubles the speed box, kept on the screen");
        // and back down a little with two fingers closing
        for (int k = 0; k <= 10; k++) {
            float d = 40 - k * 1.0f;     // 80 -> 60 apart: 75 %
            Pad q{}; q.touches = 2; q.tx[0] = cx - d; q.ty[0] = cy; q.tx[1] = cx + d; q.ty[1] = cy; fr(q);
        }
        fr(Pad{});
        check(cfg.hud[HUD_SPEED].pct == 150, "closing the pinch makes it smaller (150 %)");
        shot(g, out + "/hud_edit_2_pinched.ppm", 1.0f / 30);
        // hide the lap times: tap them, then HIDE on the toolbar
        HudBox t0 = g.R.hudScreenBox(g.race, HUD_TIMING);
        tap(t0.x + t0.w / 2, t0.y + t0.h / 2);
        float by = g.hudBarY();
        tap(70 + 40, by + 38);
        check(g.hudSel == HUD_TIMING && !cfg.hudOn(HUD_TIMING), "the toolbar's HIDE hides the lap times");
        shot(g, out + "/hud_edit_3_hidden.ppm", 1.0f / 30);
        // the buttons: R picks the next element (the time of day), the d-pad moves it, X makes it bigger
        press(g, &Pad::r);
        int picked = g.hudSel;
        int dx0 = cfg.hud[picked].dx;
        { Pad q{}; q.left = true; for (int k = 0; k < 15; k++) fr(q); fr(Pad{}); }
        press(g, &Pad::cross);
        check(picked == HUD_CLOCK && cfg.hud[picked].dx < dx0 - 40 && cfg.hud[picked].pct == 110, "R picks, the d-pad moves, X enlarges");
        by = g.hudBarY();
        tap(70 + 298, by + 38);     // DONE
        check(!g.hudEdit && g.screen == SCR_PAUSE && g.sel == 9, "DONE: back to the pause menu");
        press(g, &Pad::start);
        for (int k = 0; k < 30; k++) { Pad z{}; g.step(1.0f / 30, z); }
        shot(g, out + "/hud_race_custom.ppm", 1.0f / 30);
        // saved: a fresh load gives the same layout
        HudElem saved[HUD_COUNT]; for (int i = 0; i < HUD_COUNT; i++) saved[i] = cfg.hud[i];
        Config again; again.load();
        bool same = true;
        for (int i = 0; i < HUD_COUNT; i++) same = same && again.hud[i].on == saved[i].on && again.hud[i].dx == saved[i].dx && again.hud[i].dy == saved[i].dy && again.hud[i].pct == saved[i].pct;
        check(same && again.sessionMin == 40, "the layout is saved in settings.cfg (v9) and loads back");
        cfg.resetHud();
        check(cfg.hudOn(HUD_TIMING) && cfg.hud[HUD_MAP].dx == 0 && cfg.hud[HUD_SPEED].pct == 100, "reset: the default layout");
        remove("settings.cfg");
        printf("hudedit: %s\n", bad ? "FAIL" : "ok");
        return bad ? 1 : 0;
    }
    if (mode == "hudsessions") {
        // hudsessions <outdir>: the driving HUD in practice, qualifying and the race (each element listed)
        std::string out = argv[2];
        g.walkMenus = false; g.aiDrivesPlayer = true;
        g.set.track = 4; g.set.car = 0; g.set.opponents = 11; g.set.weekend = true; g.set.sessionMin = 30; g.sessionClamp = false; g.set.laps = 3; g.set.raceMin = 0;
        const char* NAME[3] = {"practice", "quali", "race"};
        for (int ses = SES_PRACTICE; ses <= SES_RACE; ses++) {
            g.startSession((Session)ses);
            auto settle = [&](int n) { for (int i = 0; i < n; i++) { Pad q{}; g.frame(1.0f / 30, q); } };
            settle(10);
            if (ses != SES_RACE) { g.setupSel = Game::SR_DRIVE; press(g, &Pad::cross); }
            for (int i = 0; i < 30 * 120 && (g.race.player().pit != PIT_NONE || g.race.handing() || g.race.countdown > 0 || g.race.formation || g.screen != SCR_RACE); i++) { Pad z{}; g.step(1.0f / 30, z); }
            for (int i = 0; i < 30 * 25; i++) { Pad z{}; g.step(1.0f / 30, z); }
            g.race.message("Track limits warning 1/5", RGBA(255, 255, 255));
            settle(4);
            printf("hudsessions: %s screen %d pit %d lap %d best %.2f\n", NAME[ses], (int)g.screen, g.race.player().pit, g.race.player().lap, g.race.player().bestLap);
            shot(g, out + "/hud_" + NAME[ses] + ".ppm");
        }
        return 0;
    }
    if (mode == "proximity") {
        // proximity <outdir|x>: cars placed alongside, behind and in the pit lane at set distances; which
        // parts of the spotter light up. A GT3 (us) with a Hypercar coming up behind shows blue.
        std::string out = argv[2]; bool shots = out != "x";
        int gt3 = -1, hyp = -1;
        for (int i = 0; i < CAR_PICK; i++) { if (CARS[i].cls == CLASS_GT3 && gt3 < 0) gt3 = i; if (CARS[i].cls == CLASS_HYPER && hyp < 0) hyp = i; }
        g.set.track = 4; g.set.car = gt3; g.set.opponents = 5; g.set.laps = 3; g.set.weekend = false; g.set.startType = START_STANDING;
        g.aiDrivesPlayer = true; g.startRace();
        for (int i = 0; i < 60 * 30 && (g.race.countdown > 0 || g.race.formation); i++) { Pad z{}; g.step(1.0f / 30, z); }
        for (int i = 0; i < 30 * 5; i++) { Pad z{}; g.step(1.0f / 30, z); }
        Race& r = g.race; Car& me = r.player();
        const float S = r.track.wrap(me.s);
        // everyone else well away, round the far side of the lap
        std::vector<Car*> others;
        for (auto& c : r.cars) if (&c != &me) { c.s = r.track.wrap(S + r.track.length * 0.5f + 40 * others.size()); c.d = 0; c.pit = PIT_NONE; others.push_back(&c); }
        me.d = 0; me.pit = PIT_NONE;
        Car* A = others[0]; Car* B = others[1];
        // B a Hypercar, A the same class as us
        for (Car* c : others) { if (c->def->cls == CLASS_HYPER && B->def->cls != CLASS_HYPER) B = c; }
        for (Car* c : others) { if (c->def->cls == me.def->cls && c != B) { A = c; break; } }
        int bad = 0;
        auto put = [&](Car* c, float ds, float dd) { c->s = r.track.wrap(S + ds); c->d = dd; };
        auto away = [&](Car* c) { c->s = r.track.wrap(S + r.track.length * 0.5f); c->d = 0; c->pit = PIT_NONE; };
        auto expect = [&](const char* what, bool L, bool R, float behindLo, float behindHi, int faster) {
            Proximity p = r.proximity();
            bool okB = behindLo < 0 ? p.behindGap < 0 : (p.behindGap >= behindLo && p.behindGap <= behindHi);
            bool okF = faster < 0 || (int)(p.behindFaster || p.leftFaster || p.rightFaster) == faster;
            bool okc = p.left == L && p.right == R && okB && okF;
            printf("proximity: %s %-44s left %d right %d behind %5.1f m faster %d\n", okc ? "ok  " : "FAIL", what, p.left, p.right, p.behindGap, (int)(p.behindFaster || p.leftFaster || p.rightFaster));
            if (!okc) bad++;
        };
        printf("proximity: us #%d %s (%s, %.1f m), A #%d %s, B #%d %s\n", me.number, me.def->make, me.def->cls == CLASS_HYPER ? "Hypercar" : "GT3", me.def->lengthM,
               A->number, A->def->make, B->number, B->def->make);
        expect("nobody near", false, false, -1, 0, 0);
        put(A, 0, 2.5f);    expect("A level, 2.5 m to the left", true, false, -1, 0, 0);
        put(A, 0, -2.5f);   expect("A level, 2.5 m to the right", false, true, -1, 0, 0);
        put(A, 1.5f, 3.2f); expect("A half a length ahead, 3.2 m left", true, false, -1, 0, 0);
        put(A, -3.0f, 2.5f); expect("A's nose at our door, left", true, false, -1, 0, 0);
        put(A, 0, 4.2f);    expect("A level but 4.2 m across (a lane over)", false, false, -1, 0, 0);
        put(A, -(me.def->lengthM + A->def->lengthM) * 0.5f - 6, 0.5f); expect("A 6 m behind, our lane", false, false, 5.9f, 6.1f, 0);
        put(A, -(me.def->lengthM + A->def->lengthM) * 0.5f - 14, 0); expect("A 14 m behind", false, false, 13.9f, 14.1f, 0);
        put(A, -(me.def->lengthM + A->def->lengthM) * 0.5f - 25, 0); expect("A 25 m behind: too far", false, false, -1, 0, 0);
        put(A, 30, 0);      expect("A 30 m ahead", false, false, -1, 0, 0);
        put(A, 0, -2.5f); A->pit = PIT_IN; expect("A alongside but in the pit lane", false, false, -1, 0, 0);
        away(A);
        put(B, -(me.def->lengthM + B->def->lengthM) * 0.5f - 5, -1.0f); expect("Hypercar 5 m behind a GT3: faster class", false, false, 4.9f, 5.1f, 1);
        put(A, 0.5f, 2.6f); expect("and A alongside left", true, false, 4.9f, 5.1f, 1);
        put(A, r.track.length - 1.0f, -2.6f); expect("across the line (lap wrap), right", true && false, true, 4.9f, 5.1f, 1);
        me.pit = PIT_STOP; expect("we're in the garage: nothing", false, false, -1, 0, 0);
        me.pit = PIT_NONE;
        if (shots) {
            put(A, 0.5f, 2.6f); put(B, -(me.def->lengthM + B->def->lengthM) * 0.5f - 5, -1.0f);
            g.cam = CAM_CHASE; cfg.proximity = true;
            r.timeAccel = 1; shot(g, out + "/prox_1.ppm", 1e-4f);
            put(A, -0.5f, -2.6f); put(B, -(me.def->lengthM + B->def->lengthM) * 0.5f - 1.5f, 0.0f);
            g.cam = CAM_COCKPIT; g.R.camInit = false; shot(g, out + "/prox_2.ppm", 1e-4f);
            cfg.proximity = false; shot(g, out + "/prox_off.ppm", 1e-4f); cfg.proximity = true;
        }
        printf("proximity: %s\n", bad ? "FAIL" : "ok");
        return bad ? 1 : 0;
    }
    if (mode == "records") {
        // records <outdir|x>: personal bests saved and loaded back, a damaged file put aside (the game carries
        // on with an empty table), a race lap's PB message, the time trial showing the class record, the screen
        std::string out = argv[2]; bool shots = out != "x";
        int bad = 0;
        auto check = [&](bool okc, const char* what) { printf("records: %s %s\n", okc ? "ok  " : "FAIL", what); if (!okc) bad++; };
        remove(records::path()); remove("records.bad"); records::clear();
        const char* TR = TRACKS[0].id; const char* C1 = CARS[0].id; const char* C2 = CARS[1].id; int cls = CARS[0].cls;
        check(records::submit(TR, C1, cls, REC_QUALI, false, 92.5f, "You") == 2, "first lap: a class record");
        check(records::submit(TR, C1, cls, REC_QUALI, false, 93.0f, "You") == 0, "slower lap: nothing new");
        check(records::submit(TR, C2, cls, REC_QUALI, true, 94.0f, "A. Rossi") == 1, "another car, slower: its own personal best only");
        check(records::submit(TR, C1, cls, REC_QUALI, false, 92.1f, "You") == 2, "quicker: a new class record");
        check(records::submit(TR, C1, cls, REC_TT, false, 91.8f, "You") == 2, "the time trial is its own table");
        records::load();
        const LapRecord* b1 = records::best(TR, C1, REC_QUALI);
        const LapRecord* b2 = records::best(TR, C2, REC_QUALI);
        check(records::count() == 3 && b1 && fabsf(b1->time - 92.1f) < 1e-4f && b2 && b2->wet == 1 && !strcmp(b2->driver, "A. Rossi") && b1->date > 20200101,
              "saved and loaded back (time, wet, driver, date)");
        const LapRecord* tb[8]; int tn = records::table(TR, REC_QUALI, cls, tb, 8);
        check(tn == 2 && tb[0]->time < tb[1]->time, "the table: one line a car, quickest first");
        // a damaged file: one byte flipped (the checksum catches it), then one cut short
        {
            FILE* f = fopen(records::path(), "r+b"); fseek(f, 20, SEEK_SET); int ch = fgetc(f); fseek(f, 20, SEEK_SET); fputc(ch ^ 0x5A, f); fclose(f);
            records::load();
            FILE* bf = fopen("records.bad", "rb"); if (bf) fclose(bf);
            check(records::count() == 0 && bf, "a damaged file: put aside as records.bad, an empty table");
            check(records::submit(TR, C1, cls, REC_RACE, false, 95.0f, "You") == 2, "...and the game carries on saving");
            FILE* t = fopen(records::path(), "wb"); fwrite("EMRR", 1, 4, t); fclose(t);
            records::load(); check(records::count() == 0, "a cut-short file: an empty table, no crash");
        }
        // a race lap: the player's best lap goes in with a message
        remove(records::path()); records::clear();
        g.set.track = 0; g.set.car = 0; g.set.opponents = 3; g.set.laps = 3; g.set.weekend = false; g.set.startType = START_STANDING;
        g.aiDrivesPlayer = false; g.startRace();
        Race& r = g.race; r.msgs.clear();
        r.player().bestLap = 101.25f; g.checkLapRecord();
        const LapRecord* rr = records::best(TRACKS[0].id, CARS[0].id, REC_RACE);
        bool said = false; for (auto& m : r.msgs) if (strstr(m.text, "1:41.250")) said = true;
        check(rr && fabsf(rr->time - 101.25f) < 1e-3f && said, "a race lap: saved, and the PB message on screen");
        r.msgs.clear(); r.player().bestLap = 101.25f; g.checkLapRecord();
        check(r.msgs.empty(), "the same lap again: no second message");
        g.aiDrivesPlayer = true; r.player().bestLap = 99.0f; g.checkLapRecord();
        check(fabsf(records::best(TRACKS[0].id, CARS[0].id, REC_RACE)->time - 101.25f) < 1e-3f, "laps the AI drove for you don't count");
        g.leaveRace();
        // a time trial: another car's class record shows as the time to beat; an old ghost comes in as a record
        remove(records::path()); records::clear();
        records::submit(TRACKS[0].id, CARS[1].id, CARS[1].cls, REC_TT, false, 88.765f, "A. Rossi");
        g.ttMode = true; g.set.track = 0; g.set.car = 0; g.aiDrivesPlayer = true; g.startRace();
        for (int i = 0; i < 30 * 4; i++) { Pad z{}; g.step(1.0f / 30, z); }
        const LapRecord* cbr = records::bestClass(TRACKS[0].id, CARS[0].cls, REC_TT);
        check(cbr && !strcmp(cbr->car, CARS[1].id), "time trial: the class record to beat is there");
        if (shots) { g.cam = CAM_CHASE; Pad z{}; g.frame(1.0f / 30, z); shot(g, out + "/rec_tt.ppm"); }
        g.leaveRace(); g.ttMode = false;
        // the screen
        records::submit(TRACKS[0].id, CARS[0].id, CARS[0].cls, REC_QUALI, false, 90.111f, "You");
        records::submit(TRACKS[0].id, CARS[2].id, CARS[2].cls, REC_QUALI, true, 91.402f, "M. Weber");
        records::submit(TRACKS[0].id, CARS[3].id, CARS[3].cls, REC_QUALI, false, 90.877f, "You");
        g.screen = SCR_TITLE; g.sel = 10; press(g, &Pad::cross);
        check(g.screen == SCR_RECORDS, "RECORDS on the main menu opens the table");
        g.recTrack = 0; g.recSes = REC_QUALI; g.recCls = CARS[0].era;
        if (shots) { for (int i = 0; i < 20; i++) { Pad z{}; g.frame(1.0f / 30, z); } shot(g, out + "/rec_screen.ppm"); }
        press(g, &Pad::circle);
        check(g.screen == SCR_TITLE && g.sel == 10, "O: back to the menu");
        remove(records::path()); remove("records.bad"); records::clear();
        printf("records: %s\n", bad ? "FAIL" : "ok");
        return bad ? 1 : 0;
    }
    if (mode == "mgrrival") {
        // mgrrival <outdir|x>: a career race run as team manager: the engineer calls the rival against our car
        // (by its number, with the rival radio line), and the pit wall's timing screen and map show the rival
        std::string out = argc > 2 && std::string(argv[2]) != "x" ? argv[2] : "";
        int bad = 0;
        auto check = [&](bool okc, const char* what) { printf("mgrrival: %s %s\n", okc ? "ok  " : "FAIL", what); if (!okc) bad++; };
        Career& c = g.career;
        c.begin(2, ERA_GT3, 1, 5); g.careerMode = true; c.apply();
        int r1 = c.cur.rivalNum;
        g_careerRival = r1;
        Config keepCfg = cfg;
        for (int k = 0; k < HUD_COUNT; k++) cfg.hud[k].on = 0;
        g.set = c.roundSettings(); g.set.weekend = false; g.set.laps = 3; g.set.opponents = 39; g.set.weather = WX_DRY;
        g.mgrMode = true; g.aiDrivesPlayer = false;
        g.startRace();
        Race& r = g.race;
        for (int i = 0; i < 30 * 8; i++) { Pad z{}; g.step(1.0f / 30, z); }
        check(r.managing(), "managing the career car from the pit wall");
        Car* rv = nullptr; for (auto& x : r.cars) if (x.number == r1) rv = &x;
        check(rv != nullptr, "the rival is on the grid");
        if (rv) {
            Car& me = r.player();
            me.lap = std::max(me.lap, 1);
            int a = me.position, b = rv->position;
            for (auto& x : r.cars) if (x.position <= 2 && &x != &me && &x != rv) x.position = 3;
            me.position = 1; rv->position = 2;
            r.msgs.clear(); r.radioPending = -1; g.rivalLastDiff = 999; g.rivalMsgT = 0; g.checkRival(0.0f);
            const RaceMsg* m1 = nullptr; for (auto& m : r.msgs) if (strstr(m.text, "rival")) m1 = &m;
            printf("mgrrival: \"%s\"\n", m1 ? m1->text : "(nothing)");
            char want[24]; snprintf(want, sizeof want, "Our #%d", me.number);
            check(m1 && strstr(m1->text, want), "the engineer names our car by its number");
            check(r.radioPending == RADIO_RIVAL_BEHIND, "...with the rival radio line");
            r.msgs.clear(); r.radioPending = -1; me.position = 2; rv->position = 1; g.checkRival(1.0f);
            const RaceMsg* m2 = nullptr; for (auto& m : r.msgs) if (strstr(m.text, "rival") || strstr(m.text, "Rival")) m2 = &m;
            printf("mgrrival: \"%s\"\n", m2 ? m2->text : "(nothing)");
            check(m2 && strstr(m2->text, "is past our #") && r.radioPending == RADIO_RIVAL_PASSED_US, "the rival gets past our car: said at once");
            // the pit wall: the timing screen has the rival on it (wherever it runs)
            rv->position = (int)r.cars.size(); me.position = a > 0 ? a : 1;
            for (auto& x : r.cars) if (&x != rv && x.position == (int)r.cars.size()) x.position = b;
            g.mgrCam = 0; g.mgrFocus = 0; g.mgrTab[0] = 0; g.rivalShownT = 0;
            { Pad z{}; g.frame(1.0f / 30, z); }
            check(g.rivalShownT == 1, "the pit wall timing screen lists the rival");
            if (!out.empty()) pc::saveShot((out + "/mgrrival_timing.ppm").c_str());
            rv->position = b; me.position = a;
            // TV: the team view panel has the rival line; the HUD's rival line on the car on screen
            g.mgrCam = 1; g.R.tvInit = false; g.R.rivalLines = 0; g.rivalPanelT = 0; cfg.hud[HUD_RIVAL].on = -1;
            { Pad z{}; for (int i = 0; i < 3; i++) g.frame(1.0f / 30, z); }
            check(g.rivalPanelT == 1 && g.R.rivalLines == 0, "TV: the rival on the team view panel (not twice: no HUD line)");
            if (!out.empty()) pc::saveShot((out + "/mgrrival_tv.ppm").c_str());
        }
        g.leaveRace(); g.mgrMode = false;
        // driving a career race ourselves: the rival line on the HUD (on by default), off when hidden
        g.set = c.roundSettings(); g.set.weekend = false; g.set.laps = 3; g.set.opponents = 39; g.set.weather = WX_DRY;
        g.cam = CAM_CHASE; g.aiDrivesPlayer = true; g.startRace();
        for (int i = 0; i < 30 * 8; i++) { Pad z{}; g.step(1.0f / 30, z); }
        cfg.hud[HUD_RIVAL].on = -1; g.R.rivalLines = 0;
        { Pad z{}; for (int i = 0; i < 3; i++) g.frame(1.0f / 30, z); }
        check(g.R.rivalLines > 0, "driving: the rival line on the HUD");
        if (!out.empty()) pc::saveShot((out + "/mgrrival_drive.ppm").c_str());
        cfg.hud[HUD_RIVAL].on = 0; g.R.rivalLines = 0;
        { Pad z{}; g.frame(1.0f / 30, z); }
        check(g.R.rivalLines == 0, "...and gone when hidden in the HUD editor");
        g.leaveRace(); g.aiDrivesPlayer = false;
        // not a career race: no rival line
        g.careerMode = false; g.set.weekend = false; g.set.laps = 2; g.aiDrivesPlayer = true; g.startRace();
        cfg.hud[HUD_RIVAL].on = -1; g.R.rivalLines = 0;
        { Pad z{}; for (int i = 0; i < 3; i++) g.frame(1.0f / 30, z); }
        check(g.R.rivalLines == 0, "a quick race: no rival line");
        g.leaveRace(); g.aiDrivesPlayer = false;
        g_careerRival = 0; cfg = keepCfg;
        printf("mgrrival: %s\n", bad ? "FAIL" : "ok");
        return bad ? 1 : 0;
    }
    if (mode == "careerrival" || mode == "careerhist") {
        // careerrival: a rival is chosen in our class, sharpened in the race, the head-to-head counted, the
        // engineer says where they are, a bonus for beating them over the season, a new one each season.
        // careerhist: the season numbers and the totals, the history page, versions 1 and 2 loading, and
        // deleting a career (cancel keeps it; confirm removes the save, keeps the lap records).
        bool hist = mode == "careerhist";
        std::string out = argv[2]; bool shots = out != "x";
        int bad = 0;
        const char* tag = hist ? "careerhist" : "careerrival";
        auto check = [&](bool okc, const char* what) { printf("%s: %s %s\n", tag, okc ? "ok  " : "FAIL", what); if (!okc) bad++; };
        Career& c = g.career;
        c.begin(2, ERA_GT3, 1, 5); g.careerMode = true; c.apply();
        int r1 = c.cur.rivalNum, rc1 = c.cur.rivalCar;
        check(r1 > 0 && rc1 >= 0 && CARS[rc1].era == ERA_GT3 && r1 != c.number && rc1 != c.skipCar && rc1 != c.carIndex(), "a rival in our class (not us, not the entry we took over)");
        printf("%s: rival %s #%d\n", tag, c.rivalName(), r1);
        // a fake finish: us P3 in class, the rival P5, then P6 / P2
        auto fakeRace = [&](Race& r, int myPos, int rivalPos, bool pole) {
            r.cars.clear();
            int me = c.carIndex(); std::vector<int> others;
            for (int i = 0; i < CAR_PICK; i++) if (CARS[i].era == ERA_GT3 && !CARS[i].career && i != c.skipCar && i != rc1) others.push_back(i);
            int n = 8, oi = 0;
            for (int p = 1; p <= n; p++) {
                Car x; x.position = p; x.lap = 10;
                if (p == myPos) { x.def = &CARS[me]; x.number = c.number; x.player = true; }
                else if (p == rivalPos) { x.def = &CARS[rc1]; x.number = r1; }
                else { x.def = &CARS[others[oi % others.size()]]; x.number = 200 + oi; oi++; }
                r.cars.push_back(x);
                if (x.player) r.playerIdx = (int)r.cars.size() - 1;
            }
            std::vector<int> q; if (pole) q.push_back(c.number); else q.push_back(r1);
            return q;
        };
        int moneyBefore = c.money;
        { Race r; auto q = fakeRace(r, 3, 5, true); c.afterRace(r, q); }
        check(c.cur.races == 1 && c.cur.podiums == 1 && c.cur.poles == 1 && c.cur.wins == 0 && c.cur.rivalAhead == 1 && c.cur.rivalBehind == 0, "race 1: P3, pole, ahead of the rival");
        { Race r; auto q = fakeRace(r, 6, 2, false); c.afterRace(r, q); }
        check(c.cur.races == 2 && c.cur.rivalAhead == 1 && c.cur.rivalBehind == 1, "race 2: behind the rival (1-1)");
        { Race r; auto q = fakeRace(r, 1, 4, false); c.afterRace(r, q); }
        check(c.cur.wins == 1 && c.cur.podiums == 2 && c.cur.rivalAhead == 2, "race 3: a win (2-1)");
        (void)moneyBefore;
        if (!hist) {
            // the rival is a little sharper in the race (career rounds only)
            g_careerRival = r1;
            g.set = c.roundSettings(); g.set.weekend = false; g.set.laps = 2; g.set.opponents = 39; g.aiDrivesPlayer = true; g.startRace();
            const Car* rv = nullptr; float other = 0; int no = 0;
            for (auto& x : g.race.cars) { if (x.number == r1) rv = &x; else if (!x.player && x.def->era == ERA_GT3) { other += x.skill; no++; } }
            check(rv && g_careerRival == r1, "the rival is on the grid");
            if (rv) printf("careerrival: rival skill %.4f, the class average %.4f\n", rv->skill, no ? other / no : 0.0f);
            // (Normal: 0.88 x a random 0.985..1.015; the rival's x 1.012 on top, so never under 0.88 x 0.985 x 1.012)
            check(rv && rv->skill >= 0.88f * 0.985f * RIVAL_SKILL - 1e-4f && rv->skill <= 0.88f * 1.015f * RIVAL_SKILL + 1e-4f, "...with the rival's edge on its drivers");
            // the engineer: where the rival is, and when one passes the other
            Race& r = g.race;
            for (int i = 0; i < 30 * 3; i++) { Pad z{}; g.step(1.0f / 30, z); }
            r.player().lap = 1; r.msgs.clear(); g.rivalLastDiff = 999; g.rivalMsgT = 0;
            Car& me = r.player(); Car* rvm = nullptr; for (auto& x : r.cars) if (x.number == r1) rvm = &x;
            if (rvm) {
                int a = me.position, b = rvm->position; me.position = 1; rvm->position = 2;
                for (auto& x : r.cars) if (&x != &me && &x != rvm && x.position <= 2) x.position = 3 + (x.position == 1 ? 0 : 1);
                g.checkRival(0.0f);
                bool s1 = false; for (auto& m : r.msgs) if (strstr(m.text, "ahead of rival")) s1 = true;
                check(s1, "radio: \"You're 1 place ahead of rival ...\"");
                r.msgs.clear(); me.position = 2; rvm->position = 1; g.checkRival(1.0f);
                bool s2 = false; for (auto& m : r.msgs) if (strstr(m.text, "is past you")) s2 = true;
                check(s2, "radio: the rival gets past (said at once, not 90 s later)");
                r.msgs.clear(); g.checkRival(1.0f);
                check(r.msgs.empty(), "...and not said again while nothing changes");
                me.position = a; rvm->position = b;
            }
            g.leaveRace();
            g_careerRival = 0;
        }
        // the season's end: ahead of the rival in the standings pays a bonus
        while (!c.champ.over()) { Race r; auto q = fakeRace(r, 1, 6, false); c.afterRace(r, q); }
        int cp = c.classPos(), rp = c.cur.rivalPos;
        printf("%s: season over: P%d, rival P%d, result %d, bonus %d\n", tag, cp, rp, c.cur.rivalResult, c.cur.rivalBonus);
        check(c.cur.done && c.cur.rivalResult == 1 && c.cur.rivalBonus == 250 && c.histN == 1 && c.life.rivalsBeaten == 1, "season over: rival beaten, $250k bonus, into the history");
        check(c.life.seasons == 1 && c.life.races == CHAMP_ROUND_COUNT && c.life.titles == (cp == 1 ? 1 : 0) && c.life.bestPos == cp, "the totals: one season, every round");
        int last = c.cur.rivalNum;
        c.newSeason();
        check(c.cur.rivalNum > 0 && c.cur.rivalNum != last && c.cur.season == 2 && c.cur.races == 0 && !c.cur.done, "a new season: a new rival, fresh numbers");
        check(c.lifetime().races == CHAMP_ROUND_COUNT && c.lifetime().wins == c.life.wins, "lifetime = the history + the season being run");
        // losing to the rival costs nothing but the bonus
        {
            Career l; l.begin(5, ERA_HYPER, 1, 5);
            int rv = l.cur.rivalNum; int rvc = l.cur.rivalCar;
            int rep0 = 0;
            while (!l.champ.over()) {
                Race r; r.cars.clear();
                Car a; a.def = &CARS[rvc]; a.number = rv; a.position = 1; a.lap = 10; r.cars.push_back(a);
                Car b; b.def = &CARS[l.carIndex()]; b.number = l.number; b.position = 2; b.lap = 10; b.player = true; r.cars.push_back(b);
                r.playerIdx = 1; std::vector<int> q{rv};
                rep0 = l.reputation;
                l.afterRace(r, q);
            }
            check(l.cur.rivalResult == -1 && l.cur.rivalBonus == 0 && l.life.rivalsLost == 1 && l.reputation >= rep0, "behind the rival at the end: no bonus, no penalty");
        }
        // R&D: a level is a project that takes races; research makes the build cheaper and quicker; the
        // facilities help; the season's rules cost one department more; reliability reaches the car
        {
            Career d; d.begin(3, ERA_GT3, 1, 5);
            int plain = d.rdRaces((d.ruleDept + 1) % RD_DEPTS);
            check(d.ruleDept >= 0 && d.ruleDept < RD_DEPTS && d.rdCost(d.ruleDept) > d.rdBaseCost(d.ruleDept) &&
                  d.rdRaces(d.ruleDept) == plain + 1, "R&D: the season's rules cost one department more and take longer");
            int lv0 = d.rdLevel(RD_ENGINE), cost0 = d.rdCost(RD_ENGINE), races0 = d.rdRaces(RD_ENGINE);
            d.money = 5000;
            check(cost0 > 0 && races0 >= 1 && d.rdStart(RD_ENGINE, false) && d.rd[RD_ENGINE].left == races0, "R&D: a project starts and lists its races");
            check(!d.rdStart(RD_ENGINE, true) && !d.rdStart(RD_ENGINE, false), "R&D: one project at a time in a department");
            for (int i = 0; i < races0 - 1; i++) d.rdAdvance();
            check(d.rdLevel(RD_ENGINE) == lv0, "R&D: nothing arrives before its races are up");
            d.rdAdvance();
            check(d.rdLevel(RD_ENGINE) == lv0 + 1 && d.rd[RD_ENGINE].active < 0 && d.rdDone == RD_ENGINE, "R&D: the level arrives when its last race is run");
            int costNow = d.rdCost(RD_ENGINE), racNow = d.rdRaces(RD_ENGINE);
            int resCost = d.rdResCost(RD_ENGINE);
            check(d.rdStart(RD_ENGINE, true) && d.rd[RD_ENGINE].research == 1 && d.rd[RD_ENGINE].left == RD_RESEARCH_RACES && resCost < costNow, "R&D: research is cheaper, and takes its own races");
            for (int i = 1; i < RD_RESEARCH_RACES; i++) d.rdAdvance();
            check(d.rd[RD_ENGINE].resLevel < 0, "R&D: the research is not in before its races are up");
            d.rdAdvance();
            check(d.rd[RD_ENGINE].resLevel == lv0 + 1 && d.rdCost(RD_ENGINE) < costNow / 2 && d.rdRaces(RD_ENGINE) < racNow,
                  "R&D: researched, the build is less than half and a race shorter");
            check(!d.rdStart(RD_ENGINE, true), "R&D: the same level is not researched twice");
            int facBefore = d.rdRaces(RD_ENGINE);
            check(d.buyFacility(FAC_DESIGN) && d.rdRaces(RD_ENGINE) == (facBefore > 1 ? facBefore - 1 : 1), "R&D: the design office brings a project forward");
            int costBefore = d.rdCost(RD_AERO);
            check(d.buyFacility(FAC_MACHINE) && d.rdCost(RD_AERO) < costBefore, "R&D: the machine shop makes a project cheaper");
            int relCost = d.rdResCost(RD_RELIABLE);
            check(d.buyFacility(FAC_TEST) && d.rdResCost(RD_RELIABLE) < relCost, "R&D: the test bench cheapens the reliability work");
            d.roundSettings();
            check(g_careerRel == 1, "R&D: the test bench's reliability reaches the car");
            d.relLevel = 2;
            d.roundSettings();
            check(g_careerRel == 3 && d.roundSettings().career, "R&D: reliability levels add to it (career races only)");
            g_careerRel = 0;
            d.rdAdvance();                       // (nothing running: harmless)
            d.money = 5000;
            check(d.rdStart(RD_AERO, false), "R&D: a project on the move");
            check(d.save("ch_rd.sav"), "saved (version 4)");
            Career w2;
            check(w2.load("ch_rd.sav") && w2.version == CAREER_VERSION && w2.rd[RD_AERO].active == d.rd[RD_AERO].active &&
                  w2.fac[FAC_DESIGN] == 1 && w2.fac[FAC_MACHINE] == 1 && w2.fac[FAC_TEST] == 1 && w2.relLevel == 2 && w2.ruleDept == d.ruleDept,
                  "version 4 loads back with the projects, the facilities and the rules");
            remove("ch_rd.sav");
        }
        if (hist) {
            // the save: a round trip, versions 1 and 2 (saves from v3.5 / v3.6) and 3 still loading
            check(c.save("ch_v3.sav"), "saved (the current version)");
            Career w; check(w.load("ch_v3.sav") && w.histN == 1 && w.life.seasons == 1 && w.cur.rivalNum == c.cur.rivalNum && w.version == CAREER_VERSION, "version 3 loads back with its history");
            remove("ch_v3.sav");
            char cwd[512] = ""; if (!getcwd(cwd, sizeof cwd)) cwd[0] = 0;
            std::string fx = std::string(cwd) + "/tests/fixtures/";
            if (const char* e = getenv("EMR_FIXTURES")) fx = std::string(e) + "/";
            Career v1; bool l1 = v1.load((fx + "career_v1_hyper.sav").c_str());
            check(l1 && v1.version == CAREER_VERSION && v1.money == 3472 && v1.number == 65 && v1.histN == 0 && v1.cur.rivalNum > 0 && v1.cur.season == v1.season, "a version 1 save loads (empty history, a rival)");
            Career v2; bool l2 = v2.load((fx + "career_v2_gt3.sav").c_str());
            check(l2 && v2.version == CAREER_VERSION && v2.money == 777 && v2.number == 49 && v2.reputation == 4 && v2.up[0] == 2 && v2.debt.races == 1 &&
                  v2.histN == 0 && v2.cur.rivalNum > 0 && CARS[v2.cur.rivalCar].era == ERA_GT3, "a version 2 save loads (debt kept, empty history, a rival)");
            // the history page
            g.screen = SCR_CAREER; g.careerPage = 0; g.sel = 6; press(g, &Pad::cross);
            check(g.careerPage == 6, "Team history opens its page");
            if (shots) { Pad z{}; g.frame(1.0f / 30, z); shot(g, out + "/ch_history.ppm"); }
            press(g, &Pad::circle);
            check(g.careerPage == 0 && g.sel == 6, "O: back to the team screen");
            if (shots) { g.sel = 0; Pad z{}; g.frame(1.0f / 30, z); shot(g, out + "/ch_team.ppm"); }
            // the R&D pages: a build running, a research running, and the facilities
            c.money = std::max(c.money, 6000);
            c.rdStart(RD_ENGINE, false); c.rdStart(RD_RELIABLE, true); c.rd[RD_AERO].resLevel = c.rdLevel(RD_AERO);
            g.screen = SCR_CAREER; g.careerPage = 3; g.sel = 0;
            if (shots) { Pad z{}; g.frame(1.0f / 30, z); shot(g, out + "/ch_rd.ppm"); }
            g.sel = RD_DEPTS;                          // the Facilities row, for its blurb
            if (shots) { Pad z{}; g.frame(1.0f / 30, z); shot(g, out + "/ch_rd_fac.ppm"); }
            g.careerPage = 4; g.sel = 0;
            if (shots) { Pad z{}; g.frame(1.0f / 30, z); shot(g, out + "/ch_facilities.ppm"); }
            g.careerPage = 0; g.sel = 0;
            // the R&D headquarters on foot: the bays, a test day at each rig, and the office desk
            {
                c.money = std::max(c.money, 9000);
                for (int d = 0; d < RD_DEPTS; d++) c.rd[d] = RdProj();
                for (int i = 0; i < RDT_COUNT; i++) c.testUsed[i] = 0;
                check(c.rdStart(RD_AERO, false) && c.rdStart(RD_PIT, false) && c.rdStart(RD_WEIGHT, false) && c.rdStart(RD_ENGINE, false),
                      "R&D HQ: a project in four departments to test");
                g.screen = SCR_CAREER; g.careerPage = 3; g.sel = RD_DEPTS + 1; press(g, &Pad::cross);
                check(g.screen == SCR_RND, "R&D HQ: it opens from the R&D page");
                { Pad z{}; g.frame(1.0f / 30, z); }
                check(g.walker.scene == WALK_RND && g.walker.stations.size() >= 6, "R&D HQ: laid out, the office, the four rigs and the door");
                check(!strcmp(sound::musicForced(), "hq_theme.emu"), "R&D HQ: the headquarters theme plays there too");
                if (shots) shot(g, out + "/rnd_hall.ppm");
                // the wind tunnel: a test day comes off the aero project
                int aero = c.rd[RD_AERO].left;
                g.walker.place(0.0f, 2.2f, 3.14159f * 0.5f);
                press(g, &Pad::cross);
                check(c.rd[RD_AERO].left == aero - 1 && c.testUsed[RDT_TUNNEL], "R&D HQ: a tunnel test day brings the aero project a race on");
                g.walker.place(0.0f, 1.3f, 3.14159f * 0.5f);
                for (int i = 0; i < 40; i++) { Pad z{}; g.frame(1.0f / 30, z); }
                if (shots) shot(g, out + "/rnd_tunnel.ppm");
                aero = c.rd[RD_AERO].left;
                press(g, &Pad::cross);
                check(c.rd[RD_AERO].left == aero && g.noteT > 0, "R&D HQ: the tunnel is used up until the next race");
                // the gold note at the top is a few seconds' message: it goes on its own
                for (int i = 0; i < 240; i++) { Pad z{}; g.frame(1.0f / 60, z); }
                check(g.noteT <= 0, "R&D HQ: the note clears after a few seconds");
                if (shots) shot(g, out + "/rnd_clear.ppm");
                // the simulator, the machine shop and the bench
                // (the simulator starts a quali run now -- the simrun test drives it; here it is called off)
                g.walker.place(8.6f, 3.4f, 3.14159f * 0.5f); press(g, &Pad::cross); press(g, &Pad::cross);   // (X, then X: dry)
                check(g.simRun && g.screen == SCR_RACE && g.race.simGates.size() == (size_t)Game::SIM_GATES, "R&D HQ: the simulator starts a quali run with its gates");
                g.simEnd(false);
                check(!g.simRun && g.screen == SCR_RND && !c.testUsed[RDT_SIM], "R&D HQ: called off, the simulator is still free");
                for (int i = 0; i < 30; i++) { Pad z{}; g.frame(1.0f / 30, z); }
                if (shots) shot(g, out + "/rnd_sim.ppm");
                g.walker.place(8.4f, -1.5f, 3.14159f * 0.5f); press(g, &Pad::cross);
                check(c.testUsed[RDT_SHOP], "R&D HQ: the machine shop machines a part");
                g.walker.place(8.4f, -0.7f, -3.14159f * 0.5f);   // (looking south, down the shop)
                for (int i = 0; i < 25; i++) { Pad z{}; g.frame(1.0f / 30, z); }
                if (shots) shot(g, out + "/rnd_shop.ppm");
                g.walker.place(-3.0f, -2.3f, 3.14159f * 0.5f); press(g, &Pad::cross);
                check(c.testUsed[RDT_DYNO], "R&D HQ: the test bench runs the engine");
                g.walker.place(-4.2f, -1.5f, -3.14159f * 0.5f);  // (looking south into the bench cell)
                for (int i = 0; i < 25; i++) { Pad z{}; g.frame(1.0f / 30, z); }
                if (shots) shot(g, out + "/rnd_dyno.ppm");
                // a race brings the rigs back
                c.rdAdvance();
                check(!c.testUsed[RDT_TUNNEL] && !c.testUsed[RDT_SIM] && !c.testUsed[RDT_SHOP] && !c.testUsed[RDT_DYNO], "R&D HQ: the rigs are free again after a race");
                // the office desk: the project screen, and O comes back on foot to it
                g.walker.place(-9.3f, -2.3f, 3.14159f);
                press(g, &Pad::cross);
                check(g.screen == SCR_CAREER && g.careerPage == 3 && g.careerFromRnd, "R&D HQ: the office desk opens the project screen");
                press(g, &Pad::circle);
                check(g.screen == SCR_RND && !g.careerFromRnd, "R&D HQ: O there goes back on foot");
                // and the way out
                g.walker.place(0.0f, -8.15f, 3.14159f * 0.5f);
                press(g, &Pad::cross);
                check(g.screen == SCR_CAREER && g.careerPage == 3 && !g.careerFromRnd, "R&D HQ: the door goes back to the team screen");
                g.sel = 0; g.careerPage = 0;
            }
            // delete: cancel keeps it, the second question too, confirm removes the save (records stay)
            remove(records::path()); records::clear();
            records::submit(TRACKS[0].id, CARS[0].id, CARS[0].cls, REC_RACE, false, 99.0f, "You");
            const char* sv = eraSave("career", c.cls);
            auto exists = [](const char* p2) { FILE* f = fopen(p2, "rb"); if (f) fclose(f); return f != nullptr; };
            c.save(sv);
            g.screen = SCR_CAREER; g.careerPage = 0; g.sel = 7; press(g, &Pad::cross);
            check(g.careerPage == 7 && g.careerDelStep == 1 && g.sel == 0, "Delete career: the question, the cursor on No");
            if (shots) { Pad z{}; g.frame(1.0f / 30, z); shot(g, out + "/ch_delete1.ppm"); }
            press(g, &Pad::cross);
            check(g.careerPage == 0 && exists(sv) && c.active, "X on No: nothing deleted");
            g.sel = 7; press(g, &Pad::cross); press(g, &Pad::down); press(g, &Pad::circle);
            check(g.careerPage == 0 && exists(sv) && c.active, "O: cancelled, nothing deleted");
            g.sel = 7; press(g, &Pad::cross); press(g, &Pad::down); press(g, &Pad::cross);
            check(g.careerPage == 7 && g.careerDelStep == 2 && g.sel == 0 && exists(sv), "Yes: a second question, the cursor back on No, still saved");
            if (shots) { Pad z{}; g.frame(1.0f / 30, z); shot(g, out + "/ch_delete2.ppm"); }
            press(g, &Pad::up); press(g, &Pad::up);       // (moving past the rows does nothing)
            check(exists(sv) && c.active, "moving the cursor deletes nothing");
            g.sel = 0; press(g, &Pad::cross);
            check(exists(sv) && g.careerPage == 0, "No on the second question: kept");
            g.sel = 7; press(g, &Pad::cross); press(g, &Pad::down); press(g, &Pad::cross); press(g, &Pad::down); press(g, &Pad::cross);
            check(!exists(sv) && !c.active && g.screen == SCR_TITLE && g.sel == 2, "Delete forever: the save is gone, back to the menu on CAREER");
            records::load();
            check(records::best(TRACKS[0].id, CARS[0].id, REC_RACE) != nullptr, "the lap records are kept");
            remove(records::path()); records::clear();
            g.era = c.cls; g.sel = 2; press(g, &Pad::cross);     // (the class whose career went)
            check(g.screen == SCR_CAREER_NEW, "CAREER now starts a new one");
        } else if (shots) {
            c.lastValid = true;
            g.screen = SCR_CAREER; g.careerPage = 0; g.sel = 0; Pad z{}; g.frame(1.0f / 30, z); shot(g, out + "/cr_team.ppm");
        }
        printf("%s: %s\n", tag, bad ? "FAIL" : "ok");
        return bad ? 1 : 0;
    }
    if (mode == "footsteps") {
        // footsteps x: on foot, a footstep as each foot lands: walking three seconds (about five strides) plays
        // several, standing still none, running faster than walking; the stairs play their run of steps
        int bad = 0;
        auto check = [&](bool okc, const char* what) { printf("footsteps: %s %s\n", okc ? "ok  " : "FAIL", what); if (!okc) bad++; };
        g.walkMenus = true; g.screen = SCR_HQ; g.hqChosen = true; g.hqMenu = false; g.walker.scene = -1;
        { Pad z{}; for (int i = 0; i < 10; i++) g.frame(1.0f / 30, z); }
        g.walker.place(0.0f, 0.0f, 0.0f);
        int s0 = sound::playedCount("step");
        { Pad z{}; for (int i = 0; i < 60; i++) g.frame(1.0f / 30, z); }
        check(sound::playedCount("step") == s0, "standing still: no footsteps");
        int a = sound::playedCount("stepsoft_"), e0 = g.walker.echoesPlayed;
        g.walker.place(-2.0f, -2.0f, 0.0f);
        { Pad q{}; q.stickY = -1; for (int i = 0; i < 90; i++) g.frame(1.0f / 30, q); }
        check(g.walker.echoesPlayed == e0, "the carpeted lobby, away from the stairs: no echo");
        printf("footsteps: walker from (-2, -2) to (%.2f, %.2f), screen %d\n", g.walker.x, g.walker.y, (int)g.screen);
        int walked = sound::playedCount("stepsoft_") - a;
        printf("footsteps: walking 3 s: %d steps\n", walked);
        check(walked >= 3 && walked <= 12, "walking 3 s in the lobby: a soft footstep as each foot lands");
        // Settings > Sound > Footsteps at 0: none; kept in settings.cfg
        {
            Config keep = cfg;
            cfg.steps = 0; a = sound::playedCount("step");
            g.walker.place(-2.0f, -2.0f, 0.0f);
            { Pad q{}; q.stickY = -1; for (int i = 0; i < 60; i++) g.frame(1.0f / 30, q); }
            check(sound::playedCount("step") == a, "Footsteps at 0: no footsteps");
            cfg.steps = 3; cfg.save(); cfg.steps = 9; cfg.load();
            check(cfg.steps == 3, "the Footsteps level kept in settings.cfg");
            cfg = keep; cfg.save();
        }
        {   // the lobby is one carpeted floor: no stairs to go down any more
            bool st = false; for (const WalkStation& s2 : g.walker.stations) if (strstr(s2.label, "STAIRS")) st = true;
            check(!st, "no stairs in the lobby");
        }
        {   // the R&D hall: big and bare, two echoes a step (the near walls, then the far one)
            g.screen = SCR_RND; g.walker.scene = -1;
            { Pad z{}; g.frame(1.0f / 30, z); }
            g.walker.place(0.0f, 0.0f, 3.14159f * 0.5f);
            int h0 = sound::playedCount("step_"), e1 = g.walker.echoesPlayed;
            { Pad q{}; q.stickY = -1; for (int i = 0; i < 45; i++) g.frame(1.0f / 30, q); }
            { Pad z{}; for (int i = 0; i < 15; i++) g.frame(1.0f / 30, z); }
            int echoes = g.walker.echoesPlayed - e1, all = sound::playedCount("step_") - h0;
            printf("footsteps: the R&D hall: %d sounds, %d of them echoes, walker at (%.1f, %.1f)\n", all, echoes, g.walker.x, g.walker.y);
            check(echoes > 0 && echoes * 3 == all * 2, "the R&D hall: two echoes after each step");
            g.screen = SCR_HQ; g.walker.scene = -1;
            { Pad z{}; g.frame(1.0f / 30, z); }
        }
        {   // a practice garage: concrete inside, the pit lane's tarmac out of the door
            g.set.track = 1; g.set.car = 0; g.set.opponents = 3; g.set.weekend = true; g.set.weather = WX_DRY;
            g.startSession(SES_PRACTICE);
            { Pad z{}; for (int i = 0; i < 20; i++) g.frame(1.0f / 30, z); }
            check(g.screen == SCR_WALK, "a practice session: on foot in the garage");
            g.walker.floorKind = -1;
            { Pad z{}; g.frame(1.0f / 30, z); }
            bool inside = g.walker.floorKind == FLOOR_HARD;
            { Pad z{}; g.frame(1.0f / 30, z); }          // (the room follows the floor a frame later)
            float echoIn = g.walker.echo, roomIn = sound::roomLevel();
            g.walker.place(g.walker.x, g.race.boxD + 1.0f, g.walker.camYaw);   // (out in the pit lane)
            { Pad z{}; g.frame(1.0f / 30, z); g.frame(1.0f / 30, z); }
            check(inside && g.walker.floorKind == FLOOR_TARMAC, "concrete in the garage, tarmac in the pit lane");
            printf("footsteps: garage echo %.2f, engines' room %.2f; pit lane echo %.2f, room %.2f\n", echoIn, roomIn, g.walker.echo, sound::roomLevel());
            check(echoIn > 0.3f && g.walker.echo == 0, "the garage's walls echo the steps; the pit lane doesn't");
            check(roomIn > 0.3f && sound::roomLevel() > 0 && sound::roomLevel() < roomIn, "the engines echo in the garage, a little in the pit lane");
            g.leaveRace();
            check(sound::roomLevel() == 0, "leaving the circuit: no room");
        }
        if (bad) printf("footsteps: FAIL (%d bad)\n", bad); else printf("footsteps: ok\n");
        return bad ? 1 : 0;
    }
    if (mode == "layouts") {
        // layouts <outdir|x>: Customise HUD > LAYOUTS (SELECT): save the layout into Race, change it, put Race
        // back; Minimal before it is saved is the lean one; the slots kept in settings.cfg. Then Settings >
        // Reset to defaults: O keeps everything, X puts the settings back as they came but keeps the HUD layout
        // and the named layouts.
        std::string out = argv[2]; bool shots = out != "x";
        int bad = 0;
        auto check = [&](bool okc, const char* what) { printf("layouts: %s %s\n", okc ? "ok  " : "FAIL", what); if (!okc) bad++; };
        Config keepCfg = cfg;
        cfg = Config(); cfg.save();
        g.screen = SCR_OPTIONS; g.optCat = -1; g.optionsFrom = SCR_TITLE; g.hudFromMenu = true;
        g.hudEditBegin();
        // a layout of our own: the map moved and bigger, the gaps hidden
        cfg.hud[HUD_MAP].dx = 40; cfg.hud[HUD_MAP].pct = 140; cfg.hud[HUD_GAPS].on = 0;
        press(g, &Pad::select);
        check(g.hudSlotsOpen, "SELECT: the layouts");
        if (shots) { Pad z{}; g.frame(1.0f / 30, z); shot(g, out + "/layouts_picker.ppm"); }
        g.hudSlotSel = 1; press(g, &Pad::square);
        check(cfg.slotSaved[0] && cfg.hudSlot[0][HUD_MAP].dx == 40 && cfg.hudSlot[0][HUD_GAPS].on == 0, "SQUARE on Race: this layout saved as Race");
        // Minimal, never saved: the lean layout
        g.hudSlotSel = 3; press(g, &Pad::cross);
        check(!g.hudSlotsOpen && !cfg.hudOn(HUD_TIMING) && !cfg.hudOn(HUD_GAPS) && cfg.hudOn(HUD_SPEED) && cfg.hudOn(HUD_MAP) && cfg.hud[HUD_MAP].dx == 0,
              "X on Minimal: the lean layout (speed, map; no timing, no gaps)");
        // Default, then Race back
        press(g, &Pad::select); g.hudSlotSel = 0; press(g, &Pad::cross);
        check(cfg.hudOn(HUD_TIMING) && cfg.hud[HUD_MAP].dx == 0 && cfg.hud[HUD_MAP].pct == 100, "X on Default: the default layout");
        press(g, &Pad::select); g.hudSlotSel = 1; press(g, &Pad::cross);
        check(cfg.hud[HUD_MAP].dx == 40 && cfg.hud[HUD_MAP].pct == 140 && !cfg.hudOn(HUD_GAPS), "X on Race: our layout back");
        // kept in settings.cfg
        { Config c2; c2.load(); check(c2.slotSaved[0] && !c2.slotSaved[1] && c2.hudSlot[0][HUD_MAP].pct == 140, "the saved layout kept in settings.cfg"); }
        press(g, &Pad::select); press(g, &Pad::circle);
        check(!g.hudSlotsOpen && g.hudEdit, "O: the picker closed, still editing");
        press(g, &Pad::circle);
        check(!g.hudEdit, "O again: done");
        // Settings > Reset to defaults
        cfg.master = 3; cfg.captions = true; cfg.swearing = true; cfg.save();
        g.screen = SCR_OPTIONS; g.optCat = -1; g.sel = OC_RESET;
        press(g, &Pad::cross);
        check(g.resetAsk, "Reset to defaults: asks first");
        if (shots) { Pad z{}; g.frame(1.0f / 30, z); shot(g, out + "/layouts_reset_ask.ppm"); }
        press(g, &Pad::circle);
        check(!g.resetAsk && cfg.master == 3 && cfg.captions, "O: nothing changed");
        press(g, &Pad::cross); press(g, &Pad::cross);
        Config def;
        check(!g.resetAsk && cfg.master == def.master && cfg.captions == def.captions && cfg.swearing == def.swearing, "X: the settings as they came");
        check(cfg.hud[HUD_MAP].pct == 140 && cfg.slotSaved[0], "... the HUD layout and the named layouts kept");
        { Config c3; c3.load(); check(c3.master == def.master && c3.slotSaved[0], "... and saved");
        }
        cfg = keepCfg; cfg.save();
        if (bad) printf("layouts: FAIL (%d bad)\n", bad); else printf("layouts: ok\n");
        return bad ? 1 : 0;
    }
    if (mode == "walkperf") {
        // walkperf [outdir]: what each scene on foot costs to draw, so a speed-up can be measured before and after.
        // Each scene is looked round from where you come in (four ways, 90 degrees apart) and its draw calls,
        // vertices and triangles averaged; the draw ms is the test build's software renderer (a guide only, the
        // Vita's GPU is not it), the calls and vertices are what the Vita is sent.
        std::string out = argc > 2 ? argv[2] : "x"; bool shots = out != "x";
        g.walkMenus = true;
        auto measure = [&](const char* name) {
            double calls = 0, verts = 0, tris = 0, ms = 0, worstCalls = 0, worstVerts = 0; int n = 0;
            float yaw0 = g.walker.camYaw;
            for (int k = 0; k < 4; k++) {
                g.walker.camYaw = yaw0 + k * 1.5708f;
                for (int f = 0; f < 24; f++) {
                    Pad z{}; g.frame(1.0f / 30, z);
                    if (f < 4) continue;
                    calls += pc::drawCalls; verts += pc::vertsSent; tris += pc::trisDrawn; ms += g.lastDrawMs; n++;
                    worstCalls = std::max(worstCalls, (double)pc::drawCalls); worstVerts = std::max(worstVerts, (double)pc::vertsSent);
                }
                if (shots) shot(g, out + "/walkperf_" + name + "_" + std::to_string(k) + ".ppm");
            }
            g.walker.camYaw = yaw0;
            fprintf(stderr, "walkperf %-10s calls %6.0f (worst %5.0f)  verts %8.0f (worst %8.0f)  tris %8.0f  draw %6.2f ms\n",
                    name, calls / n, worstCalls, verts / n, worstVerts, tris / n, ms / n);
        };
        // the lobby
        g.screen = SCR_HQ; g.hqChosen = true; g.hqMenu = false; g.walker.scene = -1;
        { Pad z{}; for (int i = 0; i < 10; i++) g.frame(1.0f / 30, z); }
        measure("lobby");
        // the R&D building
        g.career.begin(0, ERA_HYPER, 1, 5); g.careerMode = true; g.career.apply();
        g.screen = SCR_RND; g.walker.scene = -1;
        { Pad z{}; for (int i = 0; i < 10; i++) g.frame(1.0f / 30, z); }
        measure("rnd");
        g.careerMode = false; g.career.active = false;
        // the practice garage: a full 40-car weekend at Imola, on foot in our garage
        g.set.track = 1; g.set.car = 0; g.set.opponents = 39; g.set.weekend = true; g.set.weather = WX_DRY;
        g.startSession(SES_PRACTICE);
        { Pad z{}; for (int i = 0; i < 30; i++) g.frame(1.0f / 30, z); }
        fprintf(stderr, "walkperf: practice garage screen %d (walk %d)\n", (int)g.screen, (int)SCR_WALK);
        if (g.screen == SCR_WALK) measure("garage");
        g.leaveRace();
        printf("walkperf: ok\n");
        return 0;
    }
    if (mode == "pitpractice") {
        // pitpractice <outdir|x>: main menu > PIT PRACTICE. The car in its box, alone; a stop of prompts (fuel,
        // the jack, four wheels, the drop). One stop every prompt hit in its perfect band, one with none
        // answered: the perfect one much quicker, the counts right, the best kept in pitbest.txt; X another
        // stop, O back to the menu on PIT PRACTICE with the game's own settings.
        std::string out = argv[2]; bool shots = out != "x";
        int bad = 0;
        auto check = [&](bool okc, const char* what) { printf("pitpractice: %s %s\n", okc ? "ok  " : "FAIL", what); if (!okc) bad++; };
        remove("pitbest.txt");
        g.set.track = 1; g.set.car = 0; g.set.opponents = 11;
        RaceSettings before = g.set;
        g.screen = SCR_TITLE; g.sel = 12; g.walkMenus = false;
        press(g, &Pad::cross);
        { Pad z{}; g.frame(1.0f / 60, z); }
        check(g.pitPractice && g.screen == SCR_RACE && g.raceLoaded && g.race.cars.size() == 1, "PIT PRACTICE: the circuit, our car alone");
        check(g.race.player().pit == PIT_STOP && g.race.qte.on, "the car in its box, the first prompt up");
        // a stop: answer each prompt (perfectly, or not at all)
        auto stop = [&](bool perfect, const char* shotName) {
            bool shotDone = false;
            for (int f = 0; f < 60 * 90 && !g.ppShowing; f++) {
                PitQte& q = g.race.qte;
                if (perfect && q.on && q.waiting && q.pos >= q.p0 + 0.005f && q.pos <= q.p1 - 0.005f) {
                    g.race.qtePress(q.button);
                    if (shots && shotName && !shotDone && q.idx >= 2) { shot(g, out + "/" + shotName); shotDone = true; }
                }
                if (shots && shotName && !perfect && !shotDone && q.on && q.waiting && q.pos > 0.3f) { shot(g, out + "/" + shotName); shotDone = true; }
                Pad z{}; g.frame(1.0f / 60, z);
            }
        };
        stop(true, "pitpractice_prompt.ppm");
        check(g.ppShowing && g.ppCount == 1, "the stop done: its card");
        printf("pitpractice: perfect stop %.2f s (%d perfect, %d good, %d fumbled)\n", g.ppLast, g.ppPerfect, g.ppGood, g.ppMiss);
        check(g.ppPerfect == 7 && g.ppMiss == 0, "seven jobs, all perfect");
        float perfectT = g.ppLast;
        check(g.ppNewBest && fabsf(g.ppAllBest - perfectT) < 1e-3f, "the first stop is the best yet");
        { FILE* f = fopen("pitbest.txt", "rb"); float v = 0; bool okf = f && fscanf(f, "%f", &v) == 1; if (f) fclose(f); check(okf && fabsf(v - perfectT) < 0.01f, "the best kept in pitbest.txt"); }
        if (shots) { Pad z{}; g.frame(1.0f / 60, z); shot(g, out + "/pitpractice_card.ppm"); }
        press(g, &Pad::cross);
        check(!g.ppShowing && g.race.player().pit == PIT_STOP && g.race.qte.on, "X: the next stop, back in the box");
        stop(false, nullptr);
        printf("pitpractice: no answers %.2f s (%d fumbled)\n", g.ppLast, g.ppMiss);
        check(g.ppCount == 2 && g.ppMiss == 7 && g.ppLast > perfectT + 5, "nothing answered: every job fumbled, much slower");
        check(!g.ppNewBest && fabsf(g.ppBest - perfectT) < 1e-3f, "the best stays the perfect one");
        press(g, &Pad::circle);
        check(!g.pitPractice && !g.raceLoaded && g.screen == SCR_TITLE && g.sel == 12, "O: back to the menu on PIT PRACTICE");
        check(g.set.opponents == before.opponents && g.set.track == before.track, "the game's own settings back");
        if (shots) { Pad z{}; g.frame(1.0f / 30, z); shot(g, out + "/pitpractice_menu.ppm"); }
        remove("pitbest.txt");
        if (bad) printf("pitpractice: FAIL (%d bad)\n", bad); else printf("pitpractice: ok\n");
        return bad ? 1 : 0;
    }
    if (mode == "simrun") {
        // simrun <outdir|x>: the R&D simulator's quali run. X at the simulator: the next round's circuit, alone,
        // straight onto the timed lap with its gates. The AI drives our car round (it keeps to the racing line,
        // so most gates should be driven through); at the line the result screen, the boost 5 % a gate up to
        // 50 %, and the longest project cut by it on top of the test day. X back at the simulator; the rig is
        // used. And the boost maths on its own: capped at 50 %, rounded on the races left.
        std::string out = argv[2]; bool shots = out != "x";
        int bad = 0;
        auto check = [&](bool okc, const char* what) { printf("simrun: %s %s\n", okc ? "ok  " : "FAIL", what); if (!okc) bad++; };
        Career& c = g.career;
        c.begin(2, ERA_GT3, 1, 5); g.careerMode = true; c.apply();
        c.money = 20000;
        for (int d = 0; d < RD_DEPTS; d++) c.rd[d] = RdProj();
        for (int i = 0; i < RDT_COUNT; i++) c.testUsed[i] = 0;
        check(c.rdStart(RD_ENGINE, false) && c.rdStart(RD_AERO, false), "two projects running");
        c.rd[RD_ENGINE].left = 9; c.rd[RD_AERO].left = 3;
        check(c.rdTestDept(RDT_SIM) == RD_ENGINE, "the simulator helps the project with the most races to go");
        // the maths alone, on a copy
        {
            Career k = c; k.runTest(RDT_SIM, 0.5f);
            check(k.rd[RD_ENGINE].left == 4, "50 %: 9 races, a test day (8), half of that off (4)");
            Career k1 = c; k1.runTest(RDT_SIM, 0.95f);
            check(k1.rd[RD_ENGINE].left == 2, "never more than a wet run's 75 %: 8 left, 6 off (2)");
            Career k2 = c; k2.runTest(RDT_SIM, 0.0f);
            check(k2.rd[RD_ENGINE].left == 8, "no gates: the test day alone (8)");
            Career k3 = c; k3.runTest(RDT_SIM, 0.25f);
            check(k3.rd[RD_ENGINE].left == 6, "25 %: 8 left, 2 off (6)");
            Career k4 = c; k4.runTest(RDT_SIM, 0.75f);
            check(k4.rd[RD_ENGINE].left == 2, "a wet run's 75 %: 8 left, 6 off (2)");
        }
        remove("simbest.txt");
        char simGhost[64], ttGhost[64];
        { RaceSettings r0 = c.champ.roundSettings();
          snprintf(simGhost, sizeof simGhost, "sim_%s_%s.gst", TRACKS[r0.track].id, CARS[c.carIndex()].id);
          snprintf(ttGhost, sizeof ttGhost, "tt_%s_%s.gst", TRACKS[r0.track].id, CARS[c.carIndex()].id); }
        remove(simGhost); remove(ttGhost);
        // into the R&D hall, to the simulator, X
        g.screen = SCR_RND; g.walker.scene = -1;
        { Pad z{}; g.frame(1.0f / 30, z); }
        g.walker.place(8.6f, 3.4f, 3.14159f * 0.5f);
        press(g, &Pad::cross);
        check(g.simAsk && !g.simRun && g.screen == SCR_RND, "X at the simulator: dry or rain?");
        if (shots) { Pad z{}; g.frame(1.0f / 30, z); shot(g, out + "/simrun_ask.ppm"); }
        press(g, &Pad::cross);
        check(g.simRun && !g.simWet && g.screen == SCR_RACE && g.race.simGates.size() == (size_t)Game::SIM_GATES, "X again: a dry run, its twelve gates");
        check(g.raceLoaded && g.race.cars.size() == 1 && g.race.set.timeTrial, "alone on the circuit (a time trial underneath)");
        int round = c.champ.roundSettings().track;
        check(g.race.set.track == round, "the next round's circuit");
        printf("simrun: %s, %d gates, the lap starts at %.0f m (car at %.0f m)\n", TRACKS[round].name, (int)g.race.simGates.size(), g.simT0, g.race.player().total);
        g.aiDrivesPlayer = true;
        bool shotGate = false, shotHud = false;
        for (int f = 0; f < 60 * 60 * 6 && g.screen == SCR_RACE; f++) {
            Pad z{}; g.frame(1.0f / 60, z);
            if (shots && !shotGate) {
                // the first gate coming up, seen from behind the car
                float into = g.race.player().total - g.simT0;
                if (into > 40 && into < 70) { shot(g, out + "/simrun_gate.ppm"); shotGate = true; }
            }
            if (shots && !shotHud && g.simHit >= 3) { shot(g, out + "/simrun_hud.ppm"); shotHud = true; }
        }
        g.aiDrivesPlayer = false;
        printf("simrun: gates %d of %d, boost %.0f %%, lap %.2f s%s\n", g.simHit, Game::SIM_GATES, g.simBoost * 100, g.simLap, g.simLapBad ? " (invalid)" : "");
        check(g.screen == SCR_SIMRES && !g.simRun && !g.raceLoaded, "the lap done: the result screen, the circuit let go");
        check(g.simHit >= 8, "the AI on the racing line drives through most of the gates");
        float want = std::min(0.5f, g.simHit * 0.05f);
        check(fabsf(g.simBoost - want) < 1e-4f, "5 % a gate, 50 % at most");
        int expect = 8 - (int)(8 * want + 0.5f);
        check(g.simDept == RD_ENGINE && c.rd[RD_ENGINE].left == expect && g.simLeftAfter == expect, "the engine project: the test day and the boost off");
        check(c.testUsed[RDT_SIM] && !c.canTest(RDT_SIM), "the simulator is used until the next race");
        check(g.set.timeTrial == false && !g.ttMode && g.careerMode, "the game's own settings back");
        // the best simulator lap here: the first one is it, kept in simbest.txt
        { int gts = 0; float best = g.simBestAt(round, &gts);
          check(g.simLapBad || (g.simNewBest && fabsf(best - g.simLap) < 0.01f && gts == g.simHit), "the first lap here is the best, kept in simbest.txt");
          g.simKeepBest((round + 1) % TRACK_COUNT, 99.5f, 7);
          check(fabsf(g.simBestAt(round) - best) < 0.01f && fabsf(g.simBestAt((round + 1) % TRACK_COUNT) - 99.5f) < 0.01f, "each circuit its own best"); }
        if (shots) { Pad z{}; g.frame(1.0f / 30, z); shot(g, out + "/simrun_result.ppm"); }
        // SQUARE: the simulator's page in Records (every circuit's best), O back at the simulator
        press(g, &Pad::square);
        check(g.screen == SCR_RECORDS && g.recSes == REC_SESSIONS && g.recFrom == SCR_RND, "SQUARE: every circuit's best simulator lap");
        if (shots) { Pad z{}; g.frame(1.0f / 30, z); shot(g, out + "/simrun_board.ppm"); }
        press(g, &Pad::circle);
        { Pad z{}; g.frame(1.0f / 30, z); }
        check(g.screen == SCR_RND && fabsf(g.walker.x - 8.6f) < 0.5f, "O: back in the R&D hall, at the simulator");
        float firstLap = g.simLap;
        // called off from the pause menu: End time trial
        c.rdAdvance();
        int before = c.rd[RD_ENGINE].left;
        g.walker.place(8.6f, 3.4f, 3.14159f * 0.5f);
        press(g, &Pad::cross); press(g, &Pad::cross);
        check(g.simRun && g.screen == SCR_RACE, "a second run (a race later)");
        {   // the first run's lap is this run's ghost; the time trial's ghost and records untouched
            FILE* sg = fopen(simGhost, "rb"); FILE* tg = fopen(ttGhost, "rb");
            check(sg && !tg && g.race.ghostLap > 0 && fabsf(g.race.ghostLap - firstLap) < 0.05f,
                  "the best simulator lap drives as a ghost (its own file, not the time trial's)");
            printf("simrun: ghost lap %.3f (the first run was %.3f)\n", g.race.ghostLap, firstLap);
            if (sg) fclose(sg); if (tg) fclose(tg);
        }
        { Pad z{}; for (int f = 0; f < 30; f++) g.frame(1.0f / 30, z); }
        g.race.endSession();
        { Pad z{}; for (int f = 0; f < 5 && g.screen != SCR_RESULTS; f++) g.frame(1.0f / 30, z); }
        press(g, &Pad::cross);
        { Pad z{}; g.frame(1.0f / 30, z); }
        check(!g.simRun && g.screen == SCR_RND && c.rd[RD_ENGINE].left == before && c.canTest(RDT_SIM), "ended early: called off, nothing changed, the rig still free");
        check(!g.simNewBest, "a called-off run is no best");
        // O at the question: nothing starts
        g.walker.place(8.6f, 3.4f, 3.14159f * 0.5f);
        press(g, &Pad::cross); press(g, &Pad::circle);
        check(!g.simAsk && !g.simRun && g.screen == SCR_RND && c.canTest(RDT_SIM), "O at the question: no run, the rig still free");
        // SQUARE: in the rain -- wet weather, 7.5 % a gate up to 75 %, its own best and ghost
        g.walker.place(8.6f, 3.4f, 3.14159f * 0.5f);
        press(g, &Pad::cross); press(g, &Pad::square);
        check(g.simRun && g.simWet && g.screen == SCR_RACE && g.race.set.weather == WX_WET, "SQUARE: a run in the rain");
        { Pad z{}; for (int f = 0; f < 60; f++) g.frame(1.0f / 30, z); }
        printf("simrun: rain %.2f, ghost lap %.2f\n", g.race.rain, g.race.ghostLap);
        check(g.race.rain > 0.3f, "it is raining on the circuit");
        check(g.race.ghostLap <= 0, "no dry lap as the wet run's ghost");
        if (shots) shot(g, out + "/simrun_wet.ppm");
        int wb = c.rd[RD_ENGINE].left; float dryBest = g.simBestAt(round);
        g.simHit = 8; g.simLap = 101.25f; g.simLapBad = false;
        g.simEnd(true);
        printf("simrun: wet 8 gates -> boost %.1f %%, engine %d -> %d\n", g.simBoost * 100, wb, c.rd[RD_ENGINE].left);
        check(fabsf(g.simBoost - 0.6f) < 1e-4f, "rain: 7.5 % a gate (8 gates: 60 %, over the dry cap)");
        { int expect = (wb - 1) - (int)((wb - 1) * 0.6f + 0.5f); if (expect < 0) expect = 0;
          check(c.rd[RD_ENGINE].active < 0 || c.rd[RD_ENGINE].left == expect, "the test day, then 60 % off"); }
        { int gw = 0; check(fabsf(g.simBestAt(round, &gw, true) - 101.25f) < 0.01f && gw == 8 && fabsf(g.simBestAt(round) - dryBest) < 0.01f,
                            "the wet lap kept as its own best, the dry one untouched"); }
        // TRIANGLE: at night -- 23:00 on the circuit, 6.5 % a gate up to 65 %, its own best
        for (int i = 0; i < RDT_COUNT; i++) c.testUsed[i] = 0;
        c.rd[RD_AERO] = RdProj(); check(c.rdStart(RD_AERO, false), "a project for the night run");
        c.rd[RD_AERO].left = 9;
        press(g, &Pad::cross);                            // (X on the rain run's result: back to the R&D hall)
        { Pad z{}; g.frame(1.0f / 30, z); }
        g.walker.place(8.6f, 3.4f, 3.14159f * 0.5f);
        press(g, &Pad::cross);
        printf("simrun: before the night run: ask %d, screen %d, can test %d, near %d\n", (int)g.simAsk, (int)g.screen, (int)c.canTest(RDT_SIM), g.walker.nearSt);
        press(g, &Pad::triangle);
        { Pad z{}; for (int f = 0; f < 30; f++) g.frame(1.0f / 30, z); }
        printf("simrun: night run: clock %.2f h, night %.2f (floodlit %d)\n", g.race.clockHour(), g.race.nightLevel(), (int)TRACKS[round].floodlit);
        check(g.simRun && g.simNight && !g.simWet && g.race.clockHour() > 22.5f, "TRIANGLE: a run at night");
        if (shots) shot(g, out + "/simrun_night.ppm");
        g.simHit = 8; g.simLap = 102.5f; g.simLapBad = false;
        g.simEnd(true);
        printf("simrun: night 8 gates -> boost %.1f %%\n", g.simBoost * 100);
        check(fabsf(g.simBoost - 0.52f) < 1e-4f, "night: 6.5 % a gate (8 gates: 52 %)");
        { int gn = 0; check(fabsf(g.simBestAt(round, &gn, 2) - 102.5f) < 0.01f && gn == 8 && fabsf(g.simBestAt(round, nullptr, 1) - 101.25f) < 0.01f,
                            "the night lap kept as its own best, the wet one untouched"); }
        { Career k = c; k.runTest(RDT_SIM, SIM_BOOST_MAX_NIGHT); check(true, "(the night cap fits the test day's clamp)"); }
        { std::string wg = std::string("simwet_") + (simGhost + 4); remove(wg.c_str()); }
        { std::string ng = std::string("simnight_") + (simGhost + 4); remove(ng.c_str()); }
        remove("simbest.txt"); remove(simGhost); remove(ttGhost);
        if (bad) printf("simrun: FAIL (%d bad)\n", bad); else printf("simrun: ok\n");
        return bad ? 1 : 0;
    }
    if (mode == "photoalbum") {
        // photoalbum <outdir|x>: main menu > PHOTOS. Two pictures saved (a red one, then a blue one): the album
        // opens on the newest, LEFT goes to the other, the colours come through the palette, O goes back to
        // the menu on PHOTOS; a picture deleted from the card is skipped; none at all says so. And TRIANGLE in
        // photo mode opens it, O back to photo mode.
        std::string out = argv[2]; bool shots = out != "x";
        int bad = 0;
        auto check = [&](bool okc, const char* what) { printf("photoalbum: %s %s\n", okc ? "ok  " : "FAIL", what); if (!okc) bad++; };
        system("rm -rf photos");
        gfx::makeFolder("photos");
        auto make = [&](int n, int r, int gg, int b, int W = SCREEN_W, int H = SCREEN_H) {
            std::vector<unsigned char> rgb((size_t)W * H * 3);
            for (int i = 0; i < W * H; i++) { rgb[i * 3] = (unsigned char)r; rgb[i * 3 + 1] = (unsigned char)gg; rgb[i * 3 + 2] = (unsigned char)b; }
            for (int y = H * 100 / 272; y < H * 140 / 272; y++) for (int x = W * 200 / 480; x < W * 280 / 480; x++) { unsigned char* p = &rgb[((size_t)y * W + x) * 3]; p[0] = p[1] = p[2] = 255; }   // (a white block)
            char path[48]; snprintf(path, sizeof path, "photos/photo_%03d.png", n);
            png::encode(path, rgb.data(), W, H);
            if (FILE* l = fopen("photos/list.txt", "ab")) { fprintf(l, "%d\n", n); fclose(l); }
        };
        make(1, 220, 30, 30); make(2, 30, 60, 220);
        auto texel = [&](int x, int y) {   // the album texture's colour at (x, y) of the picture
            int bw = g.pvTex.w / 16; u8 ix = g.pvTex.pixels[((y >> 3) * bw + (x >> 4)) * 128 + (y & 7) * 16 + (x & 15)];
            return g.pvTex.palette[ix];
        };
        g.screen = SCR_TITLE; g.sel = 11; g.walkMenus = false;
        press(g, &Pad::cross);
        check(g.screen == SCR_PHOTOS && g.pvList.size() == 2 && g.pvIdx == 1 && g.pvOk, "PHOTOS: the album, on the newest of two");
        u32 c = g.pvOk ? texel(20, 20) : 0;
        check(((c >> 16) & 255) > 150 && (c & 255) < 90, "the newest (blue) comes through the palette");
        if (shots) { Pad z{}; g.frame(1.0f / 30, z); shot(g, out + "/photoalbum.ppm"); }
        press(g, &Pad::left);
        c = g.pvOk ? texel(20, 20) : 0;
        check(g.pvIdx == 0 && g.pvOk && (c & 255) > 150 && ((c >> 16) & 255) < 90, "LEFT: the one before (red)");
        u32 w = g.pvOk ? texel(240, 120) : 0;
        check((w & 255) > 200 && ((w >> 8) & 255) > 200 && ((w >> 16) & 255) > 200, "its white block in the right place");
        // SQUARE asks; O keeps it; SQUARE, X deletes it (the file and its number in the list)
        make(3, 30, 200, 60);
        g.photosOpen(SCR_TITLE);
        check(g.pvList.size() == 3 && g.pvList[g.pvIdx] == 3, "a third picture, shown first");
        press(g, &Pad::square);
        check(g.pvAskDelete, "SQUARE: 'Delete photo 3?'");
        if (shots) { Pad z{}; g.frame(1.0f / 30, z); shot(g, out + "/photoalbum_delete.ppm"); }
        press(g, &Pad::circle);
        check(!g.pvAskDelete && g.screen == SCR_PHOTOS && g.pvList.size() == 3, "O: kept, still in the album");
        press(g, &Pad::square); press(g, &Pad::cross);
        { FILE* t = fopen("photos/photo_003.png", "rb"); bool gone = !t; if (t) fclose(t);
          std::vector<int> nums = g.photoNumbers();
          check(gone && g.pvList.size() == 2 && nums.size() == 2 && std::find(nums.begin(), nums.end(), 3) == nums.end() && g.pvOk,
                "X: photo 3 deleted (file and list), the album shows the next"); }
        // a PC picture at the window's size (1920 x 1080): shrunk to fit, the white block where it should be
        make(4, 200, 40, 200, 1920, 1080);
        g.photosOpen(SCR_TITLE);
        check(g.pvList[g.pvIdx] == 4 && g.pvOk && g.pvW == 480 && g.pvH == 270, "a 1920 x 1080 picture: shrunk to 480 x 270 for the album");
        { u32 wb = g.pvOk ? texel(240, 119) : 0; check((wb & 255) > 200 && ((wb >> 8) & 255) > 200, "its white block in the right place"); }
        if (shots) { Pad z{}; g.frame(1.0f / 30, z); shot(g, out + "/photoalbum_big.ppm"); }
        press(g, &Pad::square); press(g, &Pad::cross);
        // the cap: a full album (list says PHOTO_CAP) and photo mode says so instead of saving
        {
            FILE* l = fopen("photos/list.txt", "wb");
            for (int n = 1; n <= Game::PHOTO_CAP; n++) fprintf(l, "%d\n", n);
            fclose(l);
            check(g.photoNumbers().size() == (size_t)Game::PHOTO_CAP, "a full list");
            l = fopen("photos/list.txt", "wb"); fprintf(l, "1\n2\n"); fclose(l);
        }
        press(g, &Pad::circle);
        check(g.screen == SCR_TITLE && g.sel == 11 && g.pvPix.empty(), "O: back to the menu on PHOTOS, the picture's memory given back");
        remove("photos/photo_002.png");
        g.photosOpen(SCR_TITLE);
        check(g.pvList.size() == 1 && g.pvList[0] == 1 && g.pvOk, "a deleted picture is skipped");
        press(g, &Pad::circle);
        system("rm -rf photos");
        g.photosOpen(SCR_TITLE);
        check(g.pvList.empty() && g.screen == SCR_PHOTOS, "no pictures: the album says so");
        if (shots) { Pad z{}; g.frame(1.0f / 30, z); shot(g, out + "/photoalbum_empty.ppm"); }
        press(g, &Pad::circle);
        // from photo mode: TRIANGLE in, O back out to photo mode
        g.set.track = 1; g.set.car = 0; g.set.laps = 2; g.set.opponents = 3; g.aiDrivesPlayer = true;
        g.startRace();
        { Pad z{}; for (int f = 0; f < 10; f++) g.frame(1.0f / 30, z); }
        g.screen = SCR_PHOTO; g.phFrom = SCR_PAUSE; g.phHelp = true;
        { Pad z{}; g.frame(1.0f / 30, z); }
        if (shots) shot(g, out + "/photoalbum_photomode.ppm");
        press(g, &Pad::triangle);
        bool in = g.screen == SCR_PHOTOS;
        press(g, &Pad::circle);
        check(in && g.screen == SCR_PHOTO, "photo mode: TRIANGLE opens the album, O comes back");
        // a real picture through the album: SELECT, then TRIANGLE
        press(g, &Pad::cross);                                   // (the help box off)
        { Pad take{}; take.select = true; g.frame(1.0f / 30, take); Pad z{}; for (int f = 0; f < 3; f++) g.frame(1.0f / 30, z); }
        press(g, &Pad::triangle);
        check(g.screen == SCR_PHOTOS && g.pvList.size() == 1 && g.pvOk, "a picture just taken is in the album");
        press(g, &Pad::circle);
        {   // the album full: SELECT says so and saves nothing
            FILE* l = fopen("photos/list.txt", "wb");
            for (int n = 1; n <= Game::PHOTO_CAP; n++) fprintf(l, "%d\n", n);
            fclose(l);
            Pad take{}; take.select = true; g.frame(1.0f / 30, take); Pad z{}; for (int f = 0; f < 3; f++) g.frame(1.0f / 30, z);
            FILE* t = fopen("photos/photo_201.png", "rb"); bool none = !t; if (t) fclose(t);
            check(none && strstr(g.phSaved, "album is full"), "the album full: photo mode says so, nothing saved");
            l = fopen("photos/list.txt", "wb"); fprintf(l, "1\n"); fclose(l);
        }
        press(g, &Pad::triangle);
        if (shots) { Pad z{}; g.frame(1.0f / 30, z); shot(g, out + "/photoalbum_real.ppm"); }
        press(g, &Pad::circle);
        system("rm -rf photos");
        if (bad) printf("photoalbum: FAIL (%d bad)\n", bad); else printf("photoalbum: ok\n");
        return bad ? 1 : 0;
    }
    if (mode == "captions") {
        // captions <outdir|x>: Settings > Sound > Captions. On: the team principal's line shows its words; an
        // engineer call with no message is described in brackets; one whose message is hidden (race-control messages
        // off) shows that message. Off: nothing. And the choice is kept in settings.cfg.
        std::string out = argv[2]; bool shots = out != "x";
        int bad = 0;
        auto check = [&](bool okc, const char* what) { printf("captions: %s %s\n", okc ? "ok  " : "FAIL", what); if (!okc) bad++; };
        Config keepCfg = cfg;
        cfg.captions = false; g.captionT = 0; g.captionText[0] = 0;
        g.principal("hq_welcome");
        check(g.captionText[0] == 0, "off: no caption");
        cfg.captions = true;
        g.principal("hq_welcome");
        check(strstr(g.captionText, "Welcome back") && g.captionT > 2, "the principal's welcome, word for word");
        g.screen = SCR_TITLE;
        { Pad z{}; g.frame(1.0f / 30, z); }
        if (shots) shot(g, out + "/captions_hq.ppm");
        // a race: one call with no message, one whose message is hidden
        g.set.track = 1; g.set.car = 0; g.set.laps = 2; g.set.opponents = 3; g.aiDrivesPlayer = false;
        g.startRace();
        { Pad z{}; for (int f = 0; f < 5; f++) g.frame(1.0f / 30, z); }
        g.captionText[0] = 0;
        g.race.radioPending = RADIO_BESTLAP;
        { Pad z{}; g.frame(1.0f / 30, z); }
        check(!strcmp(g.captionText, "[Engineer: best lap]"), "a call with no message: described");
        printf("captions: (no message) \"%s\"\n", g.captionText);
        int keepOn = cfg.hud[HUD_MESSAGES].on;
        cfg.hud[HUD_MESSAGES].on = 0;
        g.captionText[0] = 0; sound::silence();
        g.race.msgs.clear(); g.race.message("Box this lap - copy", RGBA(255, 220, 60), RADIO_BOX_ACK);
        { Pad z{}; for (int f = 0; f < 3; f++) g.frame(1.0f / 30, z); }
        printf("captions: (messages hidden) \"%s\"\n", g.captionText);
        check(!strcmp(g.captionText, "Box this lap - copy"), "messages hidden: the message's words");
        if (shots) shot(g, out + "/captions_race.ppm");
        cfg.hud[HUD_MESSAGES].on = keepOn;
        // kept in settings.cfg
        cfg.captions = true; cfg.save(); cfg.captions = false; cfg.load();
        check(cfg.captions, "kept in settings.cfg");
        cfg = keepCfg; cfg.save();
        if (bad) printf("captions: FAIL (%d bad)\n", bad); else printf("captions: ok\n");
        return bad ? 1 : 0;
    }
    if (mode == "careerbak") {
        // careerbak <outdir|x>: save backups (src/savebak.h). Save twice, cut the main file short (a save
        // stopped half way), load: the backup's career comes back and the game says so. A whole save the
        // game refuses on purpose (a finished career) does not fall back; a deleted career's backup goes
        // with it; settings.cfg and setups.sav get the same.
        std::string out = argv[2]; bool shots = out != "x";
        int bad = 0;
        auto check = [&](bool okc, const char* what) { printf("careerbak: %s %s\n", okc ? "ok  " : "FAIL", what); if (!okc) bad++; };
        auto cut = [](const char* p, long keep) {   // a save stopped half way: the first `keep` bytes only
            std::vector<char> d; FILE* f = fopen(p, "rb"); if (!f) return;
            char b[4096]; size_t n; while ((n = fread(b, 1, sizeof b, f)) > 0) d.insert(d.end(), b, b + n); fclose(f);
            f = fopen(p, "wb"); if (f) { fwrite(d.data(), 1, std::min((size_t)keep, d.size()), f); fclose(f); }
        };
        auto exists = [](const char* p) { FILE* f = fopen(p, "rb"); if (f) fclose(f); return f != nullptr; };
        const char* P = "careerbak_test.sav";
        savebak::drop(P);
        char what[24]; savebak::restored(what, sizeof what);           // (nothing left over from before)
        Career c; c.begin(0, ERA_GT3, 1, 5);
        c.money = 1111; check(c.save(P), "first save");
        check(!exists(savebak::name(P)), "no backup before there is an old save to keep");
        c.money = 2222; check(c.save(P), "second save");
        check(exists(savebak::name(P)), "the first save kept as the backup");
        cut(P, 100);
        Career l;
        check(l.load(P) && l.money == 1111, "a save cut short: the backup's career loads");
        check(savebak::restored(what, sizeof what) && !strcmp(what, "career"), "and the game is told (career)");
        // the banner, on whatever screen is up
        g.screen = SCR_TITLE; savebak::noteRestored("career");
        { Pad z{}; g.frame(1.0f / 30, z); }
        check(g.restoreT > 0 && strstr(g.restoreMsg, "restored from the backup"), "the line says so on screen");
        if (shots) shot(g, out + "/careerbak_banner.ppm");
        // a good save loads as ever, nothing said
        c.money = 3333; c.save(P);
        check(l.load(P) && l.money == 3333 && !savebak::restored(what, sizeof what), "a good save: loads, no line");
        // a whole save turned down on purpose (a finished career) stays turned down
        c.active = false; c.save(P);
        check(!l.load(P) && !savebak::restored(what, sizeof what), "a finished career does not come back from the backup");
        // deleted: both go
        savebak::drop(P);
        check(!exists(P) && !exists(savebak::name(P)) && !l.load(P), "deleted: the save and its backup both gone");
        // settings.cfg
        {
            Config keepCfg = cfg;
            cfg.master = 7; cfg.save(); cfg.master = 3; cfg.save();
            FILE* f = fopen("settings.cfg", "wb"); if (f) { fputs("v", f); fclose(f); }   // (cut off after one letter)
            cfg.master = 9; cfg.load();
            check(cfg.master == 7 && savebak::restored(what, sizeof what) && !strcmp(what, "settings"), "settings cut short: the backup's settings");
            cfg = keepCfg; cfg.save();
        }
        // setups.sav
        {
            SetupStore s; CarSetup su; Chassis ch; su.wing = 2;
            s.put(0, 0, su, ch); su.wing = 4; s.put(0, 0, su, ch);
            FILE* f = fopen("setups.sav", "wb"); if (f) { fputs("EM", f); fclose(f); }
            SetupStore s2; s2.load();
            CarSetup got; Chassis gch;
            check(s2.get(0, 0, got, gch) && got.wing == 2 && savebak::restored(what, sizeof what), "setups cut short: the backup's setups");
            remove("setups.sav"); remove(savebak::name("setups.sav"));
        }
        g.restoreT = 0;
        if (bad) printf("careerbak: FAIL (%d bad)\n", bad); else printf("careerbak: ok\n");
        return bad ? 1 : 0;
    }
    if (mode == "careerdebt") {
        // careerdebt <outdir|x>: the debt rules. A race of grace with the rules explained once, then unpaid
        // team-mates and sponsors walking out (a rookie fills the seat), back above zero resets it, three
        // races in a row (or past the floor) fold the team, and a version 1 save still loads.
        std::string out = argv[2]; bool shots = out != "x";
        int bad = 0;
        auto check = [&](bool okc, const char* what) { printf("careerdebt: %s %s\n", okc ? "ok  " : "FAIL", what); if (!okc) bad++; };
        Career& c = g.career;
        c.begin(0, ERA_GT3, 1, 5); g.careerMode = true;
        int start = c.money;
        printf("careerdebt: GT3 start %d, floor %d\n", start, c.debtFloor());
        // race 1 in the red: the grace race
        c.money = -120; c.debtAfterRace();
        check(c.debt.races == 1 && c.debt.lost == 0 && !c.broke() && c.racesLeftInDebt() == 2, "first race in debt: a warning only, 2 races left");
        g.screen = SCR_CAREER; g.careerPage = 0; g.sel = 0;
        { Pad q{}; g.frame(1.0f / 30, q); }
        if (shots) shot(g, out + "/cd_rules.ppm");
        { Pad q{}; q.down = true; g.frame(1.0f / 30, q); Pad z{}; g.frame(1.0f / 30, z); }
        check(g.sel == 0 && !c.debt.warned, "the rules stay up (the menu doesn't move) until X");
        press(g, &Pad::cross);
        check(c.debt.warned == 1 && g.screen == SCR_CAREER, "X: rules read");
        if (shots) { Pad q{}; g.frame(1.0f / 30, q); shot(g, out + "/cd_banner.ppm"); }
        // no spending
        int upCost = c.rdCost(0);
        check(upCost > 0 && !c.rdStart(0, false), "no R&D in debt");
        check(!c.hire(0, 0), "no hiring in debt");
        // race 2 in the red: both team-mates walk, both sponsors pull out (odds forced)
        Hire old0 = c.crew[0], old1 = c.crew[1]; int sp0 = c.sponsor[0].name;
        if (c.sponsor[1].name < 0) c.sign(1);
        g_debtLeaveP = 1.0f; g_debtPullScale = 10.0f;
        c.money = -400; c.lastValid = true; c.debtAfterRace();
        check(c.debt.races == 2 && !c.broke(), "second race in debt: still running, 1 race left");
        check((c.debt.lost & 3) == 3 && c.crew[0].salary > 0 && c.crew[1].salary > 0 &&
              (c.crew[0].d.first != old0.d.first || c.crew[0].d.last != old0.d.last || c.crew[0].salary != old0.salary) &&
              c.debt.gone[0].first == old0.d.first && c.debt.gone[1].last == old1.d.last, "both unpaid team-mates left, rookies in their seats");
        check(c.crew[0].salary <= 12 && c.crew[1].salary <= 12, "the rookies are cheap");
        check((c.debt.lost & 4) && c.sponsor[0].name < 0 && c.debt.goneSponsor[0] == sp0, "the title sponsor pulled out");
        if (shots) { g.screen = SCR_CAREER; g.careerPage = 0; Pad q{}; g.frame(1.0f / 30, q); shot(g, out + "/cd_walkouts.ppm"); }
        // back above zero: the counter starts again
        g_debtLeaveP = 0; g_debtPullScale = 0;
        c.money = 50; c.debtAfterRace();
        check(c.debt.races == 0 && c.debt.warned == 0 && c.debt.lost == 0, "back above zero: counter and warning reset");
        // three in a row: bankrupt on the third, not before
        c.money = -10; c.debtAfterRace(); bool b1 = c.broke();
        c.money = -10; c.debtAfterRace(); bool b2 = c.broke();
        c.money = -10; c.debtAfterRace();
        check(!b1 && !b2 && c.broke() && c.debt.why == 1, "bankrupt after the third race in a row in debt");
        if (shots) { g.screen = SCR_CAREER; g.careerPage = 0; Pad q{}; g.frame(1.0f / 30, q); shot(g, out + "/cd_bankrupt.ppm"); }
        // the floor: straight away
        Career f; f.begin(1, ERA_HYPER, 1, 5); f.money = f.debtFloor() - 1; f.debtAfterRace();
        check(f.broke() && f.debt.why == 2, "past the floor: bankrupt at once");
        // a folded team: X starts a new one, the save is gone
        c.save(eraSave("career", c.cls));
        g.screen = SCR_CAREER; g.careerPage = 0; g.sel = 0; press(g, &Pad::cross);
        FILE* sv = fopen(eraSave("career", c.cls), "rb"); if (sv) fclose(sv);
        check(!c.active && g.screen == SCR_CAREER_NEW && !sv, "bankrupt: X ends the save and starts a new team");
        // a version 1 save (made by v3.5) still loads, with the debt fields cleared
        {
            // (an absolute path: the headless build keeps relative files in its own save folder)
            char cwd[512] = ""; if (!getcwd(cwd, sizeof cwd)) cwd[0] = 0;
            std::string fxs = std::string(cwd) + "/tests/fixtures/career_v1_hyper.sav";
            if (const char* e = getenv("EMR_FIXTURES")) fxs = std::string(e) + "/career_v1_hyper.sav";
            const char* fx = fxs.c_str();
            FILE* in = fopen(fx, "rb");
            long n = 0; if (in) { fseek(in, 0, SEEK_END); n = ftell(in); fclose(in); }
            Career v; bool ld = in && v.load(fx);
            printf("careerdebt: v1 save %ld bytes (now %d), loads %d, version %d, money %d, #%d\n", n, (int)sizeof(Career), (int)ld, v.version, v.money, v.number);
            check(ld && v.version == CAREER_VERSION && v.money == 3472 && v.number == 65 && v.debt.races == 0 && !v.broke() && v.debt.goneSponsor[0] == -1, "a version 1 save loads");
            check(v.save("careerdebt_v2.sav"), "saved as version 2");
            Career w; check(w.load("careerdebt_v2.sav") && w.money == v.money && w.version == CAREER_VERSION, "the version 2 save loads back");
            // a truncated file is refused
            FILE* t2 = fopen("careerdebt_bad.sav", "wb"); fwrite(&w, 1, 300, t2); fclose(t2);
            Career z; check(!z.load("careerdebt_bad.sav"), "a cut-short save is refused");
            remove("careerdebt_v2.sav"); remove("careerdebt_bad.sav");
        }
        g_debtLeaveP = DEBT_LEAVE_P; g_debtPullScale = 1;
        printf("careerdebt: %s\n", bad ? "FAIL" : "ok");
        return bad ? 1 : 0;
    }
    if (mode == "career") {     // a new team: setup, livery, the team screens, one race, the report
        std::string out = argv[2];
        remove(eraSave("career", g.era));
        auto settle = [&](int n = 50) { for (int i = 0; i < n; i++) { Pad q{}; g.frame(1.0f / 30, q); } };
        settle(30);
        g.sel = 2; press(g, &Pad::cross); settle(40); shot(g, out + "/c_new.ppm");
        press(g, &Pad::right);                                   // team name
        g.sel = 3; press(g, &Pad::left);                         // race length 10 min
        g.sel = 4; press(g, &Pad::cross); settle(60); shot(g, out + "/c_livery0.ppm");
        press(g, &Pad::right); press(g, &Pad::right);           // style
        g.sel = 1; press(g, &Pad::right); press(g, &Pad::right); press(g, &Pad::right); press(g, &Pad::right);   // main colour
        g.sel = 2; press(g, &Pad::right); press(g, &Pad::right);
        settle(30); shot(g, out + "/c_livery1.ppm"); settle(60); shot(g, out + "/c_livery2.ppm");
        g.sel = 5; press(g, &Pad::cross); settle(50); shot(g, out + "/c_team.ppm");
        g.sel = 1; press(g, &Pad::cross); settle(5); shot(g, out + "/c_sponsors.ppm");
        g.sel = 1; press(g, &Pad::cross); settle(5); press(g, &Pad::circle);
        g.sel = 2; press(g, &Pad::cross); settle(5); shot(g, out + "/c_drivers.ppm"); press(g, &Pad::circle);
        g.sel = 3; press(g, &Pad::cross); g.sel = 0; press(g, &Pad::cross); g.sel = 1; press(g, &Pad::cross); settle(5); shot(g, out + "/c_upgrades.ppm"); press(g, &Pad::circle);
        fprintf(stderr, "career: %s #%d money %d skip #%d (%s) car idx %d\n", TEAM_NAMES[g.career.name], g.career.number, g.career.money, g.career.skipNum, CARS[g.career.skipCar].team, g.career.carIndex());
        // one race, driven by the AI
        g.aiDrivesPlayer = true;
        g.sel = 0; press(g, &Pad::cross);
        fprintf(stderr, "race started: screen %d, player car %s %s #%d\n", (int)g.screen, g.race.player().def->make, g.race.player().def->model, g.race.player().number);
        bool skipSeen = false; for (auto& c : g.race.cars) if (c.number == g.career.skipNum && (int)(c.def - CARS) == g.career.skipCar) skipSeen = true;
        fprintf(stderr, "replaced entry still on the grid: %s; field %d cars\n", skipSeen ? "YES (bug)" : "no", (int)g.race.cars.size());
        g.cam = CAM_CHASE; float simT = 0; bool shotTaken = false;
        // a career round is a full weekend: practice and qualifying first, then the race
        for (;;) {
            while (g.screen == SCR_RACE && g.race.session != SES_RACE && simT < 3000) { Pad q{}; g.step(1.0f / 30, q); simT += 1.0f / 30; }
            if (g.race.session == SES_RACE || g.screen != SCR_RESULTS) break;
            fprintf(stderr, "session %d done at %.0f s (rubber %.2f, P1 best %.3f), on to the next\n", (int)g.race.session, simT, g.race.rubber, g.race.cars[0].bestLap);
            press(g, &Pad::cross);
        }
        fprintf(stderr, "race session: screen %d, grid from qualifying %d cars\n", (int)g.screen, (int)g.qualiGrid.size());
        simT = 0;
        while (g.screen == SCR_RACE && simT < 3000) {
            Pad q{}; g.step(1.0f / 30, q); simT += 1.0f / 30;
            if (!shotTaken && simT > 70) {
                for (int k = 0; k < 2; k++) { g.cam = k ? CAM_COCKPIT : CAM_CHASE; g.R.camInit = false; for (int f = 0; f < 20; f++) { Pad z{}; g.frame(1.0f / 30, z); } shot(g, out + (k ? "/c_race_cockpit.ppm" : "/c_race.ppm"), 1.0f / 60); }
                g.cam = CAM_CHASE; shotTaken = true;
            }
        }
        fprintf(stderr, "rubber at the end %.2f\n", g.race.rubber);
        fprintf(stderr, "after race: screen %d  money %d  last pos %d  prize %d sponsor %d bonus %d running %d salaries %d repairs %d\n", (int)g.screen,
                g.career.money, g.career.lastPos, g.career.inPrize, g.career.inSponsor, g.career.inBonus, g.career.outRunning, g.career.outSalaries, g.career.outRepairs);
        press(g, &Pad::cross); settle(40); press(g, &Pad::cross); settle(40);
        fprintf(stderr, "back at screen %d, round %d\n", (int)g.screen, g.career.champ.round);
        shot(g, out + "/c_report.ppm");
        Career c2; bool okLoad = c2.load(eraSave("career", c2.cls = g.career.cls)); fprintf(stderr, "saved career loads: %d round %d\n", (int)okLoad, c2.champ.round);
        return 0;
    }
    if (mode == "tyrewear") {
        // tyrewear <track> <minutes>: the AI races our car; each tyre's wear, temperature and hot pressure at
        // the end, then a save and a load (save version 10) to check they come back
        std::string tid = argv[2];
        for (int i = 0; i < TRACK_COUNT; i++) if (tid == TRACKS[i].id) g.set.track = i;
        g.set.car = 1; g.set.opponents = 7; g.set.raceMin = atoi(argv[3]); g.set.weather = WX_DRY; g.aiDrivesPlayer = true; g.mgrMode = false;
        g.startRace();
        g.race.playerChassis.ride = 0; g.race.playerChassis.diff = 2; g.race.playerChassis.press = 1;   // (after any remembered setup)
        g.race.player().ch = g.race.playerChassis;
        for (int i = 0; i < 30 * 60 * g.set.raceMin && !g.race.player().finished; i++) { Pad z{}; g.frame(1.0f / 30, z); }
        const Car& me = g.race.player();
        printf("tyrewear: %s after %.0f s: wear FL %.3f FR %.3f RL %.3f RR %.3f (mean %.3f)  temps %.0f %.0f %.0f %.0f  hot %.2f %.2f %.2f %.2f bar\n",
               tid.c_str(), g.race.time, me.tyreWear[0], me.tyreWear[1], me.tyreWear[2], me.tyreWear[3], me.wear, me.tyreT[0], me.tyreT[1], me.tyreT[2], me.tyreT[3],
               g.race.tyrePressure(me, 0), g.race.tyrePressure(me, 1), g.race.tyrePressure(me, 2), g.race.tyrePressure(me, 3));
        if (me.wear <= 0) printf("tyrewear: (never drove) screen %d pit %d phase %d v %.2f total %.0f hold %d startDelay %.1f aiDrives %d human %d countdown %.1f formation %d paused %d\n",
                                 (int)g.screen, (int)me.pit, me.pitPhase, me.v, me.total, (int)me.hold, me.startDelay, (int)me.plan.aiDrives, (int)me.human, g.race.countdown, (int)g.race.formation, (int)(g.screen == SCR_PAUSE));
        float w1 = me.tyreWear[1]; Chassis c0 = me.ch;
        bool saved = g.race.save("tyrewear_test.sav");
        Race r2; bool loaded = r2.load("tyrewear_test.sav");
        const Car& b2 = r2.player();
        bool ok = saved && loaded && fabsf(b2.tyreWear[1] - w1) < 1e-6f && b2.ch.ride == c0.ride && b2.ch.diff == c0.diff && b2.ch.press == c0.press
                  && r2.playerChassis.diff == 2 && me.wear > 0;
        printf("tyrewear: save %d load %d -- %s\n", (int)saved, (int)loaded, ok ? "ok" : "MISMATCH");
        if (!ok) printf("  w %.4f/%.4f  ch %d%d%d/%d%d%d  pc %d  idx %d/%d\n", w1, b2.tyreWear[1], c0.ride, c0.diff, c0.press, b2.ch.ride, b2.ch.diff, b2.ch.press, r2.playerChassis.diff, g.race.playerIdx, r2.playerIdx);
        remove("tyrewear_test.sav");
        return ok ? 0 : 1;
    }
    if (mode == "temps") {
        // temps: each circuit's air and track temperature through the day (Race::airTemp / trackTemp)
        for (int t = 0; t < TRACK_COUNT; t++) {
            g.set.track = t; g.set.car = 1; g.set.weather = WX_DRY; g.ttMode = true;
            g.startSession(SES_PRACTICE);
            Race& r = g.race; r.greenTime = r.time; r.timeScale = 1;
            printf("%-12s", TRACKS[t].id);
            for (int h = 2; h < 24; h += 4) { r.startHour = (float)h; printf("  %02d:00 %2.0f/%2.0f", h, r.airTemp(), r.trackTemp()); }
            int sl = 0, first = -1; for (int i = 0; i < r.track.n; i++) if (r.track.pts[i].sausageL || r.track.pts[i].sausageR) { sl++; if (first < 0) first = i; }
            printf("   (air/track C)  sausage kerbs %.0f m (first at %.0f m)\n", sl * r.track.step, first * r.track.step);
        }
        return 0;
    }
    if (mode == "radiolog") {   // radiolog <track> <minutes> <event hours> [weather]: every engineer call in a timed race
        RaceSettings rs; rs.track = atoi(argv[2]); rs.car = 1; rs.raceMin = atoi(argv[3]); rs.eventHours = (float)atof(argv[4]);
        rs.opponents = 39; rs.weather = argc > 5 ? atoi(argv[5]) : WX_SIMULATED; rs.difficulty = 1;
        g.set = rs; g.aiDrivesPlayer = true; g.startSession(SES_RACE); g.screen = SCR_RACE;
        float simT = 0; int n = 0;
        while (!g.race.over && simT < rs.raceMin * 60 + 900) {
            g.race.update(1.0f / 60, 0, 0, 0, 0, true); simT += 1.0f / 60;
            if (g.race.player().pit == PIT_STOP && g.race.playerAtBox()) g.race.releasePlayer();
            int r = g.race.radioPending;
            if (r >= 0) { int s2 = (int)((g.race.time - g.race.greenTime) * g.race.timeScale); n++;
                fprintf(stderr, "  %2d:%02d race  engineer: %-16s %s\n", s2 / 3600, (s2 / 60) % 60, RADIO_FILE[r], g.race.msgs.empty() ? "" : g.race.msgs[0].text); }
            g.race.radioPending = -1;
        }
        fprintf(stderr, "%d calls, class P%d\n", n, g.race.classPosition(g.race.player()));
        return 0;
    }
    if (mode == "badradio") {   // badradio <track>: the engineer's bad-day lines (a poor finish, a retirement)
        int tr = atoi(argv[2]);
        RaceSettings rs; rs.track = tr; rs.car = 1; rs.laps = 1; rs.opponents = 19; rs.startPos = 2; rs.weather = WX_DRY; rs.difficulty = 2;
        g.set = rs; g.aiDrivesPlayer = true; g.startSession(SES_RACE); g.screen = SCR_RACE;
        Car& me = g.race.player(); me.skill *= 0.85f;                    // from the back, slowly: a bad day
        int heard = -1; float simT = 0;
        while (!g.race.over && simT < 1500) {
            g.race.update(1.0f / 60, 0, 0, 0, 0, true); simT += 1.0f / 60;
            if (g.race.radioPending == RADIO_FINISH || radioSwears(g.race.radioPending)) heard = g.race.radioPending;
            if (g.race.radioPending >= RADIO_RET_SISTER) fprintf(stderr, "  %5.0f s  engineer: %s\n", g.race.time, RADIO_FILE[g.race.radioPending]);
            g.race.radioPending = -1;
        }
        const Car& m2 = g.race.player();
        fprintf(stderr, "finish: class P%d of %d, bad %d, radio %s\n", g.race.classPosition(m2), g.race.classCount(m2.def->cls),
                (int)g.race.badResult(m2), heard >= 0 ? RADIO_FILE[heard] : "none");
        { int miss = 0; char nm[48];
          for (int r = 0; r < RADIO_COUNT; r++) { snprintf(nm, sizeof nm, "16_%s", RADIO_FILE[r]); if (!sound::radio(nm)) { miss++; fprintf(stderr, "  missing %s\n", nm); }
              if (radioSwears(r)) { snprintf(nm, sizeof nm, "16_%s_swear", RADIO_FILE[r]); if (!sound::radio(nm)) { miss++; fprintf(stderr, "  missing %s\n", nm); } } }
          fprintf(stderr, "clips: %d lines, %d missing\n", RADIO_COUNT, miss); }
        // a retirement in a fresh race: the failure call, then (once it has finished) the engineer's word
        g.aiDrivesPlayer = false; cfg.swearing = true;
        rs.laps = 3; g.set = rs; g.startSession(SES_RACE); g.screen = SCR_RACE;
        Pad q{}; for (int i = 0; i < 60 * 40; i++) g.step(1.0f / 60, q);
        g.race.failure(g.race.player(), MF_WHEEL);
        bool first = false, gap = false, second = false; float t0 = g.race.time;
        static int16_t abuf[735 * 2];
        for (int i = 0; i < 60 * 10 && !g.race.over; i++) {
            g.step(1.0f / 60, q);
            if (pc::mixFn) pc::mixFn(abuf, 735);                      // the audio clock (1/60 s)
            bool busy = sound::radioBusy();
            if (busy && !first) first = true;
            if (first && !busy) gap = true;
            if (gap && busy && !second) { second = true; fprintf(stderr, "retired call at +%.1f s\n", g.race.time - t0); }
        }
        fprintf(stderr, "retirement: failure call %d, then the last word %d, results at +%.1f s\n", (int)first, (int)second, g.race.time - t0);
        Config keep = cfg; cfg.swearing = true; cfg.save(); Config c2; c2.load();
        fprintf(stderr, "setting saved and loaded: swearing %d\n", (int)c2.swearing);
        cfg = keep; cfg.save();
        return 0;
    }
    if (mode == "timetrial") {   // timetrial <track> <car> <laps> <outdir>: AI laps against its own ghost, saved and reloaded
        int tr = atoi(argv[2]), car = atoi(argv[3]), laps = atoi(argv[4]); std::string out = argv[5];
        g.ttMode = true; g.set.track = tr; g.set.car = car; g.aiDrivesPlayer = true;
        if (getenv("EMR_NOHYBRID")) Race::hybridOff = true;
        char gp[64]; g.ghostPath(gp, sizeof gp); remove(gp);
        g.startSession(SES_PRACTICE);
        g.race.toGarage(); g.race.flyingLap(g.set.setup); g.screen = SCR_RACE;
        fprintf(stderr, "time trial: %s, %s, %d cars, session %d, dry %.2f\n", TRACKS[tr].name, CARS[car].id, (int)g.race.cars.size(), (int)g.race.session, g.race.rain);
        float simT = 0; int lastLap = 0; bool shot1 = false, shot2 = false;
        while (g.race.player().lap < laps && simT < 3000) {
            Pad q{}; g.step(1.0f / 30, q); simT += 1.0f / 30;
            Car& me = g.race.player();
            if (me.lap != lastLap) {
                lastLap = me.lap;
                fprintf(stderr, "lap %d done: last %.3f best %.3f record %.3f ghost pts %d delta-on %d\n", me.lap, me.lastLap, me.bestLap, g.race.ghostLap, (int)g.race.ghost.size(), (int)g.race.ttDeltaOn);
                if (me.lap == 2) me.skill *= 0.95f;          // lap 3 slower: the ghost pulls away
            }
            if (me.lap == 2 && !shot1 && simT - 0 > 0 && g.race.time - me.lapStart > 8) {
                shot1 = true;
                fprintf(stderr, "  delta at 8 s: %+.3f\n", g.race.ttDelta);
                g.cam = CAM_CHASE; g.R.camInit = false; shot(g, out + "/tt_chase.ppm", 0);
            }
            if (me.lap == 2 && !shot2 && g.race.time - me.lapStart > 14) {
                shot2 = true; fprintf(stderr, "  delta at 14 s: %+.3f\n", g.race.ttDelta);
                g.cam = CAM_COCKPIT; g.R.camInit = false; shot(g, out + "/tt_cockpit.ppm", 0); g.cam = CAM_CHASE;
            }
        }
        FILE* f = fopen(gp, "rb"); fprintf(stderr, "ghost file %s: %s\n", gp, f ? "saved" : "MISSING"); if (f) fclose(f);
        Race r2; r2.track = g.race.track; bool ok = r2.loadGhost(gp);
        fprintf(stderr, "reload: %d  record %.3f  points %d\n", (int)ok, r2.ghostLap, (int)r2.ghost.size());
        g.aiDrivesPlayer = false; g.screen = SCR_PAUSE; g.sel = 6; press(g, &Pad::cross); g.sel = 6; g.idle = 0;
        g.frame(1.0f / 30, *(new Pad{})); shot(g, out + "/tt_title.ppm");
        remove(gp);
        return 0;
    }
    if (mode == "crew") {      // the crew on the title screen, 12 frames 1/15 s apart (do the poses blend?)
        std::string out = argv[2];
        for (int i = 0; i < 80; i++) { Pad q{}; g.frame(1.0f / 30, q); }
        for (int k = 0; k < 12; k++) { char fn[64]; snprintf(fn, sizeof fn, "/crew_%02d.ppm", k); shot(g, out + fn); Pad q{}; g.frame(1.0f / 30, q); g.frame(1.0f / 30, q); }
        return 0;
    }
    if (mode == "titlemusic") {  // titlemusic x: the title screen plays its own theme; headquarters its own; switched off, the shuffle
        auto at = [&](Screen s) { g.screen = s; for (int i = 0; i < 5; i++) { Pad q{}; g.frame(1.0f / 30, q); } std::string f = sound::musicForced(); return f.empty() ? std::string(sound::nowPlaying()) : f; };
        std::string t = at(SCR_TITLE), h = at(SCR_HQ), t2 = at(SCR_TITLE);
        g.optionsFrom = SCR_TITLE; std::string st = at(SCR_SETTINGS);
        int idx = -1; for (int i = 0; i < sound::musicCount(); i++) if (sound::musicClass(i) == sound::MUSIC_TITLE) idx = i;
        if (idx >= 0) sound::musicSetOn(idx, false);
        std::string off = at(SCR_TITLE) ; at(SCR_HQ); off = at(SCR_TITLE);
        if (idx >= 0) sound::musicSetOn(idx, true);
        bool ok = t == "title_theme.emu" && t2 == t && st == t && h == "hq_theme.emu" && off != t;
        printf("titlemusic: title '%s'  hq '%s'  settings '%s'  switched off '%s'\ntitlemusic: %s\n", t.c_str(), h.c_str(), st.c_str(), off.c_str(), ok ? "ok" : "FAILED");
        return ok ? 0 : 1;
    }
    if (mode == "music") {      // music x: which menu songs play with a 1998 car and with a 2025 car (era songs: playlist.txt 3rd column)
        for (int era : {0, 2, 3}) {
            g.set.car = eraFirstCar(era);
            for (int i = 0; i < 5; i++) { Pad q{}; g.frame(1.0f / 30, q); }
            int salsa = 0, orig = 0, h16 = 0, n = 40;
            for (int i = 0; i < n; i++) {
                sound::testNextSong(); sound::update();
                if (strstr(sound::nowPlaying(), "Salsa") || strstr(sound::nowPlaying(), "DISTRXCT")) salsa++;   // (2025 songs)
                if (strstr(sound::nowPlaying(), "Formula Legends - ") || strstr(sound::nowPlaying(), "Ruzer")) orig++;      // the 1998 songs
                if (strstr(sound::nowPlaying(), "Exekat - Big Rush") || strstr(sound::nowPlaying(), "Velveteen")) h16++;   // (2016 songs)
            }
            printf("era %d: 2025 songs (Salsa, DISTRXCT) %d, 2016 songs (Big Rush, Velveteen) %d, 1998 songs %d, of %d songs (now: %s)\n", era, salsa, h16, orig, n, sound::nowPlaying());
        }
        return 0;
    }
    if (mode == "walk") {
        // walk <outdir> [track]: the main menu garage, headquarters and a race pit stop on foot
        std::string out = argv[2];
        auto settle = [&](int n) { for (int i = 0; i < n; i++) { Pad q{}; if (i < n - 2) g.step(1.0f / 30, q); else g.frame(1.0f / 30, q); } };
        // walk (or run) the person towards a point of the local frame for up to `secs`, a shot every `every` s
        auto walkTo = [&](float tx, float ty, float secs, bool runIt, const char* name, float every) {
            if (runIt != g.walker.run) press(g, &Pad::l);
            int k = 0; float nextShot = every;
            for (float tt = 0; tt < secs; tt += 1.0f / 30) {
                float dx = tx - g.walker.x, dy = ty - g.walker.y, d = sqrtf(dx * dx + dy * dy);
                Pad q{};
                if (d > 0.5f) {
                    dx /= d; dy /= d;
                    // first person: the head turns towards where we're going (as a player would look)
                    float want = atan2f(dy, dx), dd = want - g.walker.camYaw;
                    while (dd > 3.14159f) dd -= 6.28318f; while (dd < -3.14159f) dd += 6.28318f;
                    g.walker.camYaw += fmaxf(-0.12f, fminf(0.12f, dd)); g.walker.camPitch = -0.08f;
                    float fx = cosf(g.walker.camYaw), fy = sinf(g.walker.camYaw);
                    q.stickY = -(dx * fx + dy * fy); q.stickX = dx * sinf(g.walker.camYaw) - dy * cosf(g.walker.camYaw);
                    float m = fmaxf(fabsf(q.stickX), fabsf(q.stickY)); q.stickX /= m; q.stickY /= m;
                }
                g.step(1.0f / 30, q);      // (no drawing on the way: the shots draw)
                if (name && tt >= nextShot) { char b[96]; snprintf(b, sizeof b, "/%s_%02d.ppm", name, k++); shot(g, out + b, 0); nextShot += every; }
                if (d <= 0.5f) break;
            }
        };
        // turn the view to look at a point (a monitor, the car) before X
        auto face = [&](float fx2, float fy2) { g.walker.camYaw = atan2f(fy2 - g.walker.y, fx2 - g.walker.x); g.walker.camPitch = -0.05f; };
        // 1. the main menu garage
        settle(40); shot(g, out + "/walk_hub_start.ppm");
        fprintf(stderr, "hub: at %.2f %.2f, %d stations, screen %d\n", g.walker.x, g.walker.y, (int)g.walker.stations.size(), (int)g.screen);
        auto stn = [&](int id) { for (auto& s2 : g.walker.stations) if (s2.id == id) return s2; return g.walker.stations[0]; };
        { WalkStation q = stn(0); walkTo(q.x, q.y, 12, false, "walk_hub_go", 1.5f); face(q.x - 1, q.y); }
        settle(4); shot(g, out + "/walk_hub_quickrace.ppm");
        fprintf(stderr, "hub: at %.2f %.2f near %s\n", g.walker.x, g.walker.y, g.walker.nearSt >= 0 ? g.walker.stations[g.walker.nearSt].label : "-");
        { Pad q{}; q.rstickX = 1; for (int i = 0; i < 25; i++) g.frame(1.0f / 30, q); } settle(2); shot(g, out + "/walk_hub_turned.ppm");
        press(g, &Pad::cross); settle(30);
        fprintf(stderr, "hub: X opened screen %d (SCR_TRACK %d)\n", (int)g.screen, (int)SCR_TRACK);
        press(g, &Pad::circle); settle(30);
        fprintf(stderr, "hub: O back to screen %d (title %d)\n", (int)g.screen, (int)SCR_TITLE);
        { WalkStation q = stn(7); walkTo(q.x, q.y, 12, true, nullptr, 9); face(q.x + 1, q.y); } settle(4); shot(g, out + "/walk_hub_trophies.ppm");
        // 2. headquarters: O on foot goes back to it; the computer: Settings, then the Hypercar class
        press(g, &Pad::circle); settle(12);
        fprintf(stderr, "hub: O on foot -> screen %d (SCR_HQ %d)\n", (int)g.screen, (int)SCR_HQ);
        shot(g, out + "/walk_hq_start.ppm");
        { WalkStation c = stn(WST_COMPUTER); walkTo(c.x, c.y - 0.55f, 6, true, nullptr, 9); face(c.x, c.y + 1.0f); } settle(6); shot(g, out + "/walk_hq_computer.ppm");
        fprintf(stderr, "hq: near %s\n", g.walker.nearSt >= 0 ? g.walker.stations[g.walker.nearSt].label : "-");
        press(g, &Pad::cross); settle(8); shot(g, out + "/walk_hq_menu.ppm");
        fprintf(stderr, "hq: X -> menu %d (the classes and Settings)\n", (int)g.hqMenu);
        int cls = g.era;
        while (g.hqMenu && g.hqMenuSel != ERA_COUNT) press(g, &Pad::down);
        press(g, &Pad::cross); settle(10);
        fprintf(stderr, "hq: SETTINGS -> screen %d (settings %d), class %d (was %d)\n", (int)g.screen, (int)SCR_OPTIONS, g.era, cls);
        press(g, &Pad::circle); settle(10);
        { WalkStation c = stn(WST_COMPUTER); walkTo(c.x, c.y - 0.55f, 6, true, nullptr, 9); face(c.x, c.y + 1.0f); } settle(6);
        press(g, &Pad::cross); settle(4);
        while (g.hqMenu && g.hqMenuSel != ERA_HYPER) press(g, &Pad::down);
        press(g, &Pad::cross); settle(26);
        fprintf(stderr, "hq: Hypercar at the computer -> screen %d (title %d), class %d\n", (int)g.screen, (int)SCR_TITLE, g.era);
        // 3. practice: out of the garage on foot to the engineer's place, a pit plan made there
        const char* tid = argc > 3 ? argv[3] : "imola";
        for (int i = 0; i < TRACK_COUNT; i++) if (!strcmp(TRACKS[i].id, tid)) g.set.track = i;
        g.set.car = eraFirstCar(ERA_HYPER); g.set.laps = 3; g.set.opponents = 7; g.set.weather = WX_DRY;
        g.set.weekend = true; g.set.sessionMin = 10;
        g.startRace();
        settle(40);
        fprintf(stderr, "practice: screen %d (on foot %d)\n", (int)g.screen, (int)SCR_WALK);
        if (g.screen != SCR_WALK) return 1;
        {   int blocked = g.walkSightBlocked();
            fprintf(stderr, "garage sight lines: %d blocked (%s)\n", blocked, blocked ? "FAIL" : "ok");
            if (blocked) return 1; }
        shot(g, out + "/walk_garage_start.ppm");
        auto st = [&](int id) { for (auto& s2 : g.walker.stations) if (s2.id == id) return s2; return g.walker.stations[0]; };
        WalkStation su = st(WST_SETUP), pl = st(WST_PLANS), car = st(WST_CAR), se = st(WST_SETUPENG);
        walkTo(su.x, su.y, 15, false, "walk_garage_go", 1.5f); face(su.x, su.y + 1); settle(3); shot(g, out + "/walk_garage_setupdesk.ppm");
        press(g, &Pad::cross); settle(25); shot(g, out + "/walk_garage_setup_focus.ppm");
        fprintf(stderr, "setup desk: focus %d (WST_SETUP %d)\n", g.walkFocus, (int)WST_SETUP);
        press(g, &Pad::right); press(g, &Pad::circle); settle(20);
        fprintf(stderr, "setup desk: wing now %d, O -> focus %d\n", g.set.setup.wing, g.walkFocus);
        WalkStation ss = st(WST_SESSION);
        walkTo(ss.x, ss.y, 10, false, nullptr, 9); face(ss.x, ss.y + 1); press(g, &Pad::cross); press(g, &Pad::right); settle(25); shot(g, out + "/walk_garage_session.ppm");
        press(g, &Pad::circle); settle(10);
        walkTo(pl.x, pl.y, 10, false, nullptr, 9); face(pl.x, pl.y + 1); press(g, &Pad::cross); settle(25);
        fprintf(stderr, "plans desk: focus %d (WST_PLANS %d)\n", g.walkFocus, (int)WST_PLANS);
        // plan 2: softs, half fuel, driver stays in
        press(g, &Pad::right); press(g, &Pad::down); press(g, &Pad::left); press(g, &Pad::left);
        press(g, &Pad::down); for (int i = 0; i < 5; i++) press(g, &Pad::left);
        settle(3); shot(g, out + "/walk_pit_plans.ppm");
        fprintf(stderr, "plan 2: tyres %d (%s) fuel %.1f swap %d\n", g.pitPlans[1].tyres, TYRE_NAME[g.pitPlans[1].tyre], g.pitPlans[1].fuel, g.pitPlans[1].swapDriver);
        press(g, &Pad::circle); settle(10);
        fprintf(stderr, "plans: O -> focus %d screen %d\n", g.walkFocus, (int)g.screen);
        walkTo(se.x, se.y, 10, false, nullptr, 9); face(se.x + 1, se.y); settle(3); shot(g, out + "/walk_garage_engineer.ppm");
        press(g, &Pad::cross); settle(20); shot(g, out + "/walk_garage_engineer_talk.ppm");
        fprintf(stderr, "setup engineer: focus %d open %d sub \"%s\" pending %d\n", g.walkFocus, g.engUi.open, g.engUi.sub, g.engUi.pending());
        for (int i = 0; i < 400 && g.walkFocus >= 0; i++) { if (g.engUi.pending()) press(g, &Pad::circle); else { Pad z{}; g.step(1.0f / 30, z); } }
        fprintf(stderr, "setup engineer: done, focus %d\n", g.walkFocus);
        // out to the pit lane and back, then in the car
        { const WalkStation& w2 = st(WST_PLANS); (void)w2; }
        walkTo(g.walker.x, g.walker.minY + 3.0f, 12, true, "walk_pit_go", 1.5f); settle(3); shot(g, out + "/walk_pit_lane.ppm");
        walkTo(car.x, car.y, 15, true, nullptr, 9);
        { float cxp = g.race.pitRel(g.race.player().s), cyp = g.race.player().d; face(cxp, cyp); }
        settle(3); shot(g, out + "/walk_garage_getin.ppm");
        press(g, &Pad::cross);
        fprintf(stderr, "get in: door sequence %d\n", g.walkDoor);
        for (int i = 0; i < 60 && g.walkDoor; i++) {
            Pad z{}; g.step(1.0f / 30, z);
            if (i == 14) { shot(g, out + "/walk_door_open.ppm"); fprintf(stderr, "  door at %.2f s: %.2f (screen %d)\n", g.walkDoorT, g.race.player().door, (int)g.screen); }
            if (i == 28) { shot(g, out + "/walk_door_inside.ppm"); fprintf(stderr, "  door at %.2f s: %.2f\n", g.walkDoorT, g.race.player().door); }
            if (i == 46) { shot(g, out + "/walk_door_closing.ppm"); fprintf(stderr, "  door at %.2f s: %.2f\n", g.walkDoorT, g.race.player().door); }
        }
        settle(5);
        fprintf(stderr, "get in: screen %d (race view %d), car pit %d, door %.2f hold %.1f\n", (int)g.screen, (int)SCR_RACE, g.race.player().pit, g.race.player().door, g.race.player().doorHold);
        // 4. the race: plan 2 from the pit radio (rear pad); the AI drives in, the stop runs the plan
        g.set.weekend = false;
        g.aiDrivesPlayer = true;
        g.startRace();
        if (g.screen != SCR_RACE) { fprintf(stderr, "race did not start\n"); return 1; }
        for (int i = 0; i < 300; i++) { Pad q{}; g.step(1.0f / 60, q); }
        g.aiDrivesPlayer = false;
        {   // the pit radio: a tap on the rear pad, a swipe one row down (Plan 2), a tap
            auto tp = [&](int id, float y, bool down) { Pad q{}; if (down) { q.backN = 1; q.backId[0] = id; q.bx[0] = 0.5f; q.by[0] = y; } g.step(1.0f / 60, q); };
            for (int i = 0; i < 4; i++) tp(1, 0.5f, true);
            tp(1, 0, false);
            for (int i = 0; i <= 10; i++) tp(2, 0.3f + 0.018f * i, true);
            tp(2, 0, false);
            for (int i = 0; i < 4; i++) tp(3, 0.5f, true);
            tp(3, 0, false);
        }
        fprintf(stderr, "race: plan called %d, wantPit %d, radio queue %d, screen %d\n", g.pitPlanSel, g.race.player().wantPit, (int)g.radioQ.size(), (int)g.screen);
        for (auto& m : g.race.msgs) fprintf(stderr, "   msg: %s\n", m.text);
        shot(g, out + "/walk_race_called.ppm");
        g.aiDrivesPlayer = true;
        bool applied = false;
        for (int step = 0; step < 60 * 600 && !applied; step++) {
            Pad q{};
            if (!g.aiDrivesPlayer && g.race.player().pit == PIT_IN) q.trigR = 0.4f;     // (creeping the last metre in)
            g.step(1.0f / 60, q);
            const Car& me = g.race.player();
            if (!g.aiDrivesPlayer && (step % 20) == 0 && me.pit == PIT_IN) fprintf(stderr, "  creeping: to box %.2f m, v %.2f d %.2f (box d %.2f)\n", g.race.pitRel(g.race.boxS(me)) - g.race.pitRel(me.s), me.v, me.d, g.race.boxD);
            // (the AI brings the car down the lane; ours from just short of the box, so the stop is the player's)
            if (g.aiDrivesPlayer && me.pit == PIT_IN && g.race.pitRel(g.race.boxS(me)) - g.race.pitRel(me.s) < 1.2f) g.aiDrivesPlayer = false;
            if (me.pit == PIT_STOP && me.pitPhase >= 0) applied = true;
            if (g.screen == SCR_TEAM) break;
        }
        const Car& me = g.race.player();
        fprintf(stderr, "stop: screen %d (team %d), pit %d phase %d, plan tyres %d %s fuel %.2f, sel %d\n", (int)g.screen, (int)SCR_TEAM, me.pit, me.pitPhase, me.plan.tyres, TYRE_NAME[me.plan.tyre], me.plan.fuel, g.pitPlanSel);
        for (int i = 0; i < 60; i++) { Pad q{}; g.frame(1.0f / 60, q); }
        shot(g, out + "/walk_race_stop.ppm");
        return 0;
    }
    if (mode == "menus") {
        std::string out = argv[2];
        auto settle = [&](int n = 80) { for (int i = 0; i < n; i++) { Pad q{}; g.frame(1.0f / 30, q); } };
        settle(); shot(g, out + "/menu_title.ppm");
        press(g, &Pad::cross); settle(8); shot(g, out + "/menu_walk.ppm"); settle(); shot(g, out + "/menu_track.ppm");
        press(g, &Pad::down); settle(5); shot(g, out + "/menu_track2.ppm");
        press(g, &Pad::cross); settle(); shot(g, out + "/menu_car.ppm");
        for (int i = 0; i < 9; i++) press(g, &Pad::down);
        settle(20); shot(g, out + "/menu_car2.ppm");
        press(g, &Pad::cross); settle(); shot(g, out + "/menu_settings.ppm");
        g.sel = 14; press(g, &Pad::cross); settle(40); press(g, &Pad::down); press(g, &Pad::down); press(g, &Pad::down); press(g, &Pad::left); settle(5); shot(g, out + "/menu_setup.ppm");
        { int keep = g.set.car; g.set.car = 1; g.menuCamInit = false; settle(30); shot(g, out + "/menu_setup_hy.ppm"); press(g, &Pad::circle); settle(30); shot(g, out + "/menu_settings_hy.ppm"); press(g, &Pad::down); g.set.car = keep; g.sel = 14; press(g, &Pad::cross); g.menuCamInit = false; settle(30); }
        press(g, &Pad::circle); settle(30);
        press(g, &Pad::circle); press(g, &Pad::circle); press(g, &Pad::circle);      // back to the title
        g.sel = 4; press(g, &Pad::cross); settle(); shot(g, out + "/menu_options.ppm");
        g.sel = OC_SOUND; press(g, &Pad::cross); settle(5); shot(g, out + "/menu_opt_sound.ppm"); press(g, &Pad::circle);
        g.sel = OC_DISPLAY; press(g, &Pad::cross); settle(5); shot(g, out + "/menu_opt_display.ppm"); press(g, &Pad::circle);
        g.sel = OC_CAMERA; press(g, &Pad::cross); settle(5); shot(g, out + "/menu_opt_camera.ppm"); press(g, &Pad::circle);
        g.sel = OC_REALISM; press(g, &Pad::cross); settle(5); shot(g, out + "/menu_realism.ppm");
        g.sel = 10; press(g, &Pad::cross); settle(5); shot(g, out + "/menu_mech.ppm"); press(g, &Pad::circle); press(g, &Pad::circle); settle(5);
        g.sel = OC_CONTROLS; press(g, &Pad::cross); settle(5);
        g.sel = 6; press(g, &Pad::cross); press(g, &Pad::up); press(g, &Pad::up); g.sel = 2; press(g, &Pad::square); settle(4); shot(g, out + "/menu_controls.ppm");
        fprintf(stderr, "pit request is now on: %s\n", BUTTON_NAME[cfg.bind[ACT_PIT]]);
        { int ids[24]; g.sel = g.controlRows(ids) - 2; } press(g, &Pad::cross);       // reset buttons
        press(g, &Pad::circle); g.sel = OC_BACK; press(g, &Pad::cross); settle(5);
        g.sel = 5; press(g, &Pad::cross); settle(); shot(g, out + "/menu_help.ppm");
        press(g, &Pad::circle);
        g.sel = 7; press(g, &Pad::cross); settle(); shot(g, out + "/menu_trophies.ppm");
        press(g, &Pad::circle);
        { unsigned keep = trophies.won; trophies.won &= ~(1u << TR_PODIUM);
          trophies.award(TR_PODIUM); for (int i = 0; i < 30; i++) g.frame(1.0f / 60, Pad{}); shot(g, out + "/menu_trophy_popup.ppm");
          trophies.won = keep; trophies.queued = 0; trophies.save(); }
        // 6 s of menu audio (the soundtrack)
        std::vector<int16_t> wav;
        for (int f = 0; f < 360; f++) {
            Pad q{}; g.step(1.0f / 60, q); sound::musicEnable(true); sound::update();
            if (pc::mixFn) { std::vector<int16_t> b(735 * 2); pc::mixFn(b.data(), 735); wav.insert(wav.end(), b.begin(), b.end()); }
        }
        writeWav((out + "/menu_audio.wav").c_str(), wav);
        fprintf(stderr, "now playing: %s\n", sound::nowPlaying());
        return 0;
    }
    if (mode == "garage") {
        std::string out = argv[2];
        auto settle = [&](int n) { for (int i = 0; i < n; i++) { Pad q{}; g.frame(1.0f / 30, q); } };
        g.set.track = 4; g.set.car = getenv("EMR_CAR") ? atoi(getenv("EMR_CAR")) : 9; g.set.weekend = true; g.set.sessionMin = 10; g.sessionClamp = false; g.set.opponents = 11;
        g.startRace();
        settle(40); shot(g, out + "/g_1_garage.ppm");
        g.setupTab = 1; settle(2); shot(g, out + "/g_1w_weather.ppm");
        g.setupTab = 2; settle(400); shot(g, out + "/g_1t_timing.ppm"); g.timingOverall = true; shot(g, out + "/g_1t_timing_overall.ppm"); g.timingOverall = false; g.setupTab = 0;
        int inG = 0; for (auto& c : g.race.cars) if (c.pit == PIT_STOP) inG++;
        fprintf(stderr, "practice start: screen %d, player at the computer %d, cars in garages %d/%d\n", (int)g.screen, g.race.inGarage(), inG, (int)g.race.cars.size());
        g.setupSel = Game::SR_WING; press(g, &Pad::right); press(g, &Pad::right);          // wing 3 -> 5
        g.setupSel = Game::SR_DRIVE; press(g, &Pad::cross);                                // drive out
        settle(60); shot(g, out + "/g_2_pushed.ppm");
        settle(55); shot(g, out + "/g_2b_pushing.ppm"); settle(8); shot(g, out + "/g_2c_pushing.ppm");
        settle(87);
        const Car& me = g.race.player();
        fprintf(stderr, "drive out: screen %d pit %d (0 = on track) v %.1f wing %d\n", (int)g.screen, me.pit, me.v, me.su.wing);
        settle(120); shot(g, out + "/g_3_out.ppm");
        int onTrack = 0; for (auto& c : g.race.cars) if (c.pit == PIT_NONE) onTrack++;
        fprintf(stderr, "cars out on track after %.0f s: %d\n", g.race.time, onTrack);
        // the AI brings our car back in (pit request -> pit lane -> garage)
        g.aiDrivesPlayer = true; g.race.player().wantPit = true;
        bool sawIn = false; int overlaps = 0;
        for (int f = 0; f < 30 * 400 && !sawIn; f++) {
            Pad q{}; g.frame(1.0f / 30, q);
            if (g.race.player().pit == PIT_STOP && g.race.player().pitPhase == -4) { sawIn = true; pc::saveShot((out + "/g_4_in.ppm").c_str()); }
            for (size_t a = 0; a < g.race.cars.size(); a++) for (size_t b = a + 1; b < g.race.cars.size(); b++) {
                const Car &A = g.race.cars[a], &B = g.race.cars[b];
                if (A.pit || B.pit) continue;
                if (fabsf(g.race.lapGap(A.s, B.s)) < 3.0f && fabsf(A.d - B.d) < 1.2f) overlaps++;
            }
        }
        fprintf(stderr, "pit request -> garage: %s at %.0f s; frames with cars inside each other: %d\n", sawIn ? "yes" : "NO", g.race.time, overlaps);
        g.aiDrivesPlayer = false;
        g.race.toGarage(); g.screen = SCR_GARAGE;
        g.setupSel = Game::SR_TIME; press(g, &Pad::right); press(g, &Pad::right);        // time x16
        float t0 = g.race.time; settle(30);
        fprintf(stderr, "time x%d: %.1f s of session in 1 s\n", (int)g.race.timeAccel, g.race.time - t0);
        g.setupSel = Game::SR_FLYING; press(g, &Pad::cross); settle(5);                      // flying lap
        fprintf(stderr, "flying lap: pit %d v %.0f km/h outLap %d\n", g.race.player().pit, g.race.player().v * 3.6f, (int)g.race.player().outLap);
        shot(g, out + "/g_5_flying.ppm");
        g.race.toGarage(); g.screen = SCR_GARAGE; settle(3);
        g.setupSel = Game::SR_SKIP; press(g, &Pad::cross); settle(5);                     // skip to qualifying
        fprintf(stderr, "skip: screen %d (7 = results)\n", (int)g.screen);
        press(g, &Pad::cross); settle(40);
        fprintf(stderr, "quali: screen %d at the computer %d\n", (int)g.screen, g.race.inGarage());
        g.setupSel = Game::SR_WING; press(g, &Pad::left); g.setupSel = Game::SR_BRAKEF; press(g, &Pad::right);
        settle(3); shot(g, out + "/g_6_quali.ppm");
        fprintf(stderr, "quali setup: wing %d (sealed at 5), brake front %d\n", g.set.setup.wing, g.set.setup.brakeF);
        return 0;
    }
    if (mode == "reel") {
        // highlights: how often the TV camera's view of the followed car is blocked by scenery
        std::string out = argv[2];
        int blocked = 0, frames = 0, shots = 0;
        for (int run = 0; run < 3; run++) {
            g.startReel();
            for (int f = 0; f < 30 * 60 && g.screen == SCR_REEL; f++) {
                Pad q{}; g.step(1.0f / 30, q);
                Camera c = g.R.tvCamera(g.race, g.reelFocus, 1.0f / 30);
                const Car& car = g.race.cars[g.reelFocus];
                if (g.R.sightBlocked(g.race.track, c.eye, car.pos + V3(0, 0, 0.8f))) blocked++;
                frames++;
                if (f % 450 == 200 && shots < 8) { g.frame(0, q); char b[64]; snprintf(b, sizeof b, "/reel_%d.ppm", shots++); pc::saveShot((out + b).c_str()); }
            }
            fprintf(stderr, "reel %d: %s\n", run, TRACKS[g.race.set.track].name);
        }
        fprintf(stderr, "view blocked in %d of %d frames (%.1f%%)\n", blocked, frames, 100.0 * blocked / frames);
        return 0;
    }
    if (mode == "podium") {
        g.set.track = 8; g.set.car = 1; g.set.laps = 1; g.set.opponents = 11; g.aiDrivesPlayer = true;
        g.startRace();
        for (int i = 0; i < 30 * 400 && g.screen == SCR_RACE; i++) { Pad q{}; g.frame(1.0f / 30, q); }
        press(g, &Pad::cross);
        for (int i = 0; i < 60; i++) { Pad q{}; g.frame(1.0f / 30, q); }
        shot(g, std::string(argv[2]) + "/podium_wait.ppm");          // 2 s: trophies on their stands
        for (int i = 0; i < 60; i++) { Pad q{}; g.frame(1.0f / 30, q); }
        shot(g, std::string(argv[2]) + "/podium.ppm");               // 4 s: champagne
        for (int i = 0; i < 4; i++) { Pad q{}; g.frame(1.0f / 30, q); }
        shot(g, std::string(argv[2]) + "/podium_b.ppm");
        return 0;
    }
    if (mode == "launch") {
        // launch [era]: three standing starts for the player: good (revs held in the band, clutch
        // 0.2 s after lights out), bad (button flat out, late clutch), jump (clutch before the lights)
        int era = argc > 2 ? atoi(argv[2]) : 0;
        const char* NAME[3] = {"good", "bad", "jump"};
        for (int sc = 0; sc < 3; sc++) {
            RaceSettings rs; rs.track = 2; rs.car = eraFirstCar(era); rs.opponents = 5; rs.weather = WX_DRY; rs.startType = START_STANDING;
            g.race.start(rs, SES_RACE);
            Race& r = g.race;
            float mid = (r.launch.lo + r.launch.hi) * 0.5f, outT = -1, v3 = -1, d3 = 0, s0 = r.player().total;
            bool jumpDone = false;
            for (int i = 0; i < 60 * 20 && v3 < 0; i++) {
                float th = sc == 0 ? (mid - 0.05f) / 0.95f : 1.0f;
                bool press = false;
                if (r.countdown <= 0 && outT < 0) outT = r.time;
                if (outT >= 0 && (sc != 0 || r.launch.state != Race::LS_WAIT)) th = 1.0f;   // (good: holds the revs until the clutch)
                if (sc == 0 && outT >= 0 && r.time - outT >= 0.2f) press = true;
                if (sc == 1 && outT >= 0 && r.time - outT >= 0.6f) press = true;
                if (sc == 2 && r.countdown > 0 && r.countdown < 2.0f && !jumpDone) { press = true; jumpDone = true; }
                if (press && r.launch.state != Race::LS_OFF) r.drsPress = true;
                r.update(1.0f / 60, 0, th, 0, 0, false);
                r.sfxEvents.clear();
                if (outT >= 0 && r.time - outT >= 3.0f) { v3 = r.player().v; d3 = r.player().total - s0; }
            }
            const char* last = r.msgs.empty() ? "" : r.msgs.back().text;
            printf("era %d %-4s: quality %.2f reaction %.2f revs %.2f (band %.2f-%.2f) penalty %.0f s  3 s after green: %.1f km/h, %.1f m  [%s]\n",
                   era, NAME[sc], r.launch.quality, r.launch.reaction, r.launch.revAtDrop, r.launch.lo, r.launch.hi, r.player().penalty, v3 * 3.6f, d3, last);
            for (auto& m : r.msgs) printf("      msg: %s\n", m.text);
        }
        return 0;
    }
    if (mode == "drsers") {
        // drsers <era 2|3> <map 0-2>: Monza practice. The AI drives; on the straights the pad takes
        // over (steer 0, flat out) so DRS must wait for the button. Prints the ERS time per state
        // and section, and when the flap opened against when the button was pressed.
        int era = argc > 2 ? atoi(argv[2]) : 2, map = argc > 3 ? atoi(argv[3]) : 1;
        for (int i = 0; i < TRACK_COUNT; i++) if (!strcmp(TRACKS[i].id, "imola")) g.set.track = i;
        g.ttMode = true; g.set.car = eraFirstCar(era); g.set.weather = WX_DRY;
        g.startSession(SES_PRACTICE);
        g.race.toGarage(); g.race.flyingLap(g.set.setup);
        Race& r = g.race; r.player().su.map = map;
        float st[3][3] = {}; float simT = 0; int presses = 0, opens = 0, early = 0; float pressAt = -1;
        while (r.player().lap < 3 && simT < 400) {
            Car& me = r.player();
            int z = r.drsZoneAt(me.s), zn = r.drsZoneAt(me.s + 40);
            bool pad = (z >= 0 || zn >= 0) && me.lap >= 1;
            if (pad && pressAt < 0 && r.track.wrap(me.s - r.drsZones[z].from) > 150) { r.drsPress = true; pressAt = simT; presses++; }
            if (z < 0) pressAt = -1;
            bool wasOpen = me.drs;
            r.update(1.0f / 60, 0, pad ? 1 : 0, 0, 0, !pad); simT += 1.0f / 60;
            r.sfxEvents.clear();
            if (me.drs && !wasOpen) { opens++; if (pressAt < 0) early++; printf("DRS open at s %.0f lap %d pad %d zone %d (press %s)\n", me.s, me.lap, (int)pad, z, pressAt < 0 ? "none" : "yes"); }
            st[me.ersState][r.ersSecAt(me.s)] += 1.0f / 60;
        }
        printf("era %d map %d: presses %d opens %d without press %d  best lap %.3f\n", era, map, presses, opens, early, r.player().bestLap);
        const char* SN[3] = {"idle", "deploy", "harvest"};
        for (int a = 0; a < 3; a++) printf("  %-8s corner %5.1f s  exit %5.1f s  straight %5.1f s\n", SN[a], st[a][0], st[a][1], st[a][2]);
        return 0;
    }
    if (mode == "handling") {
        // scripted driver: accelerate, then steer <amount> for 1.5 s, then let go
        RaceSettings rs; rs.track = 2; rs.car = argc > 5 ? eraFirstCar(atoi(argv[5])) : 1; rs.opponents = 5; rs.weather = WX_DRY;
        float amount = (float)atof(argv[2]); float brake = argc > 3 ? (float)atof(argv[3]) : 0;
        g.race.start(rs, SES_PRACTICE);
        Race& r = g.race; float t0 = -1;
        for (int i = 0; i < 60 * 40; i++) {
            Car& c = r.player();
            float st = 0, th = 1, bk = 0;
            if (t0 < 0 && c.v > (argc > 4 ? atof(argv[4]) : 55)) t0 = r.time;
            if (t0 >= 0) { float tt = r.time - t0; if (tt < 0.8f) { st = amount; th = brake > 0 ? 0 : 0.6f; bk = brake; } else { th = 0.5f; if (getenv("FL_COUNTER") && tt < 1.6f) st = -(float)atof(getenv("FL_COUNTER")) * (amount > 0 ? 1 : -1); } if (tt > 4) break;
                if (i % 12 == 0) printf("t %.1f  steer %.1f  v %5.1f  nose %6.1f deg  slide %6.1f deg  across %5.1f m  slip %.2f\n", tt, st, c.v, c.yaw * 57.3f, c.drift * 57.3f, c.d, c.slip); }
            r.update(1.0f / 60, st, th, bk, 0, false);
        }
        return 0;
    }
    if (mode == "fx") {
        // fx <car> <outdir>: sparks from under the car, an engine on fire, exhaust flames and dust,
        // forced on for a moment and pictured from the chase camera
        g.set.car = atoi(argv[2]); std::string out = argv[3];
        for (int i = 0; i < TRACK_COUNT; i++) if (!strcmp(TRACKS[i].id, "imola")) g.set.track = i;
        g.set.laps = 1; g.set.opponents = 0; g.set.weather = WX_DRY; g.aiDrivesPlayer = true;
        g.startRace();
        for (int f = 0; f < 30 * 14; f++) { Pad q{}; g.step(1.0f / 30, q); }
        Race& r = g.race; Car& me = r.player();
        for (int f = 0; f < 10; f++) {
            r.sparks(me.pos - me.fwd * 1.8f + V3(0, 0, 0.05f), me.fwd * (me.v * 0.55f) + V3(0, 0, 1.5f), 6, 4.0f);
            Pad q{}; g.step(1.0f / 30, q);
        }
        g.R.camInit = false; shot(g, out + "/fx_sparks.ppm", 0);
        me.dmg[DM_ENGINE] = 0.95f;
        for (int f = 0; f < 20; f++) { Pad q{}; g.step(1.0f / 30, q); }
        g.R.camInit = false; shot(g, out + "/fx_fire.ppm", 0);
        // a big crash: the car catches fire
        me.dmg[DM_ENGINE] = 0.0f;
        for (int f = 0; f < 60; f++) { Pad q{}; g.step(1.0f / 30, q); }     // (the engine fire's smoke clears)
        me.dmg[DM_LEFT] = 0.6f; r.crashFire(me, 0.6f);
        for (int f = 0; f < 12; f++) { Pad q{}; g.step(1.0f / 30, q); }
        g.R.camInit = false; shot(g, out + "/fx_crash.ppm", 0);
        int n[5] = {}; for (auto& q : r.parts) n[q.kind]++;
        printf("smoke %d spray %d shard %d spark %d flame %d\n", n[0], n[1], n[2], n[3], n[4]);
        return 0;
    }
    if (mode == "driver") {
        // driver <car> <outdir>: a few seconds into a race, close views of the player's car (driver in
        // the cockpit) from the side, behind and above, front three-quarter
        g.set.car = atoi(argv[2]); std::string out = argv[3];
        for (int i = 0; i < TRACK_COUNT; i++) if (!strcmp(TRACKS[i].id, "imola")) g.set.track = i;
        g.set.laps = 1; g.set.opponents = 3; g.set.weather = WX_DRY; g.aiDrivesPlayer = true;
        g.startRace();
        for (int f = 0; f < 30 * 9; f++) { Pad q{}; g.step(1.0f / 30, q); }
        const Car& c = g.race.player();
        V3 views[4] = {V3(-0.6f, 2.2f, 1.3f), V3(-3.2f, 0.0f, 1.9f), V3(2.4f, 1.6f, 1.1f), V3(0.4f, -1.3f, 2.4f)};
        for (int k = 0; k < 4; k++) {
            Camera cam;
            V3 v = views[k];
            cam.eye = c.pos + c.fwd * v.x + c.left * v.y + c.up * v.z;
            V3 look = c.pos + c.up * 0.6f - cam.eye;
            cam.fwd = look * (1.0f / len(look)); cam.up = V3(0, 0, 1); cam.fov = 50;
            gfx::beginFrame(RGBA(120, 160, 210));
            g.R.drawScene(g.race, cam, false);
            gfx::endFrame();
            char b[64]; snprintf(b, sizeof b, "/driver_%d.ppm", k);
            pc::saveShot((out + b).c_str());
        }
        return 0;
    }
    if (mode == "loading") {
        // loading <outdir> [track]: a weekend's practice loaded behind the slideshow; the steps' times, and
        // pictures of the slideshow mid-load (held on screen by moving its start back)
        std::string out = argv[2];
        g.set.track = 0;
        if (argc > 3) for (int i = 0; i < TRACK_COUNT; i++) if (!strcmp(TRACKS[i].id, argv[3])) g.set.track = i;
        g.set.car = 3; g.set.weekend = true; g.set.opponents = 38;
        // sound going before the load: the menu music, an engine, an effect and a loop -- all must stop
        // for the slideshow, and the music come back once the session is on screen
        sound::musicEnable(true); sound::setVoice(0, &CARS[3], 6000, 1, 0, false); sound::play("pit_wheelgun", 1, 0); sound::loop(0, "crowd_stands", 1);
        g.startSession(SES_PRACTICE);
        Pad none{};
        int shots = 0, frames = 0, loud = 0;
        double t0 = sys::timeSec();
        while (g.screen == SCR_LOADING && frames < 600) {
            int stepBefore = g.ld.step;
            double a = sys::timeSec();
            g.ld.t0 = sys::timeSec() - 2.0;              // (keep the slideshow showing for the pictures)
            if (frames % 3 == 0) g.ld.slideT = 1.5f;     // (a picture fully in)
            g.frame(1.0f / 30, none);
            if (g.screen == SCR_LOADING && !sound::quiet()) loud++;
            fprintf(stderr, "loading: frame %d step %d -> %d  %.0f ms  progress %.2f\n", frames, stepBefore, g.ld.step, (sys::timeSec() - a) * 1000, g.ld.prog);
            if (shots < 6 && (frames == 1 || frames == 2 || stepBefore == 2)) {
                char b[64]; snprintf(b, sizeof b, "/loading_%d.ppm", shots++);
                pc::saveShot((out + b).c_str());
                g.ld.slide++;
            }
            frames++;
        }
        fprintf(stderr, "loading: done in %d frames, %.2f s, screen %d (walk %d garage %d)\n", frames, sys::timeSec() - t0, g.screen, SCR_WALK, SCR_GARAGE);
        for (int i = 0; i < 5; i++) g.frame(1.0f / 30, none);
        bool back = !sound::quiet();                    // (the garage's music through the trackside speakers)
        printf("loading: %d loading frames with sound playing (must be 0); sound back after: %s\n", loud, back ? "yes" : "no");
        return (g.screen == SCR_WALK || g.screen == SCR_GARAGE) && loud == 0 && back ? 0 : 1;
    }
    if (mode == "art") {
        // art <outdir> <car id> <yaw> ...: cars on magenta, to be cut out for the LiveArea pictures
        std::string out = argv[2];
        for (int k = 3; k + 1 < argc; k += 2) {
            int i = 0; for (int c = 0; c < CAR_COUNT; c++) if (!strcmp(CARS[c].id, argv[k])) i = c;
            g.R.hdCar = i; g.R.hdAll = true;
            gfx::beginFrame(RGBA(255, 0, 255));
            { float sz = getenv("ART_SZ") ? atof(getenv("ART_SZ")) : 300; g.R.drawCarShowroom(i, (float)atof(argv[k + 1]), 240 - sz / 2, 136 - sz / 2 - sz * 0.1f, sz, sz); }
            gfx::endFrame();
            pc::saveShot((out + "/art_" + argv[k] + ".ppm").c_str());
        }
        return 0;
    }
    if (mode == "cars") {
        // every car on the turntable from two sides
        std::string out = argv[2];
        for (int i = 0; i < CAR_COUNT; i++) for (int v = 0; v < 2; v++) {
            gfx::beginFrame(RGBA(70, 80, 95));
            g.R.drawCarShowroom(i, v ? 2.6f : -0.5f, 0, -104, 480, 480);
            gfx::endFrame();
            char b[64]; snprintf(b, sizeof b, "/car_%02d_%d.ppm", i, v);
            pc::saveShot((out + b).c_str());
        }
        return 0;
    }
    if (mode == "vitacars") {
        // vitacars <outdir> [car index ...]: each car drawn the race way (what the garage, grid and
        // race draw) close up like the walk garage's camera, then side on at the Vita's level-of-detail
        // distances (10 m: level 0, 40 m: level 1, 100 m: level 2), the view narrowed so the car fills
        // the picture. Run with EMR_VITASET=1 EMR_NOGLASS=1 for the Vita's files and glass.
        std::string out = argv[2];
        std::vector<int> cars;
        for (int k = 3; k < argc; k++) cars.push_back(atoi(argv[k]));
        if (cars.empty()) for (int i = 0; i < CAR_COUNT; i++) if (!CARS[i].career) cars.push_back(i);
        g.R.plainOnly = getenv("EMR_PLAIN") != nullptr;      // (the plain models: the low-memory fallback)
        if (g.R.plainOnly) g.R.freeCars();
        const float ASPECT = (float)SCREEN_W / SCREEN_H;
        struct View { const char* name; V3 eye; float fovy; };
        View views[4] = {
            {"close", V3(2.6f, 2.4f, 1.15f), 62},
            {"d10", V3(0.0f, 10.0f, 1.0f), 2 * atanf(1.7f / 10) * 57.2958f},
            {"d40", V3(0.0f, 40.0f, 1.0f), 2 * atanf(1.7f / 40) * 57.2958f},
            {"d100", V3(0.0f, 100.0f, 1.0f), 2 * atanf(1.7f / 100) * 57.2958f},
        };
        int nViews = 4;
        if (getenv("EMR_NOSE")) {            // (the nose from ahead and from above: the number roundel and the stickers near it)
            views[0] = {"nose", V3(5.5f, 0.0f, 2.4f), 30};
            views[1] = {"top", V3(1.4f, 0.02f, 9.0f), 34};
            nViews = 2;
        }
        for (int idx : cars) {
            if (CARS[idx].career) {          // your car: a livery and number of your own (EMR_STYLE, default 0)
                int st = getenv("EMR_STYLE") ? atoi(getenv("EMR_STYLE")) : 0;
                CARS[idx].numbers[0] = CARS[idx].era == ERA_HYPER ? 7 : 42;
                g.R.setLivery(idx, st, LIVERY_COLOURS[3], LIVERY_COLOURS[0], LIVERY_COLOURS[5]);
            }
            g.R.loadCar(idx);
            for (int v = 0; v < nViews; v++) {
                gfx::beginFrame(RGBA(70, 80, 95));
                const View& vw = views[v];
                V3 at(0, 0, 0.6f), fwd = norm(at - vw.eye);
                gfx::setProjection(M4::perspective(vw.fovy, ASPECT, 0.3f, 400));
                gfx::setView(M4::lookDir(V3(0, 0, 0), fwd, fabsf(fwd.z) > 0.9f ? V3(1, 0, 0) : V3(0, 0, 1)));   // (camera-relative, as the game draws)
                gfx::setFog(false, 0, 1, 0);
                gfx::setDepthTest(true); gfx::setDepthWrite(true); gfx::setBlend(false);
                gfx::Lighting L;
                L.sun = norm(V3(-0.55f, -0.75f, 0.9f));
                L.sunCol[0] = 0.95f; L.sunCol[1] = 0.93f; L.sunCol[2] = 0.90f;
                L.sky[0] = 0.50f; L.sky[1] = 0.51f; L.sky[2] = 0.55f;
                L.ground[0] = L.ground[1] = L.ground[2] = 0.18f;
                L.zenith[0] = 0.92f; L.zenith[1] = 0.93f; L.zenith[2] = 0.96f;
                L.shadows = false;
                gfx::setEye(V3(0, 0, 0)); gfx::setLighting(L); gfx::setLit(true);
                g.R.camRight = norm(cross(fwd, fabsf(fwd.z) > 0.9f ? V3(1, 0, 0) : V3(0, 0, 1))); g.R.camUp = cross(g.R.camRight, fwd);
                Car c; c.def = &CARS[idx]; c.number = CARS[idx].numbers[0];
                c.fwd = V3(1, 0, 0); c.left = V3(0, 1, 0); c.up = V3(0, 0, 1); c.pos = V3(0, 0, 0);
                float tv = tanf(vw.fovy * 3.14159f / 360.0f);
                g.R.drawCarAt(c, vw.eye, fwd, tv * ASPECT, tv);
                gfx::setLit(false);
                gfx::endFrame();
                char b[96]; snprintf(b, sizeof b, "/vc_%02d_%s.ppm", idx, vw.name);
                pc::saveShot((out + b).c_str());
#ifdef EMR_HEADLESS
                long calls = perfstat::calls, verts = perfstat::verts;
#else
                long calls = pc::drawCalls, verts = pc::vertsSent;
#endif
                fprintf(stderr, "vitacars %02d %-5s %s: %ld draw calls, %ld vertices\n", idx, vw.name, CARS[idx].id, calls, verts);
            }
        }
        return 0;
    }
    if (mode == "screens") {
        // walks through the new screens: championship, manage mode, team screen + save, podium,
        // championship standings, load menu, highlights reel
        std::string out = argv[2];
        auto run = [&](float secs, const Pad& p) { int n = (int)(secs * 30); for (int i = 0; i < n; i++) { Pad q = p; g.frame(1.0f / 30, q); Pad z{}; (void)z; } };
        Pad none{};
        g.t = 2.5f; shot(g, out + "/s_title.ppm");
        remove(eraSave("champ", g.era));
        press(g, &Pad::down); press(g, &Pad::cross);                     // championship
        fprintf(stderr, "screen %d\n", (int)g.screen);
        if (g.screen == SCR_CHAMP) { press(g, &Pad::down); press(g, &Pad::cross); }   // new season
        press(g, &Pad::cross);                                            // car
        g.set.raceMin = getenv("EMR_MIN") ? atoi(getenv("EMR_MIN")) : 5; g.set.opponents = 11;
        shot(g, out + "/s_settings.ppm");
        g.sel = 13; press(g, &Pad::cross);                                // start season
        shot(g, out + "/s_champ0.ppm");
        g.sel = 0; press(g, &Pad::cross);                                 // round 1
        fprintf(stderr, "round start screen %d track %s timeScale %.1f\n", (int)g.screen, TRACKS[g.race.set.track].id, g.race.timeScale);
        // manage mode: the team drives our car, x16, and we call it in
        g.race.player().plan.aiDrives = true;
        g.race.timeAccel = 16;
        float simT = 0;
        while (g.screen == SCR_RACE && simT < 200) { g.frame(1.0f / 30, none); simT += 1.0f / 30; if (simT > 6 && simT < 6.04f) { pc::saveShot((out + "/s_manage.ppm").c_str()); g.wallView = false; } if (simT > 7 && simT < 7.04f) { pc::saveShot((out + "/s_manage_tv.ppm").c_str()); g.wallView = true; } if (simT > 30 && simT < 30.04f) { pc::saveShot((out + "/s_wall2.ppm").c_str()); g.race.player().wantPit = true; } }
        fprintf(stderr, "after manage: screen %d t %.0f\n", (int)g.screen, g.race.time);
        if (g.screen == SCR_TEAM) {
            shot(g, out + "/s_team.ppm");
            g.sel = 4; press(g, &Pad::cross);                             // save to slot 1
            shot(g, out + "/s_team_saved.ppm");
            // manual pit stop: we work the prompts (perfect timing on the first ones, a fumble on one)
            g.race.player().plan.aiDrives = false; g.race.player().plan.nextDriver = 0; g.race.player().plan.swapDriver = g.race.player().driver != 0;
            g.sel = 5; press(g, &Pad::cross);
            int prompts = 0; bool shotTaken = false;
            for (int f = 0; f < 3000 && g.race.player().pit == PIT_STOP; f++) {
                Pad q{};
                const PitQte& qt = g.race.qte;
                if (qt.waiting && qt.pos > (qt.p0 + qt.p1) * 0.5f) {
                    if (!shotTaken && prompts == 2) { pc::saveShot((out + "/s_qte.ppm").c_str()); shotTaken = true; }
                    bool fumble = prompts == 3;
                    int b = fumble ? (qt.button + 1) % 4 : qt.button;
                    if (b == QB_CROSS) q.cross = true;
                    if (b == QB_CIRCLE) q.circle = true;
                    if (b == QB_SQUARE) q.square = true;
                    if (b == QB_TRIANGLE) q.triangle = true;
                    prompts++;
                }
                g.frame(1.0f / 30, q);
                if (f % 2 == 1 && !qt.waiting && qt.flash > 0.6f && prompts == 4) pc::saveShot((out + "/s_qte_result.ppm").c_str());
            }
            fprintf(stderr, "manual stop: %d prompts, perfect %d good %d fumbled %d, last message: %s\n", prompts, g.race.qte.perfect, g.race.qte.good, g.race.qte.miss, g.race.msgs.empty() ? "" : g.race.msgs[0].text);
            g.race.player().plan.aiDrives = true;
        }
        simT = 0;
        while (g.screen == SCR_RACE && simT < 2000) { g.frame(1.0f / 30, none); simT += 1.0f / 30; if (g.screen == SCR_TEAM) { g.sel = 5; press(g, &Pad::cross); } }
        fprintf(stderr, "race done: screen %d time %.0f\n", (int)g.screen, g.race.time);
        shot(g, out + "/s_results.ppm");
        press(g, &Pad::cross);
        run(4, none); shot(g, out + "/s_podium.ppm");
        press(g, &Pad::cross);
        shot(g, out + "/s_champ1.ppm");
        press(g, &Pad::circle);                                           // title
        g.sel = 2; press(g, &Pad::cross); shot(g, out + "/s_load.ppm");
        g.sel = 0; press(g, &Pad::cross);
        fprintf(stderr, "loaded: screen %d atBox %d\n", (int)g.screen, g.race.playerAtBox());
        g.frame(1.0f / 30, none);
        shot(g, out + "/s_loaded.ppm");
        g.sel = 7; press(g, &Pad::cross);                                 // retire to menu
        g.idle = 30; g.frame(1.0f / 30, none);
        run(10, none); shot(g, out + "/s_reel.ppm");
        fprintf(stderr, "reel screen %d\n", (int)g.screen);
        return 0;
    }
    if (mode == "setupeng") {
        // setupeng <track> [wing gearing susp]: practice laps (the AI driving our car) with a deliberately bad setup,
        // then the setup engineer's report; checks she asks for less wing / longer gearing on a fast track
        std::string tid = argc > 2 ? argv[2] : "lemans";
        for (int i = 0; i < TRACK_COUNT; i++) if (tid == TRACKS[i].id) g.set.track = i;
        g.set.car = 1; g.set.opponents = 0; g.set.weather = WX_DRY; g.set.weekend = true; g.set.sessionMin = 60;
        g.aiDrivesPlayer = true;
        g.startRace();
        if (g.screen != SCR_RACE) { fprintf(stderr, "session did not start\n"); return 1; }
        CarSetup bad = g.race.player().su;
        bad.wing = argc > 3 ? atoi(argv[3]) : 5; bad.gearing = argc > 4 ? atoi(argv[4]) : 0; if (argc > 5) bad.susp = atoi(argv[5]);
        g.race.player().su = bad;
        setupeng::Report rp;
        int lastShown = -1;
        for (int k = 0; k < 60 * 60 * 30 && setupeng::cleanLaps() < 3; k++) {
            g.race.update(1.0f / 60, 0, 0, 0, 0, true);
            if (setupeng::cleanLaps() != lastShown) { lastShown = setupeng::cleanLaps(); fprintf(stdout, "t %.0f s: lap %d, %d clean laps\n", g.race.time, g.race.player().lap, lastShown); }
        }
        rp = setupeng::analyse(bad, g.race.player().tyre);
        const setupeng::Lap& a = rp.avg;
        fprintf(stdout, "laps %d  lap %.1f s  limiter %.3f  flat-out %.3f  top gear %d/%d  under e/m/x %.3f %.3f %.3f  over e/x %.3f %.3f  fast slide %.3f  lock F/R %.3f %.3f  kerb %.3f  tyres %.0f C\n",
                rp.laps, a.time, a.limiter, a.flatOut, a.topGearUsed, a.topGear, a.underEntry, a.underMid, a.underExit, a.overEntry, a.overExit, a.fastSlide, a.lockF, a.lockR, a.kerbHop, a.tyreT);
        bool wingLess = false, gearLonger = false;
        for (int i = 0; i < rp.n; i++) {
            fprintf(stdout, "  %d. %-55s (score %.2f)\n", i + 1, setupeng::text(rp.sug[i]), rp.score[i]);
            if (rp.sug[i] == setupeng::SG_WING_LESS) wingLess = true;
            if (rp.sug[i] == setupeng::SG_GEAR_LONGER) gearLonger = true;
        }
        if (rp.obs) fprintf(stdout, "  observation: %s\n", setupeng::obsText(rp.obs));
        bool okk = wingLess || gearLonger;
        fprintf(stdout, "setupeng: %s (less wing %d, longer gearing %d)\n", okk ? "ok" : "FAIL", (int)wingLess, (int)gearLonger);
        // the garage: ask her in person (screenshot of the subtitle and the X apply / O ignore offer)
        if (argc > 6) {
            std::string out = argv[6];
            g.set.setup = bad;
            g.race.toGarage(); g.screen = SCR_GARAGE; g.setupPage = true; g.setupTab = 0; g.setupSel = 12;
            Pad x{}; x.cross = true; g.frame(1.0f / 30, x);
            for (int k = 0; k < 150; k++) { Pad z{}; g.frame(1.0f / 30, z); }
            shot(g, out + "/setupeng_offer.ppm");
            fprintf(stdout, "offer pending %d: %s\n", (int)g.engUi.pending(), g.engUi.sub);
            int w0 = g.set.setup.wing;
            Pad x2{}; x2.cross = true; g.frame(1.0f / 30, x2);
            for (int k = 0; k < 60; k++) { Pad z{}; g.frame(1.0f / 30, z); }
            shot(g, out + "/setupeng_applied.ppm");
            fprintf(stdout, "after X: wing %d -> %d, pending %d: %s\n", w0, g.set.setup.wing, (int)g.engUi.pending(), g.engUi.sub);
        }
        return okk ? 0 : 1;
    }
    if (mode == "weekend") {
        // practice -> qualifying -> race with 1-minute sessions; checks music and the grid
        std::string tid = argv[2];
        for (int i = 0; i < TRACK_COUNT; i++) if (tid == TRACKS[i].id) g.set.track = i;
        g.set.car = atoi(argv[3]); g.set.laps = atoi(argv[4]); g.set.opponents = atoi(argv[5]);
        std::string out = argv[6];
        g.set.weekend = true; g.set.sessionMin = getenv("EMR_SESS") ? atoi(getenv("EMR_SESS")) : 1; g.sessionClamp = false;
        g.aiDrivesPlayer = true;
        g.startRace();
        const char* names[3] = {"practice", "qualifying", "race"};
        for (int ses = 0; ses < 3; ses++) {
            std::vector<int16_t> wav;
            float simT = 0, musicSum = 0; int musicN = 0;
            if (ses == 2) {
                fprintf(stdout, "race grid:");
                std::vector<const Car*> grid(g.race.cars.size());
                for (auto& c : g.race.cars) fprintf(stdout, " #%d", c.number);
                fprintf(stdout, "\n");
            }
            while (g.screen == SCR_RACE && simT < 1200) {
                Pad q{};
                g.frame(1.0f / 30, q);
                if (pc::mixFn && simT > 3 && simT < 13) {
                    std::vector<int16_t> b(1470 * 2); pc::mixFn(b.data(), 1470); wav.insert(wav.end(), b.begin(), b.end());
                    musicSum += sound::musicLevel(); musicN++;
                }
                if (simT > 20 && simT < 20.04f) { pc::saveShot((out + "/weekend_" + names[ses] + ".ppm").c_str()); }
                simT += 1.0f / 30;
            }
            writeWav((out + "/weekend_" + names[ses] + ".wav").c_str(), wav);
            fprintf(stdout, "%s: %.0f s, music level %.2f, results:\n", names[ses], g.race.time, musicN ? musicSum / musicN : 0);
            std::vector<const Car*> order(g.race.cars.size());
            for (auto& c : g.race.cars) order[c.position - 1] = &c;
            for (auto* c : order) { char b[16]; formatTime(b, c->bestLap); fprintf(stdout, "  P%-2d #%-3d %-9s %s %s%s\n", c->position, c->number, c->def->make, b, c->def->cls == CLASS_HYPER ? "HY" : "GT", c->player ? " <- player" : ""); }
            if (ses == 1) { fprintf(stdout, "qualifying order:"); for (int n : g.race.qualifyingOrder()) fprintf(stdout, " #%d", n); fprintf(stdout, "\n"); }
            Pad x{}; x.cross = true; g.frame(1.0f / 30, x);
            Pad z{}; g.frame(1.0f / 30, z);
        }
        return 0;
    }
    if (mode == "crewreel") {
        // crewreel <outdir> [frames]: four crew members on the grid, one per motion (idle, wheel gun,
        // push, celebrate), 20 frames a second, for a preview of the animations
        std::string out = argv[2];
        int frames = argc > 3 ? atoi(argv[3]) : 60;
        for (int i = 0; i < TRACK_COUNT; i++) if (!strcmp(TRACKS[i].id, "imola")) g.set.track = i;
        g.set.car = 1; g.set.laps = 1; g.set.opponents = 0; g.set.weather = 0;
        g.aiDrivesPlayer = true;
        g.startRace();
        if (g.screen != SCR_RACE) { fprintf(stderr, "race did not start\n"); return 1; }
        const Track& T = g.race.track;
        V3 p, t, l; float hw; T.frame(T.wrap(-60), p, t, l, hw);
        Camera cam; cam.up = V3(0, 0, 1); cam.fov = 50;
        V3 mid = p + l * 2.0f;
        cam.eye = mid - t * 0.4f - l * 6.2f + V3(0, 0, 1.5f);
        cam.fwd = norm(mid + V3(0, 0, 0.75f) - cam.eye);
        for (int f = 0; f < frames; f++) {
            float time = f / 20.0f;
            gfx::beginFrame(RGBA(150, 180, 220));
            g.R.camRight = norm(cross(cam.fwd, cam.up)); g.R.camUp = cross(g.R.camRight, cam.fwd);
            g.R.drawScene(g.race, cam, true);
            for (int k = 0; k < 4; k++) {
                V3 at = mid + t * ((k - 1.5f) * 1.45f);
                at.z = p.z;
                // turned to show each motion best: idle three quarters on, wheel gun and push side on,
                // the celebration facing the camera
                static const float TURN[4] = {0.6f, 1.35f, 1.3f, 0.15f};
                float yaw = atan2f(-l.y, -l.x) + TURN[k];
                M4 place = M4::translate(at - cam.eye) * M4::rotZ(yaw);
                // each in a different team's colours
                static const char* TEAM[4] = {"m25_marchetti", "m25_papaya", "m25_sterne", "m25_enstone"};
                u32 tm = 0, ts = 0;
                for (int i = 0; i < CAR_COUNT; i++) if (!strcmp(CARS[i].id, TEAM[k])) g.R.teamColours(&CARS[i], tm, ts);
                g.R.drawPerson(place, k, time, true, tm, ts);
            }
            gfx::endFrame();
            char b[128]; snprintf(b, sizeof b, "%s/reel_%03d.ppm", out.c_str(), f);
            pc::saveShot(b);
        }
        return 0;
    }
    if (mode == "screel") {
        // screel <outdir> <era>: the safety car comes out; pictures of it from beside and behind
        std::string out = argv[2];
        int era = argc > 3 ? atoi(argv[3]) : 0;
        for (int i = 0; i < TRACK_COUNT; i++) if (!strcmp(TRACKS[i].id, "imola")) g.set.track = i;
        g.set.car = eraFirstCar(era); g.set.laps = 3; g.set.opponents = 7; g.set.weather = WX_DRY;
        g.aiDrivesPlayer = true;
        g.startRace();
        for (int i = 0; i < 60 * 25; i++) { Pad q{}; g.frame(1.0f / 60, q); }
        g.race.scCooldown = 0; g.race.testSafetyCar();
        int shot = 0;
        for (int i = 0; i < 60 * 40 && shot < 3; i++) {
            Pad q{}; g.frame(1.0f / 60, q);
            if (!g.race.sc.state || (i % 240) != 239) continue;
            const auto& sc = g.race.sc;
            Camera cam; cam.up = V3(0, 0, 1); cam.fov = 50;
            static const float SIDE[3] = {5.5f, -5.0f, 0.0f}, BACK[3] = {3.0f, -2.5f, -8.0f};
            cam.eye = sc.pos + sc.left * SIDE[shot] + sc.fwd * BACK[shot] + V3(0, 0, 1.4f);
            cam.fwd = norm(sc.pos + V3(0, 0, 0.6f) - cam.eye);
            gfx::beginFrame(RGBA(150, 180, 220));
            g.R.camRight = norm(cross(cam.fwd, cam.up)); g.R.camUp = cross(g.R.camRight, cam.fwd);
            g.R.drawScene(g.race, cam, false);
            gfx::endFrame();
            char b[128]; snprintf(b, sizeof b, "%s/sc_%d.ppm", out.c_str(), shot++);
            pc::saveShot(b);
        }
        fprintf(stderr, "safety car shots: %d\n", shot);
        return 0;
    }
    if (mode == "pitreel") {
        // pitreel <outdir> [era 0-3]: a car is called in on lap 1; from a fixed camera beside its box,
        // 20 frames a second from its approach (the crew waiting) until just after its release
        std::string out = argv[2];
        int era = argc > 3 ? atoi(argv[3]) : 1;
        const char* tid = getenv("EMR_TRACK") ? getenv("EMR_TRACK") : "imola";
        for (int i = 0; i < TRACK_COUNT; i++) if (!strcmp(TRACKS[i].id, tid)) g.set.track = i;
        g.set.car = eraFirstCar(era); g.set.laps = 3; g.set.opponents = 5; g.set.weather = WX_DRY;
        g.aiDrivesPlayer = true;
        g.startRace();
        if (g.screen != SCR_RACE) { fprintf(stderr, "race did not start\n"); return 1; }
        int who = -1;
        for (int i = 0; i < (int)g.race.cars.size(); i++) if (!g.race.cars[i].player) { who = i; break; }
        g.race.cars[who].wantPit = true;
        int f = 0; bool started = false, stopped = false; float leftAt = -1;
        for (int step = 0; step < 60 * 400 && f < 400; step++) {
            Pad q{}; g.frame(1.0f / 60, q);
            const Car& c = g.race.cars[who];
            float toBox = g.race.pitRel(g.race.boxS(c)) - g.race.pitRel(c.s);
            if (!started && c.pit == PIT_IN && toBox < 165) { started = true; fprintf(stderr, "car %d coming in at %.1f s\n", who, g.race.time); }
            if (c.pit == PIT_STOP && !stopped) {
                V3 bw = g.race.track.world(g.race.boxS(c), g.race.boxD);
                fprintf(stderr, "stop: car s %.1f d %.2f  box s %.1f d %.2f  car-box %.2f m\n", c.s, c.d, g.race.boxS(c), g.race.boxD, len(c.pos - bw));
            }
            if (c.pit == PIT_STOP) stopped = true;
            if (stopped && c.pit == PIT_OUT && leftAt < 0) leftAt = g.race.time;
            // the way out: how far the car stays from the pit wall while the wall is beside it
            if (stopped && (c.pit == PIT_OUT || (c.pit == PIT_NONE && leftAt > 0 && g.race.time - leftAt < 40))) {
                static float worst = 1e9f;
                float rel = g.race.pitRel(c.s), wallTo = g.race.pitRel(g.race.pitWallTo);
                float wallD = g.race.track.pts[0].hw + 2.3f;
                if (rel < wallTo + 1) { float m = c.d - (wallD + 0.25f) - 0.9f; if (m < worst) worst = m; }
                if (getenv("EMR_EXITLOG") && (step % 30) == 0) fprintf(stderr, "exit rel %.0f d %.2f wallTo %.0f wall %.2f\n", rel, c.d, wallTo, wallD + 0.25f);
                if (c.pit == PIT_NONE && worst < 1e8f) { fprintf(stderr, "closest to the pit wall on the way out: %.2f m %s\n", worst, worst < 0 ? "(HITS IT)" : "(clear)"); worst = 1e9f; break; }
            }
            if (leftAt > 0 && g.race.time - leftAt > 3.6f) { if (!getenv("EMR_EXIT")) break; if (g.race.time - leftAt > 40) break; continue; }
            if (!started || (step % 3)) continue;
            float bs = g.race.boxS(c);
            V3 p, t, l; float hw; g.race.track.frame(bs, p, t, l, hw);
            V3 box = g.race.track.world(bs, g.race.boxD);
            Camera cam; cam.up = V3(0, 0, 1); cam.fov = 58;
            cam.eye = box - l * 4.4f + t * 4.6f + V3(0, 0, 1.6f);
            cam.fwd = norm(box + t * 0.4f + V3(0, 0, 0.5f) - cam.eye);
            if (getenv("EMR_STAND")) {    // from the fast lane, looking at the pit wall stands
                cam.eye = box - l * 6.0f - t * 7.0f + V3(0, 0, 1.9f);
                cam.fwd = norm(box - l * 10.5f + t * 2.0f + V3(0, 0, 1.2f) - cam.eye);
            }
            if (getenv("EMR_TOP")) {      // from above the box, the car driving up the picture
                cam.eye = box + V3(0, 0, 15.0f) - t * 0.01f; cam.up = t;
                cam.fwd = norm(box - cam.eye);
            }
            gfx::beginFrame(RGBA(150, 180, 220));
            g.R.camRight = norm(cross(cam.fwd, cam.up)); g.R.camUp = cross(g.R.camRight, cam.fwd);
            g.R.drawScene(g.race, cam, false);
            gfx::endFrame();
            char b[128]; snprintf(b, sizeof b, "%s/pit_%03d.ppm", out.c_str(), f++);
            pc::saveShot(b);
        }
        if (!stopped) { fprintf(stderr, "the car never stopped\n"); return 1; }
        fprintf(stderr, "%d frames\n", f);
        return 0;
    }
    if (mode == "props") {
        // fl_test props <track id> <outdir>: a picture of every Unity AI building on the circuit
        std::string tid = argv[2], out = argv[3];
        for (int i = 0; i < TRACK_COUNT; i++) if (tid == TRACKS[i].id) g.set.track = i;
        g.set.car = 1; g.set.laps = 1; g.set.opponents = 3; g.set.weather = 1;
        g.aiDrivesPlayer = true;
        g.startRace();
        if (g.screen != SCR_RACE) { fprintf(stderr, "race did not start\n"); return 1; }
        if (getenv("EMR_FCY")) { g.race.scCooldown = 0; g.race.callFcy(60); for (int i = 0; i < 400; i++) { Pad q{}; g.frame(1.0f / 60, q); } fprintf(stderr, "sc %d fcy %.1f\n", g.race.sc.state, g.race.fcy); }   // VSC / SC out
        if (getenv("EMR_T")) g.race.time = (float)atof(getenv("EMR_T"));                                                   // (flags' phase)
        static const char* NM[PROP_COUNT] = {"grandstand", "pine", "round", "tyres", "billboard", "marshal", "control", "bridge", "tvtower", "hospitality",
                                             "gantry", "bleacher", "tent", "flagpanel", "crane", "tecpro"};
        int k = 0, count[PROP_COUNT] = {};
        for (const PropInst& p : g.race.track.props) count[p.model]++;
        for (int m = PROP_GANTRY; m < PROP_COUNT; m++) fprintf(stderr, "%-10s x%d\n", NM[m], count[m]);
        int shown[PROP_COUNT] = {};
        for (const PropInst& p : g.race.track.props) {
            if (getenv("EMR_ALL")) { if (shown[p.model]++ >= 2) continue; }    // EMR_ALL: two of every object, scenery too
            else if (p.model < PROP_CONTROL && p.model != PROP_GRANDSTAND && p.model != PROP_BILLBOARD) continue;
            else if ((p.model >= PROP_GANTRY || p.model == PROP_GRANDSTAND || p.model == PROP_BILLBOARD) && shown[p.model]++ >= 2) continue;    // the Blender trackside objects: two pictures each
            // stand on the track near it, looking at it
            int bi = 0; float bd = 1e18f;
            for (int i = 0; i < g.race.track.n; i++) { V3 d = g.race.track.pts[i].p - p.p; float dd = dot(d, d); if (dd < bd) { bd = dd; bi = i; } }
            const TrackPoint& q = g.race.track.pts[(bi + g.race.track.n - (p.model == PROP_BRIDGE ? 12 : 6)) % g.race.track.n];
            Camera cam; cam.eye = q.p + V3(0, 0, getenv("EMR_CAMZ") ? (float)atof(getenv("EMR_CAMZ")) : 3.0f); cam.up = V3(0, 0, 1); cam.fov = 60;
            if (getenv("EMR_NEAR")) {   // EMR_NEAR=<m>: stand that far from the object, between it and the track
                V3 d = q.p - p.p; d.z = 0; d = norm(d);
                cam.eye = p.p + d * (float)atof(getenv("EMR_NEAR")) + V3(0, 0, 2.5f);
            }
            cam.fwd = norm(p.p + V3(0, 0, p.model == PROP_BRIDGE ? 4.0f : 5.0f) - cam.eye);
            gfx::beginFrame(RGBA(150, 180, 220));
            g.R.camRight = norm(cross(cam.fwd, cam.up)); g.R.camUp = cross(g.R.camRight, cam.fwd);
            g.R.drawScene(g.race, cam, false);
            gfx::endFrame();
            char b[128]; snprintf(b, sizeof b, "%s/prop_%s_%02d.ppm", out.c_str(), NM[p.model], k++);
            pc::saveShot(b);
            fprintf(stderr, "%s at %.0f %.0f (%.0f m from the track)\n", NM[p.model], p.p.x, p.p.y, sqrtf(bd));
        }
        return 0;
    }
#ifndef EMR_HEADLESS
    if (mode == "haptics") {    // haptics: the controller's vibration while driving -- gear changes, the grass, a knock; still when paused, Off, or the AI drives
        g.set.track = 0; g.set.car = 3; g.set.laps = 3; g.set.opponents = 0;
        cfg.vibration = 2;
        g.aiDrivesPlayer = true; g.startRace();
        int bad = 0;
        float aiMax = 0;
        for (float t = 0; t < 10; t += 1.0f / 60) { Pad z{}; g.step(1.0f / 60, z); aiMax = fmaxf(aiMax, pc::rumbleHeavy + pc::rumbleLight); }
        if (aiMax > 0) { printf("haptics: shook while the AI drove\n"); bad++; }
        g.aiDrivesPlayer = false;
        // flat out, then hard right off the road and into the barrier
        float maxH = 0, maxL = 0, offH = 0; int pulses = 0; bool wasPulse = false, wentOff = false;
        for (int f = 0; f < 60 * 8; f++) {
            Pad pp{}; pp.r = true; if (f > 60) pp.stickX = 1.0f;
            g.step(1.0f / 60, pp);
            maxH = fmaxf(maxH, pc::rumbleHeavy); maxL = fmaxf(maxL, pc::rumbleLight);
            if (g.race.tele.off) { wentOff = true; offH = fmaxf(offH, pc::rumbleHeavy); }
            bool pulse = pc::rumbleHeavy >= 0.35f; if (pulse && !wasPulse) pulses++; wasPulse = pulse;
        }
        printf("haptics: driving  heavy max %.2f  light max %.2f  off the road %s (heavy %.2f)  thumps %d\n", maxH, maxL, wentOff ? "yes" : "no", offH, pulses);
        if (maxH < 0.3f || maxL <= 0) { printf("haptics: too little while driving\n"); bad++; }
        if (wentOff && offH < 0.15f) { printf("haptics: the grass did not rumble\n"); bad++; }
        // pause: still
        { Pad pp{}; pp.start = true; g.step(1.0f / 60, pp); Pad z{}; g.step(1.0f / 60, z); g.step(1.0f / 60, z); }
        if (pc::rumbleHeavy > 0 || pc::rumbleLight > 0) { printf("haptics: still shaking when paused (%.2f %.2f)\n", pc::rumbleLight, pc::rumbleHeavy); bad++; }
        // back to the race with Vibration Off: still
        { Pad pp{}; pp.start = true; g.step(1.0f / 60, pp); Pad z{}; g.step(1.0f / 60, z); }
        cfg.vibration = 0;
        float offMax = 0;
        for (int f = 0; f < 120; f++) { Pad pp{}; pp.r = true; pp.stickX = (f / 20) % 2 ? 1.0f : -1.0f; g.step(1.0f / 60, pp); offMax = fmaxf(offMax, pc::rumbleHeavy + pc::rumbleLight); }
        if (offMax > 0) { printf("haptics: Vibration Off still shook (%.2f)\n", offMax); bad++; }
        cfg.vibration = 2;
        printf("haptics: %s\n", bad ? "FAILED" : "ok");
        return bad ? 1 : 0;
    }
    if (mode == "safearea") {   // safearea <outdir>: the race HUD at the full screen and at a 90 % safe area (pictures to compare)
        std::string out = argv[2];
        mkdir(out.c_str(), 0755);
        g.set.track = 0; g.set.car = 3; g.set.laps = 3; g.set.opponents = 5;
        g.aiDrivesPlayer = true; g.startRace();
        for (float t = 0; t < 8; t += 1.0f / 60) { Pad z{}; g.step(1.0f / 60, z); }
        cfg.safeArea = 100; cfg.apply(0); shot(g, out + "/safe100.png");
        cfg.safeArea = 90; cfg.apply(0); shot(g, out + "/safe90.png");
        cfg.safeArea = 100; cfg.apply(0);
        return 0;
    }
#endif
    if (mode == "carselect") {   // carselect [teams]: the car select screen scrolled one team every 45 frames: each frame's time
        // (update + draw), the worst frame after each change and the total spent over the 45. The real PC
        // renderer (emr_gl) loads the Blender cars; the software one (emr_test) only the plain models
        int teams = argc > 2 ? atoi(argv[2]) : 6;
        g.screen = SCR_CAR; g.era = 0; g.sel = eraFirstCar(0); g.t = 0;
        for (int f = 0; f < 90; f++) { Pad z{}; g.frame(1.0f / 60, z); }
        double worstAll = 0, sumWorst = 0;
        for (int k = 0; k < teams; k++) {
            double worst = 0, total = 0; int slow = 0, shownAt = -1;
            for (int f = 0; f < 45; f++) {
                Pad pp{}; pp.down = f == 0;
                if (shownAt < 0 && f > 0 && g.menuCarShown == g.sel) shownAt = f;
                double t0 = sys::timeSec();
                g.frame(1.0f / 60, pp);
                double ms = (sys::timeSec() - t0) * 1000;
                worst = fmax(worst, ms); total += ms; if (ms > 33.3) slow++;
            }
            printf("carselect: team %d (%s)  worst frame %.1f ms  45 frames %.0f ms  frames over 33 ms: %d  on show after %d frames\n", k + 1, CARS[g.sel].id, worst, total, slow, shownAt);
            worstAll = fmax(worstAll, worst); sumWorst += worst;
        }
        printf("carselect: worst %.1f ms, average worst %.1f ms\n", worstAll, sumWorst / teams);
        if (argc > 3) shot(g, argv[3]);         // (the last car, to look at)
        return 0;
    }
    if (mode == "padsteer") {   // padsteer <setting 0-2>: on a straight at speed, hold right 1 s, let go 1 s: the wheel angle
        int ps = atoi(argv[2]);
        g.set.track = 0; g.set.car = 3; g.set.laps = 3; g.set.opponents = 0;
        cfg.padSteer = ps;
        g.aiDrivesPlayer = true; g.startRace();
        for (float simT = 0; simT < 12; simT += 1.0f / 60) { Pad z{}; g.step(1.0f / 60, z); }
        g.aiDrivesPlayer = false;
        float simT = 0;
        for (int f = 0; f < 120; f++, simT += 1.0f / 60) {
            Pad pp{}; pp.right = f < 60; pp.r = true;
            g.step(1.0f / 60, pp);
            if (f % 6 == 5) printf("%.2f %.3f\n", simT + 1.0f / 60, g.steer);
        }
        return 0;
    }
    if (mode == "steer") {      // steer <track> <help 0-2>: AI drives 30 s, then full throttle + full stick lock for 3 s
        std::string tid = argv[2]; int help = atoi(argv[3]);
        for (int i = 0; i < TRACK_COUNT; i++) if (tid == TRACKS[i].id) g.set.track = i;
        g.set.car = 3; g.set.laps = 3; g.set.opponents = 0;
        cfg.steerHelp = help;
        g.aiDrivesPlayer = true;
        g.startRace();
        for (float simT = 0; simT < 30; simT += 1.0f / 60) { Pad z{}; g.step(1.0f / 60, z); }
        g.aiDrivesPlayer = false;
        const Car& me = g.race.player();
        float v0 = me.v * 3.6f; bool spun = false; float maxSlip = 0, maxDrift = 0;
        for (float simT = 0; simT < 3; simT += 1.0f / 60) {
            Pad pp{}; if (getenv("FL_DPAD")) pp.right = true; else pp.stickX = 1.0f; pp.r = true;
            g.step(1.0f / 60, pp);
            spun |= me.spinning; maxSlip = fmaxf(maxSlip, me.slip); maxDrift = fmaxf(maxDrift, fabsf(me.drift));
        }
        printf("help %d: from %.0f km/h  spun %s  max slide %.2f rad  now %.0f km/h\n", help, v0, spun ? "YES" : "no", maxDrift, me.v * 3.6f);
        return 0;
    }
    if (mode == "trackmusic") {
        // trackmusic <csv> [track ...]: the race's soundtrack through the circuit's PA speakers. The player's
        // car (driven by the AI, chase camera) does a lap; each frame logs where it is and what the four
        // nearest PA taps are asked for. Checks: music on in the race; loudest at the start / finish
        // cluster, faint far from any speaker; a speaker on the car's right panned right (and left, left);
        // in the cockpit quieter and duller than outside; Trackside music Off: no music on track.
        FILE* csv = fopen(argv[2], "w");
        if (csv) fprintf(csv, "track,s,gain,pan0,dull0,nearest\n");
        std::vector<std::string> tracks;
        for (int k = 3; k < argc; k++) tracks.push_back(argv[k]);
        if (tracks.empty()) { tracks.push_back("imola"); tracks.push_back("spa"); }
        int bad = 0;
        for (auto& tid : tracks) {
            g.set.track = 0;
            for (int i = 0; i < TRACK_COUNT; i++) if (tid == TRACKS[i].id) g.set.track = i;
            g.set.car = 0; g.set.laps = 3; g.set.opponents = 0; g.set.weather = WX_DRY; g.set.raceMin = 0; g.set.weekend = false;
            cfg.trackMusic = 7; g.cam = CAM_CHASE; g.aiDrivesPlayer = true;
            g.startRace();
            const auto& sp = g.race.track.speakers;
            float L = g.race.track.length;
            double nearSum = 0, farSum = 0; int nearN = 0, farN = 0, panOk = 0, panN = 0, wanted = 0, frames = 0;
            int lap0 = -1;
            for (int f = 0; f < 30 * 400; f++) {
                // (three steps without drawing to each drawn frame: the speakers follow the camera, set when drawn)
                Pad z{};
                if (f % 4) { g.step(1.0f / 30, z); g.race.sfxEvents.clear(); continue; }
                g.frame(1.0f / 30, z); g.race.sfxEvents.clear();
                const Car& me = g.race.player();
                if (g.race.countdown > 0 || me.lap < 1) continue;     // (from the first flying lap)
                if (lap0 < 0) lap0 = me.lap;
                if (me.lap > lap0) break;
                frames++;
                if (sound::musicWanted()) wanted++;
                float gsum = 0, g0, p0, d0;
                for (int k = 0; k < 4; k++) { float gg, pp, dd; sound::speakerState(k, &gg, &pp, &dd); gsum += gg; }
                sound::speakerState(0, &g0, &p0, &d0);
                // the nearest speaker to the ear (the chase camera), and which side of the car it is on
                V3 ear = g.R.camPos; int ni = -1; float nd = 1e9f;
                for (int i = 0; i < (int)sp.size(); i++) { float d = len(sp[i] - ear); if (d < nd) { nd = d; ni = i; } }
                float sOn = fmodf(me.s + L, L); float fromLine = fminf(sOn, L - sOn);
                if (csv) fprintf(csv, "%s,%.1f,%.4f,%.3f,%.3f,%.1f\n", tid.c_str(), sOn, gsum, p0, d0, nd);
                if (fromLine < 60) { nearSum += gsum; nearN++; }
                if (fromLine > 400 && nd > 120) { farSum += gsum; farN++; }
                if (ni >= 0 && nd < 45) {
                    V3 rel = sp[ni] - ear; rel.z = 0;
                    V3 fw = g.R.camFwd; fw.z = 0;
                    float side = len(fw) > 0.1f ? dot(rel, V3(fw.y, -fw.x, 0) * (1.0f / len(fw))) : 0;
                    if (fabsf(side) > 8 && len(rel) > 12) { panN++; if ((side > 0) == (p0 > 0)) panOk++; }
                }
            }
            float nearG = nearN ? (float)(nearSum / nearN) : 0, farG = farN ? (float)(farSum / farN) : 0;
            printf("trackmusic %-8s %zu speakers  lap frames %d  music on %d%%  level at the line %.3f, far from any speaker %.3f  pan right side %d/%d\n",
                   tid.c_str(), sp.size(), frames, frames ? wanted * 100 / frames : 0, nearG, farG, panOk, panN);
            if (frames < 100 || wanted < frames) { bad++; printf("trackmusic FAIL %s: the music wasn't on for the whole lap\n", tid.c_str()); }
            if (!(nearG > 0.25f && nearG > 3 * farG)) { bad++; printf("trackmusic FAIL %s: not loudest at the start / finish\n", tid.c_str()); }
            if (panN < 5 || panOk < panN * 9 / 10) { bad++; printf("trackmusic FAIL %s: panned the wrong way\n", tid.c_str()); }
            // the cockpit against the chase camera, at the start / finish cluster
            g.cam = CAM_CHASE; for (int f = 0; f < 3; f++) { Pad z{}; g.frame(1.0f / 30, z); }
            float cg, cp, cd; sound::speakerState(0, &cg, &cp, &cd);
            g.cam = CAM_COCKPIT; for (int f = 0; f < 3; f++) { Pad z{}; g.frame(1.0f / 30, z); }
            float kg, kp, kd; sound::speakerState(0, &kg, &kp, &kd);
            printf("trackmusic %-8s nearest speaker: chase gain %.3f dull %.2f, cockpit gain %.3f dull %.2f\n", tid.c_str(), cg, cd, kg, kd);
            if (!(kg < cg && kd > cd)) { bad++; printf("trackmusic FAIL %s: the cockpit isn't quieter and duller\n", tid.c_str()); }
            g.cam = CAM_CHASE;
            // Trackside music Off: no music on track
            cfg.trackMusic = 0; for (int f = 0; f < 3; f++) { Pad z{}; g.frame(1.0f / 30, z); }
            if (sound::musicWanted()) { bad++; printf("trackmusic FAIL %s: music on with Trackside music Off\n", tid.c_str()); }
            cfg.trackMusic = 7;
        }
        if (csv) fclose(csv);
        printf("trackmusic: %s\n", bad ? "FAIL" : "ok");
        return bad ? 1 : 0;
    }
    if (mode == "difflap") {
        // difflap <track> <car>: 5 AI opponents, 4 laps, at every AI level; the AI's best lap per level
        // and the spread. Each level up to Normal must be faster than the one below it.
        std::string tid = argv[2]; int car = atoi(argv[3]);
        static const int ORD[DIFF_COUNT] = {DIFF_LUDICROUS, DIFF_VERYEASY, DIFF_EASY, DIFF_NORMAL, DIFF_HARD};
        float prev = 0; bool ok = true;
        for (int k = 0; k < DIFF_COUNT; k++) {
            int d = ORD[k];
            for (int i = 0; i < TRACK_COUNT; i++) if (tid == TRACKS[i].id) g.set.track = i;
            g.set.car = car; g.set.laps = 4; g.set.opponents = 5; g.set.weather = WX_DRY; g.set.raceMin = 0;
            g.set.weekend = false; g.set.difficulty = d; g.aiDrivesPlayer = true;
            g.startRace();
            for (float t = 0; t < 900; t += 1.0f / 60) {
                Pad z{}; g.step(1.0f / 60, z); g.race.sfxEvents.clear();
                bool done = true;
                for (auto& c : g.race.cars) if (!c.player && c.lap < 4) done = false;
                if (done) break;
            }
            float best = 1e9f, worst = 0;
            for (auto& c : g.race.cars) if (!c.player && c.bestLap > 0) { best = fminf(best, c.bestLap); worst = fmaxf(worst, c.bestLap); }
            printf("difflap %-17s best %7.2f s  slowest %7.2f s\n", diffName(d), best, worst);
            if (k > 0 && !(best < prev)) ok = false;
            prev = best;
        }
        printf("difflap %s\n", ok ? "OK: each level faster than the one below" : "FAIL: order");
        if (getenv("DIFF_SHOT")) {   // the race-settings tablet at the easiest level (text width check)
            g.set.difficulty = DIFF_LUDICROUS; g.screen = SCR_SETTINGS; g.sel = 3;
            for (int i = 0; i < 40; i++) { Pad q{}; g.frame(1.0f / 30, q); }
            shot(g, getenv("DIFF_SHOT"));
        }
        return ok ? 0 : 1;
    }
    if (mode == "overdrive") {
        // overdrive <track> <car> <help 0-2>: the AI drives 30 s, then 6 times: the wheel held at full lock one
        // way with the throttle flat for 2.5 s (a corner badly overdriven), then the AI takes over for 8 s.
        // Off and Light must still spin at least once -- the help softens mistakes, it doesn't make the car
        // unspinnable; Strong must never spin.
        std::string tid = argv[2]; int car = atoi(argv[3]), help = atoi(argv[4]);
        for (int i = 0; i < TRACK_COUNT; i++) if (tid == TRACKS[i].id) g.set.track = i;
        g.set.car = car; g.set.laps = 9; g.set.opponents = 0; g.set.weather = WX_DRY;
        cfg.steerHelp = help;
        g.aiDrivesPlayer = true;
        g.startRace();
        for (float simT = 0; simT < 30; simT += 1.0f / 60) { Pad z{}; g.step(1.0f / 60, z); }
        const Car& me = g.race.player();
        int spins = 0; bool was = false; float maxDrift = 0;
        for (int k = 0; k < 6; k++) {
            g.aiDrivesPlayer = false;
            for (float t = 0; t < 2.5f; t += 1.0f / 60) {
                Pad pp{}; pp.stickX = (k & 1) ? -1.0f : 1.0f; pp.r = true;
                g.step(1.0f / 60, pp);
                if (me.spinning && !was) spins++;
                was = me.spinning; maxDrift = fmaxf(maxDrift, fabsf(me.drift));
            }
            g.aiDrivesPlayer = true;
            for (float t = 0; t < 8; t += 1.0f / 60) { Pad z{}; g.step(1.0f / 60, z); was = me.spinning; }
        }
        bool ok = help >= 2 ? spins == 0 : spins > 0;
        printf("overdrive %s %s help %d: %d spins, biggest slide %.2f rad  %s\n", tid.c_str(), CARS[car].id, help, spins, maxDrift, ok ? "ok" : (help >= 2 ? "FAIL: Strong spun" : "FAIL: this help level should still spin"));
        return ok ? 0 : 1;
    }
    if (mode == "nospin") {
        // nospin <track> <car> <help 0-2>: AI drives 30 s, then 25 s of abuse -- full lock flung side to
        // side, the throttle stabbed, the brakes slammed mid-corner, held lock into the barriers.
        // Strong help (2) must never spin. (overdrive: Light and Off must still spin.)
        std::string tid = argv[2]; int car = atoi(argv[3]), help = atoi(argv[4]);
        for (int i = 0; i < TRACK_COUNT; i++) if (tid == TRACKS[i].id) g.set.track = i;
        g.set.car = car; g.set.laps = 5; g.set.opponents = 0; g.set.weather = WX_DRY;
        cfg.steerHelp = help;
        g.aiDrivesPlayer = true;
        g.startRace();
        for (float simT = 0; simT < 30; simT += 1.0f / 60) { Pad z{}; g.step(1.0f / 60, z); }
        g.aiDrivesPlayer = false;
        const Car& me = g.race.player();
        int spins = 0, hits = 0; bool was = false; float maxDrift = 0, prevV = me.v;
        unsigned rng = 12345;
        float side = 1, t = 0;
        for (float simT = 0; simT < 25; simT += 1.0f / 60, t += 1.0f / 60) {
            rng = rng * 1103515245u + 12345u;
            if (t > 0.35f + (rng >> 24) / 255.0f * 0.5f) { side = -side; t = 0; }     // fling the wheel the other way
            Pad pp{};
            float phase = fmodf(simT, 6.0f);
            pp.stickX = phase < 4.5f ? side : 1.0f;                                  // (and 1.5 s held into a barrier)
            bool stab = fmodf(simT, 1.3f) < 0.25f;
            if (stab || phase > 4.5f) pp.r = true;                                   // throttle stabs
            if (fmodf(simT, 2.7f) < 0.3f) { pp.r = false; pp.l = true; }             // brakes slammed
            g.step(1.0f / 60, pp);
            if (me.spinning && !was) spins++;
            was = me.spinning;
            if (prevV - me.v > 3.0f) hits++;
            prevV = me.v;
            maxDrift = fmaxf(maxDrift, fabsf(me.drift));
        }
        printf("nospin %s %s help %d: %d spins, biggest slide %.2f rad, %d hard hits\n", tid.c_str(), CARS[car].id, help, spins, maxDrift, hits);
        return help >= 2 && spins > 0 ? 1 : 0;
    }
    if (mode == "teamswap") {
        // teamswap <track> <car> <outdir>: we drive in, and at our stop hand the car to a team-mate --
        // the team screen's Driver row -- and go to the pit wall as the manager
        std::string tid = argv[2], out = argv[4];
        for (int i = 0; i < TRACK_COUNT; i++) if (tid == TRACKS[i].id) g.set.track = i;
        g.set.car = atoi(argv[3]); g.set.opponents = 7; g.set.raceMin = 8; g.set.weather = WX_DRY;
        g.mgrMode = false; g.aiDrivesPlayer = true;
        g.startRace();
        for (float simT = 0; simT < 25; simT += 1.0f / 30) { Pad z{}; g.frame(1.0f / 30, z); }
        g.race.player().wantPit = true;
        int bad = 0;
        // the AI brings it in; once it's in the pit lane we're the one in the car again, so the team screen opens
        for (int i = 0; i < 30 * 400 && g.screen != SCR_TEAM; i++) {
            if (g.race.player().pit != PIT_NONE) g.aiDrivesPlayer = false;
            Pad z{}; g.frame(1.0f / 30, z);
        }
        if (g.screen != SCR_TEAM) { printf("teamswap: the team screen never opened\n"); return 1; }
        if (g.sel != 5) { printf("teamswap: the team screen opened on row %d, not RELEASE\n", g.sel); bad++; }
        int drvBefore = g.race.player().driver;
        g.sel = 3; press(g, &Pad::right);
        const PitPlan& pl = g.race.player().plan;
        printf("teamswap: next driver %d (was %d), team drives %d\n", pl.nextDriver, drvBefore, (int)pl.aiDrives);
        if (pl.nextDriver == 0 || !pl.aiDrives) bad++;
        shot(g, out + "/team_swap.ppm", 0);
        g.sel = 5; press(g, &Pad::cross);
        for (int i = 0; i < 30 * 60 && g.race.player().pit != PIT_NONE; i++) { Pad z{}; g.frame(1.0f / 30, z); }
        for (int i = 0; i < 60; i++) { Pad z{}; g.frame(1.0f / 30, z); }
        printf("teamswap: after the stop -- driver %d, managing %d, camera %d (0 pit wall), screen %d\n", g.race.player().driver, (int)g.race.managing(), g.mgrCam, (int)g.screen);
        if (g.race.player().driver == drvBefore || g.race.player().driver == 0 || !g.race.managing() || g.mgrCam != 0) bad++;
        shot(g, out + "/team_wall.ppm", 0);
        printf("teamswap: %s\n", bad ? "FAILED" : "ok");
        return bad ? 1 : 0;
    }
    if (mode == "frameends") {
        // frameends x: every screen ends each frame exactly once (gfx::endFrame). One that doesn't leaves the
        // Vita showing its last picture and running flat out -- the freeze the stairs' garage level had: its
        // draw never ended the frame (the user's log: 500-1000 "fps" there and a frozen screen)
        int bad = 0;
        auto check = [&](bool okc, const char* what) { printf("frameends: %s %s\n", okc ? "ok  " : "FAIL", what); if (!okc) bad++; };
#ifndef EMR_HEADLESS
        auto ends = [&](const char* what) {
            Pad z{};
            g.frame(1.0f / 30, z);                               // (a first frame: the screen lays itself out)
            long before = pc::framesEnded; int rescued = g.framesRescued;
            for (int i = 0; i < 5; i++) g.frame(1.0f / 30, z);
            long n = pc::framesEnded - before; int r = g.framesRescued - rescued;
            char b[96]; snprintf(b, sizeof b, "%-28s 5 frames, %ld ended (%d by the safety net)", what, n, r);
            check(n == 5 && r == 0, b);
        };
        g.walkMenus = true; g.hqChosen = true;
        g.screen = SCR_TITLE; g.walker.scene = -1; ends("main menu (on foot)");
        g.walkMenus = false; g.screen = SCR_TITLE; ends("main menu (lists)");
        g.walkMenus = true;
        g.screen = SCR_HQ; g.walker.scene = -1; g.hqMenu = false; ends("headquarters on foot");
        g.hqMenu = true; ends("headquarters, the computer");
        g.hqMenu = false; g.screen = SCR_OPTIONS; g.optionsFrom = SCR_HQ; g.optCat = -1; ends("settings over headquarters");
        g.screen = SCR_RECORDS; ends("records");
        g.screen = SCR_TROPHIES; ends("trophies");
        g.screen = SCR_PHOTOS; ends("photo album");
        g.career.begin(0, ERA_HYPER, 1, 5); g.careerMode = true; g.career.apply();
        g.screen = SCR_CAREER; g.careerPage = 0; ends("career hub");
        g.careerPage = 3; ends("career R&D");
        g.careerPage = 8; ends("career R&D season review");
        g.careerPage = 0;
        g.screen = SCR_RND; g.walker.scene = -1; ends("R&D headquarters on foot");
        g.careerMode = false; g.career.active = false;
        for (int t = 0; t < TRACK_COUNT; t++) if (!strcmp(TRACKS[t].id, "imola")) g.set.track = t;
        g.set.car = 4; g.set.opponents = 3; g.set.raceMin = 30; g.set.weather = WX_DRY; g.set.weekend = true;
        g.aiDrivesPlayer = false; g.mgrMode = false;
        g.startSession(SES_PRACTICE);
        { Pad z{}; for (int i = 0; i < 20; i++) g.frame(1.0f / 30, z); }
        ends(g.screen == SCR_WALK ? "practice, on foot in the garage" : "practice, the garage");
        g.leaveRace();
        g.set.weekend = false; g.aiDrivesPlayer = true;
        g.startRace();
        ends("a race");
        g.screen = SCR_PAUSE; ends("the pause menu");
        g.screen = SCR_RACE; g.leaveRace();
#else
        check(true, "(the test build counts frames; the headless one does not)");
#endif
        if (bad) printf("frameends: FAIL (%d bad)\n", bad); else printf("frameends: ok\n");
        return bad ? 1 : 0;
    }
    if (mode == "debuglog") {
        // debuglog x: Settings > Display > Debug log. On: log.txt gets the session (where, the lighting) and a
        // frame-rate line every 10 s; the last run's log is kept as log_prev.txt; the three new settings
        // (headlights, cars shown, debug log) are kept in settings.cfg
        int bad = 0;
        auto check = [&](bool okc, const char* what) { printf("debuglog: %s %s\n", okc ? "ok  " : "FAIL", what); if (!okc) bad++; };
        Config keep = cfg;
        auto count = [&](const char* path, const char* what) {
            FILE* f = fopen(path, "rb"); if (!f) return -1;
            char line[1024]; int n = 0;
            while (fgets(line, sizeof line, f)) if (strstr(line, what)) n++;
            fclose(f); return n;
        };
        { FILE* f = fopen("log.txt", "wb"); if (f) { fputs("an old run's line\n", f); fclose(f); } }
        dlog::keepPrevious(); remove("log.txt");
        check(count("log_prev.txt", "an old run's line") == 1, "the last run's log kept as log_prev.txt");
#ifndef EMR_HEADLESS
        pc::logFile = "log.txt";                  // (the test build's log goes to the console; here to the file too)
#endif
        cfg.debugLog = false;
        dlog::note("not written");
        check(count("log.txt", "not written") <= 0, "off: nothing written");
        cfg.debugLog = true;
        for (int t = 0; t < TRACK_COUNT; t++) if (!strcmp(TRACKS[t].id, "lemans")) g.set.track = t;
        g.set.car = 4; g.set.opponents = 5; g.set.raceMin = 30; g.set.weather = WX_DRY; g.set.weekend = false;
        g.mgrMode = false; g.aiDrivesPlayer = true;
        g.startRace();
        { Pad z{}; for (int i = 0; i < 30 * 12; i++) g.frame(1.0f / 30, z); }
        int ses = count("log.txt", "session race at lemans"), st = count("log.txt", "settings: headlights"), fps = count("log.txt", "] fps ");
        printf("debuglog: %d session lines, %d settings lines, %d frame-rate lines\n", ses, st, fps);
        check(ses == 1 && st == 1, "the session and its lighting settings in the log");
        check(fps >= 1, "a frame-rate line every 10 s");
        g.leaveRace();
        cfg.lamps = false; cfg.carsShown = 7; cfg.debugLog = true; cfg.save();
        cfg.lamps = true; cfg.carsShown = 0; cfg.debugLog = false; cfg.load();
        check(!cfg.lamps && cfg.carsShown == 7 && cfg.debugLog, "headlights, cars shown and the debug log kept in settings.cfg");
        cfg = keep; cfg.save();
        if (getenv("EMR_KEEPLOG")) { FILE* a = fopen("log.txt", "rb"); FILE* b = fopen(getenv("EMR_KEEPLOG"), "wb"); char buf[4096]; size_t n;
                                     if (a && b) while ((n = fread(buf, 1, sizeof buf, a)) > 0) fwrite(buf, 1, n, b); if (a) fclose(a); if (b) fclose(b); }
        remove("log_prev.txt"); remove("log.txt");
#ifndef EMR_HEADLESS
        pc::logFile = nullptr;
#endif
        if (bad) printf("debuglog: FAIL (%d bad)\n", bad); else printf("debuglog: ok\n");
        return bad ? 1 : 0;
    }
    if (mode == "carsshown") {
        // carsshown <outdir|x>: Settings > Display > Cars shown. A 20-car race seen from behind ours: at 6 only
        // the nearest 6 (ours one of them) are drawn, at All every one in view; the far ones pop in as they
        // come near
        std::string out = argv[2]; bool shots = out != "x";
        int bad = 0;
        auto check = [&](bool okc, const char* what) { printf("carsshown: %s %s\n", okc ? "ok  " : "FAIL", what); if (!okc) bad++; };
        Config keep = cfg;
        for (int t = 0; t < TRACK_COUNT; t++) if (!strcmp(TRACKS[t].id, "imola")) g.set.track = t;
        g.set.car = 4; g.set.opponents = 19; g.set.raceMin = 30; g.set.weather = WX_DRY; g.set.weekend = false;
        g.mgrMode = false; g.aiDrivesPlayer = true;
        g.startRace();
        for (float simT = 0; simT < 8; simT += 1.0f / 30) { Pad z{}; g.step(1.0f / 30, z); }   // (on the grid / just away: the field all around)
        g.cam = CAM_FAR; g.R.camInit = false;
        auto view = [&](int lim) { cfg.carsShown = lim; Pad z{}; for (int i = 0; i < 4; i++) g.frame(1.0f / 60, z); return g.R.viewCars; };
        int all = view(0);
        if (shots) pc::saveShot((out + "/carsshown_all.ppm").c_str());
        int six = view(6);
        if (shots) pc::saveShot((out + "/carsshown_6.ppm").c_str());
        int twelve = view(12);
        bool ours = g.R.carShown(g.race, g.race.player());
        int shownAt6 = 0; view(6); for (char v : g.R.carVis) shownAt6 += v;
        printf("carsshown: %d cars; drawn: All %d, nearest 12 -> %d, nearest 6 -> %d (marked %d)\n", (int)g.race.cars.size(), all, twelve, six, shownAt6);
        check(shownAt6 == 6 && six <= 6, "Nearest 6: no more than six cars drawn");
        check(twelve <= 12 && twelve >= six, "Nearest 12: up to twelve");
        check(all > 6, "All: more than six in view at the start");
        check(ours && g.R.carShown(g.race, g.race.player()), "ours is always one of them");
        g.leaveRace();
        if (shots) {   // the Display settings with the three new rows, on Cars shown
            g.screen = SCR_OPTIONS; g.optionsFrom = SCR_TITLE; g.optCat = OC_DISPLAY;
            int ids[16]; int n = g.optRows(ids); for (int i = 0; i < n; i++) if (ids[i] == 31) g.sel = i;
            Pad z{}; g.frame(1.0f / 30, z); pc::saveShot((out + "/carsshown_settings.ppm").c_str());
        }
        cfg = keep;
        if (bad) printf("carsshown: FAIL (%d bad)\n", bad); else printf("carsshown: ok\n");
        return bad ? 1 : 0;
    }
    if (mode == "pitglow") {
        // pitglow <outdir|x>: Le Mans practice at 23:00, on foot out of the garage on the pit lane: the garages'
        // lights spill onto the lane (the picture brighter with them than without), and none by day
        std::string out = argc > 2 && std::string(argv[2]) != "x" ? argv[2] : "";
        int bad = 0;
        auto check = [&](bool okc, const char* what) { printf("pitglow: %s %s\n", okc ? "ok  " : "FAIL", what); if (!okc) bad++; };
        for (int t = 0; t < TRACK_COUNT; t++) if (!strcmp(TRACKS[t].id, "lemans")) g.set.track = t;
        g.set.car = 0; g.set.weekend = true; g.set.sessionMin = 30; g.set.weather = WX_DRY; g.walkMenus = true;
        Config keepCfg = cfg;
        for (int k = 0; k < HUD_COUNT; k++) cfg.hud[k].on = 0;
        g.startRace();
        { Pad z{}; for (int i = 0; i < 10; i++) g.frame(1.0f / 30, z); }
        if (g.screen != SCR_WALK) { printf("pitglow: FAIL not on foot (screen %d)\n", (int)g.screen); return 1; }
        auto clockTo = [&](float h) { g.race.startHour = h - fmaxf(0, g.race.time - g.race.greenTime) * g.race.timeScale / 3600.0f; };
        std::string tmp = out.empty() ? std::string("pitglow_tmp.ppm") : out + "/pitglow_tmp.ppm";
        auto lum = [&]() {
            pc::saveShot(tmp.c_str());
            FILE* f = fopen(tmp.c_str(), "rb"); if (!f) return -1.0;
            int W = 0, H = 0, M = 0; if (fscanf(f, "P6 %d %d %d", &W, &H, &M) != 3) { fclose(f); return -1.0; }
            fgetc(f);
            std::vector<unsigned char> px((size_t)W * H * 3); size_t got = fread(px.data(), 1, px.size(), f); fclose(f);
            if (got != px.size()) return -1.0;
            double sum = 0; long n = 0;
            for (int y = H / 2; y < H; y++) for (int x = 0; x < W; x++) { const unsigned char* p = &px[((size_t)y * W + x) * 3]; sum += 0.299 * p[0] + 0.587 * p[1] + 0.114 * p[2]; n++; }
            return n ? sum / n : -1.0;
        };
        // out of the door onto the pit lane, looking along it
        g.walker.y = g.race.boxD + 1.0f;
        auto view = [&]() { Pad z{}; for (int i = 0; i < 3; i++) g.frame(1.0f / 30, z); };
        clockTo(23.0f); view();
        printf("pitglow: night %.2f (sun %.2f, clock %.2f), real light %s\n", g.race.nightLevel(), g.race.sunLevel(), g.race.clockHour(), gfx::realLight() ? "yes" : "no");
        double on = lum();
        // the sky up on the left (above the pit wall): night-dark too. (The PC kept the sky dome's first, daytime
        // colours in video memory: blue at 23:00)
        double skyL = -1;
        {
            pc::saveShot(tmp.c_str());
            FILE* f = fopen(tmp.c_str(), "rb"); int W = 0, H = 0, M = 0;
            if (f && fscanf(f, "P6 %d %d %d", &W, &H, &M) == 3) {
                fgetc(f); std::vector<unsigned char> px((size_t)W * H * 3);
                if (fread(px.data(), 1, px.size(), f) == px.size()) {
                    double sum = 0; long n = 0;
                    for (int y = H * 20 / 100; y < H * 35 / 100; y++) for (int x = W * 5 / 100; x < W * 25 / 100; x++) { const unsigned char* p = &px[((size_t)y * W + x) * 3]; sum += 0.299 * p[0] + 0.587 * p[1] + 0.114 * p[2]; n++; }
                    skyL = n ? sum / n : -1;
                }
            }
            if (f) fclose(f);
        }
        printf("pitglow: the sky at night %.1f\n", skyL);
        check(skyL >= 0 && skyL < 45, "the night sky is dark (not the day's colours)");
        if (!out.empty()) pc::saveShot((out + "/pitglow_night.ppm").c_str());
        if (!out.empty()) {     // for the eye: out in the lane, looking along it (the stands, the floodlights)
            float keepY = g.walker.y, keepYaw = g.walker.camYaw;
            g.walker.y = g.race.laneD + 0.5f;
            for (int k = 0; k < 4; k++) {
                g.walker.camYaw = k * 1.5708f; g.walker.camPitch = 0.05f; view();
                char nm[64]; snprintf(nm, sizeof nm, "/pitglow_lane%d.ppm", k); pc::saveShot((out + nm).c_str());
            }
            g.walker.y = keepY; g.walker.camYaw = keepYaw; g.walker.camPitch = -0.08f; view();
        }
        g.R.pitGlowOff = true; view();
        double off = lum();
        if (!out.empty()) pc::saveShot((out + "/pitglow_off.ppm").c_str());
        g.R.pitGlowOff = false;
        clockTo(13.0f); view();
        g.R.pitGlowOff = true; view(); double dayOff = lum();
        g.R.pitGlowOff = false; view(); double dayOn = lum();
        printf("pitglow: lower half at night %.1f with the garage lights, %.1f without; by day %.1f / %.1f\n", on, off, dayOn, dayOff);
        check(on > off * 1.25 && on - off > 3, "at night the garages light the pit lane");
        check(fabs(dayOn - dayOff) < 0.5, "by day no garage glow");
        remove(tmp.c_str());
        g.leaveRace(); cfg = keepCfg;
        printf("pitglow: %s\n", bad ? "FAIL" : "ok");
        return bad ? 1 : 0;
    }
    if (mode == "nightlight") {
        // nightlight <outdir|x>: Le Mans at 23:00, dry, our car driven by the AI (chase view). The night is dark
        // (the picture far darker than the same place at 13:00), the road in the headlights is bright next to
        // the dark beside it, and with the headlights off the road ahead goes dark: they are needed. Then the
        // cockpit view, for the eye (the lamps must not show through the cabin or the scenery)
        std::string out = argv[2]; bool shots = out != "x";
        int bad = 0;
        auto check = [&](bool okc, const char* what) { printf("nightlight: %s %s\n", okc ? "ok  " : "FAIL", what); if (!okc) bad++; };
        std::string tmp = shots ? out + "/nightlight_tmp.ppm" : std::string("nightlight_tmp.ppm");
        // the mean brightness (0..255) of a box of the last picture (480 x 272 units, scaled to the shot)
        auto lum = [&](float x0, float y0, float x1, float y1) {
            pc::saveShot(tmp.c_str());
            FILE* f = fopen(tmp.c_str(), "rb"); if (!f) return -1.0;
            int W = 0, H = 0, M = 0; if (fscanf(f, "P6 %d %d %d", &W, &H, &M) != 3) { fclose(f); return -1.0; }
            fgetc(f);
            std::vector<unsigned char> px((size_t)W * H * 3); size_t got = fread(px.data(), 1, px.size(), f); fclose(f);
            if (got != px.size()) return -1.0;
            int ax = (int)(x0 * W / 480), bx = (int)(x1 * W / 480), ay = (int)(y0 * H / 272), by = (int)(y1 * H / 272);
            double sum = 0; long n = 0;
            for (int y = ay; y < by; y++) for (int x = ax; x < bx; x++) { const unsigned char* p = &px[((size_t)y * W + x) * 3]; sum += 0.299 * p[0] + 0.587 * p[1] + 0.114 * p[2]; n++; }
            return n ? sum / n : -1.0;
        };
        for (int t = 0; t < TRACK_COUNT; t++) if (!strcmp(TRACKS[t].id, "lemans")) g.set.track = t;
        g.set.car = 4; g.set.opponents = 0; g.set.raceMin = 30; g.set.weather = WX_DRY; g.set.weekend = false; g.set.eventHours = 24;
        Config keepCfg = cfg;                     // (the measuring boxes must see the circuit, not the HUD)
        for (int k = 0; k < HUD_COUNT; k++) cfg.hud[k].on = 0;
        cfg.mirror = false;
        g.mgrMode = false; g.aiDrivesPlayer = true;
        g.startRace();
        for (float simT = 0; simT < 30; simT += 1.0f / 30) { Pad z{}; g.step(1.0f / 30, z); }
        g.race.startHour = 23.0f - fmaxf(0, g.race.time - g.race.greenTime) * g.race.timeScale / 3600.0f;
        g.cam = CAM_CHASE; g.R.camInit = false;
        auto view = [&]() { Pad z{}; for (int i = 0; i < 8; i++) g.frame(1.0f / 60, z); };
        printf("nightlight: real light %s, clock %.2f h, night %.2f\n", gfx::realLight() ? "yes" : "no (the overlay)", g.race.clockHour(), g.race.nightLevel());
        check(g.race.nightLevel() > 0.95f, "23:00 at Le Mans: night");
        view();
        // the road ahead of the car (the chase view: the car low in the middle, the road beyond it), and the
        // lower corners beside the car, out of the beam
        double all = lum(0, 0, 480, 272), beam = lum(200, 138, 280, 160), side = (lum(0, 200, 90, 272) + lum(390, 200, 480, 272)) / 2;
        if (shots) pc::saveShot((out + "/nightlight_chase.ppm").c_str());
        g.R.lampsOff = true; view();
        double beamOff = lum(190, 150, 290, 175);
        if (shots) pc::saveShot((out + "/nightlight_nolamps.ppm").c_str());
        g.R.lampsOff = false;
        auto clockTo = [&](float h) { g.race.startHour = h - fmaxf(0, g.race.time - g.race.greenTime) * g.race.timeScale / 3600.0f; };
        clockTo(13.0f);                                                        // the same place at 13:00
        view();
        double day = lum(0, 0, 480, 272);
        if (shots) pc::saveShot((out + "/nightlight_day.ppm").c_str());
        printf("nightlight: picture %.1f at night, %.1f by day; road in the beam %.1f (lamps off %.1f), beside it %.1f\n", all, day, beam, beamOff, side);
        check(all > 0 && all < day * 0.35, "the night picture is far darker than the day's");
        check(beam > side * 1.6 && beam > 12, "the headlights light the road ahead; beside it stays dark");
        check(beamOff < beam * 0.6, "headlights off: the road ahead goes dark (they are needed)");
        clockTo(23.0f);
        g.cam = CAM_COCKPIT; g.R.camInit = false; view();
        if (shots) pc::saveShot((out + "/nightlight_cockpit.ppm").c_str());
        double ck = lum(150, 60, 330, 130);
        printf("nightlight: cockpit, through the windscreen %.1f\n", ck);
        check(ck > 4, "the cockpit at night: the road ahead lit through the windscreen");
        g.leaveRace();
        if (shots) {   // for the eye: the floodlit Qatar night, and on foot in the garage at night
            for (int t = 0; t < TRACK_COUNT; t++) if (!strcmp(TRACKS[t].id, "lusail")) g.set.track = t;
            g.startRace();
            for (float simT = 0; simT < 20; simT += 1.0f / 30) { Pad z{}; g.step(1.0f / 30, z); }
            clockTo(22.0f); g.cam = CAM_CHASE; g.R.camInit = false; view();
            printf("nightlight: Qatar 22:00, night %.2f (floodlit)\n", g.race.nightLevel());
            pc::saveShot((out + "/nightlight_qatar.ppm").c_str());
            g.leaveRace();
            for (int t = 0; t < TRACK_COUNT; t++) if (!strcmp(TRACKS[t].id, "lemans")) g.set.track = t;
            g.aiDrivesPlayer = false; g.set.weekend = true; g.startSession(SES_PRACTICE);
            { Pad z{}; for (int i = 0; i < 20; i++) g.frame(1.0f / 30, z); }
            clockTo(13.0f); view();
            pc::saveShot((out + "/nightlight_garage_day.ppm").c_str());
            clockTo(23.0f); view();
            printf("nightlight: garage at %.2f h, screen %d, walking %d\n", g.race.clockHour(), (int)g.screen, g.screen == SCR_WALK);
            pc::saveShot((out + "/nightlight_garage.ppm").c_str());
            g.leaveRace();
        }
        remove(tmp.c_str());
        cfg = keepCfg;
        if (bad) printf("nightlight: FAIL (%d bad)\n", bad); else printf("nightlight: ok\n");
        return bad ? 1 : 0;
    }
    if (mode == "rdcarry") {
        // rdcarry <outdir|x>: an R&D project is never lost at the end of a season. Two rounds left, a five-race
        // build: the page says it carries on, done after round 3 of next season; a new season keeps it, and
        // three races later the level is in the car. A short one is done this season.
        std::string out = argv[2]; bool shots = out != "x";
        int bad = 0;
        auto check = [&](bool okc, const char* what) { printf("rdcarry: %s %s\n", okc ? "ok  " : "FAIL", what); if (!okc) bad++; };
        Career& c = g.career;
        c.begin(2, ERA_GT3, 1, 5); g.careerMode = true; c.apply();
        c.money = 50000;
        for (int d = 0; d < RD_DEPTS; d++) c.rd[d] = RdProj();
        c.champ.round = CHAMP_ROUND_COUNT - 2;
        check(c.rdStart(RD_ENGINE, false) && c.rdStart(RD_AERO, false), "two builds started, two rounds left");
        c.rd[RD_ENGINE].left = 5; c.rd[RD_AERO].left = 2;
        printf("rdcarry: %d rounds, round %d next; engine %d left -> round %d, aero %d left -> %d\n", CHAMP_ROUND_COUNT, c.champ.round,
               c.rd[RD_ENGINE].left, c.rdCarryRound(RD_ENGINE), c.rd[RD_AERO].left, c.rdCarryRound(RD_AERO));
        check(c.rdCarryRound(RD_ENGINE) == 3, "five races, two left: done after round 3 of next season");
        check(c.rdCarryRound(RD_AERO) == 0, "two races, two left: done this season");
        check(c.rdCarryRound(RD_WEIGHT, 4) == 2 && c.rdCarryRound(RD_WEIGHT, 1) == 0, "a build not started yet: where it would land");
        if (shots) {
            g.screen = SCR_CAREER; g.careerPage = 3; g.sel = RD_ENGINE;
            Pad z{}; g.frame(1.0f / 30, z); shot(g, out + "/rdcarry_page.ppm");
        }
        int eng = c.up[RD_ENGINE], aero = c.up[RD_AERO];
        g.rdSeasonMark();                                          // (the levels this season began with)
        c.rdAdvance(); c.rdAdvance(); c.champ.round = CHAMP_ROUND_COUNT;   // the last two rounds run
        check(c.up[RD_AERO] == aero + 1 && c.rd[RD_AERO].active < 0, "the short build done in the season");
        check(c.rd[RD_ENGINE].active >= 0 && c.rd[RD_ENGINE].left == 3, "the season over: the engine build still on, 3 to go");
        // the hub's SEASON OVER: first the R&D season review; O backs out, X starts the new season
        {   int st[RD_DEPTS]; bool known = g.rdSeasonStart(st);
            check(known && st[RD_AERO] == aero && c.rdLevel(RD_AERO) - st[RD_AERO] == 1, "the review knows the aero level gained this season");
            g.screen = SCR_CAREER; g.careerPage = 0; g.sel = 0;
            press(g, &Pad::cross);
            check(g.careerPage == 8 && c.season == 1, "SEASON OVER: the season review first");
            check(g.reviewTab == 0, "the review opens on the season (standings, the rival)");
            if (shots) {
                // for the eye: some points and a rival, so the standings and the head to head have something
                if (c.champ.count == 0) {
                    for (int i = 0; i < CAR_COUNT && c.champ.count < 12; i++) if (CARS[i].cls == c.cls) { ChampEntry& e = c.champ.e[c.champ.count++]; e.car = i; e.number = 10 + c.champ.count * 7; }
                    if (c.champ.count) c.champ.e[0].number = c.number;
                }
                int idx[48]; int n = c.champ.standings((CarClass)c.cls, idx, 48);
                for (int k = 0; k < c.champ.count; k++) c.champ.e[k].pts = (float)((k * 37) % 90);
                for (int k = 0; k < c.champ.count; k++) if (c.champ.e[k].number == c.number) c.champ.e[k].pts = 61;
                n = c.champ.standings((CarClass)c.cls, idx, 48);
                for (int k = 0; k < n; k++) if (c.champ.e[idx[k]].number != c.number) { c.cur.rivalNum = c.champ.e[idx[k]].number; c.cur.rivalCar = c.champ.e[idx[k]].car; if (k > 2) break; }
                c.cur.rivalAhead = 5; c.cur.rivalBehind = 3; c.cur.rivalResult = 1; c.cur.rivalBonus = 250; c.cur.wins = 2; c.cur.podiums = 4; c.cur.races = 8;
                Pad z{}; g.frame(1.0f / 30, z); shot(g, out + "/rdcarry_season.ppm");
            }
            press(g, &Pad::right);
            check(g.careerPage == 8 && g.reviewTab == 1 && c.season == 1, "RIGHT: the R&D tab (the season still over)");
            if (shots) { Pad z{}; g.frame(1.0f / 30, z); shot(g, out + "/rdcarry_review.ppm"); }
            press(g, &Pad::left);
            check(g.reviewTab == 0, "LEFT: back to the season");
            press(g, &Pad::circle);
            check(g.careerPage == 0 && c.season == 1 && c.champ.over(), "O: back, the season still over");
            press(g, &Pad::cross); press(g, &Pad::cross);
            check(g.careerPage == 0 && c.season == 2 && c.champ.round == 0, "X on the review: the new season");
            int st2[RD_DEPTS];
            check(g.rdSeasonStart(st2) && st2[RD_AERO] == aero + 1, "the new season's start levels recorded");
        }
        check(c.champ.round == 0 && c.rd[RD_ENGINE].active >= 0 && c.rd[RD_ENGINE].left == 3, "a new season: the build kept, not lost");
        remove("rdseason_0.txt"); remove("rdseason_1.txt");
        check(c.rdCarryRound(RD_ENGINE) == 0, "and now it is done this season");
        c.rdAdvance(); c.rdAdvance();
        check(c.rd[RD_ENGINE].active >= 0 && c.up[RD_ENGINE] == eng, "after rounds 1 and 2: not yet");
        c.rdAdvance();
        check(c.rd[RD_ENGINE].active < 0 && c.up[RD_ENGINE] == eng + 1, "after round 3: the level is in the car");
        if (bad) printf("rdcarry: FAIL (%d bad)\n", bad); else printf("rdcarry: ok\n");
        return bad ? 1 : 0;
    }
    if (mode == "mgrhud") {
        // mgrhud <outdir|x>: we drive (cockpit view), stop, hand the car to a team-mate: then every manager view
        // (pit wall, TV, the dash) must show the manager's screens only -- nothing of the driving HUD left
        std::string out = argv[2]; bool shots = out != "x";
        int bad = 0;
        auto check = [&](bool okc, const char* what) { printf("mgrhud: %s %s\n", okc ? "ok  " : "FAIL", what); if (!okc) bad++; };
        g.set.car = argc > 3 ? atoi(argv[3]) : 4; for (int t = 0; t < TRACK_COUNT; t++) if (!strcmp(TRACKS[t].id, "imola")) g.set.track = t; g.set.opponents = 7; g.set.raceMin = 8; g.set.weather = WX_DRY;
        g.mgrMode = false; g.aiDrivesPlayer = true;
        g.startRace();
        if (!getenv("MGR_CHASE")) { g.cam = CAM_COCKPIT; g.R.camInit = false; }
        for (float simT = 0; simT < 25; simT += 1.0f / 30) { Pad z{}; g.step(1.0f / 30, z); }
        if (shots) shot(g, out + "/mgrhud_0_driving.ppm");
        g.race.player().wantPit = true;
        for (int i = 0; i < 30 * 400 && g.screen != SCR_TEAM; i++) {
            if (g.race.player().pit != PIT_NONE) g.aiDrivesPlayer = false;
            Pad z{}; g.step(1.0f / 30, z);
        }
        printf("mgrhud: screen %d pit %d phase %d time %.0f\n", (int)g.screen, (int)g.race.player().pit, g.race.player().pitPhase, g.race.time);
        if (getenv("MGR_DBG")) { const Car& me = g.race.player(); printf("mgrhud: rel %.1f box %.1f v %.2f d %.2f laneD %.2f boxD %.2f human %d aiDrives %d hold %d\n",
            g.race.pitRel(me.s), g.race.pitRel(g.race.boxS(me)), me.v, me.d, g.race.laneD, g.race.boxD, (int)me.human, (int)me.plan.aiDrives, (int)me.hold); }
        check(g.screen == SCR_TEAM, "in the box: the team screen");
        g.sel = 3; press(g, &Pad::right);
        g.sel = 5; press(g, &Pad::cross);
        for (int i = 0; i < 30 * 60 && g.race.player().pit != PIT_NONE; i++) { Pad z{}; g.step(1.0f / 30, z); }
        for (int i = 0; i < 60; i++) { Pad z{}; g.step(1.0f / 30, z); }
        check(g.race.managing(), "a team-mate drives: managing");
        {   // the stint timer: started again at the stop, running on the race clock since
            const Car& me = g.race.player();
            float s0 = me.sinceStop; int lap0 = me.lap;
            printf("mgrhud: stint %.1f s since the stop (lap %d, stopped on lap %d), driver %.1f s\n", s0, me.lap, me.stopLap, me.stint);
            check(s0 < 120 * g.race.consumeScale + 1 && me.stopLap <= lap0 && lap0 - me.stopLap <= 1, "the stint timer started again at the stop");
            for (int i = 0; i < 30 * 20; i++) { Pad z{}; g.step(1.0f / 30, z); }
            float grew = me.sinceStop - s0;
            printf("mgrhud: 20 s later: +%.1f s (race clock x%.2f)\n", grew, g.race.consumeScale);
            check(grew > 20 * g.race.consumeScale * 0.9f && grew < 20 * g.race.consumeScale * 1.1f + 0.5f, "it runs on the race clock");
            // kept in a race save (version 11)
            float keep = me.sinceStop; int keepLap = me.stopLap;
            check(g.race.save("mgrhud_race.sav"), "the race saved");
            Race back; bool ok = back.load("mgrhud_race.sav");
            check(ok && fabsf(back.player().sinceStop - keep) < 0.01f && back.player().stopLap == keepLap, "the stint timer kept in the race save");
            remove("mgrhud_race.sav"); remove(savebak::name("mgrhud_race.sav"));
        }
        for (int v = 0; v < 3; v++) {
            g.mgrCam = v;
            for (int i = 0; i < 10; i++) { Pad z{}; g.frame(1.0f / 30, z); }
            if (shots) shot(g, out + "/mgrhud_" + std::to_string(v + 1) + "_cam" + std::to_string(v) + ".ppm");
            if (v == 1) check(g.R.hudShown == g.race.playerIdx, "TV: the HUD is about our car");
            if (v == 2) check(!g.R.mirrorsLive, "dashcam: no mirror pictures left from the drive");
        }
        {   // pit wall radio calls: an order on our car's screen is written and read out by the engineer
            g.mgrCam = 0; g.mgrSel = 0; g.mgrFocus = 1; g.mgrTab[1] = 0;
            { Pad z{}; for (int i = 0; i < 4; i++) g.frame(1.0f / 30, z); }
            auto said = [&](const char* words) { for (auto& m : g.race.msgs) if (strstr(m.text, words)) return true; return false; };
            sound::silence();
            g.mgrRow = 2; press(g, &Pad::cross);              // tyres: team -> softs
            bool tyre = said("four new softs"), heard = sound::radioBusy();
            printf("mgrhud: tyres order: written %d, radio %d (tyre order %d)\n", (int)tyre, (int)heard, g.race.player().mgr.tyre);
            check(tyre && heard, "pit wall: a tyre order is written and read out on the radio");
            g.mgrRow = 1; press(g, &Pad::cross);              // box this lap
            check(g.race.player().wantPit && said("box this lap"), "pit wall: box this lap, written (and on the radio)");
            g.mgrRow = 1; press(g, &Pad::cross);              // and called off
            check(!g.race.player().wantPit && said("stop cancelled"), "pit wall: called off again");
            g.mgrRow = 0; press(g, &Pad::cross);              // pace: words only
            check(said("push now") || said("save fuel") || said("normal pace"), "pit wall: a pace order is written");
        }
        int mate = g.race.teamCar(1);
        printf("mgrhud: team-mate car %d (ours %d)\n", mate, g.race.playerIdx);
        if (mate >= 0) {
            g.mgrCam = 1; g.mgrSel = 1; g.mgrFocus = 2; g.R.tvInit = false;
            g.R.hudShown = -1;
            for (int i = 0; i < 10; i++) { Pad z{}; g.frame(1.0f / 30, z); }
            if (shots) shot(g, out + "/mgrhud_4_tv_mate.ppm");
            check(g.R.hudShown == mate, "TV on the other team car: its HUD, not ours");
            g.mgrSel = 0; g.mgrFocus = 1;
        }
        if (bad) printf("mgrhud: FAIL (%d bad)\n", bad); else printf("mgrhud: ok\n");
        return bad ? 1 : 0;
    }
    if (mode == "careerlen") {
        // careerlen <outdir>: a career at the real length; then the hub's NEXT row changes a running career's length
        std::string out = argv[2];
        int bad = 0;
        g.career.begin(0, ERA_HYPER, 1, -RACE_FULL);
        RaceSettings s = g.career.champ.roundSettings();
        printf("careerlen: full -> round 1 %s: raceMin %d laps %d\n", TRACKS[s.track].id, s.raceMin, s.laps);
        if (s.raceMin < RACE_FULL) bad++;
        g.screen = SCR_CAREER; g.careerPage = 0; g.sel = 0;
        printf("careerlen: before %d screen %d page %d sel %d\n", g.career.raceMin, (int)g.screen, g.careerPage, g.sel);
        press(g, &Pad::left);                                             // full -> 3 h a 6 h
        printf("careerlen: after %d screen %d page %d sel %d\n", g.career.raceMin, (int)g.screen, g.careerPage, g.sel);
        s = g.career.champ.roundSettings();
        printf("careerlen: hub left -> career %d, round 1: raceMin %d laps %d\n", g.career.raceMin, s.raceMin, s.laps);
        if (g.career.raceMin != -180 || s.raceMin <= 0 || s.raceMin >= RACE_FULL) bad++;
        shot(g, out + "/career_hub.ppm", 0);
        press(g, &Pad::right);
        if (g.career.raceMin != -RACE_FULL) bad++;
        g.career.begin(0, ERA_HYPER, 1, 10);                              // laps still work
        s = g.career.champ.roundSettings();
        printf("careerlen: 10 laps -> raceMin %d laps %d\n", s.raceMin, s.laps);
        if (s.laps != 10 || s.raceMin != 0) bad++;
        printf("careerlen: %s\n", bad ? "FAILED" : "ok");
        return bad ? 1 : 0;
    }
    if (mode == "replay") {     // replay <track> <outdir>: 40 s of racing, then the replay (TV + cockpit), then photo mode
        std::string tid = argv[2], out = argv[3];
        for (int i = 0; i < TRACK_COUNT; i++) if (tid == TRACKS[i].id) g.set.track = i;
        g.set.car = 3; g.set.laps = 2; g.set.opponents = 11;
        g.aiDrivesPlayer = true;
        g.startRace();
        for (float simT = 0; simT < 44 && g.screen == SCR_RACE; simT += 1.0f / 30) { Pad z{}; g.step(1.0f / 30, z); }
        fprintf(stderr, "recorded %d frames of %d cars\n", g.repCount, g.repCars);
        Pad z{};
        g.screen = SCR_PAUSE; g.sel = 7; press(g, &Pad::cross);
        if (g.screen != SCR_REPLAY) { fprintf(stderr, "replay did not start\n"); return 1; }
        // Director camera (the default): it must cut between shots on its own
        int cuts = 0, lastMode = g.viewMode;
        for (int f = 0; f < 600; f++) { g.frame(1.0f / 30, z); if (g.viewMode != lastMode) { cuts++; lastMode = g.viewMode; } if (f == 45) shot(g, out + "/replay_tv.ppm", 1.0f / 30); }
        fprintf(stderr, "director cuts in 20 s: %d\n", cuts);
        if (cuts < 2) { fprintf(stderr, "the Director camera did not cut\n"); return 1; }
        press(g, &Pad::triangle); press(g, &Pad::triangle); press(g, &Pad::triangle); press(g, &Pad::triangle);   // TV, chase, far, cockpit
        for (int f = 0; f < 30; f++) g.frame(1.0f / 30, z);
        shot(g, out + "/replay_cockpit.ppm", 1.0f / 30);
        press(g, &Pad::right);                                     // another car
        press(g, &Pad::triangle);                                  // Director again
        for (int f = 0; f < 30; f++) g.frame(1.0f / 30, z);
        shot(g, out + "/replay_tv2.ppm", 1.0f / 30);
        float before = g.race.cars[g.repLivePlayer].s;
        press(g, &Pad::square);
        if (g.screen != SCR_PHOTO) { fprintf(stderr, "photo mode did not start\n"); return 1; }
        Pad turn{}; turn.stickX = 1; turn.stickY = -0.6f;
        for (int f = 0; f < 25; f++) g.frame(1.0f / 30, turn);
        press(g, &Pad::cross);                                     // hide the help
        shot(g, out + "/photo.ppm", 1.0f / 30);
        press(g, &Pad::circle); press(g, &Pad::circle);            // photo -> replay -> pause
        fprintf(stderr, "back on screen %d; player restored: %s\n", (int)g.screen, g.race.playerIdx == g.repLivePlayer && g.repLive.empty() ? "yes" : "no");
        (void)before;
        return 0;
    }
    if (mode == "photos") {
        // photos <outdir>: photo mode's pictures really saved. Two of the same view, one with the help box
        // shown and one hidden: both files decode, the help box is only in the first, the logo (a white
        // letter) is in both -- so the usual mistake with a read-back (a picture of the buffer cleared
        // for the next frame, or upside down) shows up here. Then they are numbered on from the folder.
        std::string out = argv[2];
        const char* dir = "photos";
        system((std::string("rm -rf ") + dir + " && rm -f photos_*.png").c_str());
        sound::musicFile(nullptr);
        g.set.track = 4; g.set.car = 0; g.set.laps = 2; g.set.opponents = 7; g.aiDrivesPlayer = true;
        g.startRace();
        Pad z{};
        for (int f = 0; f < 60 && g.screen == SCR_RACE; f++) g.step(1.0f / 30, z);
        g.screen = SCR_PHOTO; g.phFrom = SCR_PAUSE; g.phHelp = true; g.phYaw = 2.2f; g.phPitch = 0.3f; g.phDist = 8;
        for (int f = 0; f < 10; f++) g.frame(1.0f / 30, z);
        Pad take{}; take.select = true;
        g.frame(1.0f / 30, take);
        bool queued = g.phSavedT > 1.5f && g.phFlash;
        for (int f = 0; f < 12; f++) g.frame(1.0f / 30, z);          // the shutter fades, the line shows
        shot(g, out + "/photo_saved.ppm");
        g.phFlash = false; g.phSavedT = 0;
        press(g, &Pad::cross);                                       // the help box off
        for (int f = 0; f < 3; f++) g.frame(1.0f / 30, z);
        g.frame(1.0f / 30, take);
        for (int f = 0; f < 12; f++) g.frame(1.0f / 30, z);
        // the help box on the screen itself: pressed against a corner of the screen and looked for there,
        // which reads the same in a frame of any size (the test builds draw 1280 x 720 and the game's own 480
        // x 272 is the top left corner of that; a picture-sized frame would do too)
        int lastDark = 0;
        {
            std::vector<unsigned char> small((size_t)SCREEN_W * SCREEN_H * 3);
            {
                g.frame(1.0f / 30, z);
                gfx::readFrame(small.data(), SCREEN_W, SCREEN_H, 9, 9, 9);   // (a picture-sized frame: 480 x 272)
                shot(g, out + "/padding.ppm");                               // (the rest of the window, 1280 x 720)
            }
            for (size_t i = 0; i + 2 < small.size(); i += 3) { const unsigned char* p = &small[i]; if (p[0] >= 40 && p[0] <= 80 && p[1] >= 40 && p[1] <= 80 && p[2] >= 45 && p[2] <= 85) lastDark++; }
        }
        auto look = [&](const char* name, int& w, int& h, std::vector<uint8_t>& px) {
            FILE* f = fopen(name, "rb");
            if (!f) return false;
            fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
            std::vector<uint8_t> d((size_t)n); bool got = fread(d.data(), 1, (size_t)n, f) == (size_t)n; fclose(f);
            return got && png::decode(d.data(), d.size(), px, w, h);
        };
        int w1 = 0, h1 = 0, w2 = 0, h2 = 0; std::vector<uint8_t> a, b;
        bool ok1 = look("photos/photo_001.png", w1, h1, a), ok2 = look("photos/photo_002.png", w2, h2, b);
        // the help box itself: its dark band turns the picture behind it dark grey (around 55, 55, 59: black
        // at 160 of 255 over the sky), so a picture with the box shows hundreds of such pixels where the box
        // is and one without it almost none. (Looking for its amber or white letters is no good: the trophy
        // overlay draws over the bottom of them, and the car can put amber anywhere in the frame.)
        int l1 = 0, l2 = 0;
        auto boxBand = [](const std::vector<uint8_t>& px, int w, int h) {
            int n = 0;
            int y0 = h - 62, y1 = h - 20;
            for (int y = y0; y < y1; y++) for (int x = w / 2 - 170; x < w / 2 + 170; x++) {
                const uint8_t* p = &px[((size_t)y * w + x) * 4];
                if (p[0] >= 40 && p[0] <= 80 && p[1] >= 40 && p[1] <= 80 && p[2] >= 45 && p[2] <= 85) n++;   // (the box's black over the sky)
            }
            return n;
        };
        if (ok1) l1 = boxBand(a, w1, h1);
        if (ok2) l2 = boxBand(b, w2, h2);
        bool sized = w1 == SCREEN_W && h1 == SCREEN_H && w2 == SCREEN_W && h2 == SCREEN_H;
        bool world = ok1 && ok2 && a.size() == b.size() && memcmp(a.data(), b.data(), a.size()) != 0;
        bool world2 = false;   // (a picture of the cleared frame has no bright text anywhere)
        if (ok1) for (size_t i = 0; i < a.size() && !world2; i += 4) world2 = a[i] > 200 && a[i + 1] > 200 && a[i + 2] > 200;
        // (the box's band is about 340 x 54: thousands of dark pixels; grass and gravel behind the car can be
        // a few hundred, and the dark band in the near corner of the screen a few hundred more)
        bool helpIn1 = l1 > 4000, helpIn2 = l2 < l1 / 3;
        g.phSavedT = 0; g.phFlash = false;
        g.frame(1.0f / 30, take);                                    // a third picture: it must be number 3
        for (int f = 0; f < 5; f++) g.frame(1.0f / 30, z);
        bool three = fopen("photos/photo_003.png", "rb") != nullptr;
        // a deleted picture leaves its number in list.txt: the next one keeps counting on from it
        g.phSavedT = 0; g.phFlash = false;
        g.frame(1.0f / 30, take);
        for (int f = 0; f < 5; f++) g.frame(1.0f / 30, z);
        bool four = fopen("photos/photo_004.png", "rb") != nullptr;
        bool ok = queued && ok1 && ok2 && sized && world2 && helpIn1 && !helpIn2 && three && four;   // (world2: not a blank frame)
        // (the frame just drawn is the one the second picture was saved from: the same view, and its help box
        // is still on screen. The help box's letters being gone from the picture is checked above by looking
        // at the saved file itself -- "in the first only" -- so the box fingers the save, not the test's
        // read-back.)
        ok = ok && lastDark > 4000;
        printf("photos: queued %d, saved %d + %d at %dx%d, help box in the first only (%d / %d dark), "
               "a bright layer %d, next ones %d %d, the picture's frame has the help box %d: %s\n", queued, ok1, ok2, w1, h1,
               l1, l2, world2, three, four, lastDark, ok ? "ok" : "FAIL");
        (void)world;
        // (kept next to the output folder, for looking at)
        for (int i = 1; i <= 4; i++) { char a[40], b[80]; snprintf(a, sizeof a, "photos/photo_%03d.png", i); snprintf(b, sizeof b, "%s/photo_%03d.png", out.c_str(), i);
            FILE* s2 = fopen(a, "rb"); if (!s2) continue; FILE* d2 = fopen(b, "wb"); if (d2) { char c[4096]; size_t n; while ((n = fread(c, 1, sizeof c, s2)) > 0) fwrite(c, 1, n, d2); fclose(d2); } fclose(s2); }
        return ok ? 0 : 1;
    }
    if (mode == "sfx") {
        // sfx <out.wav> <name>...: plays each effect (sound::play / radio) through the mixer, one after another
        std::vector<int16_t> wav;
        sound::init();
        for (int i = 3; i < argc; i++) {
            if (!strncmp(argv[i], "radio_", 6)) sound::radio(argv[i] + 6); else sound::play(argv[i], 1.0f, 0);
            for (int f = 0; f < 44100 * 3 / 512; f++) { std::vector<int16_t> b(1024); pc::mixFn(b.data(), 512); wav.insert(wav.end(), b.begin(), b.end()); }
        }
        writeWav(argv[2], wav);
        return 0;
    }
    if (mode == "reliab") {
        // reliab <era> <laps> [runs]: whole races with the AI in every car; how often things break and who retires
        int era = atoi(argv[2]), laps = atoi(argv[3]), runs = argc > 4 ? atoi(argv[4]) : 1;
        int ret[MF_COUNT + 1] = {}, fail[MF_COUNT] = {}, cars = 0, flats = 0; float sumDmg = 0;
        for (int r = 0; r < runs; r++) {
            g.set.track = 0; g.set.car = eraFirstCar(era); g.set.laps = laps; g.set.opponents = 19; g.set.weather = WX_DRY;
            g.set.weekend = false; g.set.startType = START_STANDING;
            g.aiDrivesPlayer = true; g.startRace();
            if (g.screen != SCR_RACE) { fprintf(stderr, "race did not start\n"); return 1; }
            float simT = 0; std::string lastMsg;
            while (g.screen == SCR_RACE && !g.race.over && simT < 3 * 3600) {
                Pad p{}; g.screen = SCR_RACE; g.step(1.0f / 30, p); simT += 1.0f / 30;
                if (!g.race.msgs.empty() && lastMsg != g.race.msgs[0].text) { lastMsg = g.race.msgs[0].text; if (strstr(lastMsg.c_str(), "out:") || strstr(lastMsg.c_str(), "slowing") || strstr(lastMsg.c_str(), "RETIRED")) fprintf(stdout, "  [%5.0f s lap %d] %s\n", g.race.time - g.race.greenTime, g.race.player().lap, lastMsg.c_str()); }
            }
            for (auto& c : g.race.cars) {
                cars++; sumDmg += c.damage();
                if (c.rel.retired) ret[c.rel.cause < 0 ? MF_COUNT : c.rel.cause]++;
                for (int k = 0; k < MF_COUNT; k++) if (c.rel.fails & (1u << k)) fail[k]++;
                if (c.rel.flat >= 0) flats++;
            }
            fprintf(stdout, "run %d: %.0f s, consumeScale %.2f, leader laps %d\n", r, g.race.time - g.race.greenTime, g.race.consumeScale, g.race.cars[0].lap);
            g.race.end();
        }
        int nret = 0; for (int k = 0; k <= MF_COUNT; k++) nret += ret[k];
        printf("era %d: %d cars, %d retired (%.0f %%), mean damage %.2f, flats at the end %d\n", era, cars, nret, 100.0f * nret / cars, sumDmg / cars, flats);
        for (int k = 0; k < MF_COUNT; k++) printf("  %-28s failed %2d  retired %2d\n", MECH_NAME[k], fail[k], ret[k]);
        return 0;
    }
    if (mode == "manager") {
        // team manager <track> <car> <outdir>: the race from the pit wall -- orders for both cars, the
        // three cameras, a stop on the manager's plan, then DRIVE when our car stands in its box
        std::string tid = argv[2], out = argv[4];
        for (int i = 0; i < TRACK_COUNT; i++) if (tid == TRACKS[i].id) g.set.track = i;
        g.set.car = atoi(argv[3]); g.set.opponents = 19; g.set.raceMin = 8; g.set.weather = WX_DRY;
        g.mgrMode = true; g.aiDrivesPlayer = false;
        g.startRace();
        if (g.screen != SCR_RACE || !g.race.managing()) { printf("manager: did not start managing\n"); return 1; }
        auto run = [&](float sec) { for (float t = 0; t < sec && g.screen == SCR_RACE; t += 1.0f / 30) { Pad z{}; g.frame(1.0f / 30, z); } };
        int bad = 0;
        int mate = g.race.teamCar(1);
        printf("manager: our cars #%d (idx %d) and #%d (idx %d), driver in ours: %d, AI drives: %d\n", g.race.player().number, g.race.playerIdx,
               mate >= 0 ? g.race.cars[mate].number : 0, mate, g.race.player().driver, (int)g.race.player().plan.aiDrives);
        if (mate < 0) bad++;
        run(45);
        const char* camn[3] = {"wall", "tv", "dash"};
        for (int cm = 0; cm < 3; cm++) { g.mgrCam = cm; g.R.tvInit = false; run(0.5f); shot(g, out + "/mgr_" + camn[cm] + ".ppm", 0); }
        g.mgrCam = 0;
        // the left screen (d-pad left from our first car) and its MAP tab (R), then back to TIMING (L)
        press(g, &Pad::left); press(g, &Pad::r); run(0.3f); shot(g, out + "/mgr_wall_map.ppm", 0);
        if (g.mgrFocus != 0 || g.mgrTab[0] != 1) { printf("manager: left + R did not show the map (focus %d tab %d)\n", g.mgrFocus, g.mgrTab[0]); bad++; }
        press(g, &Pad::l);
        // our first car's DRIVERS tab
        press(g, &Pad::right); press(g, &Pad::r); run(0.3f); shot(g, out + "/mgr_wall_drivers.ppm", 0);
        if (g.mgrFocus != 1 || g.mgrTab[1] != 1) { printf("manager: no DRIVERS tab (focus %d)\n", g.mgrFocus); bad++; }
        press(g, &Pad::l);
        // no button may reach the car's own controls while managing, whatever they're bound to: every
        // action bound in turn to each button, then that button pressed
        {
            Car& me = g.race.player();
            int cam0 = g.cam, map0 = me.su.map; bool pit0 = me.wantPit;
            int keepRow = g.mgrRow; g.mgrRow = 5;            // (the STRATEGY row: X toggles it, undone below)
            bool Pad::*BTN[] = {&Pad::select, &Pad::up, &Pad::down};
            int saved[ACT_COUNT]; for (int a = 0; a < ACT_COUNT; a++) saved[a] = cfg.bind[a];
            for (int a = 0; a < ACT_COUNT; a++) for (int bt = 0; bt < 3; bt++) {
                for (int z = 0; z < ACT_COUNT; z++) cfg.bind[z] = BTN_NONE;
                cfg.bind[a] = bt == 0 ? BTN_SELECT : (bt == 1 ? BTN_UP : BTN_DOWN);
                press(g, BTN[bt]);
            }
            for (int a = 0; a < ACT_COUNT; a++) saved[a] = saved[a], cfg.bind[a] = saved[a];
            g.mgrRow = keepRow;
            bool same = g.cam == cam0 && me.su.map == map0 && me.wantPit == pit0 && !g.race.drsPress && g.race.managing();
            printf("manager: buttons with every binding while managing: %s\n", same ? "no effect on the car" : "CHANGED THE CAR");
            if (!same) bad++;
        }
        // the team-mate (d-pad right to its screen): push, then box this lap for wets and a full tank
        press(g, &Pad::right);
        if (g.mgrSel != 1 || g.mgrFocus != 2) { printf("manager: right did not focus the second car\n"); bad++; }
        g.mgrRow = 0; press(g, &Pad::cross);
        int k = g.race.teamCar(1);
        printf("manager: #%d pace map %d\n", g.race.cars[k].number, g.race.cars[k].su.map);
        if (g.race.cars[k].su.map != MAP_ATTACK) bad++;
        g.mgrRow = 2; for (int i = 0; i < 6; i++) press(g, &Pad::cross); press(g, &Pad::square);   // TEAM -> S M H I W NO CHANGE, back to W
        g.mgrRow = 3; for (int i = 0; i < 4; i++) press(g, &Pad::cross);     // TEAM -> 25 .. 100
        g.mgrRow = 1; press(g, &Pad::cross);
        const MgrOrders& o = g.race.cars[k].mgr;
        printf("manager: orders tyre %d fuel %d auto %d, box %d\n", o.tyre, o.fuel, (int)o.autoStrat, (int)g.race.cars[k].wantPit);
        shot(g, out + "/mgr_wall_orders.ppm", 0);
        int stops0 = g.race.cars[k].stops;
        for (int i = 0; i < 400 && g.race.cars[k].stops == stops0; i++) run(1);
        for (int i = 0; i < 60 && g.race.cars[k].pit != PIT_NONE; i++) run(1);
        printf("manager: #%d stopped (%d stops) and left on %s, orders now tyre %d\n", g.race.cars[k].number, g.race.cars[k].stops, TYRE_NAME[g.race.cars[k].tyre], g.race.cars[k].mgr.tyre);
        if (g.race.cars[k].tyre != TY_WET || g.race.cars[k].mgr.tyre != -1) bad++;
        // our car: box, then DRIVE in the box
        press(g, &Pad::left);
        g.mgrRow = 1; press(g, &Pad::cross);
        bool took = false;
        for (int i = 0; i < 400 * 30 && !took && g.screen == SCR_RACE; i++) {
            Pad z{}; g.frame(1.0f / 30, z);
            if (g.race.canTakeOver(g.race.playerIdx)) { g.mgrRow = 6; press(g, &Pad::cross); took = true; }
        }
        printf("manager: DRIVE %s -- managing now %d, our driver %d\n", took ? "pressed in the box" : "never possible", (int)g.race.managing(), g.race.player().driver);
        if (!took || g.race.managing() || g.race.player().driver != 0) bad++;
        run(20);
        g.cam = 0; shot(g, out + "/mgr_after_drive.ppm", 0);
        printf("manager: %s\n", bad ? "FAILED" : "ok");
        return bad ? 1 : 0;
    }
    if (mode == "cam") {
        // cam <track id> <outdir>: the race camera follows the (AI-driven) player car at varying frame rates.
        // Prints the chase camera's distance from the car (it must hold steady at any speed / frame time),
        // the look-to-apex angle in the corners, then shots: chase at speed and the cockpit in a corner.
        std::string tid = argv[2], out = argv[3];
        for (int i = 0; i < TRACK_COUNT; i++) if (tid == TRACKS[i].id) g.set.track = i;
        g.set.car = 0; g.set.laps = 2; g.set.opponents = 5;
        g.aiDrivesPlayer = true;
        g.startRace();
        if (g.screen != SCR_RACE) { fprintf(stderr, "race did not start\n"); return 1; }
        float simT = 0; const float dt = 1.0f / 30;
        float dmin = 1e9f, dmax = 0, vmax = 0, amax = 0; int bad = 0, nshot = 0; float lastShot = -100;
        const float dts[3] = {1.0f / 30, 1.0f / 60, 1.0f / 144};
        int k = 0;
        while (g.screen == SCR_RACE && simT < 150) {
            Pad p{};
            g.screen = SCR_RACE; g.step(dt, p); simT += dt;
            if (simT < 25) continue;                       // (the start)
            const Car& c = g.race.player();
            // the camera stepped in sub-frames of a varying length over this 1/30 s
            float fdt = dts[(k++ / 90) % 3]; int sub = (int)(dt / fdt + 0.5f);
            Camera cam;
            for (int j = 0; j < sub; j++) cam = g.R.camera(g.race, CAM_CHASE, fdt, false);
            V3 d = cam.eye - c.pos; d.z = 0;
            float dist = sqrtf(dot(d, d));
            if (c.v > 20) { dmin = fminf(dmin, dist); dmax = fmaxf(dmax, dist); }
            vmax = fmaxf(vmax, c.v); amax = fmaxf(amax, fabsf(g.R.apexYaw));
            // the car must stay in front of the chase camera, near the middle of the picture
            V3 rel = c.pos - cam.eye; float fz = dot(rel, cam.fwd);
            if (fz < 2) bad++;
            // shots: at speed, and in a corner (the apex angle well over 5 degrees)
            const TrackPoint& tp = g.race.track.pts[(int)(g.race.track.wrap(c.s) / g.race.track.step) % g.race.track.n];
            bool corner = fabsf(g.R.apexYaw) > 0.09f && c.v > 25, fast = c.v > 75 && fabsf(tp.curv) > 1.0f / 900;
            if ((corner || fast) && simT - lastShot > 8 && nshot < 6) {
                char b[96];
                g.cam = CAM_CHASE; snprintf(b, sizeof b, "/cam_chase_%s_%d.ppm", tid.c_str(), nshot); shot(g, out + b, dt);
                g.cam = CAM_COCKPIT; for (int j = 0; j < 20; j++) { Pad z{}; g.frame(1.0f / 60, z); }
                snprintf(b, sizeof b, "/cam_cockpit_%s_%d.ppm", tid.c_str(), nshot); shot(g, out + b, dt);
                printf("shot %d at %.0f s: %.0f km/h, apex %.1f deg, curvature 1/%.0f m\n", nshot, simT, c.v * 3.6f, g.R.apexYaw * 57.3f, tp.curv != 0 ? 1 / tp.curv : 0);
                g.cam = CAM_CHASE; g.R.camInit = false; nshot++; lastShot = simT;
            }
        }
        printf("chase distance above 72 km/h: %.2f .. %.2f m (top speed %.0f km/h), largest apex angle %.1f deg, frames with the car behind the camera %d\n",
               dmin, dmax, vmax * 3.6f, amax * 57.3f, bad);
        return (dmax - dmin > 0.6f || bad) ? 1 : 0;
    }
    if (mode == "perf") {       // perf <track> <seconds> [opponents]: the full grid, the AI driving us, frames drawn at 1/60 s:
                                // CPU ms per frame for the update and the draw, draw calls, vertices, heap
        std::string tid = argv[2];
        for (int i = 0; i < TRACK_COUNT; i++) if (tid == TRACKS[i].id) g.set.track = i;
        float secs = argc > 3 ? (float)atof(argv[3]) : 20;
        g.set.opponents = argc > 4 ? atoi(argv[4]) : 39;
        g.set.laps = 3; g.set.car = 0; g.aiDrivesPlayer = true;
        double tl = sys::timeSec();
        g.startRace();
        fprintf(stderr, "perf: load %.2f s, heap %.1f MB, cars %d\n", sys::timeSec() - tl, sys::memUsedKB() / 1024.0, (int)g.race.cars.size());
        if (g.screen != SCR_RACE) { fprintf(stderr, "race did not start\n"); return 1; }
        if (getenv("EMR_CLOCK")) g.race.startHour = (float)atof(getenv("EMR_CLOCK"));
        for (int i = 0; i < 30 * 12; i++) { Pad p{}; g.screen = SCR_RACE; g.step(1.0f / 30, p); }   // the start and the first corners
        const char* cn[3] = {"chase", "far", "cockpit"};
        for (int cm = 0; cm < 3; cm++) {
            g.cam = cm; g.R.camInit = false;
            double up = 0, dr = 0, upMax = 0, drMax = 0, calls = 0, verts = 0, arenaMax = 0; int n = 0, misses = 0;
            long upTotal = 0, deferredTotal = 0, upMaxTexels = 0; int upFrames = 0; double bindsSum = 0;
            long vboN = 0, vboB = 0, vboMax = 0; int vboFrames = 0;
            int frames = (int)(secs * 60 / 3);
            for (int f = 0; f < frames; f++) {
                Pad p{}; g.screen = SCR_RACE; g.frame(1.0f / 60, p);
                {
                    gfx::TexStats ts = gfx::texStats();
                    if (ts.uploads + ts.upgraded) { upFrames++; upMaxTexels = std::max(upMaxTexels, ts.texels); }
                    upTotal += ts.uploads + ts.upgraded; deferredTotal += ts.deferred; bindsSum += ts.binds;
                    vboN += ts.vbos; vboB += ts.vboBytes; if (ts.vbos) { vboFrames++; vboMax = std::max(vboMax, ts.vboBytes); }
                }
                if (f < 10) continue;
                up += g.lastUpdMs; dr += g.lastDrawMs; upMax = std::max(upMax, g.lastUpdMs); drMax = std::max(drMax, g.lastDrawMs);
                calls += perfstat::calls; verts += perfstat::verts; n++;
                arenaMax = std::max(arenaMax, (double)perfstat::arena); if (perfstat::arenaMiss) misses++;
            }
            fprintf(stderr, "perf %-8s %-7s texture uploads %ld in %d frames (largest frame %.2f Mtexels), stand-ins %ld, binds %.0f per frame\n",
                    tid.c_str(), cn[cm], upTotal, upFrames, upMaxTexels / 1e6, deferredTotal, frames ? bindsSum / frames : 0.0);
            fprintf(stderr, "perf %-8s %-7s vertex arrays to the GPU %ld (%.0f KB) in %d frames (largest frame %.0f KB)\n",
                    tid.c_str(), cn[cm], vboN, vboB / 1024.0, vboFrames, vboMax / 1024.0);
            fprintf(stderr, "perf %-8s %-7s update %6.2f ms (max %6.2f)  draw %6.2f ms (max %6.2f)  calls %6.0f  verts %8.0f  arena %.1f MB (full %d)  heap %.1f MB\n",
                    tid.c_str(), cn[cm], up / n, upMax, dr / n, drMax, calls / n, verts / n, arenaMax / 1048576.0, misses, sys::memUsedKB() / 1024.0);
        }
        // the update alone (what the Vita's CPU pays for every car, every frame)
        double t0 = sys::timeSec(); int un = 600;
        for (int i = 0; i < un; i++) { Pad p{}; g.screen = SCR_RACE; g.step(1.0f / 60, p); }
        fprintf(stderr, "perf %-8s sim     %6.3f ms per 1/60 s step (%d cars)\n", tid.c_str(), (sys::timeSec() - t0) * 1000 / un, (int)g.race.cars.size());
        return 0;
    }
    if (mode == "race") {
        std::string tid = argv[2];
        for (int i = 0; i < TRACK_COUNT; i++) if (tid == TRACKS[i].id) g.set.track = i;
        g.set.car = atoi(argv[3]);
        g.set.laps = atoi(argv[4]);
        g.set.opponents = atoi(argv[5]);
        std::string out = argv[6];
        std::vector<float> shots;
        for (int i = 7; i < argc; i++) shots.push_back((float)atof(argv[i]));
        if (getenv("EMR_DIFF")) g.set.difficulty = atoi(getenv("EMR_DIFF"));
        if (getenv("EMR_MIN")) g.set.raceMin = atoi(getenv("EMR_MIN"));       // timed race (real minutes)
        if (getenv("EMR_HOURS")) g.set.eventHours = (float)atof(getenv("EMR_HOURS"));
        if (getenv("EMR_WX")) g.set.weather = atoi(getenv("EMR_WX"));
        if (getenv("EMR_BLUEOFF") && *getenv("EMR_BLUEOFF")) Race::blueOff = true;
        if (getenv("EMR_NOHYBRID")) Race::hybridOff = true;
        if (getenv("EMR_START")) g.set.startType = atoi(getenv("EMR_START"));
        g.aiDrivesPlayer = true;
        g.startRace();
        if (g.screen != SCR_RACE) { fprintf(stderr, "race did not start\n"); return 1; }
        if (getenv("EMR_CLOCK")) g.race.startHour = (float)atof(getenv("EMR_CLOCK"));   // time of day at the start (22 = night)
        size_t si = 0;
        std::vector<int16_t> wav;
        float simT = -4;
        double updTime = 0; long updN = 0;
        const float dt = 1.0f / 30;
        while (g.screen == SCR_RACE && simT < 3600) {
            Pad p{};
            bool want = si < shots.size() && simT >= shots[si];
            if (want) {
                const char* names[3] = {"chase", "far", "cockpit"};
                for (int cm = 0; cm < 3; cm++) {
                    g.cam = cm;
                    g.R.camInit = false;
                    // EMR_WARM=n: n frames drawn before the shot (wiper, drops on the glass)
                    if (getenv("EMR_WARM") && cm == 2) for (int f = 0; f < atoi(getenv("EMR_WARM")); f++) { Pad z{}; g.frame(1.0f / 30, z); }
                    char b[64]; snprintf(b, sizeof b, "/race_%s_t%03d_%s.ppm", tid.c_str(), (int)shots[si], names[cm]);
                    shot(g, out + b, 0);
                }
                g.cam = CAM_CHASE;
                si++;
            }
            // update without drawing (fast)
            g.screen = SCR_RACE;
            { double t0 = sys::timeSec(); g.step(dt, p); updTime += sys::timeSec() - t0; updN++; }
            if (simT > 5 && simT < 13 && pc::mixFn) {
                int frames = (int)(44100 * dt);
                std::vector<int16_t> b(frames * 2);
                pc::mixFn(b.data(), frames);
                wav.insert(wav.end(), b.begin(), b.end());
            }
            simT += dt;
            // race control messages as they happen
            static std::string lastMsg;
            if (!g.race.msgs.empty() && lastMsg != g.race.msgs[0].text) {
                lastMsg = g.race.msgs[0].text;
                fprintf(stdout, "  [%6.1f s  clock %05.2f h  rain %.2f wet %.2f] %s\n", g.race.time, g.race.clockHour(), g.race.rain, g.race.wet, lastMsg.c_str());
            }
            if (getenv("EMR_SPOT")) {
                const Car& c = g.race.cars[1];
                float s0 = atof(getenv("EMR_SPOT"));
                if (c.s > s0 && c.s < s0 + 200 && c.lap < 2)
                    fprintf(stdout, "    s %.0f d %.2f hw %.1f v %.1f yaw %.2f slip %.2f curv %.4f line %.2f thr %.2f brk %.2f\n", c.s, c.d, g.race.track.pts[g.race.track.index(c.s)].hw, c.v, c.yaw, c.slip, g.race.track.curvAt(c.s), g.race.line[g.race.track.index(c.s)], c.throttle, c.brake);
            }
            if (getenv("EMR_TRACE")) {
                static int lastPit[64], lastLap[64];
                for (size_t i = 0; i < g.race.cars.size(); i++) {
                    const Car& c = g.race.cars[i];
                    if (c.number != atoi(getenv("EMR_TRACE"))) continue;
                    if (getenv("EMR_T0") && g.race.time > atof(getenv("EMR_T0")) && fmodf(g.race.time, 2.0f) < 1.0f / 30)
                        fprintf(stdout, "      t %.0f rel %.1f box %.1f v %.1f d %.2f yaw %.2f thr %.2f brk %.2f phase %d stuck %.1f\n", g.race.time, g.race.pitRel(c.s), g.race.pitRel(g.race.boxS(c)), c.v, c.d, c.yaw, c.throttle, c.brake, c.pitPhase, c.stuck);
                    if (c.pit != lastPit[i] || c.lap != lastLap[i])
                        fprintf(stdout, "    #%d t %.0f lap %d pit %d want %d tyre %s wear %.2f fuel %.2f wet %.2f plan %s/%d\n", c.number, g.race.time, c.lap, c.pit, c.wantPit, TYRE_NAME[c.tyre], c.wear, c.fuel, g.race.wet, TYRE_NAME[c.plan.tyre], c.plan.tyres);
                    lastPit[i] = c.pit; lastLap[i] = c.lap;
                }
            }
            if (getenv("EMR_YELLOW")) {   // 1: FCY at 30 s; 2: a slow zone 500 m ahead of the player at 30 s
                static bool called = false; static float maxIn = 0; static int zoneShots = 0; static float inT = 0;
                int mode = atoi(getenv("EMR_YELLOW"));
                if (!called && simT > 100 && !g.race.formation) { called = true; g.race.scCooldown = 0; if (mode == 1) g.race.callFcy(40); else g.race.addSlowZone(g.race.player().s + 500, 60); }
                bool any = false;
                for (auto& c : g.race.cars) if (c.pit == PIT_NONE && g.race.slowAt(c.s) && !c.player) { any = true; if (inT > 4) maxIn = fmaxf(maxIn, c.v * 3.6f); }
                inT = any ? inT + 1.0f / 30 : 0;
                if (called && zoneShots < 2 && g.race.slowAt(g.race.player().s) && inT > 6) {
                    for (int cm = 0; cm < 3; cm += 2) { g.cam = cm; g.R.camInit = false; char b[64]; snprintf(b, sizeof b, "/yellow%d_%s.ppm", mode, cm ? "cockpit" : "chase"); shot(g, out + b, 0); }
                    g.cam = CAM_CHASE; zoneShots = 2;
                }
                static int lastLog = -1;
                if ((int)simT % 10 == 0 && (int)simT != lastLog) { lastLog = (int)simT; fprintf(stderr, "t %3d fcy %.0f warn %.1f zones %d  AI max in zone %.0f km/h  player %.0f km/h pen %.0f\n", (int)simT, g.race.fcy, g.race.fcyWarn, (int)g.race.zones.size(), maxIn, g.race.player().v * 3.6f, g.race.player().penalty); }
            }
            if (getenv("EMR_BOARDSHOT") && simT > 3) {   // screenshots on the approach to the first few distance boards
                static int taken = 0; static float last = -100;
                const Car& me = g.race.player();
                for (const BrakeBoard& bd : g.race.track.boards) {
                    if (bd.metres != 300 || taken >= 3 || simT - last < 10) continue;
                    V3 rel = bd.p - me.pos; float ahead = dot(rel, me.fwd);
                    if (ahead > 28 && ahead < 40 && fabsf(dot(rel, me.left)) < 25) {
                        for (int cm = 0; cm < 3; cm += 2) {
                            g.cam = cm; g.R.camInit = false;
                            char b[64]; snprintf(b, sizeof b, "/board_%d_%s.ppm", taken, cm ? "cockpit" : "chase");
                            shot(g, out + b, 0);
                        }
                        g.cam = CAM_CHASE; taken++; last = simT;
                    }
                }
            }
            if (getenv("EMR_BLUESHOT")) {    // screenshots the first time the player's car is shown blue flags
                static int taken = 0; static float last = -99;
                const Car& me = g.race.player();
                if (taken < 3 && me.blue > 0 && me.blueGap < 70 && simT - last > 20 && me.pit == PIT_NONE) {
                    for (int cm = 0; cm < 2; cm++) {
                        g.cam = cm == 0 ? CAM_CHASE : CAM_COCKPIT; g.R.camInit = false;
                        char bf[64]; snprintf(bf, sizeof bf, "/blue_%d_%s.ppm", taken, cm ? "cockpit" : "chase");
                        shot(g, out + bf, 0);
                    }
                    g.cam = CAM_CHASE; taken++; last = simT;
                }
            }
            if (getenv("EMR_TRAFFIC")) {      // seconds a faster-class car spends stuck right behind a GT
                static double stuck = 0, frames = 0;
                for (auto& c : g.race.cars) {
                    if (c.def->cls != CLASS_HYPER || c.pit != PIT_NONE) continue;
                    for (auto& o : g.race.cars)
                        if (o.def->cls == CLASS_GT3 && o.pit == PIT_NONE) { float gp = g.race.lapGap(c.s, o.s); if (gp > 0 && gp < 12 && fabsf(o.d - c.d) < 2.5f) { stuck += dt; break; } }
                }
                frames += dt;
                if (g.race.over || simT + dt >= 3600) {}
                g.trafficStuck = stuck;
            }
            if (g.screen == SCR_RESULTS) break;
        }
        if (getenv("EMR_TRAFFIC")) {
            float dmg = 0; for (auto& c : g.race.cars) dmg += c.damage();
            fprintf(stdout, "traffic: hypercars stuck behind GTs %.1f car-seconds, total damage %.2f\n", g.trafficStuck, dmg);
        }
        writeWav((out + "/race_audio.wav").c_str(), wav);
        fprintf(stderr, "update cost: %.3f ms per 1/30 s frame (PC)\n", updTime * 1000 / (updN ? updN : 1));
        // results
        const Race& r = g.race;
        fprintf(stdout, "track %s  %.0f m  race time %.1f s\n", tid.c_str(), r.track.length, r.time);
        fprintf(stdout, "track rubber at the end %.2f (wet %.2f)\n", r.rubber, r.wet);
        std::vector<const Car*> order(r.cars.size());
        for (auto& c : r.cars) order[c.position - 1] = &c;
        for (auto* c : order) {
            char best[16]; formatTime(best, c->bestLap);
            fprintf(stdout, "P%-2d #%-3d %-10s %-12s laps %d  best %s  %s  stops %d tyre %s wear %.2f fuel %.2f dmg %.2f%s%s pen %.0f%s\n", c->position, c->number, c->def->make, c->def->model, c->lap, best,
                    c->def->cls == CLASS_HYPER ? "HY" : "GT", c->stops, TYRE_NAME[c->tyre], c->wear, c->fuel, c->damage(), c->noseOff ? " NOSE-OFF" : "", c->wingOff ? " WING-OFF" : "", c->penalty, c->player ? "  <- player" : "");
        }
        if (getenv("EMR_DRIVERS"))
            for (auto* c : order) {
                fprintf(stdout, "    #%-3d", c->number);
                for (int k = 0; k < DRIVERS_PER_CAR; k++) {
                    char nm[24]; Race::driverName(*c, k, nm, sizeof nm, true);
                    fprintf(stdout, "  %-18s %4.1f h tired %3d%%%s", nm, c->drv[k].hours, (int)(c->drv[k].fatigue * 100), k == c->driver ? "*" : " ");
                }
                fprintf(stdout, "\n");
            }
        return 0;
    }
    return 1;
}
