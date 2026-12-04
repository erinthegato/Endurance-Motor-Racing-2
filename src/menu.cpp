// The menus live inside a 3D pit garage: the car sits in its box, and every menu is a screen or
// board standing in the garage (a monitor on a stand, the big wall screen, a pit board). The camera
// walks from one to the next. The same panel code draws the settings flat over a paused race.
#include "setupeng.h"
#include "trophies.h"
#include "records.h"
#include "setups.h"
#include "game.h"
#include "clip.h"
#include <cstdio>
#include <cstring>
#include <algorithm>

static const u32 WHITE = RGBA(255, 255, 255), DIM = RGBA(175, 185, 200), ACC = RGBA(255, 150, 40), GOLD = RGBA(255, 215, 70), INK = RGBA(20, 20, 20);
static const char* STARTP[3] = {"Pole", "Middle", "Back"};
static const char* STARTT[4] = {"Rolling (WEC)", "Rolling", "Standing", "Le Mans style"};
static const char* WXN[4] = {"Changeable", "Dry", "Wet", "Thunderstorm"};
static const char* CAMS[CAM_COUNT] = {"Chase", "Far chase", "Cockpit"};

// ------------------------------------------------------------------ a screen in the world
struct Panel {
    Renderer* R = nullptr;
    bool flat = false;            // true: drawn straight onto the display (pause menu)
    M4 m;                         // centre of the screen; x right, y up, z towards the viewer
    float vw = 480, vh = 272;     // layout size in "pixels"
    float k = 0.0075f;            // metres per pixel
    std::vector<WorldVertex> fills, glyphs;

    void quad(std::vector<WorldVertex>& o, float x, float y, float w, float h, float u0, float v0, float u1, float v1, u32 col, float z) {
        float x0 = (x - vw * 0.5f) * k, x1 = (x + w - vw * 0.5f) * k, y1 = (vh * 0.5f - y) * k, y0 = (vh * 0.5f - y - h) * k;
        WorldVertex a{u0, v1, col, x0, y0, z}, b{u1, v1, col, x1, y0, z}, c{u1, v0, col, x1, y1, z}, d{u0, v0, col, x0, y1, z};
        o.push_back(a); o.push_back(b); o.push_back(c); o.push_back(a); o.push_back(c); o.push_back(d);
    }
    void fill(float x, float y, float w, float h, u32 col) {
        if (flat) { gfx::drawFill2D(x, y, w, h, col); return; }
        quad(fills, x, y, w, h, 0, 0, 0, 0, col, 0.004f);
    }
    float width(const char* s, float scale = 1) const { return R->font.width(s, scale); }
    void text(float x, float y, const char* s, u32 col, float scale = 1) {
        const Font& f = R->font;
        if (flat) { f.draw(x, y, s, col, scale); return; }
        for (; *s; s++) {
            int c = (unsigned char)*s; if (c < 32 || c > 126) c = '?';
            const Font::Glyph& g = f.g[c - 32];
            if (c != ' ') quad(glyphs, x + g.xoff * scale, y, g.w * scale, g.h * scale, f.u(g.x), f.v(g.y),
                               f.u(g.x + g.w), f.v(g.y + g.h), col, 0.008f);
            x += g.adv * scale;
        }
    }
    // one line that fits maxW: shrinks the text a little (down to minScale), then cuts it with "..."
    void textFit(float x, float y, const char* s, u32 col, float scale, float maxW, float minScale = 0) {
        if (minScale <= 0) minScale = scale * 0.82f;
        float sc = scale;
        if (width(s, sc) > maxW) sc = fmaxf(minScale, sc * maxW / width(s, sc));
        if (width(s, sc) <= maxW) { text(x, y + (scale - sc) * 6, s, col, sc); return; }
        char b[128]; int n = (int)strlen(s); if (n > 120) n = 120;
        while (n > 0) { snprintf(b, sizeof b, "%.*s...", n, s); if (width(b, sc) <= maxW) break; n--; }
        text(x, y + (scale - sc) * 6, b, col, sc);
    }
    void textC(float x, float y, const char* s, u32 col, float scale = 1) { text(x - width(s, scale) * 0.5f, y, s, col, scale); }
    void textR(float x, float y, const char* s, u32 col, float scale = 1) { text(x - width(s, scale), y, s, col, scale); }
    // circuit outline (and nothing else) as dots
    void map(const Track& t, float x, float y, float size, u32 col) {
        float kk = size * t.mapScale;
        int stride = (int)(1.2f / (kk * t.step)); if (stride < 1) stride = 1;
        for (int i = 0; i < t.n; i += stride)
            fill(x + (t.pts[i].p.x - t.mapMinX) * kk - 1, y + size - (t.pts[i].p.y - t.mapMinY) * kk - 1, 2.2f, 2.2f, col);
        fill(x + (t.pts[0].p.x - t.mapMinX) * kk - 2, y + size - (t.pts[0].p.y - t.mapMinY) * kk - 2, 4, 4, RGBA(255, 150, 40));
    }
    void flush(const V3& eye) {
        if (flat) return;
        M4 mm = M4::translate(V3(0, 0, 0) - eye) * m;
        gfx::setBlend(true); gfx::setDepthWrite(false);
        for (int pass = 0; pass < 2; pass++) {
            std::vector<WorldVertex>& v = pass ? glyphs : fills;
            if (v.empty()) continue;
            int bytes = (int)(v.size() * sizeof(WorldVertex));
            WorldVertex* p = (WorldVertex*)gfx::frameAlloc(bytes);
            if (p) {
                memcpy(p, v.data(), bytes);
                gfx::flushCache(p, bytes);
                gfx::bindTexture(pass ? &R->font.tex : nullptr);
                gfx::drawWorld(p, (int)v.size(), PRIM_TRIANGLES, mm);
            }
            v.clear();
        }
        gfx::setDepthWrite(true); gfx::setBlend(false);
    }
};

static void fmtLength(char* out, const RaceSettings& s) {
    if (s.raceMin <= 0 && s.laps >= 999) { snprintf(out, 24, "Full (%d laps)", TRACKS[s.track].gpLaps); return; }
    if (s.raceMin <= 0) { snprintf(out, 24, "%d lap%s", s.laps, s.laps == 1 ? "" : "s"); return; }
    if (s.raceMin >= RACE_FULL) { snprintf(out, 24, "Full length (real time)"); return; }
    if (s.raceMin >= 60) snprintf(out, 24, "%d h%s", s.raceMin / 60, s.raceMin % 60 ? " 30" : "");
    else snprintf(out, 24, "%d min", s.raceMin);
}

// a weather icon (F1-game style), size s px at (x, y) top left: sun / moon, cloud, rain, storm
static void wxIcon(Panel& P, float x, float y, float s, float rain, bool storm, bool night) {
    float k = s / 24.0f;
    auto R = [&](float a, float b, float w, float h, u32 c) { P.fill(x + a * k, y + b * k, w * k, h * k, c); };
    bool cloudy = rain >= 0.05f;
    if (!cloudy || rain < 0.35f) {
        // the sun (or the moon at night), behind any cloud
        if (night) { R(3, 1, 11, 11, RGBA(235, 235, 210)); R(8, 0, 8, 9, RGBA(10, 30, 60)); }
        else {
            u32 sun = RGBA(255, 205, 40);
            R(4, 3, 10, 10, sun); R(8, 0, 2, 2, sun); R(8, 14, 2, 2, sun); R(1, 7, 2, 2, sun); R(15, 7, 2, 2, sun);
        }
    }
    if (cloudy) {
        u32 cl = rain > 0.65f || storm ? RGBA(110, 118, 132) : RGBA(205, 212, 222);
        R(5, 7, 10, 7, cl); R(10, 4, 9, 10, cl); R(3, 10, 19, 6, cl);
        int drops = rain < 0.35f ? 2 : (rain < 0.65f ? 3 : 4);
        for (int d = 0; d < drops; d++) R(5 + d * 4.5f, 17 + (d & 1) * 2, 1.6f, 4, RGBA(80, 160, 255));
        if (storm) { u32 b = RGBA(255, 220, 40); R(13, 15, 3, 3, b); R(11, 18, 3, 3, b); R(13, 20, 2, 3, b); }
    } else if (!night) {
        // a clear sky: nothing more
    }
}

// the track condition: a strip of road, grey when dry, darker and shining when damp, blue puddles when wet
static void trackIcon(Panel& P, float x, float y, float wet) {
    P.fill(x, y, 24, 14, wet < 0.1f ? RGBA(120, 122, 128) : (wet < 0.4f ? RGBA(70, 74, 84) : RGBA(46, 52, 66)));
    P.fill(x + 11, y + 2, 2, 4, RGBA(240, 240, 240)); P.fill(x + 11, y + 8, 2, 4, RGBA(240, 240, 240));
    if (wet >= 0.1f) P.fill(x + 3, y + 4, 5, 2, RGBA(170, 190, 220, 200));
    if (wet >= 0.4f) { P.fill(x + 15, y + 8, 6, 3, RGBA(70, 140, 240)); P.fill(x + 3, y + 9, 5, 2, RGBA(70, 140, 240)); }
}

// how fast the race clock runs: two short tip lines ("30 min real = 6 h at the track" /
// "Clock x12: 1 real min = 12 min of race time"). A lap race runs in real time.
static void fmtSpan(char* out, int n, float minutes) {
    int m = (int)(minutes + 0.5f);
    if (m >= 60) { if (m % 60) snprintf(out, n, "%d h %d min", m / 60, m % 60); else snprintf(out, n, "%d h", m / 60); }
    else snprintf(out, n, "%d min", m);
}
static void clockTip(char* a, char* b, int n, const RaceSettings& s) {
    if (s.raceMin <= 0) {
        snprintf(a, n, "TIP: a lap race runs in real time");
        snprintf(b, n, "(the clock, fuel and tyres all at x1)");
        return;
    }
    float hours = s.eventHours > 0 ? s.eventHours : TRACKS[s.track].hours;
    if (s.raceMin >= RACE_FULL) {
        char e[24]; fmtSpan(e, sizeof e, hours * 60);
        snprintf(a, n, "FULL LENGTH: %.15s in real time", e);
        snprintf(b, n, "(stints, drivers, night: all x1; save and resume)");
        return;
    }
    float scale = hours * 60.0f / s.raceMin;
    char r[24], e[24], one[24];
    fmtSpan(r, sizeof r, (float)s.raceMin); fmtSpan(e, sizeof e, hours * 60); fmtSpan(one, sizeof one, scale);
    snprintf(a, n, "TIP: %.15s real = %.15s at the track", r, e);
    snprintf(b, n, "Clock x%.0f: 1 real min = %.15s", scale, one);
}

// ------------------------------------------------------------------ the garage
namespace {
const V3 Z(0, 0, 1);
struct Station { V3 eye, target; float fov; };
// where the camera stands for each group of screens
const Station ST_TITLE = {V3(3.7f, -5.7f, 1.7f), V3(-0.4f, 0.9f, 0.85f), 46};
const Station ST_CAR = {V3(-4.7f, -4.7f, 1.7f), V3(1.1f, 0.4f, 0.6f), 46};
const Station ST_SETUP = {V3(4.8f, 3.5f, 1.7f), V3(-0.4f, -1.2f, 0.7f), 46};
const Station ST_WALL = {V3(-2.35f, 1.72f, 1.95f), V3(-2.6f, 4.9f, 2.0f), 37};

std::vector<WorldVertex> garage;
size_t standsFirst = 0;           // the monitors on stands are the last part of the garage (left out in the showroom)
Panel pTitle, pCarList, pCarInfo, pSetup, pSetupInfo, pWall;
bool built = false;

void gq(const V3& a, const V3& b, const V3& c, const V3& d, u32 ca, u32 cb) {
    WorldVertex A{0, 0, ca, a.x, a.y, a.z}, B{0, 0, ca, b.x, b.y, b.z}, C{0, 0, cb, c.x, c.y, c.z}, D{0, 0, cb, d.x, d.y, d.z};
    garage.push_back(A); garage.push_back(B); garage.push_back(C); garage.push_back(A); garage.push_back(C); garage.push_back(D);
}
u32 shade(u32 c, float k) { return RGBA((int)((c & 255) * k), (int)(((c >> 8) & 255) * k), (int)(((c >> 16) & 255) * k)); }
void gbox(const V3& lo, const V3& hi, u32 col) {
    V3 a(lo.x, lo.y, lo.z), b(hi.x, lo.y, lo.z), c(hi.x, hi.y, lo.z), d(lo.x, hi.y, lo.z);
    V3 e(lo.x, lo.y, hi.z), f(hi.x, lo.y, hi.z), g(hi.x, hi.y, hi.z), h(lo.x, hi.y, hi.z);
    gq(e, f, g, h, col, col);                                           // top
    gq(a, b, f, e, shade(col, 0.8f), shade(col, 0.8f)); gq(d, c, g, h, shade(col, 0.7f), shade(col, 0.7f));
    gq(a, d, h, e, shade(col, 0.6f), shade(col, 0.6f)); gq(b, c, g, f, shade(col, 0.9f), shade(col, 0.9f));
}

// a monitor on a stand, placed in front of a camera station (so it reads well from there)
Panel standPanel(Renderer* R, const Station& s, float dist, float rightOff, float upOff, float vw, float vh, float k, float yaw) {
    V3 f = norm(s.target - s.eye), right = norm(cross(f, Z));
    V3 pos = s.eye + f * dist + right * rightOff + Z * upOff;
    V3 n = norm(V3(-f.x, -f.y, 0));
    float c = cosf(yaw), sn = sinf(yaw);
    n = V3(n.x * c - n.y * sn, n.x * sn + n.y * c, 0);
    V3 pr = cross(Z, n);
    Panel p; p.R = R; p.vw = vw; p.vh = vh; p.k = k;
    p.m = M4::basis(pr, Z, n, pos);
    // screen, bezel and stand
    float w = vw * k * 0.5f, h = vh * k * 0.5f, e = 0.035f;
    V3 back = pos - n * 0.01f;
    gq(back - pr * (w + e) - Z * (h + e), back + pr * (w + e) - Z * (h + e), back + pr * (w + e) + Z * (h + e), back - pr * (w + e) + Z * (h + e), RGBA(30, 32, 38), RGBA(44, 46, 54));
    gq(pos - pr * w - Z * h, pos + pr * w - Z * h, pos + pr * w + Z * h, pos - pr * w + Z * h, RGBA(8, 11, 18), RGBA(14, 18, 28));
    V3 foot = pos - n * 0.05f;
    float bottom = pos.z - h - e;
    if (bottom > 0.1f) {
        gbox(V3(foot.x - 0.03f, foot.y - 0.03f, 0), V3(foot.x + 0.03f, foot.y + 0.03f, bottom), RGBA(60, 62, 70));
        gbox(V3(foot.x - 0.25f, foot.y - 0.25f, 0), V3(foot.x + 0.25f, foot.y + 0.25f, 0.04f), RGBA(50, 52, 58));
    }
    return p;
}

void buildGarage(Renderer* R) {
    built = true;
    garage.clear();
    const float W = 7, D = 5, H = 4.6f;
    u32 floorC = RGBA(96, 100, 108), wallC = RGBA(196, 200, 208), wallD = RGBA(150, 154, 162);
    // floor in strips (lighter under the lights), the painted car box
    for (int i = 0; i < 7; i++) {
        float x0 = -W + i * 2.0f, x1 = x0 + 2.0f;
        u32 c0 = shade(floorC, 0.85f + 0.15f * (i % 2));
        gq(V3(x0, -D, 0), V3(x1, -D, 0), V3(x1, D, 0), V3(x0, D, 0), shade(c0, 1.08f), shade(c0, 0.82f));
    }
    u32 yel = RGBA(240, 200, 40);
    for (int s = -1; s <= 1; s += 2) {
        gq(V3(s * 1.5f - 0.05f, -3.2f, 0.005f), V3(s * 1.5f + 0.05f, -3.2f, 0.005f), V3(s * 1.5f + 0.05f, 3.0f, 0.005f), V3(s * 1.5f - 0.05f, 3.0f, 0.005f), yel, yel);
        gq(V3(-1.5f, s * 3.1f - 0.05f, 0.005f), V3(1.5f, s * 3.1f - 0.05f, 0.005f), V3(1.5f, s * 3.1f + 0.05f, 0.005f), V3(-1.5f, s * 3.1f + 0.05f, 0.005f), yel, yel);
    }
    // walls: back, sides, front either side of the door and the lintel above it
    gq(V3(-W, D, 0), V3(W, D, 0), V3(W, D, H), V3(-W, D, H), wallD, wallC);
    gq(V3(-W, -D, 0), V3(-W, D, 0), V3(-W, D, H), V3(-W, -D, H), shade(wallD, 0.85f), shade(wallC, 0.85f));
    gq(V3(W, -D, 0), V3(W, D, 0), V3(W, D, H), V3(W, -D, H), shade(wallD, 0.92f), shade(wallC, 0.92f));
    for (int s = -1; s <= 1; s += 2)
        gq(V3(s * W, -D, 0), V3(s * 4.2f, -D, 0), V3(s * 4.2f, -D, H), V3(s * W, -D, H), shade(wallD, 0.7f), shade(wallC, 0.7f));
    gq(V3(-4.2f, -D, 3.5f), V3(4.2f, -D, 3.5f), V3(4.2f, -D, H), V3(-4.2f, -D, H), shade(wallC, 0.65f), shade(wallC, 0.7f));
    // ceiling with light strips
    gq(V3(-W, -D, H), V3(W, -D, H), V3(W, D, H), V3(-W, D, H), RGBA(58, 60, 66), RGBA(48, 50, 56));
    for (int i = -1; i <= 1; i++)
        gq(V3(i * 4.0f - 0.2f, -3.5f, H - 0.03f), V3(i * 4.0f + 0.2f, -3.5f, H - 0.03f), V3(i * 4.0f + 0.2f, 3.5f, H - 0.03f), V3(i * 4.0f - 0.2f, 3.5f, H - 0.03f), RGBA(255, 255, 245), RGBA(255, 255, 245));
    // outside the door: the pit lane, the pit wall with its fence, the track and the far bank
    gq(V3(-30, -15, -0.02f), V3(30, -15, -0.02f), V3(30, -D, -0.02f), V3(-30, -D, -0.02f), RGBA(84, 86, 90), RGBA(74, 76, 80));
    gq(V3(-30, -9.0f, -0.01f), V3(30, -9.0f, -0.01f), V3(30, -8.8f, -0.01f), V3(-30, -8.8f, -0.01f), RGBA(235, 235, 235), RGBA(235, 235, 235));
    for (int i = -6; i < 6; i++)
        gbox(V3(i * 5.0f, -15.3f, 0), V3(i * 5.0f + 5.0f, -15.0f, 1.1f), (i & 1) ? RGBA(200, 40, 40) : RGBA(225, 225, 220));
    gq(V3(-30, -32, -0.03f), V3(30, -32, -0.03f), V3(30, -15, -0.03f), V3(-30, -15, -0.03f), RGBA(56, 58, 62), RGBA(62, 64, 68));
    gq(V3(-60, -90, -0.04f), V3(60, -90, -0.04f), V3(60, -32, -0.04f), V3(-60, -32, -0.04f), RGBA(70, 120, 60), RGBA(80, 135, 66));
    gq(V3(-40, -40, 0), V3(40, -40, 0), V3(40, -44, 7), V3(-40, -44, 7), RGBA(120, 124, 132), RGBA(150, 156, 166));   // far grandstand
    // furniture: tool chests, a workbench, shelves
    gbox(V3(5.6f, 2.4f, 0), V3(6.7f, 4.4f, 1.05f), RGBA(190, 40, 36));
    gbox(V3(5.7f, 2.5f, 1.05f), V3(6.6f, 3.3f, 1.5f), RGBA(170, 34, 30));
    gbox(V3(2.2f, 4.3f, 0.85f), V3(5.2f, 4.95f, 0.92f), RGBA(120, 96, 70));
    gbox(V3(2.3f, 4.4f, 0), V3(2.4f, 4.9f, 0.85f), RGBA(70, 72, 78)); gbox(V3(5.0f, 4.4f, 0), V3(5.1f, 4.9f, 0.85f), RGBA(70, 72, 78));
    gbox(V3(-6.9f, -1.0f, 0), V3(-6.3f, 1.4f, 2.1f), RGBA(74, 78, 90));
    // the wall screen's bezel
    gbox(V3(-4.5f, 4.88f, 0.92f), V3(-0.7f, 4.99f, 3.08f), RGBA(30, 32, 38));
    gq(V3(-4.42f, 4.875f, 0.96f), V3(-0.78f, 4.875f, 0.96f), V3(-0.78f, 4.875f, 3.04f), V3(-4.42f, 4.875f, 3.04f), RGBA(8, 11, 18), RGBA(14, 18, 28));
    pWall = Panel(); pWall.R = R; pWall.vw = 480; pWall.vh = 272; pWall.k = 0.0075f;
    pWall.m = M4::basis(V3(1, 0, 0), Z, V3(0, -1, 0), V3(-2.6f, 4.87f, 2.0f));
    // monitors on stands for the other stations
    standsFirst = garage.size();
    pTitle = standPanel(R, ST_TITLE, 2.3f, 0.74f, 0.02f, 200, 176, 0.0072f, -0.22f);
    pCarList = standPanel(R, ST_CAR, 2.2f, -0.86f, 0.0f, 200, 262, 0.0068f, 0.16f);
    pCarInfo = standPanel(R, ST_CAR, 2.0f, 0.62f, -0.62f, 270, 58, 0.0052f, -0.1f);
    pSetup = standPanel(R, ST_SETUP, 2.2f, -0.74f, 0.0f, 236, 258, 0.0068f, 0.14f);
    pSetupInfo = standPanel(R, ST_SETUP, 2.0f, 0.78f, -0.62f, 250, 44, 0.0052f, -0.1f);
    gfx::flushCache(garage.data(), (int)garage.size() * (int)sizeof(WorldVertex));
}

const Station& stationFor(Screen s) {
    switch (s) {
        case SCR_TITLE: return ST_TITLE;
        case SCR_CAR: return ST_CAR;
        case SCR_SETTINGS: return ST_SETUP;
        case SCR_LIVERY: return ST_CAR;
        default: return ST_WALL;
    }
}
}   // namespace

// [walk] the monitors on stands (walk.cpp walks round them): screen centres and the way they face
int menuStands(V3* pos, V3* facing, int max) {
    if (!built) return 0;
    Panel* all[5] = {&pTitle, &pCarList, &pCarInfo, &pSetup, &pSetupInfo};
    int n = 0;
    for (Panel* p : all) {
        if (n >= max) break;
        pos[n] = V3(p->m.m[12], p->m.m[13], p->m.m[14]); facing[n] = V3(p->m.m[8], p->m.m[9], 0); n++;
    }
    return n;
}

// ------------------------------------------------------------------ drawing the garage and its screens
// [walk] a desk monitor in our garage at the track (walk.cpp): the setup computer, the session screen
// (weather / timing), the pit plans' title; `live`: the whole screen, else just its title (far off)
void Game::drawGarageDesk(int which, const V3& pos, const V3& facing, const V3& eye, bool live) {
    // (a landscape screen laid out at the setup computer's own size -- it runs to x ~296 and y ~224 -- so
    // nothing hangs off its edges: 306 x 228 units on 0.98 x 0.73 m of glass)
    Panel p; p.R = &R; p.vw = 306; p.vh = 228; p.k = 0.0032f;
    V3 pr = norm(cross(Z, facing));
    p.m = M4::basis(pr, Z, facing, pos);
    p.fill(0, 0, p.vw, p.vh, RGBA(8, 11, 18));
    static const char* TITLE[3] = {"CAR SETUP", "SESSION", "PIT PLANS"};
    if (live && which == 2 && screen == SCR_WALK && walkFocus == WST_PLANS) {
        // the plan editor, on the monitor (laid out to its 306 x 228)
        p.fill(0, 0, p.vw, 22, RGBA(0, 0, 0, 160)); p.fill(0, 22, p.vw, 2, ACC);
        p.textC(p.vw / 2, 3, "PIT PLANS", WHITE, 0.9f);
        for (int i = 0; i < PLANS; i++) {
            float bx = 13 + i * 72, by = 30;
            u32 c = i == planEdit ? ACC : (pitPlanSet[i] ? RGBA(60, 70, 90) : RGBA(30, 34, 44));
            p.fill(bx, by, 64, 18, c);
            char b[8]; snprintf(b, sizeof b, "%d", i + 1);
            p.textC(bx + 32, by + 2, b, i == planEdit ? INK : WHITE, 0.8f);
        }
        const PitPlan& q = pitPlans[planEdit];
        char v[8][64];
        snprintf(v[0], 64, "Plan %d", planEdit + 1);
        snprintf(v[1], 64, "Tyres  < %s >", q.tyres ? TYRE_NAME[q.tyre] : "stay on");
        if (raceLoaded && !race.ep().refuel) snprintf(v[2], 64, "Fuel  (no refuelling)");
        else snprintf(v[2], 64, "Fuel  < fill to %.0f%% >", q.fuel * 100);
        snprintf(v[3], 64, "Repairs  < %s >", q.repair ? "yes" : "no");
        if (q.swapDriver && raceLoaded) { char dn[24]; Race::driverName(race.player(), q.nextDriver, dn, sizeof dn); snprintf(v[4], 64, "Driver  < change to %s >", dn); }
        else snprintf(v[4], 64, "Driver  < stay in >");
        snprintf(v[5], 64, "In use  < %s >", pitPlanSet[planEdit] ? "yes" : "no (empty)");
        snprintf(v[6], 64, "Let the engineer decide");
        snprintf(v[7], 64, "Done");
        for (int r = 0; r < 8; r++) {
            float y = 52 + r * 16;
            if (r == planRow) p.fill(10, y - 2, p.vw - 20, 15, RGBA(255, 150, 40, 230));
            u32 col = r == planRow ? INK : (r >= 1 && r <= 4 && !pitPlanSet[planEdit] ? DIM : (r == 6 ? RGBA(150, 210, 255) : WHITE));
            p.textC(p.vw / 2, y, v[r], col, 0.66f);
        }
        // the setup engineer's strategy (from the laps so far, or her estimate)
        if (raceLoaded) {
            setupeng::Strategy st = setupeng::strategy(race);
            p.fill(10, 179, p.vw - 20, 1, RGBA(60, 70, 90));
            p.textC(p.vw / 2, 182, st.line[0], RGBA(150, 210, 255), 0.52f);
            char l2[150]; snprintf(l2, sizeof l2, "%s  |  %s", st.line[1], st.line[2]);
            p.textC(p.vw / 2, 193, l2, RGBA(150, 210, 255), 0.46f);
        }
        p.textC(p.vw / 2, 205, "In the race: the PIT RADIO (right stick left, or hold SELECT) calls a plan", DIM, 0.44f);
        p.textC(p.vw / 2, 216, "UP/DOWN  row   LEFT/RIGHT  change   X  select   O  back", DIM, 0.5f);
    } else if (!live || which == 2) {
        p.textC(p.vw / 2, p.vh / 2 - 34, TITLE[which], WHITE, 1.3f);
        if (which == 2) {
            char b[48];
            for (int i = 0; i < PLANS; i++) {
                const PitPlan& q = pitPlans[i];
                if (pitPlanSet[i]) snprintf(b, sizeof b, "%d  %s  %.0f%%%s", i + 1, q.tyres ? TYRE_NAME[q.tyre] : "no tyres", q.fuel * 100, q.swapDriver ? "  swap" : "");
                else snprintf(b, sizeof b, "%d  (empty)", i + 1);
                p.text(40, p.vh / 2 - 4 + i * 18, b, DIM, 0.72f);
            }
        }
    } else {
        int keep = setupTab;
        setupTab = which == 0 ? 0 : sessionTab;
        screenSetupComputer(p, true);
        setupTab = keep;
    }
    gfx::setDepthTest(true);
    p.flush(eye);
}

static void header(Panel& P, const char* title) {
    P.fill(0, 0, P.vw, 34, RGBA(0, 0, 0, 150));
    P.fill(0, 34, P.vw, 2, ACC);
    P.text(14, 6, title, WHITE, 1.4f);
    P.fill(0, P.vh - 20, P.vw, 20, RGBA(0, 0, 0, 150));
}


// the cars the car select screen and the showroom step to next (the era's teams wrap round), worth
// having in already; none on the other screens
void Game::menuNeighbours(int car, int& above, int& below) const {
    above = below = -1;
    if ((screen != SCR_CAR && screen != SCR_SHOWROOM) || car < 0 || car >= CAR_COUNT) return;
    int e = CARS[car].era, first = eraFirstCar(e), k = car - first;
    if (k < 0 || k >= TEAMS_PER_ERA) return;
    above = first + (k + TEAMS_PER_ERA - 1) % TEAMS_PER_ERA;
    below = first + (k + 1) % TEAMS_PER_ERA;
}

void Game::drawMenus(float dt) {
    // the settings opened at the headquarters console: the real screens, drawn over the room
    bool hqOptions = optionsFrom == SCR_HQ && isOptionsScreen(screen);
    if (screen == SCR_HQ || hqOptions) { drawHQ(dt); return; }
    if (!built) buildGarage(&R);
    // the camera walks to the station of the current screen
    // the car in its box: the highlighted car, the chosen car, or (on the title) each car in turn
    // (the main menu shows the picked era's cars in turn; the showroom the one being looked at)
    // One car only (the fps, and the Vita's memory: cycling the class's cars every 7 s loaded a new
    // 512 px car each time and none were let go). The title shows your car when it is of this class,
    // your career car in a career of this class, or else the class's first car (the Ardenza 499 for
    // the Hypercars)
    int classCar = set.car >= 0 && set.car < CAR_PICK && CARS[set.car].era % ERA_COUNT == era % ERA_COUNT ? set.car : eraFirstCar(era % ERA_COUNT);
    if (career.active && (int)(career.carIndex()) >= 0 && career.carIndex() < CAR_COUNT && CARS[career.carIndex()].era % ERA_COUNT == era % ERA_COUNT) classCar = career.carIndex();
    int showCar = screen == SCR_CAR ? sel : (screen == SCR_TITLE || screen == SCR_HELP ? classCar : set.car);
    if (screen == SCR_SHOWROOM) showCar = showroomCar;
    bool careerScreen = screen == SCR_CAREER || screen == SCR_LIVERY || (screen == SCR_CAREER_NEW && career.active);
    if (careerScreen && career.active) showCar = career.carIndex();
    if (showCar < 0 || showCar >= CAR_COUNT) showCar = eraFirstCar(era % ERA_COUNT);
    // The car on show. Coming into the menus it loads at once. A change (the car select screen, the
    // showroom) waits until the choice has rested a moment (scrolling past a team loads nothing), then
    // loads over a few frames -- its models first, then only the pictures this view shows (one number,
    // the medium tyres), a little each frame -- while the car before stays on show; then they swap.
    // (Where memory is tight -- the Vita -- the old car goes first and the stand is empty meanwhile)
    if (showCar != menuCarWant) { menuCarWant = showCar; menuWantT = 0; }
    menuWantT += dt;
    if (menuCarShown == -1 || (menuCarShown >= 0 && !R.isCarLoaded(menuCarShown))) {
        // coming into the menus (or the car was let go elsewhere): at once
        R.freeCarsExcept(showCar); R.loadCar(showCar); menuCarShown = menuCarWant = showCar;
    } else if (menuCarWant != menuCarShown && (menuWantT >= 0.15f || R.isCarComplete(menuCarWant))) {
        bool room = sys::memLimitKB() == 0 || sys::memUsedKB() < sys::memLimitKB() - 24 * 1024;
        if (menuCarShown >= 0 && !room) { R.freeCarsExcept(menuCarWant); menuCarShown = -2; }   // (-2: let go for room)
        if (R.loadCarStep(menuCarWant, CARS[menuCarWant].numbers[0], 0.006)) {
            int n1 = -1, n2 = -1;
            menuNeighbours(menuCarWant, n1, n2);
            R.freeCarsExcept(menuCarWant, n1, n2);     // (the new car's neighbours stay if they are already in)
            menuCarShown = menuCarWant;
        }
    } else if (menuCarWant == menuCarShown && menuWantT >= 0.3f && sys::memLimitKB() == 0) {
        // settled (the PC, the PS3: memory to spare): the teams above and below loaded in the background,
        // so stepping to either swaps at once
        int n1 = -1, n2 = -1;
        menuNeighbours(menuCarShown, n1, n2);
        if (n1 < 0 || R.loadCarStep(n1, CARS[n1].numbers[0], 0.004)) { if (n2 >= 0) R.loadCarStep(n2, CARS[n2].numbers[0], 0.004); }
    }
    R.pumpCarTextures(0.004);          // (anything a draw found missing: another number, another compound)
    const int drawCar = menuCarShown >= 0 && R.isCarLoaded(menuCarShown) ? menuCarShown : -1;
    if (drawCar >= 0) showCar = drawCar;   // (the garage's stripe, the team name and the crew go with the car on show)
    Car boxCar;
    {
        float a = 0.32f + (screen == SCR_CAR ? sinf(t * 0.4f) * 0.25f : 0) + (screen == SCR_LIVERY ? t * 0.45f : 0);   // the livery editor turns the car round
        boxCar.def = &CARS[showCar]; boxCar.number = CARS[showCar].numbers[0];
        boxCar.fwd = V3(sinf(a), -cosf(a), 0); boxCar.left = V3(cosf(a), sinf(a), 0); boxCar.up = Z; boxCar.pos = V3(0, 0, 0);
    }
    // race settings: sitting in the car (the tablet ahead, the diagnostics computer to the right)
    look += ((setupPage ? 1.0f : 0.0f) - look) * (1 - expf(-dt * 6));
    Station st = stationFor(screen);
    if (screen == SCR_SHOWROOM) {
        // walking round the car (kept inside the garage's walls)
        float ex = cosf(showYaw) * showDist, ey = sinf(showYaw) * showDist * 0.78f;
        st.eye = V3(ex, ey, 1.05f + 0.12f * showDist); st.target = V3(0, 0, 0.45f); st.fov = 46;
    }
    Camera inCam = inCarCamera(boxCar, look);
    if (screen == SCR_SETTINGS) { st.eye = inCam.eye; st.target = inCam.eye + inCam.fwd * 3; st.fov = inCam.fov; }
    if (!menuCamInit) { menuEye = st.eye; menuTarget = st.target; menuFov = st.fov; menuCamInit = true; }
    float kk = 1 - expf(-dt * 4.5f);
    menuEye = menuEye + (st.eye - menuEye) * kk;
    menuTarget = menuTarget + (st.target - menuTarget) * kk;
    menuFov += (st.fov - menuFov) * kk;
    bool seated = screen == SCR_SETTINGS && len(menuEye - st.eye) < 0.3f;
    if (seated) { menuEye = st.eye; menuTarget = st.target; }
    // a gentle sway so the scene is never frozen (not when seated)
    V3 eye = seated ? menuEye : menuEye + V3(sinf(t * 0.5f) * 0.03f, 0, sinf(t * 0.37f) * 0.015f);
    V3 fwd = seated ? inCam.fwd : norm(menuTarget - eye);
    // [walk] the main menu on foot: the walker's own camera (the menu camera glides on from it after)
    bool walking = screen == SCR_TITLE && walkMenus && !walkList;
    if (walking) { walkMenuCamera(eye, fwd, menuFov); menuEye = eye; menuTarget = eye + fwd * 3.0f; }
    if (walking) boxCar.pos.z = 0.30f;      // [walk] the car up on its stands in the main menu garage

    gfx::beginFrame(RGBA(126, 172, 228));
    M4 proj = M4::perspective(menuFov, (float)SCREEN_W / SCREEN_H, walking ? 0.1f : 0.3f, 140.0f), view = M4::lookDir(V3(0, 0, 0), fwd, Z);   // [walk] first person: walls close by
    gfx::setProjection(proj); gfx::setView(view);
    clip::setMatrices(proj, view);
    gfx::setFog(false, 0, 1, 0);
    gfx::setDepthTest(true); gfx::setDepthWrite(true); gfx::setBlend(false);
    gfx::bindTexture(nullptr);
    // (the showroom walks round the car: the monitors on their stands, the crew and the props are put away)
    bool showroom = screen == SCR_SHOWROOM;
    clip::drawWorld(garage.data(), (int)(showroom ? standsFirst : garage.size()), M4::translate(V3(0, 0, 0) - eye));
    R.camRight = norm(cross(fwd, Z)); R.camUp = cross(R.camRight, fwd);
    float tanV = tanf(menuFov * 3.14159f / 360.0f), tanH = tanV * SCREEN_W / SCREEN_H;

    if (!seated && drawCar >= 0) R.drawCarAt(boxCar, eye, fwd, tanH, tanV);
    // team stripe along the walls in the car's colour, the name of the game above it
    {
        u32 col = CARS[showCar].colour | 0xFF000000u;
        M4 wall = M4::translate(V3(0, 0, 0) - eye) * M4::basis(V3(1, 0, 0), Z, V3(0, -1, 0), V3(0, 4.985f, 0));
        R.quad3D(wall, -7, 0.0f, 7, 0.75f, col);
        R.quad3D(wall, -7, 3.30f, 7, 3.36f, col);
        R.text3D(wall * M4::translate(V3(-0.6f, 3.85f, 0.01f)), "ENDURANCE MOTOR RACING", 0.40f, RGBA(40, 44, 54), true);
        R.text3D(wall * M4::translate(V3(3.4f, 2.2f, 0.01f)), CARS[showCar].team, 0.34f, col, true);
    }
    // crew, fuel rig, tyres, spare wheels
    auto prop = [&](const Model& md, const V3& at, float yaw, float sc) {
        if (!md.lodCount) return;
        gfx::bindTexture(&md.lod[0].tex);
        M4 place = M4::translate(at - eye) * M4::rotZ(yaw) * M4::scale(sc, sc, sc);
        clip::drawModel(md.lod[0].verts, md.lod[0].count, md.matrix(place));
    };
    if (!showroom) {
        const V3 at[4] = {V3(-5.5f, 0.9f, 0), V3(1.5f, 3.9f, 0), V3(-3.9f, -1.6f, 0), V3(-5.2f, -6.8f, 0)};
        const float yaw[4] = {-0.3f, -1.8f, 0.5f, 1.2f};
        u32 tm, ts; R.teamColours(&CARS[showCar], tm, ts);     // the garage's crew in the team's colours
        for (int k = 0; k < 4; k++) R.drawPerson(M4::translate(at[k] - eye) * M4::rotZ(yaw[k]), Renderer::ANIM_IDLE, t + k * 0.6f, true, tm, ts);
    }
    if (!showroom) prop(R.fuelRig, V3(-5.0f, -2.8f, 0), 0.4f, 1);
    prop(R.prop[PROP_TYRES], V3(-5.9f, 3.9f, 0), 0, 1); prop(R.prop[PROP_TYRES], V3(-5.9f, 2.5f, 0), 0.5f, 1); prop(R.prop[PROP_TYRES], V3(6.0f, -3.9f, 0), 0.2f, 1);
    for (int i = 0; i < 4; i++) prop(R.wheel, V3(3.0f + i * 0.5f, 4.55f, 1.28f), 1.5708f, 1);

    // ---- the screens
    switch (screen) {
        case SCR_TITLE: screenTitle(pTitle); break;
        case SCR_CAR: screenCar(pCarList, pCarInfo); break;
        case SCR_TRACK: screenTrack(pWall); break;
        case SCR_CHAMP: screenChamp(pWall); break;
        case SCR_CAREER: screenCareer(pWall); break;
        case SCR_CAREER_NEW: screenCareerNew(pWall); break;
        case SCR_LIVERY: screenLivery(pCarList, pCarInfo); break;
        case SCR_LOAD: screenLoad(pWall); break;
        case SCR_HELP: screenHelp(pWall); break;
        case SCR_TROPHIES: screenTrophies(pWall); break;
        case SCR_RECORDS: screenRecords(pWall); break;
        case SCR_OPTIONS: screenOptions(pWall); break;
        case SCR_CONTROLS: screenControls(pWall); break;
        case SCR_MUSIC: screenMusic(pWall); break;
        case SCR_REALISM: screenRealism(pWall); break;
        default: break;
    }
    // screens that are not in use show a standby picture
    Panel* all[6] = {&pTitle, &pCarList, &pCarInfo, &pSetup, &pSetupInfo, &pWall};
    for (Panel* p : all) {
        if (showroom && p != &pWall) { p->fills.clear(); p->glyphs.clear(); continue; }
        if (p->fills.empty() && p->glyphs.empty()) {
            if (p == &pWall) {
                p->textC(240, 96, TRACKS[set.track].name, WHITE, 1.5f);
                p->textC(240, 132, TRACKS[set.track].location, DIM, 0.9f);
                p->fill(40, 170, 400, 2, ACC);
            } else if (p == &pTitle) p->textC(p->vw / 2, p->vh / 2 - 10, "MAIN MENU", DIM, 1.0f);
            else p->fill(p->vw * 0.5f - 20, p->vh * 0.5f - 1, 40, 2, ACC);
        }
        p->flush(eye);
    }
    if (seated) {
        Camera c; c.eye = eye; c.fwd = fwd; c.up = Z; c.fov = menuFov;
        M4 carRel, wheelM;
        R.drawCabin(boxCar, c, carRel, wheelM);
        drawInCarPanels(boxCar, c, carRel, false);
    }
    if (screen == SCR_SHOWROOM) drawShowroomInfo();
    if (walking) drawWalkHub(eye, fwd);      // [walk]
    nowPlayingBar();
    if (cfg.showFps) drawFps();
    finishFrame();
}

// music: what's playing (flat, in the corner); the songs play through, they can't be skipped
void Game::nowPlayingBar() {
    const char* np = sound::nowPlaying();
    if (!np[0] || sound::trackTime() > 6.0f) return;
    // a small strip at the top centre for the first 6 s of a song: the bottom edge holds every screen's
    // button hints and it used to sit on top of them (the career screen); kept to a third of the width
    char b[96];
    snprintf(b, sizeof b, "%s", np);
    float sc = 0.66f, maxW = SCREEN_W / 3.0f;
    if (R.font.width(b, sc) > maxW) sc = fmaxf(0.54f, sc * maxW / R.font.width(b, sc));
    for (int n = (int)strlen(b); n > 4 && R.font.width(b, sc) > maxW; n--) snprintf(b, sizeof b, "%.*s...", n - 1, np);
    float w = R.font.width(b, sc) + 14;
    gfx::setDepthTest(false); gfx::setBlend(true);
    gfx::drawFill2D((SCREEN_W - w) * 0.5f, 2, w, 16, RGBA(0, 0, 0, 160));
    R.font.draw((SCREEN_W - w) * 0.5f + 7, 3, b, RGBA(255, 200, 120), sc);
    gfx::setBlend(false); gfx::setDepthTest(true);
}

// ------------------------------------------------------------------ in the car: tablet and diagnostics computer
static const float SETUP_LOOK = 0.80f;          // how far the driver turns to the right to see the setup screen (radians)

Camera Game::inCarCamera(const Car& c, float lk) const {
    Camera cam;
    int idx = (int)(c.def - CARS);
    V3 e = R.carLoaded[idx] ? R.cockpitEye(idx) : V3(0, 0, 1);
    M4 place = M4::basis(c.fwd, c.left, c.up, c.pos);
    cam.eye = place.point(e);
    float th = lk * SETUP_LOOK;                 // the setup screen sits ahead and to the right, inside the car
    cam.fwd = norm(c.fwd * cosf(th) - c.left * sinf(th) + c.up * (-0.10f - 0.04f * lk));
    cam.up = c.up; cam.fov = 62;
    return cam;
}

bool Game::parcFerme() const { return raceLoaded && (race.session == SES_QUALI || race.session == SES_RACE); }

void Game::drawInCarPanels(const Car& c, const Camera& cam, const M4& carRel, bool trackGarage) {
    int idx = (int)(c.def - CARS);
    V3 eL = R.cockpitEye(idx) - V3(R.carModel[idx].cabX, 0, 0);       // eye in cabin space
    M4 carW = M4::translate(cam.eye) * carRel;                        // cabin space -> world
    M4 rel = M4::translate(V3(0, 0, 0) - cam.eye);
    gfx::setFog(false, 0, 1, 0);
    if (!trackGarage) {
        // the race-settings tablet clipped above the dash
        Panel P; P.R = &R; P.vw = 236; P.vh = 258; P.k = 0.00135f;
        P.m = carW * M4::translate(eL + V3(0.38f, 0, -0.045f)) * M4::basis(V3(0, -1, 0), V3(0, 0, 1), V3(-1, 0, 0), V3(0, 0, 0));
        float w = P.vw * P.k * 0.5f, h = P.vh * P.k * 0.5f;
        // drawn on top of the cabin: the hypercars' wheel sits high enough to cover its lower half
        gfx::setDepthTest(false);
        R.quad3D(rel * P.m * M4::translate(V3(0, 0, -0.006f)), -0.02f, -h - 0.25f, 0.02f, -h, RGBA(40, 42, 48));   // mount
        R.quad3D(rel * P.m * M4::translate(V3(0, 0, -0.004f)), -w - 0.014f, -h - 0.014f, w + 0.014f, h + 0.014f, RGBA(24, 26, 30));
        R.quad3D(rel * P.m * M4::translate(V3(0, 0, -0.002f)), -w, -h, w, h, RGBA(8, 11, 18));
        screenSetupTablet(P);
        P.flush(cam.eye);
        gfx::setDepthTest(true);
    }
    // the diagnostics computer: a screen on an arm inside the cabin, ahead and to the right of the driver,
    // closer than the roll cage and the door so nothing of the car gets in the way. Drawn on top of the cabin.
    {
        Panel P; P.R = &R; P.vw = 300; P.vh = 230; P.k = 0.00165f;
        const float dist = 0.50f, a = SETUP_LOOK, down = 0.13f;
        V3 at = eL + V3(dist * cosf(a), -dist * sinf(a), -dist * down);
        V3 right(-sinf(a), -cosf(a), 0), up(0, 0, 1), toEye(-cosf(a), sinf(a), 0);
        P.m = carW * M4::translate(at) * M4::basis(right, up, toEye, V3(0, 0, 0));
        float w = P.vw * P.k * 0.5f, h = P.vh * P.k * 0.5f;
        M4 m = rel * P.m;
        gfx::setDepthTest(false);
        R.quad3D(m * M4::translate(V3(0, 0, -0.03f)), -0.012f, -h - 0.16f, 0.012f, -h, RGBA(52, 54, 60));        // arm
        R.quad3D(m * M4::translate(V3(0, 0, -0.01f)), -w - 0.012f, -h - 0.012f, w + 0.012f, h + 0.012f, RGBA(28, 30, 36));
        R.quad3D(m * M4::translate(V3(0, 0, -0.005f)), -w, -h, w, h, RGBA(8, 11, 18));
        screenSetupComputer(P, trackGarage);
        P.flush(cam.eye);
        gfx::setDepthTest(true);
    }
}

// the race settings, on the tablet in the car
void Game::screenSetupTablet(Panel& P) {
    P.fill(0, 0, P.vw, 22, RGBA(0, 0, 0, 150));
    P.fill(0, 22, P.vw, 2, ACC);
    P.text(8, 3, champMode ? "SEASON SETTINGS" : "RACE SETTINGS", WHITE, 0.9f);
    char v[15][48], len_[24];
    fmtLength(len_, set);
    snprintf(v[0], 48, "Length:  < %s >", len_);
    snprintf(v[1], 48, "Team:  < %s >", CARS[set.car].team);
    snprintf(v[2], 48, "Opponents:  < %d >", set.opponents);
    snprintf(v[3], 48, "AI:  < %s >", diffName(set.difficulty));
    snprintf(v[4], 48, "Grid:  < %s >", STARTP[set.startPos]);
    snprintf(v[5], 48, "Start:  < %s >", STARTT[set.startType]);
    snprintf(v[6], 48, "Weather:  < %s >", WXN[set.weather]);
    snprintf(v[7], 48, "Role:  < %s >", mgrMode ? "Team manager" : (set.manualPits ? "Driver, manual stops" : "Driver, auto crew"));
    snprintf(v[8], 48, "Gears:  < %s >", set.manualGears ? "Manual" : "Auto");
    snprintf(v[9], 48, "Camera:  < %s >", CAMS[cam]);
    snprintf(v[10], 48, "Weekend:  < %s >", !set.weekend ? "Race only" : (cfg.hyperpole ? "P+Q+Hyperpole" : "Practice+Quali"));
    snprintf(v[11], 48, "Sessions:  < %d min >", set.sessionMin);
    snprintf(v[12], 48, "Change car");
    snprintf(v[13], 48, champMode && !champ.active ? "START SEASON" : (set.weekend ? "START PRACTICE" : "START RACE"));
    snprintf(v[14], 48, "Car setup  (computer) >");
    for (int i = 0; i < 15; i++) {
        float y = 27 + i * 13.2f;
        if (i == sel && !setupPage) P.fill(4, y - 1, P.vw - 8, 14, RGBA(255, 150, 40, 230));
        bool off = (i == 11 && !set.weekend);
        P.text(10, y, v[i], i == sel && !setupPage ? INK : (i == 13 ? GOLD : (i == 14 ? RGBA(140, 200, 255) : (off ? DIM : WHITE))), 0.76f);
    }
    {
        char a[64], b2[64];
        clockTip(a, b2, sizeof a, set);
        P.text(10, 228, a, RGBA(140, 200, 255), 0.62f);
        if (set.weekend && set.raceMin > 0) { size_t l = strlen(b2); snprintf(b2 + l, sizeof b2 - l, "  (P+Q x1)"); }
        P.text(10, 238, b2, RGBA(140, 200, 255), 0.62f);
    }
    P.textC(P.vw / 2, 250, "LEFT/RIGHT change  X select  O back", DIM, 0.6f);
}

// car setup on the diagnostics computer (and the session's times when in the garage at the track)
void Game::screenSetupComputer(Panel& P, bool trackGarage) {
    static const char* SOFT3[3] = {"Soft", "Medium", "Stiff"};
    static const char* GEAR3[3] = {"Short", "Medium", "Long"};
    CarSetup& su = set.setup;
    bool pf = parcFerme();
    char b[64];
    P.fill(0, 0, P.vw, 20, RGBA(0, 0, 0, 160));
    P.fill(0, 20, P.vw, 2, RGBA(80, 180, 255));
    snprintf(b, sizeof b, "DIAGNOSTICS - %s %s", CARS[set.car].make, CARS[set.car].model);
    if (trackGarage) {
        // at the track: two tabs, SETUP and WEATHER, switched with L / R
        static const char* TABS[3] = {"SETUP", "WEATHER", "TIMING"};
        for (int k = 0; k < 3; k++) {
            float tx = 6 + k * 74;
            bool on = setupTab == k;
            P.fill(tx, 2, 70, 16, on ? RGBA(80, 180, 255, 230) : RGBA(40, 46, 60, 200));
            P.textC(tx + 35, 2, TABS[k], on ? INK : WHITE, 0.66f);
        }
        P.textR(P.vw - 6, 4, "L / R", DIM, 0.56f);
        if (setupTab != 0) {
            if (setupTab == 1) screenForecast(P); else screenTiming(P);
            P.textC(P.vw / 2, 212, walkMenus ? (setupTab == 2 ? "L / R  tabs   SQUARE  class / overall   O back" : "L / R  tabs     O back") : (setupTab == 2 ? "L / R  tabs   SQUARE  class / overall   X drive out   O pause" : "L / R  tabs     X drive out     O pause"), DIM, 0.58f);
            return;
        }
    } else P.text(6, 2, b, WHITE, 0.8f);
    static const char* RIDE3[3] = {"Low", "Medium", "High"};
    static const char* DIFF3[3] = {"Open", "Medium", "Locked"};
    Chassis& ch = race.playerChassis;
    char v[SR_ROWS][40];
    snprintf(v[SR_WING], 40, "Rear wing  < %d >", su.wing);
    snprintf(v[SR_SPRINGS], 40, "Springs  < %s >", SOFT3[su.susp]);
    snprintf(v[SR_RIDE], 40, "Ride height  < %s >", RIDE3[ch.ride]);
    snprintf(v[SR_DIFF], 40, "Differential  < %s >", DIFF3[ch.diff]);
    snprintf(v[SR_GEARING], 40, "Gearing  < %s >", GEAR3[su.gearing]);
    snprintf(v[SR_BRAKEF], 40, "Brake front  < %d%% >", su.brakeF);
    snprintf(v[SR_BRAKER], 40, "Brake rear  < %d%% >", su.brakeR);
    snprintf(v[SR_PRESS], 40, "Tyre pressure  < %.2f bar >", PRESS_COLD0 + PRESS_STEP * ch.press);
    snprintf(v[SR_MAP], 40, "Engine map  < %s >", MAP_NAME[su.map]);
    snprintf(v[SR_TYRE], 40, "Tyres  < %s >", TYRE_NAME[su.tyre]);
    snprintf(v[SR_FUEL], 40, "Fuel  < %d%% >", su.fuel);
    snprintf(v[SR_DRIVE], 40, trackGarage ? "DRIVE OUT" : "< Race settings");
    snprintf(v[SR_FLYING], 40, "FLYING LAP");
    snprintf(v[SR_TIME], 40, "Time  < x%d >", (int)(raceLoaded ? race.timeAccel : 1));
    snprintf(v[SR_SKIP], 40, raceLoaded && race.set.timeTrial ? "End time trial" : (raceLoaded && race.session == SES_PRACTICE ? "Skip to qualifying" : "Skip to the race"));
    snprintf(v[SR_ASK], 40, "Ask the engineer  (%d laps)", setupeng::cleanLaps());
    int rows = trackGarage ? SR_ROWS : SR_DRIVE + 1;
    bool active = setupPage || trackGarage;
    float rowH = trackGarage ? 10.4f : 14;
    for (int i = 0; i < rows; i++) {
        float y = 25 + i * rowH;
        bool sealed = pf && i < SR_BRAKEF;
        bool timeOff = i == SR_TIME && raceLoaded && race.set.sessionMin <= 5;
        if (i == setupSel && active) P.fill(3, y - 2, 170, rowH - 1, sealed || timeOff ? RGBA(120, 120, 130, 230) : RGBA(80, 180, 255, 230));
        u32 col = i == setupSel && active ? INK : (sealed || timeOff ? DIM : (i == SR_DRIVE || i == SR_FLYING ? GOLD : (i == SR_ASK ? RGBA(140, 200, 255) : WHITE)));
        P.text(8, y, v[i], col, trackGarage ? 0.6f : 0.7f);
        if (sealed) P.textR(170, y + 1, "SEALED", i == setupSel && active ? INK : RGBA(255, 120, 60), 0.5f);
    }
    // read-outs on the right
    float x = 182, y = 28;
    float bias = su.bias();
    P.text(x, y, "BRAKE BALANCE", DIM, 0.58f); y += 12;
    P.fill(x, y, 110, 8, RGBA(40, 44, 54));
    P.fill(x, y, 110 * bias, 8, RGBA(80, 180, 255));
    P.fill(x + 110 * 0.63f - 1, y - 2, 2, 12, RGBA(120, 255, 140));
    snprintf(b, sizeof b, "%d%% front", (int)(bias * 100 + 0.5f)); P.text(x, y + 10, b, WHITE, 0.62f); y += 26;
    const ClassPhys& ph = Race::phys(CARS[set.car].era);
    static const float RATIO[3] = {0.95f, 1.0f, 1.05f};
    float top = ph.topKmh * (1 - (su.wing - 3) * 0.015f) * fminf(1.0f, RATIO[su.gearing] + 0.03f);
    snprintf(b, sizeof b, "Top speed ~%d km/h", (int)top); P.text(x, y, b, WHITE, 0.62f); y += 13;
    float grip = 1 + (su.wing - 3) * 0.05f;
    P.text(x, y, "Downforce", DIM, 0.58f);
    P.fill(x + 56, y + 3, 54, 6, RGBA(40, 44, 54)); P.fill(x + 56, y + 3, 54 * clampf((grip - 0.85f) / 0.3f, 0, 1), 6, RGBA(255, 190, 60)); y += 13;
    const char* bal = su.bias() < 0.6f ? "Rotates on the brakes" : (su.bias() > 0.68f ? "Stable on the brakes" : "Balanced");
    P.text(x, y, bal, RGBA(140, 200, 255), 0.6f); y += 13;
    const char* ride = su.susp == 0 ? "Soft: kerbs and rain" : (su.susp == 2 ? "Stiff: sharp, dry" : "Medium springs");
    P.text(x, y, ride, RGBA(140, 200, 255), 0.6f); y += 13;
    // what the row under the cursor does (the new chassis settings)
    {
        const char* tip = nullptr;
        if (setupSel == SR_RIDE) tip = ch.ride == 0 ? "Low: downforce; bottoms on bumps" : (ch.ride == 2 ? "High: safe over kerbs; less grip" : "Medium ride height");
        if (setupSel == SR_DIFF) tip = ch.diff == 0 ? "Open: turns in; less traction" : (ch.diff == 2 ? "Locked: traction; slides out" : "Medium differential");
        if (setupSel == SR_PRESS) tip = ch.press < 2 ? "Low: warm, grippy; hot days wear" : (ch.press > 2 ? "High: cooler; less grip" : "Hot ~1.80 bar is best");
        if (tip) { P.text(x, y, tip, GOLD, 0.56f); y += 12; }
    }
    y += 3;
    float trackKm = (raceLoaded ? race.track.length : (previewIdx == set.track && preview.n ? preview.length : 5000.0f)) / 1000.0f;
    static const float MAPF[MAP_COUNT] = {0.6f, 1.0f, 1.25f};
    float laps = su.fuel / 100.0f * (CARS[set.car].cls == CLASS_HYPER ? 180.0f : 190.0f) / (trackKm * MAPF[su.map]);
    snprintf(b, sizeof b, "Fuel: ~%d laps", (int)laps); P.text(x, y, b, WHITE, 0.62f); y += 16;
    if (trackGarage && raceLoaded) {
        const Car& me = race.player();
        P.fill(x - 4, y - 2, 118, 1, RGBA(80, 180, 255));
        float left = fmaxf(0, race.sessionLength - race.time);
        snprintf(b, sizeof b, "%s  %d:%02d", race.session == SES_PRACTICE ? "PRACTICE" : (race.hyperpole ? "HYPERPOLE" : "QUALIFYING"), (int)left / 60, (int)left % 60);
        if (race.set.timeTrial) {
            if (race.ghostLap > 0) { char t3[16]; formatTime(t3, race.ghostLap); snprintf(b, sizeof b, "TIME TRIAL  record %s", t3); }
            else snprintf(b, sizeof b, "TIME TRIAL  no record yet");
        }
        P.text(x, y + 2, b, GOLD, 0.62f); y += 15;
        char t2[16]; formatTime(t2, me.bestLap);
        snprintf(b, sizeof b, "P%d  best %s", me.position, t2); P.text(x, y, b, WHITE, 0.62f); y += 13;
        formatTime(t2, me.lastLap); snprintf(b, sizeof b, "last %s", t2); P.text(x, y, b, DIM, 0.62f); y += 13;
        const char* gr = race.rubber < 0.25f ? "green" : (race.rubber < 0.55f ? "rubbering in" : "rubbered in");
        snprintf(b, sizeof b, "Track: %s %d%%", gr, (int)(race.rubber * 100)); P.text(x, y, b, RGBA(140, 200, 255), 0.6f);
    }
    if (pf) P.textC(P.vw / 2, 194, "PARC FERME: the chassis settings are sealed", RGBA(255, 120, 60), 0.6f);
    if (trackGarage && engUi.open && engUi.sub[0]) {
        // the setup engineer talking: her words (two lines if long), and the offer
        P.fill(2, 192, P.vw - 4, 31, RGBA(10, 14, 22, 225));
        P.text(8, 193, "SETUP ENGINEER", RGBA(255, 190, 60), 0.5f);
        char l1[96], l2[96]; snprintf(l1, sizeof l1, "%s", engUi.sub); l2[0] = 0;
        size_t n = strlen(l1);
        if (n > 48) { size_t k = n / 2; while (k < n && l1[k] != ' ') k++; if (k < n) { l1[k] = 0; snprintf(l2, sizeof l2, "%s", l1 + k + 1); } }
        P.text(8, 202, l1, WHITE, 0.56f);
        if (l2[0]) P.text(8, 211, l2, WHITE, 0.56f);
        if (engUi.pending()) P.textR(P.vw - 8, 193, "X apply   O ignore", GOLD, 0.52f);
    } else
    P.textC(P.vw / 2, 212, trackGarage ? (setupSel == SR_ASK ? "X ask the engineer   L / R  tabs   O pause" : (walkMenus ? "X select   UP/DOWN  row   LEFT/RIGHT  change   O back" : "X drive out / flying lap / skip   L / R  tabs   O pause")) : "LEFT/RIGHT change   O back", DIM, 0.58f);
}

// the weather screen beside the diagnostics computer (F1-game style): the forecast strip -- an icon, the
// time and the chance of rain for now and the next hour of track time -- and the track's condition now
void Game::screenForecast(Panel& P) {
    if (!raceLoaded) return;
    char tb[48];
    float y = 30;
    P.text(8, y, "FORECAST", RGBA(140, 200, 255), 0.62f);
    y += 14;
    // the strip: now and the next hour of track time, every 20 min -- an icon, the time, the chance of rain
    Race::WxSlot ws[4];
    race.forecastSlots(ws, 4, 20);
    for (int k = 0; k < 4; k++) {
        float sx = 8 + k * 72;
        P.fill(sx, y, 66, 74, k == 0 ? RGBA(80, 180, 255, 70) : RGBA(255, 255, 255, 18));
        bool night = ws[k].hour < 6.5f || ws[k].hour > 19.5f;
        wxIcon(P, sx + 15, y + 6, 36, ws[k].rain, ws[k].storm, night);
        if (k == 0) snprintf(tb, sizeof tb, "NOW"); else snprintf(tb, sizeof tb, "%02d:%02d", (int)ws[k].hour, (int)(ws[k].hour * 60) % 60);
        P.textC(sx + 33, y + 46, tb, k == 0 ? WHITE : DIM, 0.6f);
        snprintf(tb, sizeof tb, "%d%%", ws[k].chance);
        P.textC(sx + 33, y + 59, tb, ws[k].chance >= 50 ? RGBA(90, 170, 255) : RGBA(170, 180, 195), 0.58f);
    }
    y += 84;
    // the track as it is now
    P.text(8, y, "TRACK NOW", RGBA(140, 200, 255), 0.62f);
    y += 14;
    trackIcon(P, 8, y, race.wet);
    const char* tw = race.wet < 0.1f ? "DRY" : (race.wet < 0.4f ? "DAMP" : (race.wet < 0.7f ? "WET" : "SOAKED"));
    snprintf(tb, sizeof tb, "%s   %d%% water", tw, (int)(race.wet * 100 + 0.5f));
    P.text(40, y - 1, tb, WHITE, 0.62f);
    P.fill(40, y + 11, 150, 3, RGBA(40, 44, 54)); P.fill(40, y + 11, 150 * clampf(race.wet, 0, 1), 3, RGBA(70, 140, 240));
    snprintf(tb, sizeof tb, "Air %d C  Track %d C", (int)(race.airTemp() + 0.5f), (int)(race.trackTemp() + 0.5f));
    P.text(200, y - 1, tb, DIM, 0.52f);
    y += 22;
    char n1[48], n2[48], n3[48];
    race.forecast(n1, n2, n3);
    P.text(8, y, n2, GOLD, 0.6f); y += 13;
    static const char* TN[TY_COUNT] = {"slicks", "slicks", "slicks", "inters", "wets"};
    int tNow = race.bestTyreFor(race.wet), tLater = race.bestTyreFor(fmaxf(race.wet * 0.5f, ws[3].rain * 0.9f));
    snprintf(tb, sizeof tb, "Tyres: %s now, %s in an hour", TN[tNow], TN[tLater]);
    P.text(8, y, tb, WHITE, 0.58f); y += 13;
    if (race.session != SES_RACE) P.text(8, y, "Inters and wets: the Tyres row on the SETUP tab", RGBA(140, 200, 255), 0.52f);
}

// the LIVE TIMING tab: the circuit with every car on it (Hypercars red, LMGT3s orange, you gold, in the
// pits grey) and the session's timing, class by class, best laps and the gaps to the class leader
void Game::screenTiming(Panel& P) {
    if (!raceLoaded) return;
    const Track& T = race.track;
    // the map, fitted into a 120 x 150 box (y up on the panel = north)
    float x0 = 6, y0 = 26, bw = 120, bh = 150;
    P.fill(x0, y0, bw, bh, RGBA(255, 255, 255, 14));
    float mnx = 1e9f, mxx = -1e9f, mny = 1e9f, mxy = -1e9f;
    for (int i = 0; i < T.n; i += 8) { const V3& p = T.pts[i].p; mnx = fminf(mnx, p.x); mxx = fmaxf(mxx, p.x); mny = fminf(mny, p.y); mxy = fmaxf(mxy, p.y); }
    float sc = fminf((bw - 12) / fmaxf(mxx - mnx, 1.0f), (bh - 12) / fmaxf(mxy - mny, 1.0f));
    float ox = x0 + bw * 0.5f - (mnx + mxx) * 0.5f * sc, oy = y0 + bh * 0.5f + (mny + mxy) * 0.5f * sc;
    auto mx = [&](const V3& p) { return ox + p.x * sc; };
    auto my = [&](const V3& p) { return oy - p.y * sc; };
    int stepPts = T.n / 160 + 1;
    for (int i = 0; i < T.n; i += stepPts) P.fill(mx(T.pts[i].p) - 1, my(T.pts[i].p) - 1, 2, 2, RGBA(200, 205, 215));
    { const V3& s0 = T.pts[0].p; P.fill(mx(s0) - 2, my(s0) - 2, 4, 4, RGBA(255, 255, 255)); }   // the line
    for (int pass = 0; pass < 2; pass++)
        for (const Car& c : race.cars) {
            if (c.player != (pass == 1)) continue;                     // you on top
            V3 p = T.pts[T.index(c.s)].p;
            u32 col = c.player ? RGBA(255, 210, 40) : (c.pit != PIT_NONE ? RGBA(120, 120, 130) : (c.def->cls == CLASS_HYPER ? RGBA(235, 50, 45) : RGBA(255, 150, 30)));
            float r = c.player ? 3.0f : 2.0f;
            P.fill(mx(p) - r, my(p) - r, r * 2, r * 2, col);
        }
    char b[48], t2[16];
    // the timing, overall: the whole multi-class field in one order (best laps in practice and
    // qualifying, race order in the race), each row tagged with its class colour
    if (timingOverall) {
        std::vector<const Car*> ord;
        if (race.session == SES_RACE) { ord.resize(race.cars.size()); for (const Car& c : race.cars) ord[c.position - 1] = &c; }
        else for (int num : race.qualifyingOrder()) for (const Car& o : race.cars) if (o.number == num) ord.push_back(&o);
        float tx = 132, ty = 26;
        P.fill(tx, ty, 160, 10, RGBA(60, 66, 80, 220));
        P.text(tx + 3, ty - 1, "OVERALL", WHITE, 0.5f);
        P.textR(tx + 158, ty - 1, "SQUARE: BY CLASS", DIM, 0.42f);
        int me = 0; for (int k = 0; k < (int)ord.size(); k++) if (ord[k]->player) me = k;
        int first = me > 12 ? me - 12 : 0;          // the top of the order, or the rows up to you
        float lead = ord.empty() ? 0 : ord[0]->bestLap;
        for (int k = first, row = 1; k < (int)ord.size() && row < 16; k++, row++) {
            const Car* c = ord[k];
            float yy = ty + row * 11;
            if (c->player) P.fill(tx, yy, 160, 10, RGBA(255, 210, 40, 70));
            u32 col = c->player ? RGBA(255, 220, 90) : WHITE;
            snprintf(b, sizeof b, "%d", k + 1); P.textR(tx + 12, yy - 1, b, DIM, 0.5f);
            P.fill(tx + 15, yy + 1, 3, 8, c->def->cls == CLASS_HYPER ? RGBA(235, 50, 45) : RGBA(255, 150, 30));   // the class colour
            snprintf(b, sizeof b, "#%d %s", c->number, c->def->make); P.text(tx + 21, yy - 1, b, col, 0.5f);
            if (race.session == SES_RACE) {
                if (k == 0) snprintf(b, sizeof b, "L%d", c->lap + 1);
                else { const Car* a = ord[0]; int laps = a->lap - c->lap; float gap = (a->total - c->total) / fmaxf(a->v, 30.0f);
                       if (laps > 0 && a->total - c->total > race.track.length) snprintf(b, sizeof b, "+%d LAP%s", laps, laps > 1 ? "S" : "");
                       else snprintf(b, sizeof b, "+%.1f", gap); }
                P.textR(tx + 158, yy - 1, c->pit != PIT_NONE ? "PIT" : b, c->pit != PIT_NONE ? DIM : col, 0.5f);
            } else if (c->bestLap > 0) {
                if (c->pit != PIT_NONE) P.textR(tx + 112, yy, c->pit == PIT_STOP ? "garage" : "pit", DIM, 0.42f);
                if (k == 0 || lead <= 0) { formatTime(t2, c->bestLap); P.textR(tx + 158, yy - 1, t2, col, 0.5f); }
                else { snprintf(b, sizeof b, "+%.3f", c->bestLap - lead); P.textR(tx + 158, yy - 1, b, col, 0.5f); }
            } else P.textR(tx + 158, yy - 1, c->pit == PIT_STOP ? "garage" : "no time", DIM, 0.5f);
        }
    } else {
    // the timing: each class by best lap
    std::vector<int> order = race.qualifyingOrder();
    float tx = 132, ty = 26;
    P.textR(tx + 158, ty - 11, "SQUARE: OVERALL", DIM, 0.42f);
    int shownCls = -1, pos = 0, row = 0;
    float leadBest[2] = {0, 0};
    for (int num : order) {
        const Car* c = nullptr; for (const Car& o : race.cars) if (o.number == num) c = &o;
        if (!c) continue;
        int cls = c->def->cls;
        if (cls != shownCls) {
            if (row >= 15) break;
            shownCls = cls; pos = 0; leadBest[cls] = c->bestLap;
            P.fill(tx, ty + row * 11, 160, 10, cls == CLASS_HYPER ? RGBA(200, 40, 40, 200) : RGBA(230, 130, 20, 200));
            P.text(tx + 3, ty + row * 11 - 1, ERA_NAME[cls], WHITE, 0.5f);
            row++;
        }
        pos++;
        // each class: its top six, and you wherever you are
        if (pos > 6 && !c->player) continue;
        if (row >= 16) continue;
        float yy = ty + row * 11;
        if (c->player) P.fill(tx, yy, 160, 10, RGBA(255, 210, 40, 70));
        u32 col = c->player ? RGBA(255, 220, 90) : WHITE;
        snprintf(b, sizeof b, "%d", pos); P.textR(tx + 12, yy - 1, b, DIM, 0.5f);
        snprintf(b, sizeof b, "#%d %s", c->number, c->def->make); P.text(tx + 16, yy - 1, b, col, 0.5f);
        if (c->bestLap > 0) {
            if (c->pit != PIT_NONE) P.textR(tx + 112, yy, c->pit == PIT_STOP ? "garage" : "pit", DIM, 0.42f);
            if (pos == 1 || leadBest[cls] <= 0) { formatTime(t2, c->bestLap); P.textR(tx + 158, yy - 1, t2, col, 0.5f); }
            else { snprintf(b, sizeof b, "+%.3f", c->bestLap - leadBest[cls]); P.textR(tx + 158, yy - 1, b, col, 0.5f); }
        } else P.textR(tx + 158, yy - 1, c->pit == PIT_STOP ? "garage" : "no time", DIM, 0.5f);
        row++;
    }
    }
    float left = fmaxf(0, race.sessionLength - race.time);
    snprintf(b, sizeof b, "%s  %d:%02d left", race.session == SES_PRACTICE ? "PRACTICE" : (race.hyperpole ? "HYPERPOLE" : "QUALIFYING"), (int)left / 60, (int)left % 60);
    P.text(6, 180, b, GOLD, 0.58f);
}

int Game::updateSetup(int dx, int dy, bool ok, bool back, bool trackGarage) {
    int rows = trackGarage ? SR_ROWS : SR_DRIVE + 1;
    setupSel = (setupSel + dy + rows) % rows;
    CarSetup& su = set.setup;
    Chassis& ch = race.playerChassis;
    bool pf = parcFerme();
    // the setup engineer (practice / qualifying): X asks; her suggestion waits for X apply / O ignore (Game::update)
    if (ok && trackGarage && setupSel == SR_ASK && !engUi.pending()) { setupeng::Strategy st = setupeng::strategy(race); engUi.ask(su, su.tyre, pf, &st); return 0; }
    if (dx) {
        auto step = [&](int& v, int d, int lo, int hi) { v += d; if (v < lo) v = lo; if (v > hi) v = hi; };
        switch (setupSel) {
            case SR_WING: if (!pf) step(su.wing, dx, 1, 5); break;
            case SR_SPRINGS: if (!pf) step(su.susp, dx, 0, 2); break;
            case SR_RIDE: if (!pf) step(ch.ride, dx, 0, 2); break;
            case SR_DIFF: if (!pf) step(ch.diff, dx, 0, 2); break;
            case SR_GEARING: if (!pf) step(su.gearing, dx, 0, 2); break;
            case SR_BRAKEF: step(su.brakeF, dx * 5, 30, 100); break;
            case SR_BRAKER: step(su.brakeR, dx * 5, 20, 100); break;
            case SR_PRESS: step(ch.press, dx, 0, 4); break;
            case SR_MAP: step(su.map, dx, 0, MAP_COUNT - 1); break;
            case SR_TYRE: {
                // practice and qualifying: the full range, inters and wets too (the race starts on what the track calls for)
                bool wetOk = raceLoaded && trackGarage && race.session != SES_RACE;
                step(su.tyre, dx, TY_SOFT, wetOk ? TY_WET : TY_HARD);
                if (!wetOk && su.tyre > TY_HARD) su.tyre = TY_HARD;
                break;
            }
            case SR_FUEL: step(su.fuel, dx * 10, 10, 100); break;
            case SR_TIME:
                if (trackGarage && race.set.sessionMin > 5) { static const int A[3] = {1, 4, 16}; int k = race.timeAccel >= 16 ? 2 : (race.timeAccel >= 4 ? 1 : 0); k = (k + dx + 3) % 3; race.timeAccel = (float)A[k]; }
                break;
        }
        if (setupSel < SR_BRAKEF && pf) { snprintf(note, sizeof note, "Sealed: parc ferme"); noteT = 1.5f; }
    }
    int leave = 0;
    if (ok && setupSel == SR_DRIVE) leave = 1;
    else if (ok && trackGarage && setupSel == SR_FLYING) leave = 2;
    else if (ok && trackGarage && setupSel == SR_SKIP) leave = 3;
    else if (back && !trackGarage) leave = 1;
    if (leave && !ttMode) setups.put(set.track, CARS[set.car].era, su, ch);   // remembered for this circuit and era
    return leave;
}

// practice / qualifying: in the garage at the circuit, sitting in the car at the computer
void Game::drawGarageView() {
    Car& me = race.player();
    look += (1.0f - look) * (1 - expf(-lastDt * 6));
    gfx::beginFrame(R.skyColour(race));
    Camera c = inCarCamera(me, look);
    R.drawScene(race, c, true);
    R.drawNight(race);
    M4 carRel, wheelM;
    R.drawCabin(me, c, carRel, wheelM);
    drawInCarPanels(me, c, carRel, true);
    if (cfg.showFps) drawFps();
    finishFrame();
}

// ------------------------------------------------------------------ podium: the drivers on the steps
static bool project(const M4& pv, const V3& p, float& sx, float& sy) {
    const float* m = pv.m;
    float x = m[0] * p.x + m[4] * p.y + m[8] * p.z + m[12], y = m[1] * p.x + m[5] * p.y + m[9] * p.z + m[13];
    float w = m[3] * p.x + m[7] * p.y + m[11] * p.z + m[15];
    if (w <= 0.01f) return false;
    sx = (x / w * 0.5f + 0.5f) * SCREEN_W; sy = (0.5f - y / w * 0.5f) * SCREEN_H;
    return true;
}

void Game::drawPodium() {
    gfx::beginFrame(RGBA(60, 90, 140));
    std::vector<const Car*> cls;
    CarClass pc = race.player().def->cls;
    for (auto& c : race.cars) if (c.def->cls == pc) cls.push_back(&c);
    std::sort(cls.begin(), cls.end(), [](const Car* a, const Car* b) { return a->position < b->position; });
    V3 eye(sinf(t * 0.15f) * 0.8f, -7.6f, 2.3f), target(0, 0.8f, 2.25f);
    V3 fwd = norm(target - eye);
    M4 proj = M4::perspective(42, (float)SCREEN_W / SCREEN_H, 0.3f, 200.0f), view = M4::lookDir(V3(0, 0, 0), fwd, Z);
    gfx::setProjection(proj); gfx::setView(view); clip::setMatrices(proj, view);
    gfx::setFog(false, 0, 1, 0); gfx::setDepthTest(true); gfx::setDepthWrite(true); gfx::setBlend(false);
    M4 rel = M4::translate(V3(0, 0, 0) - eye);
    auto box = [&](V3 lo, V3 hi, u32 col) {
        M4 front = rel * M4::basis(V3(1, 0, 0), Z, V3(0, -1, 0), V3(0, lo.y, 0));
        R.quad3D(front, lo.x, lo.z, hi.x, hi.z, col);
        M4 top = rel * M4::basis(V3(1, 0, 0), V3(0, 1, 0), Z, V3(0, 0, hi.z));
        R.quad3D(top, lo.x, lo.y, hi.x, hi.y, RGBA((col & 255) * 4 / 5 + 40, ((col >> 8) & 255) * 4 / 5 + 40, ((col >> 16) & 255) * 4 / 5 + 40));
        for (int sd = 0; sd < 2; sd++) {
            float x = sd ? hi.x : lo.x;
            M4 side = rel * M4::basis(V3(0, 1, 0), Z, V3(sd ? 1.0f : -1.0f, 0, 0), V3(x, 0, 0));
            R.quad3D(side, lo.y, lo.z, hi.y, hi.z, RGBA((col & 255) * 3 / 5, ((col >> 8) & 255) * 3 / 5, ((col >> 16) & 255) * 3 / 5));
        }
    };
    // pit straight, the podium balcony and its backdrop
    R.quad3D(rel * M4::basis(V3(1, 0, 0), V3(0, 1, 0), Z, V3(0, 0, 0)), -60, -40, 60, 2, RGBA(70, 72, 78));
    R.quad3D(rel * M4::basis(V3(1, 0, 0), V3(0, 1, 0), Z, V3(0, 0, 0.004f)), -60, -6.2f, 60, -6.0f, RGBA(230, 230, 230));
    box(V3(-6.5f, 0.0f, 0), V3(6.5f, 2.4f, 0.4f), RGBA(40, 46, 60));
    R.quad3D(rel * M4::basis(V3(1, 0, 0), Z, V3(0, -1, 0), V3(0, 1.6f, 0)), -6.5f, 0.4f, 6.5f, 6.0f, RGBA(18, 30, 70));
    R.quad3D(rel * M4::basis(V3(1, 0, 0), Z, V3(0, -1, 0), V3(0, 1.59f, 0)), -6.5f, 4.9f, 6.5f, 5.05f, RGBA(255, 150, 40));
    char b[96];
    snprintf(b, sizeof b, "%s  -  %s", TRACKS[race.set.track].name, ERA_SHORT[CARS[race.set.car].era]); (void)pc;
    R.text3D(rel * M4::basis(V3(1, 0, 0), Z, V3(0, -1, 0), V3(0, 1.58f, 5.45f)), b, 0.42f, RGBA(255, 255, 255), true);
    R.text3D(rel * M4::basis(V3(1, 0, 0), Z, V3(0, -1, 0), V3(0, 1.58f, 4.45f)), "FIA WEC 2027", 0.24f, RGBA(150, 170, 210), true);
    static const float SX[3] = {0, -2.9f, 2.9f}, SH[3] = {1.45f, 1.0f, 0.75f};
    static const u32 SC[3] = {RGBA(210, 170, 50), RGBA(180, 185, 195), RGBA(170, 110, 60)};
    M4 pv = proj * view;
    for (int k = 0; k < 3 && k < (int)cls.size(); k++) {
        box(V3(SX[k] - 1.35f, 0.1f, 0.4f), V3(SX[k] + 1.35f, 1.5f, 0.4f + SH[k]), SC[k]);
        char n[12]; snprintf(n, sizeof n, "%d", k + 1);
        M4 face = rel * M4::basis(V3(1, 0, 0), Z, V3(0, -1, 0), V3(0, 0.09f, 0));
        R.text3D(face * M4::translate(V3(SX[k], 0.4f + SH[k] * 0.62f, 0)), n, 0.42f, RGBA(20, 20, 20), true);
        snprintf(b, sizeof b, "#%d %s", cls[k]->number, cls[k]->def->team);
        R.text3D(face * M4::translate(V3(SX[k], 0.4f + SH[k] * 0.22f, 0)), b, 0.13f, RGBA(20, 20, 20), true);
        // Formula 1: the driver on his step, in his team's suit and helmet. Trophies wait on the step beside them, then
        // go up over their heads as the celebration starts (with the March of the Toreadors playing).
        float topZ = 0.4f + SH[k];
        bool party = t > 2.5f;
        u32 tm, ts; R.teamColours(cls[k]->def, tm, ts);
        int people = 1;
        for (int d = 0; d < people; d++) {
            float x = SX[k];
            float hop = (party && t < 9 && !R.poseCount[Renderer::ANIM_CELEBRATE]) ? fmaxf(0, sinf(t * 7 + d * 2 + k)) * 0.12f : 0;
            V3 at(x, 0.8f, topZ + hop);
            M4 place = M4::translate(at - eye) * M4::rotZ(-1.5708f + (d ? 0.25f : 0));
            bool rep = d == 1;          // the team's representative: celebrates a beat later, more calmly
            bool cheer = party && (!rep || t > 3.4f);
            R.drawPerson(place, cheer ? Renderer::ANIM_CELEBRATE : Renderer::ANIM_IDLE, t * (rep ? 0.7f : 1.0f) + k * 0.21f, true, tm, ts);
            // the trophy: on its stand, then held up (riding the jump of the celebration)
            float tw = (k == 0 && !rep) ? 0.11f : 0.08f, th = (k == 0 && !rep) ? 0.34f : 0.26f;
            V3 cup;
            if (!cheer) cup = V3(x + 0.42f, 0.45f, topZ);                  // on the step, beside him
            else {
                float ph = fmodf(t * (rep ? 0.7f : 1.0f) * 5.0f + k * 1.05f, 6.0f);   // (the celebration's poses: 5 a second, there and back)
                float up = ph < 3 ? ph / 3 : (6 - ph) / 3;
                cup = V3(x, 0.78f, topZ + 1.95f + up * 0.32f);
            }
            M4 cm = M4::translate(cup - eye);
            u32 gold = rep ? RGBA(200, 205, 215) : RGBA(235, 190, 60);
            R.box3D(cm, V3(-tw * 0.7f, -tw * 0.7f, 0), V3(tw * 0.7f, tw * 0.7f, 0.05f), RGBA(40, 40, 44));      // base
            R.box3D(cm, V3(-0.025f, -0.025f, 0.05f), V3(0.025f, 0.025f, th * 0.45f), gold);                  // stem
            R.box3D(cm, V3(-tw, -tw, th * 0.45f), V3(tw, tw, th), gold);                                     // cup
        }
        float sx, sy;
        if (project(pv, V3(SX[k], 0.8f, topZ + 1.75f), sx, sy)) { podiumScr[k][0] = sx; podiumScr[k][1] = sy; }
    }
    // the three cars parked on the pit straight below
    float tanV = tanf(42 * 3.14159f / 360.0f), tanH = tanV * SCREEN_W / SCREEN_H;
    R.camRight = norm(cross(fwd, Z)); R.camUp = cross(R.camRight, fwd);
    static const float CX[3] = {0, -6.2f, 6.2f};
    for (int k = 0; k < 3 && k < (int)cls.size(); k++) {
        float a = 3.14159f + (k == 1 ? -0.55f : (k == 2 ? 0.55f : 0));
        Car tmp = *cls[k];
        tmp.fwd = V3(sinf(a), -cosf(a), 0); tmp.left = V3(cosf(a), sinf(a), 0); tmp.up = Z; tmp.pos = V3(CX[k], k ? -3.4f : -3.0f, -0.25f);
        tmp.noseOff = tmp.wingOff = false;
        R.drawCarAt(tmp, eye, fwd, tanH, tanV);
    }
    // champagne and confetti
    static gfx::Sprite2D sp[800];
    int n = 0;
    for (auto& bt : bits) if (n < 800) sp[n++] = gfx::Sprite2D{bt.x, bt.y, bt.kind ? 3.0f : 2.0f, bt.kind ? 4.0f : 2.0f, 0, 0, 0, 0, bt.col};
    gfx::setDepthTest(false); gfx::setBlend(true);
    gfx::bindTexture(nullptr);
    gfx::drawSprites2D(sp, n);
    if (!cls.empty()) {     // the winner and his team
        char d0[24];
        Race::driverName(*cls[0], 0, d0, sizeof d0);
        snprintf(b, sizeof b, "Winner: %s  -  %s", d0, cls[0]->def->team);
        float w = R.font.width(b, 0.75f) + 16;
        gfx::drawFill2D(SCREEN_W / 2 - w / 2, SCREEN_H - 62, w, 17, RGBA(0, 0, 0, 150));
        R.font.drawCentre(SCREEN_W / 2, SCREEN_H - 61, b, WHITE, 0.75f);
    }
    int mine = (int)(std::find(cls.begin(), cls.end(), &race.player()) - cls.begin()) + 1;
    snprintf(b, sizeof b, "You finished P%d", mine);
    gfx::drawFill2D(SCREEN_W / 2 - 100, SCREEN_H - 40, 200, 18, RGBA(0, 0, 0, 150));
    R.font.drawCentre(SCREEN_W / 2, SCREEN_H - 39, b, GOLD, 0.85f);
    R.font.drawCentre(SCREEN_W / 2, SCREEN_H - 16, "X / O  continue", DIM, 0.8f);
    finishFrame();
}

void Game::drawFps() {
    char b[48]; snprintf(b, sizeof b, "%d fps  %.1f MB", (int)(fps + 0.5f), sys::memUsedKB() / 1024.0f);
    gfx::setDepthTest(false); gfx::setBlend(true);
    gfx::drawFill2D(SCREEN_W / 2 - 46, 0, 92, 13, RGBA(0, 0, 0, 140));
    R.font.drawCentre(SCREEN_W / 2, 0, b, RGBA(120, 255, 140), 0.7f);
    gfx::setBlend(false); gfx::setDepthTest(true);
}

// the settings menus over a paused race
void Game::drawOptionsFlat() {
    gfx::setDepthTest(false); gfx::setBlend(true); gfx::setFog(false, 0, 1, 0);
    gfx::drawFill2D(0, 0, SCREEN_W, SCREEN_H, RGBA(6, 9, 16, 215));
    Panel P; P.R = &R; P.flat = true;
    if (screen == SCR_OPTIONS) screenOptions(P);
    else if (screen == SCR_REALISM) screenRealism(P);
    else if (screen == SCR_MUSIC) screenMusic(P);
    else screenControls(P);
    gfx::setBlend(false); gfx::setDepthTest(true);
}

// ------------------------------------------------------------------ what each screen shows
void Game::screenTitle(Panel& P) {
    P.fill(0, 0, P.vw, 22, RGBA(0, 0, 0, 150));
    P.fill(0, 22, P.vw, 2, ACC);
    char b[48]; snprintf(b, sizeof b, "MAIN MENU  %s", ERA_SHORT[era]);
    P.text(8, 3, b, WHITE, 0.9f);
    const char* items[TITLE_N] = {"QUICK RACE", "CHAMPIONSHIP", "CAREER", "LOAD RACE", "SETTINGS", "CREDITS", "TIME TRIAL",
                                  "TROPHIES", "SHOWROOM", "HEADQUARTERS", "RECORDS", "PHOTOS", "PIT PRACTICE"};
    for (int i = 0; i < TITLE_N; i++) {
        int id = TITLE_ORDER[i];
        float y = 25 + i * 10.2f;      // (thirteen rows: closer together, clear of the line under them)
        if (id == sel) P.fill(8, y - 1.5f, P.vw - 16, 10.2f, RGBA(255, 150, 40, 230));
        P.textC(P.vw / 2, y, items[id], id == sel ? INK : WHITE, 0.74f);
    }
    P.textC(P.vw / 2, 160, walkMenus ? "O  back to walking (headquarters: by the door)" : "O  headquarters (change class)", DIM, 0.58f);   // [walk]
    if (sound::musicPackMissing())
        P.textC(P.vw / 2, 169, "Music pack not installed (see README)", ACC, 0.56f);
}

void Game::screenTrack(Panel& P) {
    char b[96];
    snprintf(b, sizeof b, "SELECT CIRCUIT  %s", ERA_SHORT[era]);
    header(P, b);
    for (int i = 0; i < ERA_ROUNDS; i++) {
        int ti = eraTrack(era, i);
        float y = 46 + i * 19.5f;
        if (i == sel) P.fill(8, y - 1, 196, 18.5f, RGBA(255, 150, 40, 230));
        snprintf(b, sizeof b, "%d  %s", i + 1, TRACKS[ti].name);
        P.text(14, y, b, i == sel ? INK : WHITE, 0.74f);
    }
    int ti = eraTrack(era, sel);
    if (previewIdx != ti) { preview.load(&TRACKS[ti], false); previewIdx = ti; }
    P.fill(214, 42, 258, 206, RGBA(0, 0, 0, 120));
    if (preview.n) {
        P.map(preview, 226, 48, 130, WHITE);
        P.text(366, 52, "Lap", DIM, 0.75f);
        snprintf(b, sizeof b, "%.3f km", preview.length / 1000.0f); P.text(366, 66, b, WHITE, 0.9f);
        P.text(366, 90, "Height range", DIM, 0.75f);
        snprintf(b, sizeof b, "%.0f m", preview.elevMax - preview.elevMin); P.text(366, 104, b, WHITE, 0.9f);
        P.text(366, 128, "Race", DIM, 0.75f);
        snprintf(b, sizeof b, "%d laps", TRACKS[ti].gpLaps); P.text(366, 142, b, WHITE, 0.9f);
        if (TRACKS[ti].street || TRACKS[ti].floodlit) P.text(366, 160, TRACKS[ti].floodlit ? (TRACKS[ti].street ? "Street, at night" : "Night race") : "Street circuit", ACC, 0.7f);
    } else P.text(240, 120, "circuit data missing", ACC, 0.9f);
    snprintf(b, sizeof b, "%s  -  %s", TRACKS[ti].location, ERA_NAME[era]);
    P.text(224, 190, b, WHITE, 0.72f);
    P.text(224, 208, "Real layout and heights, today's track", DIM, 0.66f);
    P.text(224, 222, strcmp(TRACKS[ti].id, "lemans") && strcmp(TRACKS[ti].id, "fuji") ? "Outline: bacinger/f1-circuits  Heights: EU-DEM/SRTM" : "Outline: OpenStreetMap  Heights: EU-DEM/SRTM", DIM, 0.58f);
    P.textC(240, 254, "X  choose     O  back", DIM, 0.8f);
}

void Game::screenCar(Panel& P, Panel& I) {
    char b[96];
    P.fill(0, 0, P.vw, 22, RGBA(0, 0, 0, 150));
    P.fill(0, 22, P.vw, 2, ACC);
    int e = CARS[sel % CAR_PICK].era;
    snprintf(b, sizeof b, "%s  %s", champMode ? "SEASON CAR" : "SELECT TEAM", ERA_SHORT[e]);
    P.text(8, 3, b, WHITE, 0.9f);
    for (int k = 0; k < TEAMS_PER_ERA; k++) {
        int i = eraFirstCar(e) + k;
        float y = 30 + k * 20.0f;
        if (i == sel) P.fill(4, y - 1, P.vw - 8, 19, RGBA(255, 150, 40, 230));
        P.fill(8, y + 4, 9, 9, CARS[i].colour | 0xFF000000u);
        snprintf(b, sizeof b, "%s", CARS[i].team);
        P.text(22, y, b, i == sel ? INK : WHITE, 0.72f);
    }
    P.textC(P.vw / 2, 249, "X choose   O back", DIM, 0.62f);
    const CarDef& d = CARS[sel % CAR_PICK];
    snprintf(b, sizeof b, "%s %s  (%s %s)", d.make, d.model, ERA_SHORT[d.era], d.type == TYPE_GT3 ? "" : TYPE_NAME[d.type]);
    I.text(8, 3, b, WHITE, 0.9f);
    snprintf(b, sizeof b, "%s  #%d & #%d", d.team, d.numbers[0], d.numbers[1]);
    I.text(8, 21, b, DIM, 0.76f);
    snprintf(b, sizeof b, "%s   %.0f kW (BoP)   %.0f kg", d.engine, d.powerKW, d.massKg);
    I.text(8, 38, b, DIM, 0.76f);
}


void Game::screenChamp(Panel& P) {
    header(P, "CHAMPIONSHIP");
    char b[96];
    P.fill(8, 40, 200, 208, RGBA(0, 0, 0, 120));
    for (int i = 0; i < CHAMP_ROUND_COUNT; i++) {
        const ChampRound& r = CHAMP_ROUNDS[i];
        u32 col = i < champ.round ? DIM : (i == champ.round ? GOLD : WHITE);
        snprintf(b, sizeof b, "%d  %s", i + 1, TRACKS[champ.trackIndex(i)].name); (void)r;
        P.text(14, 44 + i * 14, b, col, 0.64f);
    }
    const char* items[3] = {champ.over() ? "SEASON OVER - new season" : "START NEXT ROUND", "New season", "Back"};
    for (int i = 0; i < 3; i++) {
        float y = 186 + i * 19;
        if (i == sel) P.fill(12, y - 2, 192, 17, RGBA(255, 150, 40, 230));
        P.text(18, y, items[i], i == sel ? INK : (i == 0 ? GOLD : WHITE), 0.8f);
    }
    CarClass pc = CARS[champ.base.car].cls;
    int idx[48]; int n = champ.standings(pc, idx, 48);
    P.fill(214, 40, 258, 208, RGBA(0, 0, 0, 120));
    snprintf(b, sizeof b, "%s STANDINGS  (after %d of %d)", ERA_SHORT[champ.era()], champ.round, CHAMP_ROUND_COUNT);
    P.text(220, 44, b, ACC, 0.7f);
    int me = -1;
    for (int k = 0; k < n; k++) { const ChampEntry& e = champ.e[idx[k]]; if (e.number == CARS[champ.base.car].numbers[0]) me = k; }
    int first = me > 9 ? me - 9 : 0;
    for (int k = 0; k < 10 && first + k < n; k++) {
        const ChampEntry& e = champ.e[idx[first + k]];
        snprintf(b, sizeof b, "%2d  #%-3d %-9s %5.1f  W%d", first + k + 1, e.number, CARS[e.car].make, e.pts, e.wins);
        P.text(222, 62 + k * 17, b, first + k == me ? GOLD : WHITE, 0.72f);
        if (champ.lastPts[idx[first + k]] > 0) { snprintf(b, sizeof b, "+%d", champ.lastPts[idx[first + k]]); P.textR(468, 62 + k * 17, b, RGBA(120, 230, 120), 0.66f); }
    }
    if (!n) { snprintf(b, sizeof b, "No points yet - the season opens at %s", TRACKS[champ.trackIndex(0)].name); P.text(222, 70, b, DIM, 0.64f); }
    if (!champ.over()) {
        char a[64], b2[64];
        clockTip(a, b2, sizeof a, champ.roundSettings());
        P.text(220, 226, a, RGBA(140, 200, 255), 0.6f);
        P.text(220, 237, b2, RGBA(140, 200, 255), 0.6f);
    }
    fmtLength(b, champ.base);
    char b2[160]; snprintf(b2, sizeof b2, "%s %s   races %s (Le Mans twice as long)", CARS[champ.base.car].make, CARS[champ.base.car].model, b);
    P.textC(240, 255, b2, DIM, 0.66f);
}

void Game::screenLoad(Panel& P) {
    header(P, "LOAD RACE");
    P.fill(30, 50, 420, 180, RGBA(0, 0, 0, 120));
    for (int i = 0; i < 4; i++) {
        float y = 62 + i * 40;
        if (i == sel) P.fill(36, y - 4, 408, 34, RGBA(255, 150, 40, 230));
        u32 col = i == sel ? INK : WHITE;
        if (i == 3) { P.text(46, y + 4, "Back", col, 0.9f); continue; }
        char p[32], b[96]; snprintf(p, sizeof p, "save%d.sav", i + 1);
        RaceSettings s; int ses; float rt; int lap;
        if (Race::peek(p, s, ses, rt, lap)) {
            snprintf(b, sizeof b, "Slot %d:  %s", i + 1, TRACKS[s.track].name);
            P.text(46, y, b, col, 0.85f);
            int sec = (int)rt;
            snprintf(b, sizeof b, "%s %s   lap %d   %d:%02d into the race", CARS[s.car].make, CARS[s.car].model, lap + 1, sec / 3600, (sec / 60) % 60);
            P.text(46, y + 15, b, i == sel ? RGBA(40, 40, 40) : DIM, 0.7f);
        } else {
            snprintf(b, sizeof b, "Slot %d:  empty", i + 1);
            P.text(46, y + 4, b, col, 0.85f);
        }
    }
    if (noteT > 0) P.textC(240, 234, note, GOLD, 0.8f);
    P.textC(240, 255, "Races are saved at a pit stop (team screen)", DIM, 0.75f);
}

void Game::screenHelp(Panel& P) {
    // credits (how to play is in the README): they roll up the panel and start again
    header(P, "CREDITS");
    struct Line { const char* role; const char* who; };
    static const Line L[] = {
        {"Producer / CEO / Engineer", "Erin"},
        {"Code", "Erin"},
        {"Studio", "CODE 4 Studios"},
        {"Engine", "Endurance Motor Racing 3D"},
        {"", ""},
        {"Intro music", "Take On The World - All Good Folks (Uppbeat)"},
        {"Attract music", "Nocturn Tonebox (made with ElevenLabs)"},
        {"Headquarters music", "Second Floor (made with ElevenLabs)"},
        {"LMGT3 music", "Originals, Epidemic Sound, Uppbeat"},
        {"Hypercar music", "Uppbeat (uppbeat.io), Epidemic Sound"},
        {"Le Mans and Fuji", "OpenStreetMap contributors (ODbL)"},
        {"", ""},
        {"Music from Epidemic Sound", "(epidemicsound.com)"},
        {"Epidemic Sound", "Ruzer - Fever Drone"},
        {"Epidemic Sound", "Ruzer - Summit"},
        {"Epidemic Sound", "Ruzer - Turn Down"},
        {"Epidemic Sound", "Ruzer - 1988"},
        {"Epidemic Sound", "Ben Elson - 2AM"},
        {"Epidemic Sound", "Lupus Nocte - Inferadise"},
        {"Epidemic Sound", "Velveteen - Do You Wanna Follow"},
        {"", ""},
        {"Team radio voice", "ElevenLabs"},
        {"Headquarters voice", "ElevenLabs (the team principal)"},
        {"Cars, wheels, cockpits", "Modelled in Blender"},
        {"Pit crew, safety cars, props", "Modelled in Blender"},
        {"Circuit outlines", "bacinger/f1-circuits (MIT)"},
        {"Circuit heights", "EU-DEM 25 m, SRTM 30 m"},
        {"", ""},
        {"Thank you for playing", "EMR HD"},
    };
    const float top = 44, bottom = 238, row = 16.2f;
    P.fill(30, 42, 420, 200, RGBA(0, 0, 0, 120));
    int n = sizeof(L) / sizeof(L[0]);
    float total = n * row + (bottom - top);               // all the lines, then a screen's gap before they come round again
    float roll = fmodf(t * 16.0f, total);
    for (int i = 0; i < n; i++) {
        float y = bottom - roll + i * row;
        if (y < top - row) y += total;                    // (the start of the next pass)
        if (y < top || y > bottom - 10 || !L[i].who[0]) continue;
        // fade in at the bottom, out at the top
        float edge = fminf(y - top, bottom - 10 - y);
        int a = (int)(255 * fminf(1.0f, edge / 18.0f));
        bool head = i < 2 || !strcmp(L[i].role, "Music from Epidemic Sound") || !strcmp(L[i].role, "Thank you for playing");
        u32 rc = head ? ACC : DIM, wc = head ? GOLD : WHITE;
        rc = (rc & 0x00FFFFFFu) | ((u32)a << 24); wc = (wc & 0x00FFFFFFu) | ((u32)a << 24);
        P.textR(214, y, L[i].role, rc, 0.74f);
        P.text(226, y, L[i].who, wc, head ? 0.86f : 0.76f);
    }
    P.textC(240, 255, "X or O  back", DIM, 0.75f);
}

void Game::screenTrophies(Panel& P) {
    char b[48]; snprintf(b, sizeof b, "TROPHIES  %d / %d", trophies.count(), (int)TR_COUNT);
    header(P, b);
    P.fill(14, 40, 452, 208, RGBA(0, 0, 0, 120));
    static const u32 TC[4] = {RGBA(205, 127, 50), RGBA(200, 205, 215), RGBA(250, 205, 60), RGBA(150, 210, 255)};
    for (int i = 0; i < TR_COUNT; i++) {
        int col = i / 8, row = i % 8;
        float x = 20 + col * 226, y = 45 + row * 25.5f;
        bool got = trophies.has(i);
        const TrophyDef& t = TROPHIES[i];
        P.fill(x, y + 2, 14, 14, got ? TC[t.tier] : RGBA(60, 60, 66));
        if (got) P.fill(x + 4, y + 6, 6, 6, RGBA(10, 12, 18));
        P.text(x + 20, y, t.name, got ? WHITE : DIM, 0.72f);
        P.text(x + 20, y + 11, t.how, got ? GOLD : RGBA(120, 125, 135), 0.54f);
    }
    P.textC(240, 255, "X or O  back", DIM, 0.75f);
}

void Game::screenRecords(Panel& P) {
    const TrackDef& td = TRACKS[recTrack % TRACK_COUNT];
    char b[96];
    header(P, "RECORDS");
    if (recSes >= REC_SESSIONS) {
        // the R&D simulator's page: the best simulator lap at every circuit (simbest.txt), the gates it got
        P.textR(470, 5, "SIMULATOR", GOLD, 0.8f);
        P.textR(470, 20, "the best quali-run lap at each circuit", WHITE, 0.62f);
        P.fill(8, 42, 464, 206, RGBA(0, 0, 0, 160));
        const float CX[5] = {16, 168, 236, 290, 382};
        const char* H[5] = {"Circuit", "Best lap", "Gates", "In the rain", "At night"};
        for (int k = 0; k < 5; k++) P.text(CX[k], 48, H[k], k == 3 ? RGBA(120, 190, 255) : (k == 4 ? RGBA(255, 215, 120) : ACC), 0.6f);
        float y = 64; int runs = 0;
        for (int i = 0; i < TRACK_COUNT && i < 12; i++) {
            int gates = 0, wg = 0, ng = 0; float best = simBestAt(i, &gates), wet = simBestAt(i, &wg, 1), night = simBestAt(i, &ng, 2);
            P.textFit(CX[0], y, TRACKS[i].name, best > 0 || wet > 0 || night > 0 ? WHITE : DIM, 0.62f, CX[1] - CX[0] - 6);
            if (wet > 0) { char tm[16]; formatTime(tm, wet); snprintf(b, sizeof b, "%s %d/%d", tm, wg, SIM_GATES); P.text(CX[3], y, b, RGBA(120, 190, 255), 0.56f); runs++; }
            if (night > 0) { char tm[16]; formatTime(tm, night); snprintf(b, sizeof b, "%s %d/%d", tm, ng, SIM_GATES); P.text(CX[4], y, b, RGBA(255, 215, 120), 0.56f); runs++; }
            if (best > 0) {
                char tm[16]; formatTime(tm, best); P.text(CX[1], y, tm, WHITE, 0.62f);
                snprintf(b, sizeof b, "%d / %d", gates, SIM_GATES); P.text(CX[2], y, b, gates >= 10 ? RGBA(80, 230, 120) : DIM, 0.62f);
                runs++;
            } else P.text(CX[1], y, "-", DIM, 0.62f);
            y += 14.5f;
        }
        if (!runs) P.textC(240, y + 8, "No simulator laps yet: run the simulator at the R&D headquarters", DIM, 0.6f);
        P.text(14, P.vh - 17, "UP/DOWN session  O back", DIM, 0.6f);
        return;
    }
    snprintf(b, sizeof b, "< %s >", td.name); P.textR(470, 5, b, GOLD, 0.8f);
    snprintf(b, sizeof b, "%s   %s", REC_SESSION_NAME[recSes % REC_SESSIONS], ERA_SHORT[recCls % ERA_COUNT]); P.textR(470, 20, b, WHITE, 0.62f);
    P.fill(8, 42, 464, 206, RGBA(0, 0, 0, 160));
    const LapRecord* rows[24];
    int n = records::table(td.id, recSes % REC_SESSIONS, recCls % ERA_COUNT, rows, 24);
    const float CX[6] = {16, 40, 200, 272, 380, 436};
    const char* H[6] = {"#", "Car", "Time", "Driver", "Date", ""};
    for (int k = 0; k < 5; k++) P.text(CX[k], 48, H[k], ACC, 0.6f);
    float y = 64;
    for (int i = 0; i < n && i < 12; i++) {
        const LapRecord& r = *rows[i];
        const char* make = r.car; const char* model = "";
        for (int c = 0; c < CAR_COUNT; c++) if (!strcmp(CARS[c].id, r.car)) { make = CARS[c].make; model = CARS[c].model; }
        u32 col = i == 0 ? RGBA(200, 140, 255) : WHITE;
        snprintf(b, sizeof b, "%d", i + 1); P.text(CX[0], y, b, col, 0.62f);
        snprintf(b, sizeof b, "%s %s", make, model); P.text(CX[1], y, b, col, 0.62f);
        char t[16]; formatTime(t, r.time); P.text(CX[2], y, t, col, 0.62f);
        P.text(CX[3], y, r.driver, DIM, 0.6f);
        snprintf(b, sizeof b, "%04d-%02d-%02d", r.date / 10000, (r.date / 100) % 100, r.date % 100); P.text(CX[4] - 4, y, r.date ? b : "-", DIM, 0.56f);
        if (r.wet) P.text(CX[5] + 8, y, "WET", RGBA(70, 140, 240), 0.56f);
        y += 14.5f;
    }
    if (!n) {
        P.textC(240, 120, "No laps here yet", DIM, 0.8f);
        P.textC(240, 140, "Your best laps in races, qualifying and time trials go in this table", DIM, 0.6f);
    }
    P.text(14, P.vh - 17, "LEFT/RIGHT track  UP/DOWN session  L/R class  O back", DIM, 0.6f);
}

void Game::screenOptions(Panel& P) {
    header(P, "SETTINGS");
    static const char* PRESET[5] = {"Quality", "Balanced", "Performance", "Custom", "Potato"};
    static const char* DISTN[3] = {"Far", "Medium", "Near"};
    char v[40][56];
    auto vol = [](char* o, const char* name, int x) {
        char bar[12]; for (int i = 0; i < 10; i++) bar[i] = i < x ? '|' : '.'; bar[10] = 0;
        snprintf(o, 56, "%-9s < %s >  %d", name, bar, x);
    };
    vol(v[0], "Master", cfg.master); vol(v[1], "Music", cfg.music); vol(v[2], "Engines", cfg.engine); vol(v[3], "Effects", cfg.effects); vol(v[4], "Radio", cfg.radio);
    vol(v[29], "Footsteps", cfg.steps);
    snprintf(v[5], 56, "Optimisation:  < %s >", PRESET[cfg.preset]);
    snprintf(v[6], 56, "VSync:  < %s >", cfg.vsync ? "On" : "Off");
    snprintf(v[7], 56, "Frame rate:  < %s >", cfg.fps ? "30" : "60");
    snprintf(v[8], 56, "Draw distance:  < %s >", DISTN[cfg.distance]);
    snprintf(v[9], 56, "Scenery:  < %s >", cfg.scenery ? "Full" : "Reduced");
    snprintf(v[10], 56, "Smoke, spray, rain:  < %s >", cfg.effects3d ? "Full" : "Reduced");
    snprintf(v[11], 56, "Show frame rate:  < %s >", cfg.showFps ? "On" : "Off");
    snprintf(v[12], 56, "Auto quality:  < %s >", cfg.autoQuality ? (autoLevel ? "On (lowered)" : "On") : "Off");
    if (cfg.attractOn) snprintf(v[13], 56, "Attract screen:  < On, after %d s >", cfg.attract);
    else snprintf(v[13], 56, "Attract screen:  < Off >");
    if (cfg.trackMusic) snprintf(v[25], 56, "Trackside music:  < On, %d >", cfg.trackMusic);
    else snprintf(v[25], 56, "Trackside music:  < Off >");
    snprintf(v[14], 56, "Pit stop camera:  < %s >", cfg.pitCam ? "Your camera" : "Cinematic");
    snprintf(v[15], 56, "Controls...");   // (not a row now: a category)
    snprintf(v[16], 56, "Back");
    snprintf(v[26], 56, "Customise HUD...");
    {   int on = 0, n = sound::musicCount(); for (int i = 0; i < n; i++) if (sound::musicOn(i)) on++;
        snprintf(v[27], 56, "Music:  %d of %d songs on...", on, n); }
    snprintf(v[17], 56, "Steering wheel:  < %s >", cfg.hideWheel ? "Hidden" : "Shown");
    static const char* CKS[4] = {"Instruments", "Instruments + timing", "Instruments + full HUD", "Virtual HUD"};
    snprintf(v[18], 56, "Cockpit display:  < %s >", cfg.hideWheel ? "Virtual HUD (wheel hidden)" : CKS[cfg.cockpitShow]);
    snprintf(v[21], 56, "Reset HUD layout");   // (the HUD is customised from the pause menu in a race)
    snprintf(v[19], 56, "Rear-view mirror:  < %s >", cfg.mirror ? "On" : "Off");
    snprintf(v[20], 56, "Engineer on a bad day:  < %s >", cfg.swearing ? "Swears" : "Clean");
    snprintf(v[28], 56, "Captions:  < %s >", cfg.captions ? "On" : "Off");
    snprintf(v[22], 56, "Look to apex:  < %s >", cfg.lookApex ? "On" : "Off");
    snprintf(v[23], 56, "Cockpit rumble:  < %s >", cfg.rumble ? "On" : "Off");
    snprintf(v[38], 56, "Safe area:  < %d %% >", cfg.safeArea);
    if (gfx::resolutionCount() > 0)
        snprintf(v[39], 56, "Resolution:  < %s >%s", gfx::resolutionName(gfx::resolutionWanted()), gfx::resolutionWanted() != gfx::resolutionNow() ? " (restart)" : "");
    {   static const char* VIB[4] = {"Off", "Light", "Normal", "Strong"};
        snprintf(v[37], 56, "Vibration:  < %s >", VIB[cfg.vibration < 0 || cfg.vibration > 3 ? 2 : cfg.vibration]); }
    snprintf(v[24], 56, "Proximity indicator:  < %s >", cfg.proximity ? "On" : "Off");
    snprintf(v[30], 56, "Headlights:  < %s >", cfg.lamps ? (gfx::realLight() ? "Real light" : "Real light (not available)") : "Classic");
    if (cfg.carsShown > 0) snprintf(v[31], 56, "Cars shown:  < Nearest %d >", cfg.carsShown);
    else snprintf(v[31], 56, "Cars shown:  < All >");
    snprintf(v[32], 56, "Debug log:  < %s >", cfg.debugLog ? "On" : "Off");
    {   const bool pot = cfg.preset == 4;           // (Potato turns these off whatever they say)
        snprintf(v[33], 56, "Shadows:  < %s >", pot ? "Off (Potato)" : cfg.shadows ? "On" : "Off");
        snprintf(v[34], 56, "Side mirrors:  < %s >", pot ? "Off (Potato)" : cfg.sideMirrors ? "Live" : "Off");
        snprintf(v[35], 56, "Ground detail:  < %s >", pot ? "Off (Potato)" : cfg.groundDetail ? "On" : "Off");
        snprintf(v[36], 56, "Lit scenery:  < %s >", pot ? "Off (Potato)" : cfg.litScenery ? "On" : "Off"); }
    if (optCat < 0) {
        // the categories
        static const char* SUB[OPT_CATS] = {"Volumes, music, the engineer on a bad day, captions",
            "Optimisation, frame rate, draw distance, scenery, effects", "Menus, cameras, look to apex, rumble, vibration, HUD, mirror",
            "Buttons, steering help, tilt steering", "Temperatures, slipstream, damage, mechanical problems",
            "Every setting as it came (your HUD layout is kept)", ""};
        for (int i = 0; i < OPT_CATS && !resetAsk; i++) {      // (the question alone while it is up: text draws over boxes)
            float y = 44 + i * 29;
            bool on = i == sel;
            P.fill(40, y - 3, 400, 26, on ? RGBA(255, 150, 40, 230) : RGBA(0, 0, 0, 120));
            P.text(52, y, OPT_CAT_NAME[i], on ? INK : WHITE, 0.86f);
            if (SUB[i][0]) P.text(52, y + 13, SUB[i], on ? INK : DIM, 0.58f);
        }
        if (resetAsk) {
            P.fill(90, 96, 300, 64, RGBA(40, 12, 10, 245));
            P.text(52, 44, "Reset to defaults", ACC, 0.86f);
            P.textC(240, 104, "Reset every setting to its default?", WHITE, 0.82f);
            P.textC(240, 122, "Sound, display, camera, controls and realism", DIM, 0.6f);
            P.textC(240, 140, "X  reset       O  keep my settings", RGBA(255, 180, 150), 0.68f);
        }
        P.textC(240, 255, resetAsk ? "" : "X open     O back", DIM, 0.7f);
        return;
    }
    int ids[24]; int n = optRows(ids);
    P.text(20, 40, OPT_CAT_NAME[optCat], ACC, 0.7f);
    // (a long list -- Display has twelve rows -- sits a little tighter so the tip line stays clear;
    // past twelve it scrolls, the chosen row kept in view, arrows where there is more)
    const bool tight = n > 9;
    const float y0 = tight ? 50 : 56, step = tight ? 15.5f : 19, rs = tight ? 0.74f : 0.82f;
    const int VIS = 12;
    int top = 0;
    if (n > VIS) { top = sel - VIS / 2; if (top < 0) top = 0; if (top > n - VIS) top = n - VIS; }
    if (top > 0) P.text(446, y0, "^", DIM, 0.7f);
    if (n > VIS && top + VIS < n) P.text(446, y0 + (VIS - 1) * step, "v", DIM, 0.7f);
    for (int k = top; k < n && k < top + VIS; k++) {
        int i = ids[k];
        float y = y0 + (k - top) * step + (i == 16 ? 6 : 0);
        if (k == sel) P.fill(40, y - 2, 400, step - 2, RGBA(255, 150, 40, 230));
        P.text(52, y, v[i], k == sel ? INK : ((i == 18 && cfg.hideWheel) ? DIM : WHITE), rs);
    }
    const float tipY = tight ? 243 : 240;
    if (n > 0 && sel >= 0 && sel < n && ids[sel] == 28) P.textC(240, tipY, "The words of every voice line on the screen: the engineer, the team principal", DIM, 0.6f);
    if (n > 0 && sel >= 0 && sel < n && ids[sel] == 26) P.textC(240, tipY, "Move, resize, show or hide the HUD elements (snap to a grid)", DIM, 0.6f);
    if (n > 0 && sel >= 0 && sel < n && ids[sel] == 21)
        P.textC(240, tipY, noteT > 0 ? note : "Back to the standard layout", noteT > 0 ? GOLD : DIM, 0.6f);
    // Optimisation: what the chosen level means
    if (n > 0 && sel >= 0 && sel < n && ids[sel] == 5) {
        static const char* PTIP[5] = {"Everything on: the best looks", "A shorter view, less smoke and spray",
            "30 frames a second, the near scenery only", "Your own mix of the settings below",
            "Potato: the plainest cars, no shadows, smoke or mirror, a short view. The least memory, the most frames"};
        P.textC(240, tipY, PTIP[cfg.preset < 0 || cfg.preset > 4 ? 0 : cfg.preset], DIM, 0.6f);
    }
    if (n > 0 && sel >= 0 && sel < n && ids[sel] == 30)
        P.textC(240, tipY, "Real light: dark nights, headlights light the road. Classic: the old night", DIM, 0.6f);
    if (n > 0 && sel >= 0 && sel < n && ids[sel] == 31)
        P.textC(240, tipY, "Fewer cars drawn, more frames: the others appear as they come near", DIM, 0.6f);
    {   static const char* GTIP[4] = {"The sun's shadows: cars, walls, trees and buildings. Off: more frames",
            "The side mirrors show what is behind, live. Off: more frames",
            "The ground's patches and grain, the road's sheen (a mirror in the rain)",
            "Buildings and props lit by the sun and your headlights. Off: their painted-on light"};
        if (n > 0 && sel >= 0 && sel < n && ids[sel] >= 33 && ids[sel] <= 36)
            P.textC(240, tipY, noteT > 0 ? note : GTIP[ids[sel] - 33], noteT > 0 ? GOLD : DIM, 0.6f); }
    if (n > 0 && sel >= 0 && sel < n && ids[sel] == 38) {
        P.textC(240, tipY, "LEFT/RIGHT until the corner marks sit inside your TV's edges", DIM, 0.6f);
        // the corner marks: drawn at the screen's corners, the safe area pulls them in to where the HUD's
        // edges will be
        const u32 M = RGBA(255, 150, 40, 255); const float L = 18, T = 2, W = SCREEN_W, H = SCREEN_H;
        P.fill(0, 0, L, T, M); P.fill(0, 0, T, L, M); P.fill(W - L, 0, L, T, M); P.fill(W - T, 0, T, L, M);
        P.fill(0, H - T, L, T, M); P.fill(0, H - L, T, L, M); P.fill(W - L, H - T, L, T, M); P.fill(W - T, H - L, T, L, M);
    }
    if (n > 0 && sel >= 0 && sel < n && ids[sel] == 39)
        P.textC(240, tipY, "Sharper on a 1080p TV; 720p for the most frames. Takes effect when you restart", DIM, 0.6f);
    if (n > 0 && sel >= 0 && sel < n && ids[sel] == 37)
        P.textC(240, tipY, "The controller shakes: kerbs, grass, knocks, locked wheels, gear changes", DIM, 0.6f);
    if (n > 0 && sel >= 0 && sel < n && ids[sel] == 32)
        P.textC(240, tipY, "Writes log.txt (frame rate, lighting, each session) to send if something goes wrong", DIM, 0.6f);
    P.textC(240, 255, "LEFT/RIGHT change     X select     O back", DIM, 0.75f);
}

void Game::screenMusic(Panel& P) {
    header(P, "MUSIC");
    int n = sound::musicCount(), on = 0;
    for (int i = 0; i < n; i++) if (sound::musicOn(i)) on++;
    char b[96];
    snprintf(b, sizeof b, "%d of %d songs on, in the menus, trackside and at headquarters", on, n);
    P.text(20, 36, b, ACC, 0.66f);
    P.fill(14, 48, 452, 11 * 16 + 4, RGBA(0, 0, 0, 120));
    if (n == 0) P.textC(240, 120, "The music pack isn't installed", DIM, 0.8f);
    for (int r = 0; r < 11 && musicTop + r < n; r++) {
        int i = musicTop + r;
        float y = 51 + r * 16;
        bool s = i == musicSel, m = sound::musicOn(i);
        if (s) P.fill(16, y - 1, 448, 15, RGBA(255, 150, 40, 230));
        P.fill(24, y + 2, 9, 9, m ? RGBA(90, 220, 120) : RGBA(70, 74, 84));
        P.text(40, y, sound::musicName(i), s ? INK : (m ? WHITE : DIM), 0.72f);
        int c = sound::musicClass(i);
        if (c == sound::MUSIC_HQ) P.textR(458, y + 1, "Headquarters", s ? INK : DIM, 0.58f);
        else if (c == sound::MUSIC_TITLE) P.textR(458, y + 1, "Title screen", s ? INK : DIM, 0.58f);
        else if (c >= 0) P.textR(458, y + 1, c == 0 ? "Hypercar" : "LMGT3", s ? INK : DIM, 0.58f);
    }
    if (n > 11) {                                         // where the list is
        float h = 11 * 16.0f * 11 / n, y = 50 + (11 * 16.0f - h) * musicTop / (n - 11);
        P.fill(466, y, 3, h, RGBA(255, 150, 40, 200));
    }
    const char* now = sound::nowPlaying();
    if (now && now[0]) { snprintf(b, sizeof b, "Now playing: %s", now); P.textC(240, 232, b, GOLD, 0.62f); }
    P.textC(240, 250, "X on / off   SQUARE play now   TRIANGLE all on / off   O back", DIM, 0.66f);
}

void Game::screenControls(Panel& P) {
    header(P, "CONTROLS");
    int ids[24]; int n = controlRows(ids);
    static const char* TILT[4] = {"Off", "Gentle", "Normal", "Strong"};
    static const char* HELP[3] = {"Off", "Light", "Strong"};
    static const char* PADS[3] = {"Quick", "Smooth", "Extra smooth"};
    // two columns: the buttons on the left, the driving options (then reset / back) on the right
    P.fill(14, 40, 222, 178, RGBA(0, 0, 0, 120));
    P.fill(244, 40, 222, 178, RGBA(0, 0, 0, 120));
    P.text(22, 44, "BUTTONS", ACC, 0.66f);
    P.text(252, 44, "DRIVING", ACC, 0.66f);
    int right = 0;
    for (int k = 0; k < n; k++) {
        int id = ids[k];
        bool left = id < ACT_COUNT;
        float x = left ? 18 : 248, y = left ? 58 + id * 17.5f : 58 + right++ * 19.5f;
        if (id == CR_RESET) y += 8;                       // a little gap before reset / back
        if (id == CR_BACK) y += 8;
        bool on = k == sel;
        if (on) P.fill(x, y - 2, 214, 17, RGBA(255, 150, 40, 230));
        u32 col = on ? INK : WHITE, val = on ? INK : GOLD;
        char b[32];
        if (left) {
            P.text(x + 6, y, ACTION_NAME[id], col, 0.78f);
            if (rebinding == id) P.textR(x + 208, y, ((int)(t * 3) & 1) ? "press a button" : "", col, 0.78f);
            else P.textR(x + 208, y, buttonName(cfg.bind[id]), on ? INK : (cfg.bind[id] < 0 ? DIM : GOLD), 0.78f);
        } else if (id == CR_HELP) {
            snprintf(b, sizeof b, "< %s >", HELP[cfg.help()]);
            P.text(x + 6, y, "Steering help", col, 0.78f); P.textR(x + 208, y, b, val, 0.78f);
        } else if (id == CR_PADSTEER) {
            snprintf(b, sizeof b, "< %s >", PADS[cfg.padSteer]);
            P.text(x + 6, y, "Button steering", col, 0.78f); P.textR(x + 208, y, b, val, 0.78f);
        } else if (id == CR_TILT) {
            snprintf(b, sizeof b, "< %s >", TILT[cfg.tilt]);
            P.text(x + 6, y, "Tilt steering", col, 0.78f); P.textR(x + 208, y, b, val, 0.78f);
        } else if (id == CR_TILTDIR) {
            P.text(x + 6, y, "Tilt direction", col, 0.78f); P.textR(x + 208, y, cfg.tiltInvert ? "< Reversed >" : "< Normal >", val, 0.78f);
        } else P.text(x + 6, y, id == CR_RESET ? "Reset buttons" : "Back", col, 0.78f);
    }
    // one line about what the selected option does
    int id = ids[sel];
    const char* tip = id == ACT_PIT ? (input::hasTouch() ? "Press: box this lap. Hold, or tap the rear pad: the pit radio" : "Press: box this lap. Hold: the pit radio") :
        id < ACT_COUNT ? "X: press a new button     SQUARE: no button" :
        id == CR_HELP ? "Light: catches small slides, overdriving can still spin. Strong: no slides" :
        id == CR_PADSTEER ? "D-pad: smooth turns in and out gently, so taps make small corrections" :
        id == CR_TILT ? "Turn the Vita like a wheel (the stick still works)" :
        id == CR_TILTDIR ? "Reversed if turning right steers left" :
        "";
    P.textC(240, 224, tip, DIM, 0.66f);
    P.textC(240, 238, input::hasTouch() ? "Always: left stick steers, R gas, L brake" : "Always: stick / D-pad steer, R gas, L brake, START pause", DIM, 0.6f);
    P.textC(240, 255, rebinding >= 0 ? "Press the new button for this action" : "X  change     O  back", DIM, 0.72f);
}

// (the intro is in intro.cpp)

// ------------------------------------------------------------------ the pit wall (managing the race)
// A stand on the pit wall next to our box, looking up the track at the cars coming towards it, with two
// screens on the desk: live timing for the whole field, and our car's numbers.
Camera Game::pitWallCamera() const {
    const Car& me = race.player();
    float sb = race.boxS(me);
    float hw = race.track.pts[race.track.index(sb)].hw;
    Camera c;
    c.eye = race.track.world(sb, hw + 2.9f, 3.4f);
    V3 tgt = race.track.world(sb - 230, -3.0f, -9.0f);      // up the track, so it shows above the screens
    c.fwd = norm(tgt - c.eye); c.up = V3(0, 0, 1); c.fov = 60;
    return c;
}

static void gapText(char* b, int n, const Race& r, const Car& c) {
    int down = r.lapsDown(c);
    float g = r.gap(c);
    if (c.position == 1) snprintf(b, n, "LEADER");
    else if (down >= 1) snprintf(b, n, "+%d LAP%s", down, down > 1 ? "S" : "");
    else if (g < 0) snprintf(b, n, "-");
    else if (g >= 60) snprintf(b, n, "+%d:%04.1f", (int)g / 60, fmodf(g, 60));
    else snprintf(b, n, "+%.1f", g);
}

void Game::drawPitWall(const Camera& cam) {
    // the engineers' stand on the pit wall at our box: a roof over it, a desk, and three screens --
    // live timing for the whole multi-class field, then one for each of our cars with its orders
    const Race& r = race;
    gfx::setFog(false, 0, 1, 0);
    gfx::setProjection(M4::perspective(cam.fov, (float)SCREEN_W / SCREEN_H, 0.05f, 50.0f));
    gfx::setView(M4::lookDir(V3(0, 0, 0), cam.fwd, cam.up));
    gfx::setDepthTest(false);
    V3 f = cam.fwd, rt = norm(cross(f, V3(0, 0, 1))), up = cross(rt, f);
    M4 rel = M4::translate(V3(0, 0, 0) - cam.eye);
    auto facing = [&](float x, float y, float dist, float toe) {
        V3 at = cam.eye + f * dist + rt * x + up * y;
        V3 z = norm(cam.eye - at + rt * toe);
        V3 xx = norm(cross(V3(0, 0, 1), z)), yy = cross(z, xx);
        return M4::basis(xx, yy, z, at);
    };
    // the stand: the roof's edge across the top, its two posts, the desk under the screens
    R.quad3D(rel * facing(0, 0.47f, 0.9f, 0), -1.3f, -0.03f, 1.3f, 0.10f, RGBA(22, 24, 30));
    R.quad3D(rel * facing(0, 0.445f, 0.9f, 0), -1.3f, -0.006f, 1.3f, 0.006f, RGBA(255, 150, 40));
    for (int s = -1; s <= 1; s += 2) R.quad3D(rel * facing(s * 0.86f, 0.0f, 0.9f, 0), -0.025f, -0.5f, 0.025f, 0.45f, RGBA(30, 32, 38));
    R.quad3D(rel * facing(0, -0.47f, 0.9f, 0), -1.3f, -0.12f, 1.3f, 0.06f, RGBA(28, 30, 36));
    R.quad3D(rel * facing(0, -0.415f, 0.89f, 0), -1.3f, -0.005f, 1.3f, 0.005f, RGBA(255, 150, 40));
    const u32 W = RGBA(235, 240, 250), D = RGBA(140, 150, 170), A = RGBA(255, 150, 40), G = RGBA(255, 215, 70);
    const u32 HYC = RGBA(230, 45, 40), GTC = RGBA(255, 150, 30);
    static const u32 TYC[TY_COUNT] = {RGBA(235, 40, 40), RGBA(250, 210, 30), RGBA(240, 240, 240), RGBA(40, 200, 60), RGBA(40, 120, 255)};
    char b[64];
    std::vector<const Car*> order(r.cars.size());
    for (auto& c : r.cars) order[c.position - 1] = &c;
    int nTeam = r.teamCar(1) >= 0 ? 2 : 1;
    auto screen = [&](Panel& P, float x, float toe, bool lit) {
        P.R = &R; P.vw = 196; P.vh = 172; P.k = 0.0025f;
        P.m = facing(x, -0.188f, 0.86f, toe);
        float w = P.vw * P.k * 0.5f, h = P.vh * P.k * 0.5f;
        R.quad3D(rel * P.m * M4::translate(V3(0, 0, -0.006f)), -w - 0.012f, -h - 0.012f, w + 0.012f, h + 0.012f, lit ? A : RGBA(20, 21, 24));
        R.quad3D(rel * P.m * M4::translate(V3(0, 0, -0.004f)), -w - 0.006f, -h - 0.006f, w + 0.006f, h + 0.006f, RGBA(20, 21, 24));
        R.quad3D(rel * P.m * M4::translate(V3(0, 0, -0.003f)), -w, -h, w, h, RGBA(6, 9, 16));
    };

    // ---- screen 1, MAP tab (Square): the live track map, every car in its class colour, ours highlighted
    if (mgrTab[0] == 1) {
        Panel P; screen(P, -0.53f, -0.22f, mgrFocus == 0);
        P.fill(0, 0, P.vw, 15, RGBA(30, 34, 46));
        P.text(4, 1, "TIMING", D, 0.62f); P.fill(44, 0, 36, 15, RGBA(255, 150, 40)); P.text(48, 1, "MAP", RGBA(16, 18, 24), 0.7f);
        float h0 = r.clockHour(); snprintf(b, sizeof b, "%02d:%02d  x%d", (int)h0, (int)(h0 * 60) % 60, (int)r.timeAccel); P.textR(P.vw - 4, 1, b, W, 0.64f);
        const Track& T = r.track;
        float x0 = 6, y0 = 19, bw = P.vw - 12, bh = P.vh - 19 - 18;
        float mnx = 1e9f, mxx = -1e9f, mny = 1e9f, mxy = -1e9f;
        for (int i = 0; i < T.n; i += 8) { const V3& q = T.pts[i].p; mnx = fminf(mnx, q.x); mxx = fmaxf(mxx, q.x); mny = fminf(mny, q.y); mxy = fmaxf(mxy, q.y); }
        float sc = fminf((bw - 8) / fmaxf(mxx - mnx, 1.0f), (bh - 8) / fmaxf(mxy - mny, 1.0f));
        float ox = x0 + bw * 0.5f - (mnx + mxx) * 0.5f * sc, oy = y0 + bh * 0.5f + (mny + mxy) * 0.5f * sc;
        auto mx = [&](const V3& q) { return ox + q.x * sc; };
        auto my = [&](const V3& q) { return oy - q.y * sc; };
        int stepPts = T.n / 220 + 1;
        for (int i = 0; i < T.n; i += stepPts) P.fill(mx(T.pts[i].p) - 1, my(T.pts[i].p) - 1, 2, 2, RGBA(150, 156, 170));
        { const V3& s0 = T.pts[0].p; P.fill(mx(s0) - 1, my(s0) - 4, 2, 8, W); }        // the line
        for (int pass = 0; pass < 2; pass++)
            for (const Car& c : r.cars) {
                if (c.mgr.team != (pass == 1)) continue;               // ours on top
                V3 q = T.pts[T.index(c.s)].p;
                if (c.mgr.team) {
                    bool sel = &c == &r.cars[r.teamCar(mgrSel) >= 0 ? r.teamCar(mgrSel) : r.playerIdx];
                    P.fill(mx(q) - 4, my(q) - 4, 8, 8, sel ? G : RGBA(255, 255, 255));
                    P.fill(mx(q) - 3, my(q) - 3, 6, 6, c.def->cls == CLASS_HYPER ? HYC : GTC);
                    snprintf(b, sizeof b, "%d", c.number); P.text(mx(q) + 5, my(q) - 6, b, sel ? G : W, 0.56f);
                } else if (careerMode && career.active && career.cur.rivalNum && c.number == career.cur.rivalNum) {
                    // the career's rival: an orange marker with its number
                    P.fill(mx(q) - 3, my(q) - 3, 6, 6, RGBA(255, 150, 60));
                    snprintf(b, sizeof b, "%d", c.number); P.text(mx(q) + 4, my(q) - 6, b, RGBA(255, 150, 60), 0.52f);
                } else {
                    u32 col = c.pit != PIT_NONE ? RGBA(90, 90, 100) : (c.def->cls == CLASS_HYPER ? HYC : GTC);
                    P.fill(mx(q) - 1.5f, my(q) - 1.5f, 3, 3, col);
                }
            }
        P.fill(0, P.vh - 14, P.vw, 14, RGBA(30, 34, 46));
        P.fill(4, P.vh - 10, 6, 6, HYC); P.text(13, P.vh - 13, "HYPERCAR", D, 0.56f);
        P.fill(66, P.vh - 10, 6, 6, GTC); P.text(75, P.vh - 13, "LMGT3", D, 0.56f);
        P.fill(116, P.vh - 11, 8, 8, G); P.text(127, P.vh - 13, "OURS", D, 0.56f);
        P.flush(cam.eye);
    }
    // ---- screen 1: live timing, overall, each car tagged with its class colour
    else {
        Panel P; screen(P, -0.53f, -0.22f, mgrFocus == 0);
        P.fill(0, 0, P.vw, 15, RGBA(30, 34, 46));
        P.fill(0, 0, 52, 15, RGBA(255, 150, 40)); P.text(4, 1, "TIMING", RGBA(16, 18, 24), 0.7f); P.text(56, 1, "MAP", D, 0.62f);
        float left = r.raceLeft();
        if (left >= 0) { int sec = (int)(left * r.timeScale); snprintf(b, sizeof b, "%d:%02d:%02d", sec / 3600, (sec / 60) % 60, sec % 60); }
        else snprintf(b, sizeof b, "lap %d/%d", order[0]->lap + 1, r.set.laps);
        P.textR(P.vw - 4, 1, b, W, 0.7f);
        float y = 17;
        P.text(3, y, "P", D, 0.6f); P.text(26, y, "CAR", D, 0.6f); P.text(118, y, "GAP", D, 0.6f); P.text(176, y, "T", D, 0.6f);
        y += 12;
        // the leaders, then the rows round the selected car
        int sel = r.teamCar(mgrSel); if (sel < 0) sel = r.playerIdx;
        int me = r.cars[sel].position - 1;
        int first = me - 4; if (first > (int)order.size() - 7) first = (int)order.size() - 9; if (first < 0) first = 0;
        // the career's rival (orange): always on the list -- below the window when it is further back or
        // ahead -- and its gap given to our selected car instead of to the leader
        const Car* rv = rivalCar();
        const u32 RIV = RGBA(255, 150, 60);
        auto inWindow = [&](int k, int cap) {
            int n = 0;
            for (int j = 0; j < (int)order.size() && n < cap; j++) { if (j >= 2 && j < first) continue; if (j == k) return true; n++; }
            return false;
        };
        int rvK = -1; if (rv) for (int k = 0; k < (int)order.size(); k++) if (order[k] == rv) rvK = k;
        bool rvExtra = rv && rvK >= 0 && !inWindow(rvK, 9);
        float pitch = rvExtra ? 12.5f : 13.0f;      // (with the rival's extra row: a little tighter, clear of the message bar)
        auto rowFor = [&](const Car& c) {
            bool ours = c.mgr.team, isRv = &c == rv;
            if (ours) P.fill(1, y - 1, P.vw - 2, pitch, &c == &r.cars[sel] ? RGBA(110, 70, 12) : RGBA(60, 46, 16));
            else if (isRv) P.fill(1, y - 1, P.vw - 2, pitch, RGBA(70, 34, 14));
            u32 col = ours ? G : (isRv ? RIV : W);
            snprintf(b, sizeof b, "%d", c.position); P.textR(18, y, b, col, 0.66f);
            P.fill(21, y + 1, 3, 10, c.def->cls == CLASS_HYPER ? HYC : GTC);
            snprintf(b, sizeof b, "#%d %s", c.number, c.def->make); P.text(27, y, b, col, 0.66f);
            if (c.pit != PIT_NONE) P.text(118, y, c.pit == PIT_STOP ? "IN PIT" : "PIT", A, 0.66f);
            else if (isRv && !r.cars[sel].rel.retired) {
                // the rival against our selected car: + behind us, - ahead of us (laps when a lap apart)
                r.gapText(c, r.cars[sel], b, sizeof b);
                P.text(118, y, b, col, 0.66f);
            }
            else { gapText(b, sizeof b, r, c); P.text(118, y, b, col, 0.66f); }
            P.fill(176, y + 2, 5, 9, TYC[c.tyre]);
            snprintf(b, sizeof b, "%d", c.stops); P.textR(P.vw - 3, y, b, D, 0.62f);
            y += pitch;
        };
        int rowsShown = 0, cap = rvExtra ? 8 : 9;
        for (int k = 0; k < (int)order.size() && rowsShown < cap; k++) {
            if (k >= 2 && k < first) continue;                  // P1, P2, then the window
            const Car& c = *order[k];
            if (k == first && first > 2) { P.fill(3, y + 5, P.vw - 6, 1, RGBA(60, 66, 80)); }
            rowFor(c); rowsShown++;
        }
        if (rvExtra) { P.fill(3, y + 0.5f, P.vw - 6, 1, RIV); y += 2.5f; rowFor(*rv); }
        rivalShownT = rv ? 1 : 0;
        P.fill(0, P.vh - 14, P.vw, 14, RGBA(30, 34, 46));
        if (!r.msgs.empty()) P.text(4, P.vh - 13, r.msgs[0].text, (r.msgs[0].color & 0xFFFFFFu) | 0xFF000000u, 0.56f);
        else { const char* wx = r.rain < 0.05f ? "Dry" : (r.rain < 0.5f ? "Light rain" : "Heavy rain");
               float h0 = r.clockHour(); snprintf(b, sizeof b, "%02d:%02d  %s, track %d%% wet  x%d", (int)h0, (int)(h0 * 60) % 60, wx, (int)(r.wet * 100), (int)r.timeAccel);
               P.text(4, P.vh - 13, b, RGBA(140, 190, 255), 0.56f); }
        P.flush(cam.eye);
    }

    // ---- screens 2 and 3: our cars, each with its numbers and the manager's orders
    for (int t = 0; t < 2; t++) {
        int idx = r.teamCar(t);
        bool selected = t == mgrSel, focused = mgrFocus == t + 1;
        Panel P; screen(P, t == 0 ? 0.0f : 0.53f, t == 0 ? 0.0f : 0.22f, focused && idx >= 0);
        if (idx < 0) { P.textC(P.vw / 2, P.vh / 2 - 6, t < nTeam ? "" : "ONE CAR TEAM", D, 0.7f); P.flush(cam.eye); continue; }
        const Car& c = r.cars[idx];
        const MgrOrders& o = c.mgr;
        P.fill(0, 0, P.vw, 15, RGBA(30, 34, 46));
        P.fill(0, 0, 4, 15, c.def->cls == CLASS_HYPER ? HYC : GTC);
        snprintf(b, sizeof b, "#%d", c.number); P.text(7, 1, b, selected ? G : W, 0.7f);
        snprintf(b, sizeof b, "P%d %s  OVR %d", r.classPosition(c), c.def->cls == CLASS_HYPER ? "HY" : "GT3", c.position); P.textR(P.vw - 4, 1, b, W, 0.6f);
        bool drvTab = mgrTab[t + 1] == 1;
        P.fill(drvTab ? 76 : 32, 0, drvTab ? 46 : 42, 15, RGBA(255, 150, 40));
        P.text(35, 1, "ORDERS", drvTab ? D : RGBA(16, 18, 24), 0.56f);
        P.text(79, 1, "DRIVERS", drvTab ? RGBA(16, 18, 24) : D, 0.56f);
        float y = 17;
        auto bar = [&](float x, float yy, float ww, float v, u32 col) { P.fill(x, yy, ww, 6, RGBA(40, 44, 54)); P.fill(x, yy, ww * clampf(v, 0, 1), 6, col); };
        float lf = r.lapFuel(c); int lapsFuel = lf > 0 ? (int)(c.fuel / lf) : 0;
        P.text(4, y, "FUEL", D, 0.62f); bar(38, y + 3, 64, c.fuel, c.fuel > 0.15f ? RGBA(80, 180, 255) : RGBA(250, 60, 40));
        snprintf(b, sizeof b, "%d%% %dL", (int)(c.fuel * 100), lapsFuel); P.textR(P.vw - 4, y, b, W, 0.62f);
        y += 12;
        float life = 1 - c.wear;
        P.text(4, y, "TYRE", D, 0.62f); bar(38, y + 3, 64, life, life > 0.4f ? RGBA(80, 220, 90) : (life > 0.15f ? RGBA(250, 200, 40) : RGBA(250, 60, 40)));
        P.fill(106, y + 2, 5, 9, TYC[c.tyre]);
        snprintf(b, sizeof b, "%s %dL", TYRE_NAME[c.tyre], c.tyreLaps); P.textR(P.vw - 4, y, b, W, 0.62f);
        y += 12;
        { char nm[24]; Race::driverName(c, c.driver, nm, sizeof nm); const Driver& d = c.drv[c.driver];
          P.text(4, y, nm, W, 0.62f); bar(84, y + 3, 40, d.fatigue, d.fatigue < 0.45f ? RGBA(80, 220, 90) : (d.fatigue < 0.7f ? RGBA(250, 200, 40) : RGBA(250, 60, 40)));
          // the driver's time in the car against the stint limit (orange in its last half hour)
          snprintf(b, sizeof b, "%d:%02d/%dh", (int)c.stint / 3600, ((int)c.stint / 60) % 60, (int)MAX_STINT_H);
          P.textR(P.vw - 4, y, b, c.stint > (MAX_STINT_H - 0.5f) * 3600 ? RGBA(255, 120, 60) : D, 0.62f); }
        y += 12;
        {   // the stint timer: the run since the last stop (race time, h:mm:ss) and its laps
            int s = (int)c.sinceStop, laps = c.lap - c.stopLap; if (laps < 0) laps = 0;
            P.text(4, y, "STINT", D, 0.62f);
            snprintf(b, sizeof b, "%d:%02d:%02d", s / 3600, (s / 60) % 60, s % 60); P.text(38, y, b, W, 0.62f);
            snprintf(b, sizeof b, "%d LAP%s", laps, laps == 1 ? "" : "S"); P.textR(P.vw - 4, y, b, D, 0.62f);
        }
        y += 12;
        if (c.pit != PIT_NONE) snprintf(b, sizeof b, "%s", c.pit == PIT_STOP ? "IN THE BOX" : "PIT LANE");
        else if (c.lastLap > 0) { char t1[16]; formatTime(t1, c.lastLap); snprintf(b, sizeof b, "LAST %s  DMG %d%%", t1, (int)(c.damage() * 100)); }
        else snprintf(b, sizeof b, "DMG %d%%", (int)(c.damage() * 100));
        P.text(4, y, b, c.pit != PIT_NONE ? A : D, 0.62f);
        y += 13;
        P.fill(3, y - 2, P.vw - 6, 1, RGBA(60, 66, 80));
        if (drvTab) {
            // DRIVERS: the three of them -- who's in, how tired, hours driven against the limits
            for (int k = 0; k < DRIVERS_PER_CAR; k++) {
                const Driver& d = c.drv[k];
                char nm[24]; Race::driverName(c, k, nm, sizeof nm);
                bool in = k == c.driver;
                if (in) P.fill(2, y - 1, P.vw - 4, 25, RGBA(60, 46, 16));
                snprintf(b, sizeof b, "%s%s", in ? "> " : "  ", nm); P.text(4, y, b, in ? G : W, 0.64f);
                if (c.mgr.driver == k) P.textR(P.vw - 4, y, "NEXT", A, 0.56f);
                y += 12;
                P.text(14, y, "TIRED", D, 0.54f);
                bar(46, y + 3, 50, d.fatigue, d.fatigue < 0.45f ? RGBA(80, 220, 90) : (d.fatigue < 0.7f ? RGBA(250, 200, 40) : RGBA(250, 60, 40)));
                snprintf(b, sizeof b, "%.1f / %.0f h", d.hours, (float)MAX_DRIVE_H); P.textR(P.vw - 4, y, b, d.hours > MAX_DRIVE_H - 1.5f ? RGBA(255, 120, 60) : D, 0.56f);
                y += 14;
            }
            snprintf(b, sizeof b, "Stint limit %.0f h, in the car %d:%02d", (float)MAX_STINT_H, (int)c.stint / 3600, ((int)c.stint / 60) % 60);
            P.text(4, y + 2, b, D, 0.54f);
            P.flush(cam.eye);
            continue;
        }
        // the orders
        static const char* PACE[MAP_COUNT] = {"SAVE", "NORMAL", "PUSH"};
        char v[7][40], nm[24];
        snprintf(v[0], 40, "PACE  < %s >", PACE[c.su.map]);
        snprintf(v[1], 40, "BOX THIS LAP  < %s >", c.wantPit ? "YES" : "NO");
        snprintf(v[2], 40, "TYRES  < %s >", o.tyre < 0 ? "TEAM" : (o.tyre >= TY_COUNT ? "NO CHANGE" : TYRE_NAME[o.tyre]));
        if (o.fuel < 0) snprintf(v[3], 40, "FUEL  < TEAM >"); else snprintf(v[3], 40, "FUEL  < %d%% >", o.fuel);
        if (o.driver < 0) snprintf(v[4], 40, "DRIVER  < TEAM >");
        else { Race::driverName(c, o.driver, nm, sizeof nm); snprintf(v[4], 40, "DRIVER  < %s >", nm); }
        snprintf(v[5], 40, "STRATEGY  < %s >", o.autoStrat ? "TEAM" : "MINE");
        bool canDrive = r.canTakeOver(idx);
        snprintf(v[6], 40, canDrive ? "X  DRIVE" : "DRIVE  (in the box)");
        for (int k = 0; k < 7; k++) {
            if (focused && k == mgrRow) P.fill(2, y - 1, P.vw - 4, 12, RGBA(255, 150, 40, 220));
            u32 col = focused && k == mgrRow ? RGBA(16, 18, 24) : (k == 6 ? (canDrive ? G : D) : W);
            if (k == 1 && c.wantPit && !(focused && k == mgrRow)) col = A;
            P.text(6, y, v[k], col, 0.62f);
            y += 12;
        }
        P.flush(cam.eye);
    }
    gfx::setDepthTest(true);
}

// ------------------------------------------------------------------ career mode screens
static void money(char* b, int n, int k) {        // $k -> "$1.52M" / "$520k"
    int a = k < 0 ? -k : k;
    if (a >= 1000) snprintf(b, n, "%s$%d.%02dM", k < 0 ? "-" : "", a / 1000, (a % 1000) / 10);
    else snprintf(b, n, "%s$%dk", k < 0 ? "-" : "", a);
}

static const char* fmtLenShort(int m) { static char b[16]; if (m >= 60) snprintf(b, sizeof b, "%d h%s", m / 60, m % 60 ? " 30" : ""); else snprintf(b, sizeof b, "%d min", m); return b; }

void Game::screenCareerNew(Panel& P) {
    header(P, "NEW CAREER");
    char b[96];
    char v[6][64];
    snprintf(v[0], 64, "Team:  < %s >", TEAM_NAMES[newName]);
    snprintf(v[1], 64, "Class:  %s", ERA_NAME[era]);
    snprintf(v[2], 64, "Opponents:  < %s >", diffName(newDiff));
    if (newMin > 0) snprintf(v[3], 64, "Race length:  < %d laps >", newMin);
    else if (newMin <= -RACE_FULL) snprintf(v[3], 64, "Race length:  < Full length >");
    else if (newMin <= -60) snprintf(v[3], 64, "Race length:  < %d h%s a 6 h >", -newMin / 60, (-newMin) % 60 ? " 30" : "");
    else snprintf(v[3], 64, "Race length:  < %d min a 6 h >", -newMin);
    snprintf(v[4], 64, "START THE TEAM");
    snprintf(v[5], 64, "Back");
    P.fill(8, 42, 250, 206, RGBA(0, 0, 0, 120));
    for (int i = 0; i < 6; i++) {
        float y = 52 + i * 30;
        if (i == sel) P.fill(12, y - 3, 242, 21, RGBA(255, 150, 40, 230));
        P.text(20, y, v[i], i == sel ? INK : (i == 4 ? GOLD : i == 1 ? DIM : WHITE), 0.78f);
    }
    P.fill(266, 42, 206, 206, RGBA(0, 0, 0, 120));
    float y = 50;
    P.text(274, y, "YOUR OWN TEAM", ACC, 0.8f); y += 20;
    const char* lines[] = {"Your two cars take the", "place of a team on the grid.", "", "Between races: sign", "sponsors, hire your team-", "mate and a reserve, buy", "upgrades, paint the livery.", ""};
    for (const char* l : lines) { P.text(274, y, l, WHITE, 0.66f); y += 14; }
    money(b, sizeof b, newCls == ERA_HYPER ? 4000 : 1500);
    char b2[128]; snprintf(b2, sizeof b2, "Budget to start: %s", b); P.text(274, y, b2, GOLD, 0.7f); y += 15;
    P.text(274, y, newCls == ERA_HYPER ? "A Hypercar programme costs" : "LMGT3: the cheaper", DIM, 0.64f); y += 13;
    P.text(274, y, newCls == ERA_HYPER ? "far more - and pays more." : "way into the WEC.", DIM, 0.64f); y += 15;
    {
        if (newMin > 0) { snprintf(b2, sizeof b2, "TIP: %d laps a round, in any", newMin); P.text(274, y, b2, RGBA(140, 200, 255), 0.6f); y += 11;
                          P.text(274, y, "round's time of day", RGBA(140, 200, 255), 0.6f); }
        else if (newMin <= -RACE_FULL) { P.text(274, y, "TIP: the real thing - 6 h to", RGBA(140, 200, 255), 0.6f); y += 11;
                                         P.text(274, y, "24 h at Le Mans. Save at stops!", RGBA(140, 200, 255), 0.6f); }
        else { char one[24]; fmtSpan(one, sizeof one, 6 * 60.0f / -newMin);
               snprintf(b2, sizeof b2, "TIP: a 6 h round in %s:", fmtLenShort(-newMin)); P.text(274, y, b2, RGBA(140, 200, 255), 0.6f); y += 11;
               snprintf(b2, sizeof b2, "1 real min = %s", one); P.text(274, y, b2, RGBA(140, 200, 255), 0.6f); }
    }
    P.textC(240, 254, "UP/DOWN choose   LEFT/RIGHT change   X select   O back", DIM, 0.72f);
}

void Game::screenLivery(Panel& P, Panel& I) {
    char b[96];
    P.fill(0, 0, P.vw, 22, RGBA(0, 0, 0, 150));
    P.fill(0, 22, P.vw, 2, ACC);
    P.text(8, 3, "LIVERY", WHITE, 0.9f);
    const char* label[6] = {"Style", "Main colour", "Second colour", "Accent", "Race number", "DONE"};
    int col[3] = {career.colA, career.colB, career.colC};
    for (int i = 0; i < 6; i++) {
        float y = 34 + i * 36;
        if (i == sel) P.fill(4, y - 3, P.vw - 8, 33, RGBA(255, 150, 40, 230));
        u32 tc = i == sel ? INK : WHITE;
        P.text(12, y, label[i], i == 5 ? (i == sel ? INK : GOLD) : (i == sel ? INK : DIM), 0.72f);
        if (i == 0) P.text(24, y + 14, LIVERY_STYLE_NAMES[career.style], tc, 0.8f);
        if (i >= 1 && i <= 3) {
            P.fill(24, y + 15, 14, 12, LIVERY_COLOURS[col[i - 1]] | 0xFF000000u);
            P.text(44, y + 14, LIVERY_COLOUR_NAMES[col[i - 1]], tc, 0.8f);
        }
        if (i == 4) { snprintf(b, sizeof b, "#%d", career.number); P.text(24, y + 14, b, tc, 0.8f); }
        if (i < 5) { P.text(P.vw - 26, y + 12, "<", tc, 0.8f); P.text(P.vw - 14, y + 12, ">", tc, 0.8f); }
    }
    P.textC(P.vw / 2, 249, "LEFT/RIGHT change   O done", DIM, 0.62f);
    const CarDef& d = CARS[career.carIndex()];
    snprintf(b, sizeof b, "%s %s  #%d", d.make, d.model, career.number);
    I.text(8, 3, b, WHITE, 0.9f);
    I.text(8, 21, d.team, DIM, 0.76f);
    if (noteT > 0) I.text(8, 38, note, GOLD, 0.66f);
    else { snprintf(b, sizeof b, "%s   %.0f kW   %.0f kg", d.engine, d.powerKW, d.massKg); I.text(8, 38, b, DIM, 0.76f); }
}

void Game::screenCareer(Panel& P) {
    char b[128], m[32];
    const Career& c = career;
    snprintf(b, sizeof b, "%s", TEAM_NAMES[c.name % TEAM_NAME_COUNT]);
    header(P, b);
    snprintf(b, sizeof b, "SEASON %d", c.season); P.textR(470, 5, b, DIM, 0.75f);
    // the season's rival, and how the head-to-head stands (finishes ahead - behind)
    if (c.cur.rivalNum) {
        snprintf(b, sizeof b, "RIVAL %s #%d  %d-%d", c.rivalName(), c.cur.rivalNum, c.cur.rivalAhead, c.cur.rivalBehind);
        P.textR(470, 20, b, RGBA(255, 170, 80), 0.6f);
    }
    // left: the menu of this page
    P.fill(8, 42, 200, 206, RGBA(0, 0, 0, 120));
    const float rh = careerPage == 0 ? 21.0f : 27.0f;      // (the main page has nine rows)
    auto row = [&](int i, const char* s, u32 col) {
        float y = 50 + i * rh;
        if (i == sel) P.fill(12, y - 3, 192, rh - 2, RGBA(255, 150, 40, 230));
        P.textFit(20, y, s, i == sel ? INK : col, 0.74f, 180);      // (one line inside the 192 px bar: long circuit names shrink, then "...")
    };
    // right: details
    P.fill(214, 42, 258, 206, RGBA(0, 0, 0, 120));
    float y = 48;
    auto line = [&](const char* s, u32 col, float sc = 0.66f) { P.text(222, y, s, col, sc); y += sc > 0.7f ? 17 : 14; };
    int rd = c.champ.round;
    if (careerPage == 0) {
        if (c.broke()) snprintf(b, sizeof b, "BANKRUPT - start again");
        else if (c.champ.over()) snprintf(b, sizeof b, "START SEASON %d", c.season + 1);
        else snprintf(b, sizeof b, "NEXT: R%d %s", rd + 1, TRACKS[c.champ.trackIndex(rd)].name);
        row(0, b, GOLD);
        // the race length (left / right on the NEXT row changes it)
        {
            char len[40];
            if (c.raceMin > 0) snprintf(len, sizeof len, "%d laps", c.raceMin);
            else if (c.raceMin <= -RACE_FULL) snprintf(len, sizeof len, "Full length");
            else snprintf(len, sizeof len, "%s a 6 h", fmtLenShort(-c.raceMin));
            snprintf(b, sizeof b, "Races: < %s >", len);
            P.text(20, 50 + CAREER_ROWS * rh - 5, b, sel == 0 ? GOLD : DIM, 0.62f);
        }
        const char* items[CAREER_ROWS - 1] = {"Sponsors", "Drivers", "R&D", "Livery", "Standings", "Team history", "Delete career", "Save and quit"};
        for (int i = 0; i < CAREER_ROWS - 1; i++) row(i + 1, items[i], i == 6 ? RGBA(255, 120, 100) : WHITE);
        const bool modal = c.broke() || (c.money < 0 && !c.debt.warned);
        if (!modal) {
        money(m, sizeof m, c.money);
        snprintf(b, sizeof b, "Budget %s", m); P.text(222, y, b, c.money < 0 ? RGBA(255, 90, 60) : GOLD, 1.0f); y += 22;
        int cp = c.classPos();
        ChampEntry* me = nullptr; for (int i = 0; i < c.champ.count; i++) if (c.champ.e[i].number == c.number) me = (ChampEntry*)&c.champ.e[i];
        snprintf(b, sizeof b, "%s  round %d/%d  %s P%d  %.0f pts", ERA_SHORT[c.cls % ERA_COUNT], rd < CHAMP_ROUND_COUNT ? rd + 1 : CHAMP_ROUND_COUNT, CHAMP_ROUND_COUNT,
                 "champ.", cp, me ? me->pts : 0.0f);
        if (!cp) snprintf(b, sizeof b, "%s  round %d/%d  no points yet", ERA_SHORT[c.cls % ERA_COUNT], rd + 1, CHAMP_ROUND_COUNT);
        line(b, WHITE);
        snprintf(b, sizeof b, "#%d  Eng %d  Aero %d  Wt %d  Pit %d  Rel %d", c.number, c.up[0], c.up[1], c.up[2], c.up[3], c.relLevel); line(b, DIM);
        char n1[24], n2[24];
        Car tmp; tmp.drv[1] = c.crew[0].d; tmp.drv[2] = c.crew[1].d;
        Race::driverName(tmp, 1, n1, sizeof n1); Race::driverName(tmp, 2, n2, sizeof n2);
        snprintf(b, sizeof b, "You + %s (%d), reserve %s (%d)", n1, driverRating(c.crew[0].d), n2, driverRating(c.crew[1].d)); line(b, DIM);
        snprintf(b, sizeof b, "Sponsors: %s%s%s", c.sponsor[0].name >= 0 ? SPONSOR_NAMES[c.sponsor[0].name] : "none",
                 c.sponsor[1].name >= 0 ? ", " : "", c.sponsor[1].name >= 0 ? SPONSOR_NAMES[c.sponsor[1].name] : "");
        line(b, DIM);
        if (!c.champ.over() && !c.broke() && c.money >= 0) {
            char a[64], b2[64];
            clockTip(a, b2, sizeof a, c.roundSettings());
            line(a, RGBA(140, 200, 255), 0.6f); line(b2, RGBA(140, 200, 255), 0.6f);
        }
        y += 4;
        if (c.lastValid) {
            snprintf(b, sizeof b, "LAST RACE: P%d in class", c.lastPos); line(b, ACC, 0.7f);
            int in = c.inPrize + c.inSponsor + c.inBonus, out = c.outRunning + c.outSalaries + c.outRepairs;
            if (!c.debt.lost) {     // (when people walked out, their lines take this room)
                snprintf(b, sizeof b, "Prize +%dk  sponsors +%dk  bonus +%dk", c.inPrize, c.inSponsor, c.inBonus); line(b, RGBA(120, 230, 120));
                snprintf(b, sizeof b, "Running -%dk  salaries -%dk  repairs -%dk", c.outRunning, c.outSalaries, c.outRepairs); line(b, RGBA(255, 140, 110));
            }
            money(m, sizeof m, in - out); snprintf(b, sizeof b, "Net %s%s", in - out >= 0 ? "+" : "", m); line(b, in - out >= 0 ? RGBA(120, 230, 120) : RGBA(255, 140, 110));
            if (c.seasonEndBonus) { money(m, sizeof m, c.seasonEndBonus); snprintf(b, sizeof b, "Season prize money +%s", m); line(b, GOLD); }
            if (c.champ.over()) {   // the season is done: R&D in the works carries on (nothing is lost)
                int carry = 0; for (int d = 0; d < RD_DEPTS; d++) if (c.rd[d].active >= 0) carry++;
                if (carry) { snprintf(b, sizeof b, "R&D: %d project%s carr%s on into next season", carry, carry == 1 ? "" : "s", carry == 1 ? "ies" : "y"); line(b, RGBA(140, 200, 255), 0.6f); }
            }
            // unpaid: who walked out (one line for the drivers, one for the sponsors)
            if (c.debt.lost & 3) {
                char nm[2][24]; int k2 = 0;
                for (int k = 0; k < 2; k++) if (c.debt.lost & (1 << k)) { Car tmp; tmp.drv[1] = c.debt.gone[k]; Race::driverName(tmp, 1, nm[k2++], 24); }
                if (k2 == 2) snprintf(b, sizeof b, "Unpaid, %s and %s left", nm[0], nm[1]); else snprintf(b, sizeof b, "Unpaid, %s left: a rookie joins", nm[0]);
                line(b, RGBA(255, 90, 60), 0.6f);
            }
            if (c.debt.lost & 12) {
                const char* sn[2]; int k2 = 0;
                for (int k = 0; k < 2; k++) if (c.debt.lost & (4 << k)) sn[k2++] = SPONSOR_NAMES[c.debt.goneSponsor[k] % SPONSOR_NAME_COUNT];
                if (k2 == 2) snprintf(b, sizeof b, "%s and %s pulled out", sn[0], sn[1]); else snprintf(b, sizeof b, "%s pulled out (unpaid bills)", sn[0]);
                line(b, RGBA(255, 90, 60), 0.6f);
            }
        } else {
            line("Each race costs entry, crew,", DIM); line("tyres and fuel, and salaries.", DIM);
            line("Prize money, sponsors and", DIM); line("bonuses pay for it all.", DIM);
        }
        if (!c.champ.over() && rd < CHAMP_ROUND_COUNT && c.money >= 0) {
            money(m, sizeof m, c.runningCost(rd) + c.salaries());
            snprintf(b, sizeof b, "Next race costs about %s", m); P.text(222, 232, b, DIM, 0.62f);
        }
        }
        // in debt: a banner with the races left; the first time, the rules over the whole panel;
        // bankrupt: the end of the team
        const u32 RED = RGBA(255, 90, 60);
        if (c.broke()) {
            P.fill(214, 42, 258, 206, RGBA(40, 0, 0, 235));
            P.textC(343, 64, "TEAM BANKRUPT", RED, 1.3f);
            money(m, sizeof m, c.money);
            snprintf(b, sizeof b, "Budget %s", m); P.textC(343, 96, b, WHITE, 0.8f);
            P.textC(343, 122, c.debt.why == 2 ? "The debt grew past the limit" : "Three races in a row in debt", DIM, 0.66f);
            P.textC(343, 138, "and the creditors have closed the team.", DIM, 0.66f);
            CareerLife L = c.lifetime();
            snprintf(b, sizeof b, "%d season%s, %d races: %d wins, %d podiums", L.seasons + (c.cur.done ? 0 : 1), L.seasons + (c.cur.done ? 0 : 1) == 1 ? "" : "s", L.races, L.wins, L.podiums);
            P.textC(343, 156, b, WHITE, 0.6f);
            snprintf(b, sizeof b, "%d poles, %d titles, %d rivals beaten", L.poles, L.titles, L.rivalsBeaten);
            P.textC(343, 170, b, WHITE, 0.6f);
            P.textC(343, 196, "X: start a new team", GOLD, 0.72f);
        } else if (c.money < 0 && !c.debt.warned) {
            P.fill(214, 42, 258, 206, RGBA(40, 0, 0, 235));
            P.textC(343, 52, "IN DEBT", RED, 1.3f);
            float ry = 82;
            auto rl = [&](const char* s2, u32 col) { P.text(224, ry, s2, col, 0.6f); ry += 13; };
            rl("The team can't pay its bills:", WHITE);
            rl("- no upgrades or new drivers until", DIM);
            rl("  the budget is back above zero", DIM);
            rl("- after the next race, unpaid team-", DIM);
            rl("  mates may leave (a rookie steps in)", DIM);
            rl("  and sponsors may pull out", DIM);
            snprintf(b, sizeof b, "- %d race%s in a row in debt, or below", DEBT_RACES_MAX, DEBT_RACES_MAX == 1 ? "" : "s"); rl(b, DIM);
            money(m, sizeof m, c.debtFloor()); snprintf(b, sizeof b, "  %s, and the team folds", m); rl(b, DIM);
            ry += 6;
            snprintf(b, sizeof b, "Clear it within %d race%s.", c.racesLeftInDebt(), c.racesLeftInDebt() == 1 ? "" : "s"); rl(b, GOLD);
            P.textC(343, 232, "X: understood", GOLD, 0.66f);
        } else if (c.money < 0) {
            int left = c.racesLeftInDebt();
            P.fill(214, 226, 258, 20, RGBA(150, 20, 10, 230));
            snprintf(b, sizeof b, "IN DEBT: clear it in %d race%s or the team folds", left, left == 1 ? "" : "s");
            P.textC(343, 230, b, WHITE, 0.6f);
        }
    } else if (careerPage == 1) {
        P.text(20, 48, "OFFERS (to season end)", ACC, 0.62f);
        for (int i = 0; i < 3; i++) {
            const Sponsor& o = c.offers[i];
            if (o.name >= 0) snprintf(b, sizeof b, "%s%s", o.title ? "Title: " : "", SPONSOR_NAMES[o.name]);
            else snprintf(b, sizeof b, "(signed)");
            float yy = 66 + i * 40;
            if (i == sel) P.fill(12, yy - 3, 192, 36, RGBA(255, 150, 40, 230));
            P.text(18, yy, b, i == sel ? INK : WHITE, 0.68f);
            if (o.name >= 0) { snprintf(b, sizeof b, "%dk/race +%dk if top %d", o.perRace, o.bonus, o.goal); P.text(18, yy + 15, b, i == sel ? INK : DIM, 0.6f); }
        }
        { float yy = 66 + 3 * 40; if (sel == 3) P.fill(12, yy - 3, 192, 21, RGBA(255, 150, 40, 230)); P.text(20, yy, "Back", sel == 3 ? INK : WHITE, 0.74f); }
        line("YOUR SPONSORS", ACC, 0.7f);
        for (int s = 0; s < 2; s++) {
            const Sponsor& sp = c.sponsor[s];
            if (sp.name >= 0) { snprintf(b, sizeof b, "%s: %s", s ? "Partner" : "Title", SPONSOR_NAMES[sp.name]); line(b, WHITE);
                snprintf(b, sizeof b, "  %dk a race, +%dk if top %d in class", sp.perRace, sp.bonus, sp.goal); line(b, DIM); }
            else { snprintf(b, sizeof b, "%s: (empty)", s ? "Partner" : "Title"); line(b, DIM); y += 14; }
        }
        y += 6;
        line("Signing an offer replaces the", DIM); line("sponsor in that slot. Offers", DIM); line("change after every race.", DIM);
    } else if (careerPage == 2) {
        P.text(20, 48, "DRIVER MARKET", ACC, 0.62f);
        for (int i = 0; i < 6; i++) {
            const Hire& h = c.market[i];
            Car tmp; tmp.drv[1] = h.d; char nm[24]; Race::driverName(tmp, 1, nm, sizeof nm);
            float yy = 64 + i * 25;
            if (i == sel) P.fill(12, yy - 3, 192, 23, RGBA(255, 150, 40, 230));
            snprintf(b, sizeof b, "%s  %d", nm, driverRating(h.d)); P.text(18, yy, b, i == sel ? INK : WHITE, 0.66f);
            snprintf(b, sizeof b, "stamina %d  %dk/race", (int)(h.d.stamina * 100), h.salary); P.text(18, yy + 11, b, i == sel ? INK : DIM, 0.56f);
        }
        { float yy = 64 + 6 * 25; if (sel == 6) P.fill(12, yy - 3, 192, 21, RGBA(255, 150, 40, 230)); P.text(20, yy, "Back", sel == 6 ? INK : WHITE, 0.74f); }
        line("YOUR TEAM-MATES", ACC, 0.7f);
        for (int s = 0; s < 2; s++) {
            Car tmp; tmp.drv[1] = c.crew[s].d; char nm[24]; Race::driverName(tmp, 1, nm, sizeof nm);
            snprintf(b, sizeof b, "Seat %d: %s  rating %d", s + 2, nm, driverRating(c.crew[s].d)); line(b, WHITE);
            snprintf(b, sizeof b, "  stamina %d   %dk a race", (int)(c.crew[s].d.stamina * 100), c.crew[s].salary); line(b, DIM);
        }
        y += 6;
        line("X: hire for seat 2", GOLD); line("SQUARE: hire for seat 3", GOLD);
        line("Signing fee: one race's pay.", DIM);
        line("Rating = speed; stamina = how", DIM); line("long before they tire.", DIM);
    } else if (careerPage == 3) {
        // the R&D department (F1 My Team style): a level of the car per department, built over races
        P.text(20, 46, "R&D DEPARTMENT", ACC, 0.6f);
        {
            // the strip beside it, what is going on at a glance: the projects running and the next one done,
            // the test rigs still free before the next race, the races left in the season
            int running = 0, soon = -1;
            for (int d = 0; d < RD_DEPTS; d++)
                if (c.rd[d].active >= 0) { running++; if (soon < 0 || c.rd[d].left < c.rd[soon].left) soon = d; }
            int free = 0; for (int i = 0; i < RDT_COUNT; i++) if (c.canTest(i)) free++;
            int racesLeft = std::max(0, CHAMP_ROUND_COUNT - c.champ.round);
            char s1[64], s2[64];
            if (soon >= 0) snprintf(s1, sizeof s1, "%d running, next: %s in %d race%s", running, RD_DEPT_NAMES[soon], c.rd[soon].left, c.rd[soon].left == 1 ? "" : "s");
            else snprintf(s1, sizeof s1, "nothing in the works");
            if (c.ruleDept >= 0 && c.ruleDept < RD_DEPTS) snprintf(s2, sizeof s2, "rigs %d/%d, %d left, rules: %s", free, RDT_COUNT, racesLeft, RD_DEPT_NAMES[c.ruleDept]);
            else snprintf(s2, sizeof s2, "rigs ready %d/%d, %d race%s left", free, RDT_COUNT, racesLeft, racesLeft == 1 ? "" : "s");
            // (inside the left column, clear of the budget: smaller rather than into it)
            auto fit = [&](const char* s) { float sc = 0.5f; while (sc > 0.36f && R.font.width(s, sc) > 210 - 108) sc -= 0.02f; return sc; };
            P.text(108, 44, s1, soon >= 0 ? RGBA(120, 230, 120) : RGBA(255, 170, 90), fit(s1));
            P.text(108, 52, s2, DIM, fit(s2));
        }
        for (int i = 0; i < RD_DEPTS + 3; i++) {
            float yy = 62 + i * 24;
            bool on = i == sel;
            if (on) P.fill(12, yy - 2, 192, 21, RGBA(255, 150, 40, 230));
            if (i < RD_DEPTS) {
                int lv = c.rdLevel(i);
                const RdProj& p = c.rd[i];
                snprintf(b, sizeof b, "%s  %d/%d", RD_DEPT_NAMES[i], lv, UP_MAX);
                P.text(18, yy, b, on ? INK : WHITE, 0.64f);
                for (int k = 0; k < UP_MAX; k++)
                    P.fill(140 + k * 12, yy + 3, 9, 7, k < lv ? RGBA(20, 110, 30) : (on ? RGBA(120, 90, 50) : RGBA(60, 64, 74)));
                if (p.active >= 0) snprintf(b, sizeof b, "%s level %d: %d race%s left", p.research ? "Research" : "Building", p.active + 1, p.left, p.left == 1 ? "" : "s");
                else if (lv >= UP_MAX) snprintf(b, sizeof b, "top level");
                else { char mm[16]; money(mm, sizeof mm, c.rdCost(i)); snprintf(b, sizeof b, "%slevel %d in %s, %d race%s", p.resLevel == lv ? "researched: " : "", lv + 1, mm, c.rdRaces(i), c.rdRaces(i) == 1 ? "" : "s"); }
                P.text(18, yy + 11, b, on ? INK : DIM, 0.5f);
            } else if (i == RD_DEPTS) {
                P.text(20, yy, "Facilities >", on ? INK : WHITE, 0.68f);
            } else if (i == RD_DEPTS + 1) {
                P.text(20, yy - 1, "Visit the R&D HQ >", on ? INK : WHITE, 0.68f);
                P.text(20, yy + 10, "walk the bays, run the rigs", on ? INK : DIM, 0.5f);
            } else {
                P.text(20, yy, "Back", on ? INK : WHITE, 0.72f);
            }
        }
        money(m, sizeof m, c.money); snprintf(b, sizeof b, "Budget %s", m); line(b, GOLD, 0.9f); y += 4;
        if (sel < RD_DEPTS) {
            const RdProj& p = c.rd[sel];
            int lv = c.rdLevel(sel);
            line(RD_DEPT_NAMES[sel], ACC, 0.76f);
            line(RD_DEPT_WHAT[sel], WHITE, 0.62f);
            snprintf(b, sizeof b, "Level %d of %d", lv, UP_MAX); line(b, DIM, 0.6f);
            y += 2;
            if (p.active >= 0) {
                snprintf(b, sizeof b, "%s level %d", p.research ? "Researching" : "Building", p.active + 1); line(b, GOLD, 0.64f);
                int tot = p.research ? RD_RESEARCH_RACES : std::max(1, c.rdRaces(sel));
                P.fill(222, y - 2, 236, 5, RGBA(40, 44, 54));
                // (the build's length can change after it started -- the rules, the design office -- so the
                // share done is kept inside 0..1; a negative width drew the bar backwards across the page)
                P.fill(222, y - 2, 236 * clampf(1.0f - (float)p.left / (float)tot, 0, 1), 5, RGBA(80, 220, 90));
                y += 9;
                snprintf(b, sizeof b, "%d race%s to go", p.left, p.left == 1 ? "" : "s"); line(b, GOLD, 0.6f);
                if (int nr = c.rdCarryRound(sel)) {   // (not lost: it carries on into the next season)
                    snprintf(b, sizeof b, "Carries on: done after round %d", nr); line(b, RGBA(140, 200, 255), 0.58f);
                    line("of next season (kept, not lost)", RGBA(140, 200, 255), 0.54f);
                }
            } else if (lv >= UP_MAX) {
                line("Top level reached", GOLD, 0.64f);
            } else {
                money(m, sizeof m, c.rdCost(sel));
                snprintf(b, sizeof b, "Build: %s, %d race%s", m, c.rdRaces(sel), c.rdRaces(sel) == 1 ? "" : "s"); line(b, WHITE, 0.6f);
                if (int nr = c.rdCarryRound(sel, c.rdRaces(sel))) { snprintf(b, sizeof b, "(done after round %d next season)", nr); line(b, RGBA(140, 200, 255), 0.54f); }
                money(m, sizeof m, c.rdResCost(sel));
                snprintf(b, sizeof b, "Research first: %s, %d races", m, RD_RESEARCH_RACES); line(b, RGBA(140, 200, 255), 0.6f);
                if (p.resLevel == lv) line("Researched: 55% off, a race less", RGBA(120, 230, 120), 0.58f);
            }
            if (c.ruleDept == sel) {
                line("NEW RULES THIS SEASON", RGBA(255, 120, 60), 0.58f);
                line("+45% cost, +1 race", RGBA(255, 120, 60), 0.58f);
            }
            y += 4;
            line("X  start the build", GOLD, 0.58f);
            line("SQUARE  research it first", GOLD, 0.58f);
        } else {
            line("THE FACILITIES", ACC, 0.76f);
            line("Behind the R&D department.", DIM, 0.6f);
            y += 2;
            line("Design office: a race off", WHITE, 0.58f);
            line("every project, a level.", DIM, 0.54f);
            line("Machine shop: 15% off", WHITE, 0.58f);
            line("project costs, a level.", DIM, 0.54f);
            line("Test bench: reliability", WHITE, 0.58f);
            line("cheaper, tougher cars.", DIM, 0.54f);
            y += 4;
            line("X: go to the facilities", GOLD, 0.58f);
        }
    } else if (careerPage == 4) {
        P.text(20, 46, "FACILITIES", ACC, 0.62f);
        for (int f = 0; f < FAC_COUNT; f++) {
            float yy = 64 + f * 40;
            bool on = f == sel;
            if (on) P.fill(12, yy - 3, 192, 36, RGBA(255, 150, 40, 230));
            snprintf(b, sizeof b, "%s  %d/%d", RD_FAC_NAMES[f], c.fac[f], FAC_MAX);
            P.text(18, yy, b, on ? INK : WHITE, 0.66f);
            for (int k = 0; k < FAC_MAX; k++)
                P.fill(160 + k * 12, yy + 4, 9, 7, k < c.fac[f] ? RGBA(20, 110, 30) : (on ? RGBA(120, 90, 50) : RGBA(60, 64, 74)));
            int cost = c.facCost(f);
            if (cost) { money(m, sizeof m, cost); snprintf(b, sizeof b, "next level %s", m); } else snprintf(b, sizeof b, "fully built");
            P.text(18, yy + 16, b, on ? INK : DIM, 0.56f);
        }
        { float yy = 64 + FAC_COUNT * 40; if (sel == FAC_COUNT) P.fill(12, yy - 3, 192, 21, RGBA(255, 150, 40, 230)); P.text(20, yy, "Back", sel == FAC_COUNT ? INK : WHITE, 0.74f); }
        money(m, sizeof m, c.money); snprintf(b, sizeof b, "Budget %s", m); line(b, GOLD, 0.9f); y += 4;
        if (sel < FAC_COUNT) {
            line(RD_FAC_NAMES[sel], ACC, 0.76f);
            if (sel == FAC_DESIGN) { line("Each level takes a race off", WHITE, 0.6f); line("every project (never below 1).", DIM, 0.56f); }
            if (sel == FAC_MACHINE) { line("Each level cuts 15% off the", WHITE, 0.6f); line("cost of every project.", DIM, 0.56f); }
            if (sel == FAC_TEST) { line("Reliability projects 10%", WHITE, 0.6f); line("cheaper, and 6% fewer", WHITE, 0.6f); line("breakdowns a level.", DIM, 0.56f); }
            y += 4;
            line("One project per department.", DIM, 0.56f);
            line("Builds take races to arrive.", DIM, 0.56f);
            line("X  build the next level", GOLD, 0.58f);
        }
    } else if (careerPage == 6) {
        // the team's history: a row per season (the one being run last), the totals under it
        P.fill(8, 42, 464, 206, RGBA(0, 0, 0, 200));
        row(0, "Back", WHITE);
        float ty = 76;
        const float CX[10] = {14, 44, 84, 112, 138, 162, 190, 218, 246, 330};
        const char* H[10] = {"Yr", "Class", "Pos", "Rc", "W", "Pole", "Pod", "DNF", "Budget", "Rival"};
        for (int k = 0; k < 10; k++) P.text(CX[k], ty, H[k], ACC, 0.58f);
        ty += 14;
        auto seasonRow = [&](const SeasonStat& st, bool running) {
            char v[10][28];
            snprintf(v[0], 28, "%d", st.season); snprintf(v[1], 28, "%s", ERA_SHORT[st.cls % ERA_COUNT]);
            if (running) snprintf(v[2], 28, "now"); else if (st.classPos) snprintf(v[2], 28, "P%d", st.classPos); else snprintf(v[2], 28, "-");
            snprintf(v[3], 28, "%d", st.races); snprintf(v[4], 28, "%d", st.wins); snprintf(v[5], 28, "%d", st.poles);
            snprintf(v[6], 28, "%d", st.podiums); snprintf(v[7], 28, "%d", st.dnfs);
            char a[16], z[16]; money(a, sizeof a, st.moneyStart); money(z, sizeof z, running ? c.money : st.moneyEnd);
            snprintf(v[8], 28, "%s>%s", a, z);
            const char* rn = st.rivalCar >= 0 && st.rivalCar < CAR_COUNT ? CARS[st.rivalCar].make : "-";
            if (!st.rivalNum) snprintf(v[9], 28, "-");
            else if (st.rivalResult > 0) snprintf(v[9], 28, "%s #%d beaten", rn, st.rivalNum);
            else if (st.rivalResult < 0) snprintf(v[9], 28, "%s #%d ahead", rn, st.rivalNum);
            else snprintf(v[9], 28, "%s #%d %d-%d", rn, st.rivalNum, st.rivalAhead, st.rivalBehind);
            u32 col = running ? GOLD : (st.classPos == 1 ? RGBA(250, 205, 60) : WHITE);
            for (int k = 0; k < 10; k++) P.text(CX[k], ty, v[k], col, 0.58f);
            ty += 13;
        };
        int first = std::max(0, c.histN - 8);       // (the last 8 seasons fit, with the one being run)
        for (int i = first; i < c.histN; i++) seasonRow(c.hist[i], false);
        if (!c.cur.done) seasonRow(c.cur, true);
        if (!c.histN && c.cur.done) P.text(14, ty, "No seasons yet", DIM, 0.6f);
        CareerLife L = c.lifetime();
        float by = 206;
        P.fill(12, by - 4, 456, 1, ACC);
        snprintf(b, sizeof b, "CAREER  %d season%s  %d races  %d wins  %d poles  %d podiums  %d DNF", L.seasons, L.seasons == 1 ? "" : "s", L.races, L.wins, L.poles, L.podiums, L.dnfs);
        P.text(14, by, b, WHITE, 0.6f);
        if (L.bestPos) snprintf(b, sizeof b, "Titles %d   best P%d   drivers hired %d   sponsors signed %d   rivals beaten %d of %d", L.titles, L.bestPos, L.hired, L.signedUp, L.rivalsBeaten, L.rivalsBeaten + L.rivalsLost);
        else snprintf(b, sizeof b, "Titles %d   drivers hired %d   sponsors signed %d   rivals beaten %d of %d", L.titles, L.hired, L.signedUp, L.rivalsBeaten, L.rivalsBeaten + L.rivalsLost);
        P.text(14, by + 14, b, DIM, 0.56f);
    } else if (careerPage == 8 && reviewTab == 0) {
        // the season review, first tab: the class's final standings (our car gold, the rival's orange), our
        // season in numbers and how the rivalry went (Career::afterRace counted it race by race)
        P.fill(8, 42, 464, 206, RGBA(0, 0, 0, 205));
        snprintf(b, sizeof b, "SEASON %d IN REVIEW", c.season); P.textC(240, 48, b, ACC, 0.9f);
        P.text(20, 62, "< THE SEASON >", GOLD, 0.58f); P.text(140, 62, "R&D", DIM, 0.58f);
        auto ordinal = [](int k) { static char o[2][16]; static int w = 0; w ^= 1; const char* sx = (k % 100 >= 11 && k % 100 <= 13) ? "th" : (k % 10 == 1 ? "st" : (k % 10 == 2 ? "nd" : (k % 10 == 3 ? "rd" : "th"))); snprintf(o[w], 16, "%d%s", k, sx); return (const char*)o[w]; };
        const u32 RIV = RGBA(255, 150, 60);
        int idx[48]; int n = c.champ.standings((CarClass)c.cls, idx, 48);
        snprintf(b, sizeof b, "%s FINAL STANDINGS", ERA_SHORT[c.cls % ERA_COUNT]); P.text(20, 82, b, DIM, 0.58f);
        int shown = 0; bool meShown = false, rivShown = false;
        auto standRow = [&](int k) {
            const ChampEntry& e = c.champ.e[idx[k]];
            bool me = e.number == c.number, riv = c.cur.rivalNum && e.number == c.cur.rivalNum;
            meShown |= me; rivShown |= riv;
            snprintf(b, sizeof b, "%2d  #%-3d %-10s %5.1f", k + 1, e.number, CARS[e.car].make, e.pts);
            P.text(20, 96 + shown * 13, b, me ? GOLD : (riv ? RIV : WHITE), 0.6f);
            shown++;
        };
        for (int k = 0; k < n && k < 8; k++) standRow(k);
        // our car and the rival's always on the list (below the top eight when they finished further back)
        for (int k = 8; k < n && shown < 10; k++) {
            int num = c.champ.e[idx[k]].number;
            if ((!meShown && num == c.number) || (!rivShown && c.cur.rivalNum && num == c.cur.rivalNum)) standRow(k);
        }
        if (!n) P.text(20, 96, "No races were run", DIM, 0.6f);
        // the right column: our season, then the rival
        const float RX = 262;
        int cp = c.classPos();
        P.text(RX, 82, "YOUR SEASON", DIM, 0.58f);
        if (cp) snprintf(b, sizeof b, "%s in the class", ordinal(cp)); else snprintf(b, sizeof b, "Not classified");
        P.text(RX, 96, b, cp == 1 ? GOLD : WHITE, 0.7f);
        snprintf(b, sizeof b, "%d win%s, %d podium%s, %d pole%s", c.cur.wins, c.cur.wins == 1 ? "" : "s", c.cur.podiums, c.cur.podiums == 1 ? "" : "s", c.cur.poles, c.cur.poles == 1 ? "" : "s");
        P.textFit(RX, 112, b, WHITE, 0.6f, 466 - RX);
        snprintf(b, sizeof b, "%d race%s, %d retirement%s", c.cur.races, c.cur.races == 1 ? "" : "s", c.cur.dnfs, c.cur.dnfs == 1 ? "" : "s");
        P.textFit(RX, 125, b, WHITE, 0.6f, 466 - RX);
        P.text(RX, 146, "THE RIVAL", DIM, 0.58f);
        if (!c.cur.rivalNum) P.text(RX, 160, "No rival this season", DIM, 0.62f);
        else {
            int rp = c.rivalClassPos();
            snprintf(b, sizeof b, "#%d %s", c.cur.rivalNum, c.rivalName()); P.textFit(RX, 160, b, RIV, 0.7f, 466 - RX);
            if (rp) snprintf(b, sizeof b, "Finished %s", ordinal(rp)); else snprintf(b, sizeof b, "Not classified");
            P.text(RX, 176, b, WHITE, 0.6f);
            snprintf(b, sizeof b, "Head to head: %d - %d in races", c.cur.rivalAhead, c.cur.rivalBehind);
            P.textFit(RX, 189, b, WHITE, 0.6f, 466 - RX);
            if (c.cur.rivalResult > 0) { money(m, sizeof m, c.cur.rivalBonus); snprintf(b, sizeof b, "Beaten! Bonus %s", m); P.text(RX, 206, b, RGBA(80, 230, 120), 0.66f); }
            else if (c.cur.rivalResult < 0) P.text(RX, 206, "They finished ahead", RGBA(255, 110, 90), 0.66f);
        }
        if (c.seasonEndBonus > 0) { money(m, sizeof m, c.seasonEndBonus); snprintf(b, sizeof b, "Season prize %s", m); P.text(RX, 224, b, GOLD, 0.6f); }
    } else if (careerPage == 8) {
        // the season review, second tab: R&D, between the season's end and the next one: each department, the level it
        // began the season on and has now, and what is still in the works (carried on: the round of next
        // season it lands after) or researched and ready to build
        P.fill(8, 42, 464, 206, RGBA(0, 0, 0, 205));
        snprintf(b, sizeof b, "SEASON %d IN REVIEW", c.season); P.textC(240, 48, b, ACC, 0.9f);
        P.text(20, 62, "THE SEASON", DIM, 0.58f); P.text(140, 62, "< R&D >", GOLD, 0.58f);
        int start[RD_DEPTS]; bool known = rdSeasonStart(start);
        const float CX[4] = {20, 132, 216, 262};
        P.text(CX[0], 78, "Department", DIM, 0.58f); P.text(CX[1], 78, known ? "Level  start > now" : "Level now", DIM, 0.58f);
        P.text(CX[3], 78, "Next", DIM, 0.58f);
        int gained = 0;
        for (int d = 0; d < RD_DEPTS; d++) {
            float y = 94 + d * 22;
            int now = c.rdLevel(d);
            P.text(CX[0], y, RD_DEPT_NAMES[d], WHITE, 0.66f);
            if (known) {
                int g = now - start[d]; if (g > 0) gained += g;
                snprintf(b, sizeof b, "%d > %d", start[d], now); P.text(CX[1], y, b, WHITE, 0.66f);
                if (g > 0) { snprintf(b, sizeof b, "+%d", g); P.text(CX[2], y, b, RGBA(80, 230, 120), 0.66f); }
            } else { snprintf(b, sizeof b, "%d of %d", now, UP_MAX); P.text(CX[1], y, b, WHITE, 0.66f); }
            const RdProj& p = c.rd[d];
            u32 col = DIM;
            if (p.active >= 0) {
                int nr = c.rdCarryRound(d);
                if (nr) snprintf(b, sizeof b, "%s L%d: carries on, done after round %d", p.research ? "Research" : "Build", p.active + 1, nr);
                else snprintf(b, sizeof b, "%s L%d: %d race%s to go", p.research ? "Research" : "Build", p.active + 1, p.left, p.left == 1 ? "" : "s");
                col = RGBA(140, 200, 255);
            } else if (now >= UP_MAX) { snprintf(b, sizeof b, "top level"); col = GOLD; }
            else if (p.resLevel == now) { snprintf(b, sizeof b, "L%d researched: cheaper to build", now + 1); col = RGBA(120, 230, 120); }
            else snprintf(b, sizeof b, "nothing in the works");
            P.textFit(CX[3], y, b, col, 0.6f, 466 - CX[3]);
        }
        float by = 94 + RD_DEPTS * 22 + 6;
        P.fill(20, by - 4, 440, 1, ACC);
        if (known) snprintf(b, sizeof b, "%d level%s gained this season", gained, gained == 1 ? "" : "s");
        else snprintf(b, sizeof b, "(the levels this season began with were not recorded: an older career)");
        P.text(20, by, b, known && gained ? RGBA(80, 230, 120) : DIM, 0.64f);
        money(m, sizeof m, c.money); snprintf(b, sizeof b, "Budget %s.  Projects are never lost: they carry on.", m); P.text(20, by + 15, b, WHITE, 0.6f);
        P.text(20, by + 30, "The new season brings new rules for one department.", DIM, 0.58f);
    } else if (careerPage == 7) {
        // deleting the career: two questions, the cursor on "No" each time
        P.fill(8, 42, 464, 206, RGBA(40, 0, 0, 225));
        const u32 RED = RGBA(255, 90, 60);
        P.textC(240, 52, careerDelStep == 2 ? "ARE YOU SURE?" : "DELETE CAREER?", RED, 1.2f);
        snprintf(b, sizeof b, "%s  -  season %d", TEAM_NAMES[c.name % TEAM_NAME_COUNT], c.season); P.textC(240, 82, b, WHITE, 0.72f);
        money(m, sizeof m, c.money); snprintf(b, sizeof b, "Budget %s   %s #%d", m, ERA_SHORT[c.cls % ERA_COUNT], c.number); P.textC(240, 98, b, WHITE, 0.66f);
        P.textC(240, 118, careerDelStep == 2 ? "The team, its history and its save go for good." : "This can't be undone.", DIM, 0.66f);
        P.textC(240, 132, "Your lap records and trophies are kept.", DIM, 0.6f);
        const char* opt[2] = {careerDelStep == 2 ? "No, keep my career" : "No", careerDelStep == 2 ? "Delete forever" : "Yes, delete"};
        for (int i = 0; i < 2; i++) {
            float yy = 158 + i * 28;
            if (i == sel) P.fill(150, yy - 3, 180, 22, i == 1 ? RED : RGBA(255, 150, 40, 230));
            P.textC(240, yy, opt[i], i == sel ? INK : (i == 1 ? RED : WHITE), 0.76f);
        }
    } else if (careerPage == 5) {
        row(0, "Back", WHITE);
        int idx[48]; int n = c.champ.standings((CarClass)c.cls, idx, 48);
        snprintf(b, sizeof b, "%s STANDINGS  (after %d of %d)", ERA_SHORT[c.cls % ERA_COUNT], rd, CHAMP_ROUND_COUNT); line(b, ACC, 0.7f);
        for (int k = 0; k < 11 && k < n; k++) {
            const ChampEntry& e = c.champ.e[idx[k]];
            snprintf(b, sizeof b, "%2d  #%-3d %-10s %5.1f", k + 1, e.number, CARS[e.car].make, e.pts);
            line(b, e.number == c.number ? GOLD : WHITE);
        }
        if (!n) line("No races run yet this season", DIM);
    }
    if (noteT > 0) { P.fill(0, P.vh - 20, P.vw, 20, RGBA(0, 0, 0, 200)); P.textC(240, P.vh - 17, note, GOLD, 0.72f); }
    else P.textC(240, P.vh - 17, careerPage == 8 ? "LEFT/RIGHT season / R&D   X new season   O back" : careerPage == 7 ? "UP/DOWN choose   X confirm   O cancel" : careerPage == 2 ? "X / SQUARE hire   O back" :
                 careerPage == 3 ? (careerFromRnd ? "X build   SQUARE research   O walk the HQ" : "X build   SQUARE research   O back") : careerPage == 4 ? "X build   O back" :
                 (careerPage == 0 && sel == 0 ? "LEFT/RIGHT race length   X race   O back" : "UP/DOWN choose   X select   O back"), DIM, 0.68f);
}

// ------------------------------------------------------------------ settings > controls > car realism
void Game::screenRealism(Panel& P) {
    Realism& R = cfg.real;
    header(P, mechPage ? "MECHANICAL PROBLEMS" : "CAR REALISM");
    P.fill(14, 40, 452, 196, RGBA(0, 0, 0, 120));
    char v[12][56]; const char* tips[12] = {};
    int n;
    auto yn = [&](bool b, bool forced) { return forced ? "On (full)" : (b ? "On" : "Off"); };
    if (!mechPage) {
        bool f = R.full;
        snprintf(v[0], 56, "Full authentic experience"); tips[0] = "Everything on, damage at least 100 %";
        snprintf(v[1], 56, "Apply on opponents"); tips[1] = "The AI cars overheat, break down and blow tyres too";
        snprintf(v[2], 56, "Tyre temperature and wear"); tips[2] = "Off: the tyres never wear and are always warm";
        snprintf(v[3], 56, "Brake temperature"); tips[3] = "Cold brakes bite less; overheated ones fade (LMGT3 steel discs earlier)";
        snprintf(v[4], 56, "Engine cooling and damage"); tips[4] = "Sitting in another car's tow heats the engine";
        snprintf(v[5], 56, "Slipstreaming"); tips[5] = "Less drag right behind another car";
        snprintf(v[6], 56, "Blow tyre when worn"); tips[6] = "A worn-out tyre can burst";
        snprintf(v[7], 56, "Ground contact"); tips[7] = "Kerbs and gravel knock the floor and suspension";
        snprintf(v[8], 56, "Consume fuel"); tips[8] = "Off: the tank never runs down";
        snprintf(v[9], 56, "Damage sensitivity"); tips[9] = "How much a hit hurts";
        snprintf(v[10], 56, "Mechanical problems..."); tips[10] = "Which failures can happen (Hypercar hybrids a little more often)";
        snprintf(v[11], 56, "Back");
        n = 12;
        const char* val[12] = {R.full ? "On" : "Off", yn(R.opponents, f), yn(R.tyres, f), yn(R.brakes, f), yn(R.cooling, f),
                               yn(R.slipstream, f), yn(R.blowTyre, f), yn(R.ground, f), yn(R.fuel, f), nullptr, nullptr, nullptr};
        char dmg[16]; snprintf(dmg, sizeof dmg, "%d %%", (int)(R.damageK() * 100 + 0.5f)); val[9] = dmg;
        for (int i = 0; i < n; i++) {
            float y = 46 + i * 15.6f + (i >= 10 ? 4 : 0);
            bool on = i == sel;
            if (on) P.fill(20, y - 2, 440, 15, RGBA(255, 150, 40, 230));
            bool dim = f && i >= 1 && i <= 8;
            P.text(28, y, v[i], on ? INK : (dim ? DIM : WHITE), 0.76f);
            if (val[i]) { char b[24]; snprintf(b, sizeof b, "< %s >", val[i]); P.textR(452, y, b, on ? INK : (dim ? DIM : GOLD), 0.76f); }
        }
    } else {
        for (int k = 0; k < MF_COUNT; k++) snprintf(v[k], 56, "%s", MECH_NAME[k]);
        snprintf(v[MF_COUNT], 56, "Back");
        tips[MF_TURBO] = "Turbo engines only (most Hypercars and many LMGT3s)";
        tips[MF_PUNCTURE] = "A flat tyre: box for a new set";
        tips[MF_LEAK] = "The engine overheats until it lets go";
        tips[MF_THROTTLE] = "The throttle cuts out, or the brakes go soft";
        n = MF_COUNT + 1;
        for (int i = 0; i < n; i++) {
            float y = 50 + i * 17.5f + (i == MF_COUNT ? 6 : 0);
            bool on = i == sel;
            if (on) P.fill(20, y - 2, 440, 16, RGBA(255, 150, 40, 230));
            P.text(28, y, v[i], on ? INK : (R.full && i < MF_COUNT ? DIM : WHITE), 0.78f);
            if (i < MF_COUNT) P.textR(452, y, R.mechOn(i) ? (R.full ? "< On (full) >" : "< On >") : "< Off >", on ? INK : (R.full ? DIM : GOLD), 0.78f);
        }
    }
    if (sel >= 0 && sel < n && tips[sel]) P.textC(240, 240, tips[sel], DIM, 0.64f);
    P.textC(240, 255, "LEFT/RIGHT or X change     O back", DIM, 0.72f);
}

// ------------------------------------------------------------------ team headquarters
// The headquarters lobby, kept clean: white wallpaper and a pale stone floor, a glass desk with a
// model of each era's car, one flush screen per job on the far wall and the circuit through a full-height
// window. Left / right walks along the desk, X picks the era (then the main menu). Built once, drawn
// relative to the camera like the garage.
namespace {
std::vector<WorldVertex> hq;
bool hqBuilt = false;
const float HQ_CAR_X[ERA_COUNT] = {-0.6f, 0.6f};
const float HQ_DESK_Y = 0.95f, HQ_TOP = 0.76f, HQ_PLINTH = 0.055f, HQ_SCALE = 0.12f;
// the trackside headquarters: half its width and depth, its height (the pit wall of monitors is on +y)
const float HQ_W = 8.0f, HQ_D = 6.5f, HQ_H = 3.9f;
const char* HQ_LINE1[ERA_COUNT] = {"Hypercar: LMH and LMDh prototypes, ~500 kW hybrids",
                                    "LMGT3: production-based GT racers, ~400 kW"};
const char* HQ_LINE2[ERA_COUNT] = {"Fighting for the overall win; lapping the GTs all race",
                                    "Heavier and slower: watch your mirrors for the Hypercars"};

void hqQuad(const V3& a, const V3& b, const V3& c, const V3& d, u32 ca, u32 cb) {
    WorldVertex A{0, 0, ca, a.x, a.y, a.z}, B{0, 0, ca, b.x, b.y, b.z}, C{0, 0, cb, c.x, c.y, c.z}, D{0, 0, cb, d.x, d.y, d.z};
    hq.push_back(A); hq.push_back(B); hq.push_back(C); hq.push_back(A); hq.push_back(C); hq.push_back(D);
}
void hqBox(const V3& lo, const V3& hi, u32 col) {
    V3 a(lo.x, lo.y, lo.z), b(hi.x, lo.y, lo.z), c(hi.x, hi.y, lo.z), d(lo.x, hi.y, lo.z);
    V3 e(lo.x, lo.y, hi.z), f(hi.x, lo.y, hi.z), g(hi.x, hi.y, hi.z), h(lo.x, hi.y, hi.z);
    hqQuad(e, f, g, h, col, col);
    hqQuad(a, b, f, e, shade(col, 0.8f), shade(col, 0.8f)); hqQuad(d, c, g, h, shade(col, 0.7f), shade(col, 0.7f));
    hqQuad(a, d, h, e, shade(col, 0.62f), shade(col, 0.62f)); hqQuad(b, c, g, f, shade(col, 0.9f), shade(col, 0.9f));
}

// a white piece of furniture: the same box with only a hint of shading, so it stays white in the room
void hqWhiteBox(const V3& lo, const V3& hi, u32 col) {
    V3 a(lo.x, lo.y, lo.z), b(hi.x, lo.y, lo.z), c(hi.x, hi.y, lo.z), d(lo.x, hi.y, lo.z);
    V3 e(lo.x, lo.y, hi.z), f(hi.x, lo.y, hi.z), g(hi.x, hi.y, hi.z), h(lo.x, hi.y, hi.z);
    hqQuad(e, f, g, h, col, col);
    hqQuad(a, b, f, e, shade(col, 0.97f), shade(col, 0.97f)); hqQuad(d, c, g, h, shade(col, 0.99f), shade(col, 0.99f));
    hqQuad(a, d, h, e, shade(col, 0.95f), shade(col, 0.95f)); hqQuad(b, c, g, f, shade(col, 0.99f), shade(col, 0.99f));
}

void buildHQ() {
    hqBuilt = true;
    hq.clear();
    const float W = HQ_W, D = HQ_D, H = HQ_H;
    // ---- a clean, sterile headquarters: white wallpaper, pale porcelain floor, nothing hung on the walls
    const u32 tileA = RGBA(232, 234, 236), joint = RGBA(203, 207, 212);
    const u32 wall = RGBA(250, 251, 252), seam = RGBA(232, 235, 239), reveal = RGBA(199, 203, 208);
    const u32 lacquer = RGBA(243, 245, 247), glassTop = RGBA(223, 231, 236), steel = RGBA(152, 158, 166);
    // the floor: 1 m porcelain tiles with hairline joints -- no rug (the stairs down are gone: one whole floor)
    hqQuad(V3(-W, -D, 0), V3(W, -D, 0), V3(W, D, 0), V3(-W, D, 0), tileA, tileA);
    for (int ix = 1; ix < 16; ix++) {                       // (one pale stone floor with hairline joints)
        float x = -W + ix * 1.0f;
        hqQuad(V3(x - 0.004f, -D, 0.001f), V3(x + 0.004f, -D, 0.001f), V3(x + 0.004f, D, 0.001f), V3(x - 0.004f, D, 0.001f), joint, joint);
    }
    for (int iy = 1; iy < 13; iy++) {
        float y = -D + iy * 1.0f;
        hqQuad(V3(-W, y - 0.004f, 0.001f), V3(W, y - 0.004f, 0.001f), V3(W, y + 0.004f, 0.001f), V3(-W, y + 0.004f, 0.001f), joint, joint);
    }
    // soft shadows so the white room still reads as a room (under the desk, the bench and the plinth)
    hqQuad(V3(-1.90f, -0.24f, 0.004f), V3(1.90f, -0.24f, 0.004f), V3(1.90f, 1.40f, 0.004f), V3(-1.90f, 1.40f, 0.004f), RGBA(226, 229, 233), RGBA(222, 225, 229));
    hqQuad(V3(-7.34f, -2.84f, 0.004f), V3(-6.58f, -2.84f, 0.004f), V3(-6.58f, 1.84f, 0.004f), V3(-7.34f, 1.84f, 0.004f), RGBA(228, 231, 235), RGBA(225, 228, 232));
    hqQuad(V3(4.02f, 2.97f, 0.004f), V3(5.98f, 2.97f, 0.004f), V3(5.98f, 4.13f, 0.004f), V3(4.02f, 4.13f, 0.004f), RGBA(227, 230, 234), RGBA(224, 227, 231));
    // the walls: white wallpaper with a fine vertical seam every 0.9 m, a shadow gap at the floor and the top
    hqQuad(V3(-W, D, 0.03f), V3(W, D, 0.03f), V3(W, D, H - 0.05f), V3(-W, D, H - 0.05f), wall, wall);
    hqQuad(V3(W, -D, 0.03f), V3(W, D, 0.03f), V3(W, D, H - 0.05f), V3(W, -D, H - 0.05f), shade(wall, 0.97f), shade(wall, 0.97f));
    hqQuad(V3(-W, -D, 0.03f), V3(W, -D, 0.03f), V3(W, -D, H - 0.05f), V3(-W, -D, H - 0.05f), shade(wall, 0.9f), shade(wall, 0.9f));
    for (float x = -W + 0.9f; x < W - 0.05f; x += 0.9f) {          // the wallpaper's seams
        hqQuad(V3(x, D - 0.002f, 0.03f), V3(x + 0.026f, D - 0.002f, 0.03f), V3(x + 0.026f, D - 0.002f, H - 0.05f), V3(x, D - 0.002f, H - 0.05f), seam, seam);
        hqQuad(V3(x, -D + 0.002f, 0.03f), V3(x + 0.026f, -D + 0.002f, 0.03f), V3(x + 0.026f, -D + 0.002f, H - 0.05f), V3(x, -D + 0.002f, H - 0.05f), shade(seam, 0.94f), shade(seam, 0.94f));
    }
    for (float y = -D + 0.9f; y < D - 0.05f; y += 0.9f)
        hqQuad(V3(W - 0.002f, y, 0.03f), V3(W - 0.002f, y + 0.026f, 0.03f), V3(W - 0.002f, y + 0.026f, H - 0.05f), V3(W - 0.002f, y, H - 0.05f), seam, seam);
    // the shadow gaps: a thin line where the walls meet the floor and the ceiling (no skirting, no boards)
    hqQuad(V3(-W, D - 0.004f, 0), V3(W, D - 0.004f, 0), V3(W, D - 0.004f, 0.035f), V3(-W, D - 0.004f, 0.035f), reveal, reveal);
    hqQuad(V3(W - 0.004f, -D, 0), V3(W - 0.004f, D, 0), V3(W - 0.004f, D, 0.035f), V3(W - 0.004f, -D, 0.035f), reveal, reveal);
    hqQuad(V3(-W, -D + 0.004f, 0), V3(W, -D + 0.004f, 0), V3(W, -D + 0.004f, 0.035f), V3(-W, -D + 0.004f, 0.035f), reveal, reveal);
    hqQuad(V3(-W, D - 0.004f, H - 0.05f), V3(W, D - 0.004f, H - 0.05f), V3(W, D - 0.004f, H - 0.012f), V3(-W, D - 0.004f, H - 0.012f), reveal, reveal);
    hqQuad(V3(W - 0.004f, -D, H - 0.05f), V3(W - 0.004f, D, H - 0.05f), V3(W - 0.004f, D, H - 0.012f), V3(W - 0.004f, -D, H - 0.012f), reveal, reveal);
    hqQuad(V3(-W, -D + 0.004f, H - 0.05f), V3(W, -D + 0.004f, H - 0.05f), V3(W, -D + 0.004f, H - 0.012f), V3(-W, -D + 0.004f, H - 0.012f), reveal, reveal);
    // the left wall: floor-to-ceiling glazing on the circuit, slim dark frames
    const float wy0 = -5.9f, wy1 = 5.9f, wz0 = 0.55f, wz1 = 3.55f;
    hqQuad(V3(-W, -D, 0.03f), V3(-W, wy0, 0.03f), V3(-W, wy0, H - 0.05f), V3(-W, -D, H - 0.05f), shade(wall, 0.92f), shade(wall, 0.9f));
    hqQuad(V3(-W, wy1, 0.03f), V3(-W, D, 0.03f), V3(-W, D, H - 0.05f), V3(-W, wy1, H - 0.05f), shade(wall, 0.92f), shade(wall, 0.9f));
    hqQuad(V3(-W, wy0, 0.03f), V3(-W, wy1, 0.03f), V3(-W, wy1, wz0), V3(-W, wy0, wz0), shade(wall, 0.97f), shade(wall, 0.97f));
    hqBox(V3(-W, wy0, wz0 - 0.03f), V3(-W + 0.07f, wy1, wz0 + 0.005f), RGBA(240, 242, 245));   // the sill
    hqQuad(V3(-W, wy0, wz1), V3(-W, wy1, wz1), V3(-W, wy1, H - 0.05f), V3(-W, wy0, H - 0.05f), shade(wall, 0.95f), shade(wall, 0.93f));
    for (float y = wy0; y <= wy1 + 0.01f; y += (wy1 - wy0) / 4)
        hqBox(V3(-W - 0.02f, y - 0.022f, wz0), V3(-W + 0.015f, y + 0.022f, wz1), RGBA(44, 48, 54));
    hqBox(V3(-W - 0.02f, wy0, wz0 - 0.02f), V3(-W + 0.015f, wy1, wz0 + 0.012f), RGBA(50, 54, 60));
    hqBox(V3(-W - 0.02f, wy0, wz1 - 0.012f), V3(-W + 0.015f, wy1, wz1 + 0.02f), RGBA(44, 48, 54));
    hqBox(V3(-W - 0.02f, wy0, 2.55f), V3(-W + 0.015f, wy1, 2.59f), RGBA(44, 48, 54));
    // outside: the circuit seen through the glass -- the pit wall just below the window, the grass and
    // the track behind it, the tree line across the way, a start gantry and the evening sky
    hqQuad(V3(-80, -90, -3), V3(-80, 90, -3), V3(-80, 90, 60), V3(-80, -90, 60), RGBA(214, 228, 240), RGBA(120, 160, 206));   // the sky
    hqQuad(V3(-72, -70, -0.22f), V3(-W, -70, -0.22f), V3(-W, 70, -0.22f), V3(-72, 70, -0.22f), RGBA(102, 144, 82), RGBA(114, 156, 90));   // the infield
    hqQuad(V3(-30, -70, -0.20f), V3(-8.05f, -70, -0.20f), V3(-8.05f, 70, -0.20f), V3(-30, 70, -0.20f), RGBA(122, 126, 132), RGBA(134, 138, 144));   // the pit lane
    hqQuad(V3(-15.0f, -70, -0.19f), V3(-14.7f, -70, -0.19f), V3(-14.7f, 70, -0.19f), V3(-15.0f, 70, -0.19f), RGBA(238, 238, 233), RGBA(238, 238, 233));
    // the pit wall outside: a clean white wall with one thin orange line (no team boards)
    hqBox(V3(-18.2f, -70, -0.2f), V3(-17.9f, 70, 0.58f), RGBA(228, 231, 235));
    for (int i = 0; i < 12; i++) {   // the garages behind it: soft grey doors, so the lane has depth
        float y0 = -58 + i * 11.0f;
        hqQuad(V3(-17.89f, y0 + 1.0f, -0.18f), V3(-17.89f, y0 + 8.5f, -0.18f), V3(-17.89f, y0 + 8.5f, 0.42f), V3(-17.89f, y0 + 1.0f, 0.42f), RGBA(214, 218, 223), RGBA(218, 222, 227));
    }
    hqQuad(V3(-17.88f, -70, 0.50f), V3(-17.88f, 70, 0.50f), V3(-17.88f, 70, 0.56f), V3(-17.88f, -70, 0.56f), RGBA(255, 150, 40), RGBA(255, 150, 40));
    hqQuad(V3(-72, -70, -0.21f), V3(-34, -70, -0.21f), V3(-34, 70, -0.21f), V3(-72, 70, -0.21f), RGBA(108, 150, 86), RGBA(100, 142, 80));
    hqQuad(V3(-58, -70, -0.19f), V3(-42, -70, -0.19f), V3(-42, 70, -0.19f), V3(-58, 70, -0.19f), RGBA(104, 106, 112), RGBA(116, 118, 124));
    hqQuad(V3(-52.0f, -70, -0.18f), V3(-48.0f, -70, -0.18f), V3(-48.0f, 70, -0.18f), V3(-52.0f, 70, -0.18f), RGBA(206, 206, 200), RGBA(210, 210, 204));
    hqBox(V3(-78, -70, -0.2f), V3(-72, 70, 3.6f), RGBA(74, 104, 70));
    for (int i = 0; i < 9; i++) {
        float y = -62 + i * 15.0f;
        hqBox(V3(-77, y, -0.2f), V3(-72.5f, y + 6.0f, 4.6f + (i % 3) * 1.2f), (i % 2) ? RGBA(96, 128, 88) : RGBA(82, 114, 78));
    }
    hqBox(V3(-53, -3.0f, 0), V3(-52.6f, -2.6f, 13.0f), RGBA(150, 154, 162));
    hqBox(V3(-53, 2.6f, 0), V3(-52.6f, 3.0f, 13.0f), RGBA(150, 154, 162));
    hqBox(V3(-53.2f, -3.0f, 12.2f), V3(-52.4f, 3.0f, 13.2f), RGBA(70, 74, 82));
    hqQuad(V3(-53.3f, -2.6f, 12.35f), V3(-53.3f, 2.6f, 12.35f), V3(-53.3f, 2.6f, 13.05f), V3(-53.3f, -2.6f, 13.05f), RGBA(255, 150, 40), RGBA(255, 150, 40));
    hqQuad(V3(-52.95f, -3.0f, 12.9f), V3(-52.95f, 3.0f, 12.9f), V3(-52.95f, 3.0f, 13.1f), V3(-52.95f, -3.0f, 13.1f), RGBA(246, 246, 242), RGBA(246, 246, 242));
    // the ceiling: a white slab with four recessed linear lights
    hqQuad(V3(-W, -D, H), V3(W, -D, H), V3(W, D, H), V3(-W, D, H), RGBA(242, 244, 246), RGBA(242, 244, 246));
    for (int i = 0; i < 4; i++) {
        float x = -4.8f + i * 3.2f;
        hqQuad(V3(x - 0.11f, -5.4f, H - 0.010f), V3(x + 0.11f, -5.4f, H - 0.010f), V3(x + 0.11f, 5.4f, H - 0.010f), V3(x - 0.11f, 5.4f, H - 0.010f), RGBA(228, 231, 235), RGBA(228, 231, 235));
        hqQuad(V3(x - 0.072f, -5.3f, H - 0.006f), V3(x + 0.072f, -5.3f, H - 0.006f), V3(x + 0.072f, 5.3f, H - 0.006f), V3(x - 0.072f, 5.3f, H - 0.006f), RGBA(255, 255, 252), RGBA(255, 255, 252));
    }
    // ---- the spawn lobby: the team computer stands in the middle of the room (the desk, the monitor,
    // the keyboard, the chair), and the props are
    // the things a clean team lobby has: a bench on the window, two planters, today's car on a plinth and
    // a coffee counter. Nothing else hangs on the walls.
    const float DESK_Y0 = -0.04f, DESK_Y1 = 1.20f, DESK_Z = 0.74f;
    // the desk: a white lacquer slab on two slim end panels, a glass top inset, a steel cable tray below
    hqWhiteBox(V3(-1.62f, DESK_Y0, DESK_Z - 0.05f), V3(1.62f, DESK_Y1, DESK_Z - 0.006f), lacquer);
    hqQuad(V3(-1.58f, DESK_Y0 + 0.04f, DESK_Z + 0.001f), V3(1.58f, DESK_Y0 + 0.04f, DESK_Z + 0.001f),
           V3(1.58f, DESK_Y1 - 0.04f, DESK_Z + 0.001f), V3(-1.58f, DESK_Y1 - 0.04f, DESK_Z + 0.001f), glassTop, glassTop);
    hqWhiteBox(V3(-1.60f, DESK_Y0 + 0.06f, 0), V3(-1.54f, DESK_Y1 - 0.06f, DESK_Z - 0.05f), lacquer);
    hqWhiteBox(V3(1.54f, DESK_Y0 + 0.06f, 0), V3(1.60f, DESK_Y1 - 0.06f, DESK_Z - 0.05f), lacquer);
    hqBox(V3(-1.46f, 0.34f, DESK_Z - 0.13f), V3(1.46f, 0.40f, DESK_Z - 0.05f), steel);
    // the computer: a slim dark monitor on its foot, the keyboard and the mouse on the glass
    hqWhiteBox(V3(-0.18f, 0.50f, DESK_Z), V3(0.18f, 0.78f, DESK_Z + 0.02f), RGBA(224, 228, 233));
    hqBox(V3(-0.05f, 0.60f, DESK_Z + 0.02f), V3(0.05f, 0.66f, DESK_Z + 0.26f), RGBA(56, 60, 68));
    hqBox(V3(-0.62f, 0.55f, DESK_Z + 0.24f), V3(0.62f, 0.61f, DESK_Z + 0.68f), RGBA(30, 33, 39));
    hqQuad(V3(-0.58f, 0.549f, DESK_Z + 0.28f), V3(0.58f, 0.549f, DESK_Z + 0.28f),
           V3(0.58f, 0.549f, DESK_Z + 0.64f), V3(-0.58f, 0.549f, DESK_Z + 0.64f), RGBA(11, 14, 20), RGBA(15, 18, 25));
    hqBox(V3(-0.30f, 0.14f, DESK_Z + 0.001f), V3(0.30f, 0.42f, DESK_Z + 0.012f), RGBA(38, 41, 47));
    hqBox(V3(0.42f, 0.22f, DESK_Z + 0.001f), V3(0.54f, 0.34f, DESK_Z + 0.020f), RGBA(52, 56, 62));
    // the chair behind it: a white shell on a slim steel column
    hqWhiteBox(V3(-0.30f, 1.54f, 0.42f), V3(0.30f, 1.98f, 0.48f), RGBA(243, 245, 247));
    hqBox(V3(-0.03f, 1.92f, 0.10f), V3(0.03f, 1.98f, 0.48f), steel);
    hqWhiteBox(V3(-0.28f, 1.90f, 0.48f), V3(0.28f, 1.98f, 0.98f), RGBA(246, 248, 250));
    hqBox(V3(-0.03f, 1.74f, 0.10f), V3(0.03f, 1.80f, 0.42f), steel);
    hqBox(V3(-0.26f, 1.66f, 0), V3(0.26f, 1.72f, 0.10f), RGBA(132, 138, 146));
    // ---- the bench along the window, white and slim, and the two planters that flank it
    hqWhiteBox(V3(-7.30f, -2.60f, 0.40f), V3(-6.62f, 1.60f, 0.46f), RGBA(246, 248, 250));
    for (float y = -2.35f; y < 1.50f; y += 1.85f) hqBox(V3(-7.20f, y - 0.05f, 0), V3(-6.72f, y + 0.05f, 0.40f), RGBA(206, 210, 215));
    auto planter = [&](float x, float y) {
        hqWhiteBox(V3(x - 0.27f, y - 0.27f, 0), V3(x + 0.27f, y + 0.27f, 0.52f), RGBA(244, 246, 248));
        hqQuad(V3(x - 0.23f, y - 0.23f, 0.521f), V3(x + 0.23f, y - 0.23f, 0.521f), V3(x + 0.23f, y + 0.23f, 0.521f), V3(x - 0.23f, y + 0.23f, 0.521f), RGBA(120, 118, 112), RGBA(126, 124, 118));
        for (int b2 = 0; b2 < 5; b2++) {          // (a sculptural grass: thin blades, not a bush)
            float ox = (b2 - 2) * 0.075f, oy = ((b2 * 7) % 5 - 2) * 0.055f, hh = 1.02f + (b2 % 3) * 0.16f;
            hqBox(V3(x + ox - 0.010f, y + oy - 0.010f, 0.52f), V3(x + ox + 0.010f, y + oy + 0.010f, hh), RGBA(96, 124, 92));
        }
    };
    planter(-6.86f, -3.20f); planter(-6.86f, 2.18f);
    // ---- today's car on a low white plinth, a hairline of light under it
    hqWhiteBox(V3(4.10f, 3.05f, 0.02f), V3(5.90f, 4.05f, 0.52f), RGBA(238, 241, 245));
    hqQuad(V3(4.12f, 3.05f, 0.021f), V3(5.88f, 3.05f, 0.021f), V3(5.88f, 3.05f, 0.034f), V3(4.12f, 3.05f, 0.034f), RGBA(255, 255, 250), RGBA(255, 255, 250));
    hqQuad(V3(4.02f, 2.97f, 0.004f), V3(5.98f, 2.97f, 0.004f), V3(5.98f, 4.13f, 0.004f), V3(4.02f, 4.13f, 0.004f), RGBA(224, 228, 232), RGBA(222, 226, 230));
    // ---- the coffee counter on the far wall: a white top, a black work surface, the machine and three cups
    hqWhiteBox(V3(-5.30f, 5.92f, 0), V3(-3.20f, 6.44f, 0.90f), lacquer);
    hqBox(V3(-5.32f, 5.90f, 0.90f), V3(-3.18f, 6.46f, 0.93f), RGBA(24, 27, 32));
    hqBox(V3(-4.62f, 6.10f, 0.93f), V3(-4.06f, 6.38f, 1.30f), RGBA(58, 62, 70));
    hqBox(V3(-4.48f, 6.11f, 1.14f), V3(-4.22f, 6.13f, 1.26f), RGBA(178, 184, 192));
    for (int c = 0; c < 3; c++) hqBox(V3(-3.96f + c * 0.10f, 6.10f, 0.93f), V3(-3.90f + c * 0.10f, 6.16f, 1.03f), RGBA(250, 251, 252));
    // a slim clock on the far wall: the only thing hung up
    hqBox(V3(1.86f, D - 0.05f, 2.62f), V3(2.46f, D - 0.02f, 3.22f), RGBA(238, 240, 244));
    hqQuad(V3(1.92f, D - 0.06f, 2.68f), V3(2.40f, D - 0.06f, 2.68f), V3(2.40f, D - 0.06f, 3.16f), V3(1.92f, D - 0.06f, 3.16f), RGBA(250, 251, 252), RGBA(250, 251, 252));
    hqBox(V3(2.14f, D - 0.075f, 2.92f), V3(2.17f, D - 0.065f, 3.10f), RGBA(70, 76, 84));
    hqBox(V3(2.13f, D - 0.075f, 2.90f), V3(2.30f, D - 0.065f, 2.93f), RGBA(70, 76, 84));
    // the way out to the garage: a flush white door with a slim steel handle and a green exit light
    hqQuad(V3(-1.05f, -D + 0.012f, 0.05f), V3(1.05f, -D + 0.012f, 0.05f), V3(1.05f, -D + 0.012f, 2.38f), V3(-1.05f, -D + 0.012f, 2.38f), RGBA(240, 242, 245), RGBA(244, 246, 248));
    hqQuad(V3(-1.05f, -D + 0.014f, 0.05f), V3(-1.03f, -D + 0.014f, 0.05f), V3(-1.03f, -D + 0.014f, 2.38f), V3(-1.05f, -D + 0.014f, 2.38f), RGBA(198, 202, 207), RGBA(198, 202, 207));
    hqQuad(V3(1.03f, -D + 0.014f, 0.05f), V3(1.05f, -D + 0.014f, 0.05f), V3(1.05f, -D + 0.014f, 2.38f), V3(1.03f, -D + 0.014f, 2.38f), RGBA(198, 202, 207), RGBA(198, 202, 207));
    hqQuad(V3(-1.05f, -D + 0.014f, 2.36f), V3(1.05f, -D + 0.014f, 2.36f), V3(1.05f, -D + 0.014f, 2.38f), V3(-1.05f, -D + 0.014f, 2.38f), RGBA(198, 202, 207), RGBA(198, 202, 207));
    hqBox(V3(0.78f, -D + 0.006f, 0.95f), V3(0.82f, -D + 0.03f, 1.30f), RGBA(120, 126, 134));
    hqBox(V3(-0.07f, -D + 0.010f, 2.40f), V3(0.07f, -D + 0.018f, 2.44f), RGBA(90, 200, 130));   // the exit light
    hqQuad(V3(-1.10f, -D + 0.008f, 0.02f), V3(-1.05f, -D + 0.008f, 0.02f), V3(-1.05f, -D + 0.008f, 2.42f), V3(-1.10f, -D + 0.008f, 2.42f), RGBA(212, 216, 221), RGBA(212, 216, 221));   // the reveal
    hqQuad(V3(1.05f, -D + 0.008f, 0.02f), V3(1.10f, -D + 0.008f, 0.02f), V3(1.10f, -D + 0.008f, 2.42f), V3(1.05f, -D + 0.008f, 2.42f), RGBA(212, 216, 221), RGBA(212, 216, 221));
    hqQuad(V3(-1.10f, -D + 0.008f, 2.38f), V3(1.10f, -D + 0.008f, 2.38f), V3(1.10f, -D + 0.008f, 2.42f), V3(-1.10f, -D + 0.008f, 2.42f), RGBA(212, 216, 221), RGBA(212, 216, 221));
    hqQuad(V3(-1.05f, -D + 0.008f, 0.02f), V3(1.05f, -D + 0.008f, 0.02f), V3(1.05f, -D + 0.008f, 0.05f), V3(-1.05f, -D + 0.008f, 0.05f), RGBA(198, 202, 207), RGBA(198, 202, 207));
}
}   // namespace

// the principal at headquarters: his welcome as you walk in, then a word for the class looked at (the
// monitors and the pick get theirs where they are used: walk.cpp, the SCR_HQ pick). Each visit says its
// welcome once; the class line waits for the welcome to finish.
void Game::hqVoice() {
    if (screen != SCR_HQ) return;      // (the welcome belongs to the visit: walkHQLayout clears it, not every screen change)
    if (!hqSpoke) {
        hqSpoke = true;
        hqVoiceClass = hqSel;             // (the class he speaks of next is the one already on screen)
        principal("hq_welcome");
        return;
    }
    if (hqSel != hqVoiceClass) {
        if (sound::voiceBusy()) return;   // (let the welcome finish first)
        hqVoiceClass = hqSel;
        principal(hqSel == ERA_HYPER ? "hq_hyper" : "hq_gt3");
    }
}

void Game::chooseEra(int e) {
    era = e; hqChosen = true;
    if (set.car < 0 || set.car >= CAR_PICK || CARS[set.car].era != e) set.car = eraFirstCar(e) + ((set.car >= 0 ? set.car : 0) % TEAMS_PER_ERA);
    bool inCal = false;
    for (int k = 0; k < ERA_ROUNDS; k++) if (eraTrack(e, k) == set.track) inCal = true;
    if (!inCal) set.track = eraTrack(e, 0);
}

void Game::drawHQ(float dt) {
    if (!hqBuilt) buildHQ();
    // the spawn lobby: the camera stands in front of the team computer (on foot the walker's own eyes)
    V3 eye(sinf(t * 0.4f) * 0.02f, -1.90f, 1.40f + sinf(t * 0.31f) * 0.008f);
    V3 target(0.0f, 0.56f, 1.24f);
    V3 fwd = norm(target - eye);
    float fov = 42;
    if (walkMenus) walkMenuCamera(eye, fwd, fov);      // [walk] the lobby on foot
    gfx::beginFrame(RGBA(228, 231, 234));   // (the white room: a light clear colour behind it)
    M4 proj = M4::perspective(fov, (float)SCREEN_W / SCREEN_H, 0.05f, 120.0f), view = M4::lookDir(V3(0, 0, 0), fwd, Z);
    gfx::setProjection(proj); gfx::setView(view);
    clip::setMatrices(proj, view);
    gfx::setFog(false, 0, 1, 0);
    gfx::setDepthTest(true); gfx::setDepthWrite(true); gfx::setBlend(false);
    gfx::bindTexture(nullptr);
    clip::drawWorld(hq.data(), (int)hq.size(), M4::translate(V3(0, 0, 0) - eye));
    R.camRight = norm(cross(fwd, Z)); R.camUp = cross(R.camRight, fwd);
    // the car on the plinth in the corner: the player's class car, turning slowly (one model, not four)
    {
        int idx = set.car >= 0 && set.car < CAR_PICK && CARS[set.car].era == era % ERA_COUNT ? set.car : eraFirstCar(era % ERA_COUNT);
        M4 place = M4::translate(V3(5.00f, 3.55f, 0.53f) - eye) * M4::rotZ(-0.7f + t * 0.25f) * M4::scale(0.30f, 0.30f, 0.30f);
        R.drawCarModel(idx, place, true);
    }
    // the computer's monitor without the walker: the class it is showing (the menus outside [walk])
    if (!walkMenus) {
        M4 mon = M4::translate(V3(0.0f, 0.548f, 1.20f) - eye) * M4::basis(V3(1, 0, 0), V3(0, 0, 1), V3(0, -1, 0), V3(0, 0, 0));
        R.text3D(mon * M4::translate(V3(0, 0.055f, 0.006f)), ERA_SHORT[hqSel], 0.130f, RGBA(250, 250, 248), true);
        R.text3D(mon * M4::translate(V3(0, -0.062f, 0.006f)), TRACKS[set.track % TRACK_COUNT].name, 0.040f, RGBA(190, 194, 200), true);
        R.text3D(mon * M4::translate(V3(0, -0.132f, 0.006f)), "X  OPEN", 0.040f, RGBA(255, 150, 40), true);
    }
    // [walk] the screens' words and the stations (not when the room is only the backdrop for Settings)
    if (walkMenus && screen == SCR_HQ) drawWalkHQ(eye, fwd);

    // from the computer: the real Settings screens over the room (settings live in one place)
    if (screen != SCR_HQ) {
        drawOptionsFlat();
        // the computer's line over the category list, as on foot (the pages have their own bottom bars)
        if (noteT > 0 && optCat < 0) {
            gfx::setDepthTest(false); gfx::setBlend(true);
            float w = R.font.width(note, 0.8f) + 20;
            gfx::drawFill2D(SCREEN_W / 2 - w / 2, SCREEN_H - 38, w, 16, RGBA(8, 10, 14, 190));
            R.font.drawCentre(SCREEN_W / 2, SCREEN_H - 34, note, GOLD, 0.8f);
            gfx::setBlend(false); gfx::setDepthTest(true);
        }
        if (cfg.showFps) drawFps();
        finishFrame();
        return;
    }
    // the words: what the era is, how to pick it
    gfx::setDepthTest(false); gfx::setBlend(true);
    Panel P; P.R = &R; P.flat = true;
    P.fill(0, 0, SCREEN_W, 26, RGBA(0, 0, 0, 160));
    P.fill(0, 26, SCREEN_W, 2, ACC);
    P.text(10, 5, "TEAM HEADQUARTERS", WHITE, 1.0f);
    // (on foot the computer's monitor has the class: no class banner over it, just the slim bar)
    if (!walkMenus) {
        P.textR(SCREEN_W - 10, 7, "choose your class", DIM, 0.75f);
        P.fill(0, SCREEN_H - 74, SCREEN_W, 74, RGBA(0, 0, 0, 170));
        char b[64]; snprintf(b, sizeof b, "%s", ERA_NAME[hqSel]);
        for (char* c = b; *c; c++) if (*c >= 'a' && *c <= 'z') *c -= 32;
        P.textC(SCREEN_W / 2, SCREEN_H - 70, b, ACC, 1.15f);
        P.textC(SCREEN_W / 2, SCREEN_H - 46, HQ_LINE1[hqSel], WHITE, 0.72f);
        P.textC(SCREEN_W / 2, SCREEN_H - 32, HQ_LINE2[hqSel], DIM, 0.72f);
    } else {
        P.textR(SCREEN_W - 10, 7, hqMenu ? "team computer" : "team headquarters", DIM, 0.75f);
    }
    P.text(10, SCREEN_H - 16, walkMenus ? (hqMenu ? "UP/DOWN  class or settings     X  choose     O  close"
                                               : (walker.nearSt >= 0 ? "X  use it     L  run     right stick  look" : "Walk up to the computer: pick the class there     L  run     right stick  look"))
                                        : "LEFT / RIGHT  class     X  choose     O  main menu", DIM, 0.64f);   // [walk]
    if (!walkMenus) for (int e = 0; e < ERA_COUNT; e++) P.fill(SCREEN_W / 2 - 30 + e * 16, SCREEN_H - 82, 12, 4, e == hqSel ? ACC : RGBA(255, 255, 255, 90));
    gfx::setBlend(false); gfx::setDepthTest(true);
    nowPlayingBar();
    if (cfg.showFps) drawFps();
    finishFrame();
}

// the showroom: the car's team, model and numbers over the garage view
void Game::drawShowroomInfo() {
    const CarDef& d = CARS[showroomCar];
    gfx::setDepthTest(false); gfx::setBlend(true);
    Panel P; P.R = &R; P.flat = true;
    P.fill(0, 0, SCREEN_W, 26, RGBA(0, 0, 0, 160));
    P.fill(0, 26, SCREEN_W, 2, ACC);
    char b[96];
    snprintf(b, sizeof b, "SHOWROOM  %s", ERA_SHORT[d.era]);
    P.text(10, 5, b, WHITE, 1.0f);
    snprintf(b, sizeof b, "%d / %d", showroomCar - eraFirstCar(d.era) + 1, TEAMS_PER_ERA);
    P.textR(SCREEN_W - 10, 7, b, DIM, 0.75f);
    P.fill(8, 36, 170, 112, RGBA(0, 0, 0, 150));
    P.fill(8, 36, 4, 112, d.colour | 0xFF000000u);
    P.text(18, 40, d.team, WHITE, 1.05f);
    snprintf(b, sizeof b, "%s %s", d.make, d.model);
    P.text(18, 60, b, ACC, 0.8f);
    snprintf(b, sizeof b, "Engine  %s", d.engine);
    P.text(18, 80, b, DIM, 0.66f);
    snprintf(b, sizeof b, "Power  %.0f hp", d.powerKW * 1.341f);
    P.text(18, 95, b, DIM, 0.66f);
    snprintf(b, sizeof b, "Weight  %.0f kg with driver", d.massKg);
    P.text(18, 110, b, DIM, 0.66f);
    snprintf(b, sizeof b, "Cars  #%d  #%d", d.numbers[0], d.numbers[1]);
    P.text(18, 125, b, DIM, 0.66f);
    P.fill(0, SCREEN_H - 22, SCREEN_W, 22, RGBA(0, 0, 0, 160));
    P.text(8, SCREEN_H - 18, "LEFT/RIGHT team  L/R class  R stick turn  UP/DOWN zoom  /\\ spin  O back", DIM, 0.56f);
    gfx::setBlend(false); gfx::setDepthTest(true);
}
