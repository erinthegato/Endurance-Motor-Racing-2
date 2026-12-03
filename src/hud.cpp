// The custom HUD: each in-race HUD element's default box, drawing it through its offset and scale,
// and the editor (pause menu > Customise HUD) that moves, resizes, shows and hides the elements.
#include "game.h"
#include <cmath>
#include <cstdio>

// ------------------------------------------------------------------ the elements' boxes
// The default boxes are where each element draws today (render.cpp drawHUD, render_fx.cpp drawRaceInfo,
// drawProximity, drawTelemetry; the mirror in game.cpp). An element is drawn at
// (box.x + dx + (x - box.x) * s, box.y + dy + (y - box.y) * s): moved by dx / dy, sized s from its corner.
HudBox Renderer::hudBox(const Race& r, int id) const {
    switch (id) {
    case HUD_POSITION:  return {6, 6, 136, 40};
    case HUD_TIMING:    return {SCREEN_W - 128, 6, 122, 46};
    case HUD_CLOCK:     return {SCREEN_W - 128, 54, 50, 14};
    case HUD_SPEED:     return {SCREEN_W - 112, SCREEN_H - 66, 106, 60};      // (with the hybrid bar above it)
    case HUD_STATUS:    return {6, 52, 80, 92};
    case HUD_NOTICES:   return {6, (hudLight || !cfg.hudOn(HUD_STATUS)) ? 52.0f : 148.0f, 110, 66};
    case HUD_GAPS:      return {SCREEN_W - 128, 72, 122, 58};
    case HUD_MAP:       return {6, SCREEN_H - 86, 80, 80};
    case HUD_TELEMETRY: return {92, SCREEN_H - 60, SCREEN_W - 92 - 118, 54};
    case HUD_FLAGS:     return {SCREEN_W / 2 - 90, 50, 180, 20};
    case HUD_MESSAGES:  { float L, R; msgBand(r, L, R); return {L, 74, R - L, 15}; }
    case HUD_SPOTTER:   return {SCREEN_W / 2 - 72, cfg.hudOn(HUD_TELEMETRY) ? SCREEN_H - 74.0f : SCREEN_H - 16.0f, 144, 10};   // the bar behind
    case HUD_MIRROR:    return {SCREEN_W / 2 - 74, 2, 148, 36};
    case HUD_RIVAL:     return {SCREEN_W - 128, (hudLight || !cfg.hudOn(HUD_GAPS)) ? 72.0f : 132.0f, 122, 15};   // (under the gaps panel when it shows)
    }
    return {0, 0, 1, 1};
}

HudBox Renderer::hudScreenBox(const Race& r, int id) const {
    HudBox b = hudBox(r, id);
    const HudElem& e = cfg.hud[id];
    float s = e.pct / 100.0f;
    return {b.x + e.dx, b.y + e.dy, b.w * s, b.h * s};
}

bool Renderer::hudBegin(const Race& r, int id) {
    if (!cfg.hudOn(id)) return false;               // hidden: nothing drawn, nothing worked out
    const HudElem& e = cfg.hud[id];
    if (e.dx == 0 && e.dy == 0 && e.pct == 100) { gfx::set2DTransform(0, 0, 1); return true; }
    HudBox b = hudBox(r, id);
    float s = e.pct / 100.0f;
    gfx::set2DTransform(b.x + e.dx - b.x * s, b.y + e.dy - b.y * s, s);
    return true;
}

void Renderer::hudEnd() { gfx::set2DTransform(0, 0, 1); }

// ------------------------------------------------------------------ the editor
// Touch (the Vita's front screen; the PC's mouse): a finger on an element picks it, dragging moves it;
// two fingers pinch the picked element bigger or smaller; the toolbar's buttons. Buttons: L / R pick,
// the d-pad / left stick move, Square / X smaller / bigger, Triangle show / hide, SELECT reset, O done.
static const float BAR_X = 70, BAR_W = 340, BAR_H = 66;
enum { HB_PREV, HB_NEXT, HB_SHOW, HB_SMALLER, HB_BIGGER, HB_GRID, HB_RESET, HB_DONE, HB_COUNT };   // (HB_RESET: LAYOUTS)
// the LAYOUTS picker: Default, then the named layouts, each row with its SAVE box (not Default's)
static const char* const SLOT_ROWS[1 + Config::HUD_SLOTS] = {"Default", "Race", "Endurance", "Minimal"};
static const float PK_X = 150, PK_Y = 70, PK_W = 180, PK_ROW = 22;
static HudBox pickRow(int i) { return {PK_X + 6, PK_Y + 22 + i * PK_ROW, PK_W - 70, PK_ROW - 3}; }
static HudBox pickSave(int i) { return {PK_X + PK_W - 60, PK_Y + 22 + i * PK_ROW, 54, PK_ROW - 3}; }
static const int GRID = 8;   // grid snap step, screen units
static HudBox barButton(int b, float y) {
    switch (b) {
    case HB_PREV:    return {BAR_X + 4, y + 4, 34, 20};
    case HB_NEXT:    return {BAR_X + BAR_W - 38, y + 4, 34, 20};
    case HB_SHOW:    return {BAR_X + 4, y + 28, 68, 20};
    case HB_SMALLER: return {BAR_X + 76, y + 28, 32, 20};
    case HB_BIGGER:  return {BAR_X + 112, y + 28, 32, 20};
    case HB_GRID:    return {BAR_X + 148, y + 28, 58, 20};
    case HB_RESET:   return {BAR_X + 210, y + 28, 60, 20};
    case HB_DONE:    return {BAR_X + 274, y + 28, 62, 20};
    }
    return {0, 0, 0, 0};
}
static bool inBox(const HudBox& b, float x, float y) { return x >= b.x && x < b.x + b.w && y >= b.y && y < b.y + b.h; }
static bool overlap(const HudBox& a, const HudBox& b) { return a.x < b.x + b.w && b.x < a.x + a.w && a.y < b.y + b.h && b.y < a.y + a.h; }

float Game::hudBarY() const {
    HudBox s = R.hudScreenBox(race, hudSel);
    static const float Y[3] = {104, 172, 40};
    for (float y : Y) if (!overlap(s, HudBox{BAR_X, y, BAR_W, BAR_H})) return y;
    return Y[0];
}

void Game::hudClamp(int id) {
    HudElem& e = cfg.hud[id];
    HudBox b = R.hudBox(race, id);
    // no bigger than the screen
    int maxPct = (int)(fminf(SCREEN_W / b.w, SCREEN_H / b.h) * 100);
    if (maxPct > HUD_MAX_PCT) maxPct = HUD_MAX_PCT;
    if (e.pct > maxPct) e.pct = maxPct;
    if (e.pct < HUD_MIN_PCT) e.pct = HUD_MIN_PCT;
    float s = e.pct / 100.0f, w = b.w * s, h = b.h * s;
    float x = b.x + e.dx, y = b.y + e.dy;
    if (x + w > SCREEN_W) x = SCREEN_W - w;
    if (x < 0) x = 0;
    if (y + h > SCREEN_H) y = SCREEN_H - h;
    if (y < 0) y = 0;
    e.dx = (int)lroundf(x - b.x); e.dy = (int)lroundf(y - b.y);
}

void Game::hudSnap(int id) {
    if (!cfg.hudGrid) return;
    HudElem& e = cfg.hud[id];
    HudBox b = R.hudBox(race, id);
    float x = b.x + e.dx, y = b.y + e.dy;
    e.dx = (int)lroundf(lroundf(x / GRID) * GRID - b.x);
    e.dy = (int)lroundf(lroundf(y / GRID) * GRID - b.y);
    hudClamp(id);
}

void Game::hudEditBegin() {
    hudEdit = true; hudDrag = -2; hudPinch = false; hudMoveAcc[0] = hudMoveAcc[1] = 0;
    if (hudSel < 0 || hudSel >= HUD_COUNT) hudSel = HUD_POSITION;
}

// resize the element around a centre point (pinch, the +/- buttons), then keep it on the screen
static void hudResize(Game& g, int id, int pct, float cx, float cy) {
    HudElem& e = cfg.hud[id];
    HudBox b = g.R.hudBox(g.race, id);
    e.pct = pct < HUD_MIN_PCT ? HUD_MIN_PCT : (pct > HUD_MAX_PCT ? HUD_MAX_PCT : pct);
    float s = e.pct / 100.0f;
    e.dx = (int)lroundf(cx - b.w * s * 0.5f - b.x);
    e.dy = (int)lroundf(cy - b.h * s * 0.5f - b.y);
    g.hudClamp(id);
}

void Game::updateHudEdit(float dt, const Pad& p) {
    auto centre = [&](int id, float& cx, float& cy) { HudBox s = R.hudScreenBox(race, id); cx = s.x + s.w * 0.5f; cy = s.y + s.h * 0.5f; };
    auto toggle = [&](int id) {
        if (id == HUD_MIRROR) cfg.mirror = !cfg.mirror;
        else cfg.hud[id].on = cfg.hudOn(id) ? 0 : 1;
    };
    auto stepSize = [&](int d) { float cx, cy; centre(hudSel, cx, cy); hudResize(*this, hudSel, cfg.hud[hudSel].pct + d, cx, cy); };
    bool done = false;
    // ---- the LAYOUTS picker, while it is open: UP / DOWN pick, X puts that layout on, SQUARE saves the
    // layout as it is now into it (not Default), O closes; or a tap on a row / its SAVE box
    if (hudSlotsOpen) {
        const int N = 1 + Config::HUD_SLOTS;
        auto put = [&](int i) {
            if (i == 0) cfg.resetHud(); else cfg.loadSlot(i - 1);
            snprintf(note, sizeof note, "HUD layout: %s", SLOT_ROWS[i]); noteT = 2;
            hudSlotsOpen = false; cfg.save();
        };
        auto keep = [&](int i) {
            if (i <= 0) return;
            cfg.saveSlot(i - 1); cfg.save();
            snprintf(note, sizeof note, "This layout saved as %s", SLOT_ROWS[i]); noteT = 2;
        };
        if (pressed(p, &Pad::up)) hudSlotSel = (hudSlotSel + N - 1) % N;
        if (pressed(p, &Pad::down)) hudSlotSel = (hudSlotSel + 1) % N;
        if (pressed(p, &Pad::cross)) put(hudSlotSel);
        else if (pressed(p, &Pad::square)) keep(hudSlotSel);
        else if (pressed(p, &Pad::circle) || pressed(p, &Pad::select) || pressed(p, &Pad::start)) hudSlotsOpen = false;
        if (p.touches > 0 && prev.touches == 0) {
            float x = p.tx[0], y = p.ty[0];
            bool hit = false;
            for (int i = 0; i < N; i++) {
                if (i > 0 && inBox(pickSave(i), x, y)) { hudSlotSel = i; keep(i); hit = true; break; }
                if (inBox(pickRow(i), x, y)) { hudSlotSel = i; put(i); hit = true; break; }
            }
            if (!hit && !inBox(HudBox{PK_X, PK_Y, PK_W, 22 + N * PK_ROW + 18}, x, y)) hudSlotsOpen = false;   // (a tap outside: closed)
        }
        hudDrag = -2;
        return;
    }
    // ---- touch
    int n = p.touches;
    if (n == 0) { hudDrag = -1; hudPinch = false; }
    else if (n >= 2) {
        float d = hypotf(p.tx[1] - p.tx[0], p.ty[1] - p.ty[0]);
        if (!hudPinch) {
            hudPinch = true; hudPinchD0 = fmaxf(d, 8.0f); hudPinchPct0 = cfg.hud[hudSel].pct;
            centre(hudSel, hudPinchCx, hudPinchCy);
        } else hudResize(*this, hudSel, (int)lroundf(hudPinchPct0 * d / hudPinchD0), hudPinchCx, hudPinchCy);
        hudDrag = -2;                                 // (lifting one finger doesn't jump the element)
    } else if (prev.touches == 0) {
        // a new finger: the toolbar's buttons first, then the element under it (the smallest, shown before hidden)
        float x = p.tx[0], y = p.ty[0], by = hudBarY();
        hudDrag = -2;
        if (inBox(HudBox{BAR_X, by, BAR_W, BAR_H}, x, y)) {
            for (int b = 0; b < HB_COUNT; b++) {
                if (!inBox(barButton(b, by), x, y)) continue;
                if (b == HB_PREV) hudSel = (hudSel + HUD_COUNT - 1) % HUD_COUNT;
                if (b == HB_NEXT) hudSel = (hudSel + 1) % HUD_COUNT;
                if (b == HB_SHOW) toggle(hudSel);
                if (b == HB_SMALLER) stepSize(-10);
                if (b == HB_BIGGER) stepSize(10);
                if (b == HB_GRID) { cfg.hudGrid = !cfg.hudGrid; hudSnap(hudSel); }
                if (b == HB_RESET) { hudSlotsOpen = true; hudDrag = -2; return; }
                if (b == HB_DONE) done = true;
            }
        } else {
            int best = -1; float bestA = 1e30f;
            for (int id = 0; id < HUD_COUNT; id++) {
                HudBox s = R.hudScreenBox(race, id);
                if (!inBox(s, x, y)) continue;
                float a = s.w * s.h + (cfg.hudOn(id) ? 0 : 1e6f);
                if (a < bestA) { bestA = a; best = id; }
            }
            if (best >= 0) {
                hudSel = best; hudDrag = best;
                hudGrabX = x; hudGrabY = y; hudGrabDx = cfg.hud[best].dx; hudGrabDy = cfg.hud[best].dy;
            }
        }
    } else if (hudDrag >= 0 && !hudPinch) {
        HudElem& e = cfg.hud[hudDrag];
        e.dx = hudGrabDx + (int)lroundf(p.tx[0] - hudGrabX);
        e.dy = hudGrabDy + (int)lroundf(p.ty[0] - hudGrabY);
        hudClamp(hudDrag);
        hudSnap(hudDrag);
    }
    // ---- buttons
    if (pressed(p, &Pad::l)) hudSel = (hudSel + HUD_COUNT - 1) % HUD_COUNT;
    if (pressed(p, &Pad::r)) hudSel = (hudSel + 1) % HUD_COUNT;
    if (pressed(p, &Pad::triangle)) toggle(hudSel);
    if (pressed(p, &Pad::square)) stepSize(-10);
    if (pressed(p, &Pad::cross)) stepSize(10);
    if (pressed(p, &Pad::select)) { hudSlotsOpen = true; return; }   // (the layouts: Default is the old reset)
    if (pressed(p, &Pad::circle) || pressed(p, &Pad::start)) done = true;
    // the d-pad or the left stick moves the picked element, 120 units a second
    float mx = (p.right ? 1.0f : 0.0f) - (p.left ? 1.0f : 0.0f), my = (p.down ? 1.0f : 0.0f) - (p.up ? 1.0f : 0.0f);
    if (fabsf(p.stickX) > 0.3f) mx = p.stickX;
    if (fabsf(p.stickY) > 0.3f) my = p.stickY;
    hudMoveAcc[0] += mx * 120 * dt; hudMoveAcc[1] += my * 120 * dt;
    // (grid on: a tap moves one grid step at once, holding steps on a step at a time)
    int q = cfg.hudGrid ? GRID : 1;
    if (cfg.hudGrid && (pressed(p, &Pad::left) || pressed(p, &Pad::right) || pressed(p, &Pad::up) || pressed(p, &Pad::down))) {
        hudMoveAcc[0] = mx * q; hudMoveAcc[1] = my * q;
    }
    int sx = (int)(hudMoveAcc[0] / q) * q, sy = (int)(hudMoveAcc[1] / q) * q;
    if (sx || sy) {
        hudMoveAcc[0] -= sx; hudMoveAcc[1] -= sy;
        cfg.hud[hudSel].dx += sx; cfg.hud[hudSel].dy += sy;
        hudClamp(hudSel);
        hudSnap(hudSel);
    }
    if (!mx && !my) hudMoveAcc[0] = hudMoveAcc[1] = 0;
    if (done) {
        cfg.save(); hudEdit = false;
        if (hudFromMenu) { int ids[16]; int n = optRows(ids); for (int k = 0; k < n; k++) if (ids[k] == 26) sel = k; hudFromMenu = false; }
        else sel = 9;
    }
}

void Game::drawHudEdit() {
    // the HUD as it is in the chase view (every element that has something to show), then the frames
    R.hudManage = false;
    if (raceLoaded && !race.cars.empty()) { R.hudRival = rivalNum(); R.drawHUD(race, CAM_CHASE); }
    gfx::setDepthTest(false); gfx::setBlend(true); gfx::bindTexture(nullptr); gfx::set2DTransform(0, 0, 1);
    if (!raceLoaded || race.cars.empty()) {
        // from the main menu (no race): a road under a sky, each element a broadcast panel with its name
        for (int i = 0; i < 17; i++) { float y = i * 8.0f; gfx::drawFill2D(0, y, SCREEN_W, 8, RGBA(70 + i * 5, 110 + i * 5, 170 + i * 3)); }
        gfx::drawFill2D(0, 136, SCREEN_W, SCREEN_H - 136, RGBA(52, 92, 48));
        for (int i = 0; i < 17; i++) {                  // the road narrowing to the horizon
            float k = i / 16.0f, w = 40 + k * 420, y = 136 + i * 8.0f;
            gfx::drawFill2D(SCREEN_W / 2 - w / 2, y, w, 8, RGBA(70, 72, 78));
        }
        for (int id = 0; id < HUD_COUNT; id++) {
            if (!cfg.hudOn(id)) continue;
            HudBox s = R.hudScreenBox(race, id);
            gfx::drawFill2D(s.x, s.y, s.w, s.h * 0.5f, RGBA(30, 36, 50, 210));
            gfx::drawFill2D(s.x, s.y + s.h * 0.5f, s.w, s.h * 0.5f, RGBA(16, 20, 30, 215));
            gfx::drawFill2D(s.x, s.y, s.w, 2, RGBA(255, 150, 40));
            float sc = fminf(0.6f, (s.w - 6) / fmaxf(1.0f, R.font.width(HUD_NAME[id], 1.0f)));
            if (s.h >= 10) R.font.drawCentre(s.x + s.w / 2, s.y + s.h / 2 - 6 * sc / 0.6f, HUD_NAME[id], RGBA(220, 226, 236), sc);
        }
    }
    if (cfg.hudGrid)                                    // the grid, faint (every other line)
        for (int x = GRID * 2; x < SCREEN_W; x += GRID * 2) gfx::drawFill2D(x, 0, 1, SCREEN_H, RGBA(255, 255, 255, 22));
    if (cfg.hudGrid)
        for (int y = GRID * 2; y < SCREEN_H; y += GRID * 2) gfx::drawFill2D(0, y, SCREEN_W, 1, RGBA(255, 255, 255, 22));
    auto frame = [&](const HudBox& b, float t, u32 col) {
        gfx::drawFill2D(b.x, b.y, b.w, t, col); gfx::drawFill2D(b.x, b.y + b.h - t, b.w, t, col);
        gfx::drawFill2D(b.x, b.y + t, t, b.h - 2 * t, col); gfx::drawFill2D(b.x + b.w - t, b.y + t, t, b.h - 2 * t, col);
    };
    const u32 ORANGE = RGBA(255, 150, 40), WHITE_ = RGBA(255, 255, 255), DIM_ = RGBA(175, 185, 200);
    for (int id = 0; id < HUD_COUNT; id++) {
        if (id == hudSel) continue;
        HudBox s = R.hudScreenBox(race, id);
        if (cfg.hudOn(id)) frame(s, 1, RGBA(255, 255, 255, 110));
        else {
            gfx::drawFill2D(s.x, s.y, s.w, s.h, RGBA(60, 0, 0, 70));
            frame(s, 1, RGBA(255, 80, 60, 150));
            R.font.draw(s.x + 2, s.y + 1, "hidden", RGBA(255, 120, 100, 200), 0.45f);
        }
    }
    {   // the picked element: an orange frame and its name
        HudBox s = R.hudScreenBox(race, hudSel);
        if (!cfg.hudOn(hudSel)) gfx::drawFill2D(s.x, s.y, s.w, s.h, RGBA(60, 0, 0, 90));
        frame(s, 2, ORANGE);
        float ly = s.y + s.h + 1 > SCREEN_H - 12 ? s.y - 12 : s.y + s.h + 1;
        float lx = s.x < 2 ? 2 : s.x;
        float lw = R.font.width(HUD_NAME[hudSel], 0.55f) + 6;
        if (lx + lw > SCREEN_W - 2) lx = SCREEN_W - 2 - lw;
        gfx::drawFill2D(lx, ly, lw, 11, RGBA(0, 0, 0, 190));
        R.font.draw(lx + 3, ly, HUD_NAME[hudSel], ORANGE, 0.55f);
    }
    // the toolbar
    float by = hudBarY();
    gfx::drawFill2D(BAR_X, by, BAR_W, BAR_H, RGBA(10, 14, 22, 225));
    frame(HudBox{BAR_X, by, BAR_W, BAR_H}, 1, RGBA(255, 150, 40, 160));
    char b[64];
    bool on = cfg.hudOn(hudSel);
    snprintf(b, sizeof b, "%s  %d%%%s", HUD_NAME[hudSel], cfg.hud[hudSel].pct, on ? "" : "  (hidden)");
    R.font.drawCentre(BAR_X + BAR_W / 2, by + 6, b, on ? WHITE_ : RGBA(255, 120, 100), 0.7f);
    static const char* LABEL[HB_COUNT] = {"<", ">", "", "-", "+", "", "LAYOUTS", "DONE"};
    for (int k = 0; k < HB_COUNT; k++) {
        HudBox q = barButton(k, by);
        u32 fill = k == HB_DONE ? RGBA(255, 150, 40, 230) : RGBA(40, 48, 64, 230);
        gfx::drawFill2D(q.x, q.y, q.w, q.h, fill);
        const char* l = k == HB_SHOW ? (on ? "HIDE" : "SHOW") : (k == HB_GRID ? (cfg.hudGrid ? "GRID ON" : "GRID OFF") : LABEL[k]);
        R.font.drawCentre(q.x + q.w / 2, q.y + 3, l, k == HB_DONE ? RGBA(20, 20, 20) : WHITE_, 0.66f);
    }
    R.font.drawCentre(BAR_X + BAR_W / 2, by + 52, input::hasTouch() ? "Drag: move   Pinch: size   L / R: pick   Triangle: show / hide   SELECT: layouts"
                                                                     : "D-pad: move   Square / X: size   L / R: pick   Triangle: show / hide   SELECT: layouts", DIM_, 0.5f);
    if (hudSlotsOpen) {
        const int N = 1 + Config::HUD_SLOTS;
        float h = 22 + N * PK_ROW + 18;
        gfx::drawFill2D(0, 0, SCREEN_W, SCREEN_H, RGBA(0, 0, 0, 165));      // (the editor dimmed behind it)
        gfx::drawFill2D(PK_X, PK_Y, PK_W, h, RGBA(10, 14, 22, 250));
        frame(HudBox{PK_X, PK_Y, PK_W, h}, 1, ORANGE);
        R.font.drawCentre(PK_X + PK_W / 2, PK_Y + 5, "HUD LAYOUTS", ORANGE, 0.66f);
        for (int i = 0; i < N; i++) {
            HudBox r = pickRow(i), s = pickSave(i);
            bool on = i == hudSlotSel;
            gfx::drawFill2D(r.x, r.y, r.w, r.h, on ? RGBA(255, 150, 40, 230) : RGBA(40, 48, 64, 230));
            char nm[40];
            snprintf(nm, sizeof nm, "%s%s", SLOT_ROWS[i], i > 0 && !cfg.slotSaved[i - 1] ? " *" : "");
            R.font.draw(r.x + 5, r.y + 4, nm, on ? RGBA(20, 20, 20) : WHITE_, 0.62f);
            if (i > 0) {
                gfx::drawFill2D(s.x, s.y, s.w, s.h, RGBA(30, 70, 40, 230));
                R.font.drawCentre(s.x + s.w / 2, s.y + 4, "SAVE", WHITE_, 0.58f);
            }
        }
        R.font.drawCentre(PK_X + PK_W / 2, PK_Y + 22 + N * PK_ROW + 2, "X use   SQUARE save here   O close", DIM_, 0.48f);
        R.font.drawCentre(PK_X + PK_W / 2, PK_Y + 22 + N * PK_ROW + 10, "* not saved yet: its starting layout", DIM_, 0.42f);
    }
    gfx::setBlend(false); gfx::setDepthTest(true);
}
