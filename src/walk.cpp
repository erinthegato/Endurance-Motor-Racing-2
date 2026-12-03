// On foot: the walker (movement, collisions, the first-person view, a person drawn in team kit) and
// the places walked round -- the headquarters lobby, the garage level below it, the main menu garage and
// the pits at the track. See walk.h.
#include "game.h"
#include "clip.h"
#include "setups.h"
#include "records.h"
#include "stairwell.h"
#include <cstdio>
#include <cstring>
#include <cmath>

static const u32 W_WHITE = RGBA(255, 255, 255), W_DIM = RGBA(175, 185, 200), W_ACC = RGBA(255, 150, 40), W_GOLD = RGBA(255, 215, 70);
static const float PI_ = 3.14159265f;
static float wrapA(float a) { while (a > PI_) a -= 2 * PI_; while (a < -PI_) a += 2 * PI_; return a; }
static float clampW(float v, float a, float b) { return v < a ? a : (v > b ? b : v); }
static const float DOOR_SEQ = 1.8f;          // getting in / out of the car: the door, the step, the door
static const float STEP_SEQ = 0.75f;         // a car with no doors that open (no 'DOR1' hinges: the plain models): just the step in / out
static float doorSeq = DOOR_SEQ;             // this get-in's length (set when it starts)

// ------------------------------------------------------------------ the walker
void Walker::clear() {
    boxes.clear(); roofs.clear(); obbs.clear(); posts.clear(); stations.clear();
    nearSt = -1; ceiling = 99; boundsAreWalls = true;
    laterN = 0; echo = 0;                   // (a new place: no echoes left over from the last one)
}

void Walker::later(const char* name, float vol, float delay) {
    if (vol <= 0.005f || laterN >= 6) return;
    laterQ[laterN++] = {name, vol, delay};
}

void Walker::place(float px, float py, float facing) {
    x = px; y = py; z = floorAt(px, py); yaw = facing; vx = vy = 0; run = false; stillT = 0;
    camYaw = facing; camPitch = -0.08f; lookVX = lookVY = 0; camInit = true; phase = 0; bob = 0;
}

float Walker::floorAt(float px, float py) const {
    float f = 0;
    for (const WalkBox& b : boxes)
        if (b.h <= STEP_H && px >= b.x0 && px <= b.x1 && py >= b.y0 && py <= b.y1 && b.h > f) f = b.h;
    return f;
}

// push the person (a circle) out of whatever it stands in
void Walker::collide() {
    auto pushBox = [&](float lx, float ly, float hx, float hy, float& ox, float& oy) {
        // lx, ly: the person relative to a box centred on 0 with half sizes hx, hy; returns the push
        float cx = clampW(lx, -hx, hx), cy = clampW(ly, -hy, hy);
        float dx = lx - cx, dy = ly - cy, d2 = dx * dx + dy * dy;
        ox = oy = 0;
        if (d2 >= RADIUS * RADIUS) return false;
        if (d2 > 1e-8f) { float d = sqrtf(d2), k = (RADIUS - d) / d; ox = dx * k; oy = dy * k; return true; }
        // the centre inside: out by the nearest side
        float px = hx - fabsf(lx) + RADIUS, py = hy - fabsf(ly) + RADIUS;
        if (px < py) ox = lx >= 0 ? px : -px; else oy = ly >= 0 ? py : -py;
        return true;
    };
    for (int it = 0; it < 3; it++) {
        float ox, oy;
        for (const WalkBox& b : boxes) {
            if (b.h <= STEP_H) continue;                       // stepped onto, not walked into
            float hx = (b.x1 - b.x0) * 0.5f, hy = (b.y1 - b.y0) * 0.5f;
            if (pushBox(x - (b.x0 + hx), y - (b.y0 + hy), hx, hy, ox, oy)) { x += ox; y += oy; }
        }
        for (const WalkObb& o : obbs) {
            float c = cosf(o.ang), s = sinf(o.ang);
            float lx = (x - o.cx) * c + (y - o.cy) * s, ly = -(x - o.cx) * s + (y - o.cy) * c;
            if (pushBox(lx, ly, o.hx, o.hy, ox, oy)) { x += ox * c - oy * s; y += ox * s + oy * c; }
        }
        for (const WalkPost& p : posts) {
            float dx = x - p.x, dy = y - p.y, d2 = dx * dx + dy * dy, r = p.r + RADIUS;
            if (d2 < r * r) {
                float d = sqrtf(d2);
                if (d < 1e-4f) { dx = 1; dy = 0; d = 1; }
                x = p.x + dx / d * r; y = p.y + dy / d * r;
            }
        }
        x = clampW(x, minX + RADIUS, maxX - RADIUS);
        y = clampW(y, minY + RADIUS, maxY - RADIUS);
    }
}

bool Walker::update(float dt, const Pad& p, const Pad& prev) {
    t += dt;
    // the echoes due (the names are string literals: nothing to free)
    for (int i = 0; i < laterN; ) {
        if ((laterQ[i].t -= dt) > 0) { i++; continue; }
        sound::play(laterQ[i].name, laterQ[i].vol, 0); echoesPlayed++;
        laterQ[i] = laterQ[--laterN];
    }
    if (!camInit) { camYaw = yaw; camInit = true; }
    // the pad: the left stick (analogue: a light push walks slowly), else the d-pad
    float sx = 0, sy = 0;
    float sm = sqrtf(p.stickX * p.stickX + p.stickY * p.stickY);
    if (sm > 0.22f) {
        float k = clampW((sm - 0.22f) / (0.88f - 0.22f), 0, 1) / sm;
        sx = p.stickX * k; sy = p.stickY * k;
    } else {
        sx = (float)((p.right ? 1 : 0) - (p.left ? 1 : 0));
        sy = (float)((p.down ? 1 : 0) - (p.up ? 1 : 0));
        float m = sqrtf(sx * sx + sy * sy);
        if (m > 1) { sx /= m; sy /= m; }
    }
    moving = sx * sx + sy * sy > 0.0025f;
    if (p.l && !prev.l) run = !run;                       // L: run / walk
    if (moving) stillT = 0; else if ((stillT += dt) > 0.8f) run = false;   // (stopping drops back to a walk)
    // the right stick looks round (the turn eases in and out: a head, not a snap); pitch to about +-70 deg
    float rx = fabsf(p.rstickX) > 0.15f ? p.rstickX : 0, ry = fabsf(p.rstickY) > 0.15f ? p.rstickY : 0;
    float kl = 1 - expf(-dt * 12.0f);
    lookVX += (-rx * 2.4f - lookVX) * kl;
    lookVY += (-ry * 1.6f - lookVY) * kl;
    camYaw = wrapA(camYaw + lookVX * dt);
    camPitch = clampW(camPitch + lookVY * dt, -1.22f, 1.22f);
    // where the pad points, from the way you look
    float fx = cosf(camYaw), fy = sinf(camYaw), rgx = sinf(camYaw), rgy = -cosf(camYaw);
    float wx = fx * -sy + rgx * sx, wy = fy * -sy + rgy * sx;
    float top = run ? RUN : WALK;
    float acc = moving ? (run ? 7.5f : 5.0f) : 9.0f;
    float dvx = wx * top - vx, dvy = wy * top - vy, dl = sqrtf(dvx * dvx + dvy * dvy), mx = acc * dt;
    if (dl > mx) { dvx *= mx / dl; dvy *= mx / dl; }
    vx += dvx; vy += dvy;
    float ox = x, oy = y;
    x += vx * dt; y += vy * dt;
    collide();
    // walking into something: lose the speed into it (so the stride doesn't run on the spot)
    if (dt > 0) {
        float ax = (x - ox) / dt, ay = (y - oy) / dt;
        if (ax * ax + ay * ay < vx * vx + vy * vy) { vx = ax; vy = ay; }
    }
    float sp = sqrtf(vx * vx + vy * vy);
    yaw = camYaw;                                          // (the body turns with the head)
    // the stride: a walk ~0.9 cycles a second, a run ~1.4 (longer steps)
    float cycle = sp <= WALK ? 1.55f : 1.55f + (sp - WALK) * 0.57f;
    float phaseWas = phase;
    if (sp > 0.05f) phase += sp / cycle * 2 * PI_ * dt;
    else { float rest = roundf(phase / PI_) * PI_; phase += (rest - phase) * fminf(1, dt * 8); }
    // a footstep each time a foot lands (twice a stride), one of three takes, a little louder running
    if (sp > 0.05f && floorf(phase / PI_) > floorf(phaseWas / PI_)) {
        // the floor: concrete (the garages, the R&D building), the office's soft floor, the pit lane's tarmac
        static const char* STEP[3][3] = {{"step_1", "step_2", "step_3"}, {"stepsoft_1", "stepsoft_2", "stepsoft_3"},
                                         {"steptar_1", "steptar_2", "steptar_3"}};
        static int k = 0; k = (k + 1 + (int)(phase * 7) % 2) % 3;
        int fl = floorKind >= 0 && floorKind <= 2 ? floorKind : 0;
        float v = (sp > WALK + 0.5f ? 0.42f : 0.28f) * cfg.steps / 7.0f;   // (Settings > Sound > Footsteps; 7 is as made)
        if (v > 0) {
            sound::play(STEP[fl][k], v, 0);
            // the room answers: the near walls' reflection, then (a big hall) the far wall's
            if (echo > 0) {
                later(STEP[fl][k], v * 0.42f * echo, echoGap);
                if (echoTaps > 1) later(STEP[fl][k], v * 0.2f * echo, echoGap * 2.2f);
            }
        }
    }
    float w = clampW(sp / WALK, 0, 1), r = clampW((sp - WALK) / (RUN - WALK), 0, 1);
    bob = (0.022f * w + 0.045f * r) * (0.5f - fabsf(sinf(phase)));
    z += (floorAt(x, y) - z) * fminf(1, dt * 12);
    // the station looked at: in reach and within ~25 deg of the view (the one most straight ahead), else
    // the nearest in reach
    nearSt = -1; float bd = 1e9f, ba = 0.44f; int looked = -1;
    for (int i = 0; i < (int)stations.size(); i++) {
        const WalkStation& s = stations[i];
        float dx = s.x - x, dy = s.y - y, d2 = dx * dx + dy * dy;
        if (d2 >= s.r * s.r) continue;
        if (d2 < bd) { bd = d2; nearSt = i; }
        float a = d2 > 0.04f ? fabsf(wrapA(atan2f(dy, dx) - camYaw)) : 0;
        if (a < ba) { ba = a; looked = i; }
    }
    if (looked >= 0) nearSt = looked;
    return nearSt >= 0 && p.cross && !prev.cross;
}

void Walker::camera(V3& eye, V3& target) const {
    // the eyes: a gentle bob up and down with the stride (more running) and a little sway side to side
    float sp = sqrtf(vx * vx + vy * vy);
    float w = clampW(sp / WALK, 0, 1), r = clampW((sp - WALK) / (RUN - WALK), 0, 1);
    float sway = sinf(phase) * (0.008f * w + 0.014f * r);
    eye = V3(x + sinf(camYaw) * sway, y - cosf(camYaw) * sway, z + (helmet ? EYE_HELMET : EYE_H) + bob * 0.7f);
    float cp = cosf(camPitch);
    target = eye + V3(cosf(camYaw) * cp, sinf(camYaw) * cp, sinf(camPitch));
}

// the person: boxes for boots, legs, hips, body, arms and gloves, the helmet with its visor; the legs
// and arms swing with the stride (more, and the knees and elbows bend more, running)
void Walker::draw(Renderer& R, const M4& place, u32 suit, u32 trim) const {
    float sp = sqrtf(vx * vx + vy * vy);
    float w = clampW(sp / WALK, 0, 1), r = clampW((sp - WALK) / (RUN - WALK), 0, 1);
    float legA = 0.40f * w + 0.42f * r;
    float s = sinf(phase), c = cosf(phase);
    float lean = 0.04f * w + 0.20f * r;
    float breathe = sp < 0.1f ? 0.004f * sinf(t * 2.1f) : 0;
    u32 boot = RGBA(26, 26, 30), glove = RGBA(34, 34, 38), visor = RGBA(16, 20, 30);
    const float HIP = 0.92f + bob, TH = 0.44f, SH = 0.44f;
    M4 base = place * M4::translate(V3(0, 0, z * 0));    // (the floor height is already in `place`)
    // legs: thigh from the hip, shin from the knee, the boot at the foot
    for (int side = -1; side <= 1; side += 2) {
        float ph = side < 0 ? 1.0f : -1.0f;               // left leg forward when sin > 0
        float thigh = ph * legA * s;
        float swingC = ph * c;                             // > 0 while this leg swings forward
        float knee = (0.10f + 0.30f * w + 1.10f * r) * fmaxf(0.0f, swingC) + 0.05f * w;
        M4 hip = base * M4::translate(V3(0, side * 0.105f, HIP)) * M4::rotY(-thigh);
        R.box3D(hip, V3(-0.075f, -0.07f, -TH), V3(0.075f, 0.07f, 0.02f), suit);
        R.box3D(hip, V3(0.074f, -0.02f, -TH * 0.8f), V3(0.078f, 0.02f, -0.05f), trim);      // the stripe down the leg
        M4 kn = hip * M4::translate(V3(0, 0, -TH)) * M4::rotY(knee);
        R.box3D(kn, V3(-0.065f, -0.062f, -SH), V3(0.065f, 0.062f, 0.0f), suit);
        M4 ft = kn * M4::translate(V3(0, 0, -SH)) * M4::rotY(-knee * 0.5f + thigh * 0.2f);
        R.box3D(ft, V3(-0.09f, -0.06f, -0.075f), V3(0.17f, 0.06f, 0.01f), boot);
    }
    // body: hips, belt, chest leaning into the run
    M4 body = base * M4::translate(V3(0, 0, HIP)) * M4::rotY(lean);
    R.box3D(body, V3(-0.11f, -0.18f, -0.04f), V3(0.11f, 0.18f, 0.10f), suit);
    R.box3D(body, V3(-0.115f, -0.185f, 0.10f), V3(0.115f, 0.185f, 0.15f), trim);              // belt
    R.box3D(body, V3(-0.12f, -0.21f, 0.15f + breathe), V3(0.13f, 0.21f, 0.56f + breathe), suit);
    R.box3D(body, V3(0.13f, -0.06f, 0.20f), V3(0.135f, 0.06f, 0.50f), trim);                  // the chest panel
    // arms: opposite to the legs, elbows bent (a lot when running)
    for (int side = -1; side <= 1; side += 2) {
        float ph = side < 0 ? -1.0f : 1.0f;
        float arm = ph * legA * 0.85f * s;
        float elbow = 0.20f + 0.25f * w + 1.15f * r;
        M4 sh = body * M4::translate(V3(0, side * 0.255f, 0.52f + breathe)) * M4::rotY(-arm) * M4::rotX(side * 0.08f);
        R.box3D(sh, V3(-0.055f, -0.05f, -0.30f), V3(0.055f, 0.05f, 0.04f), suit);
        R.box3D(sh, V3(-0.056f, -0.051f, -0.06f), V3(0.056f, 0.051f, 0.04f), trim);          // shoulder flash
        M4 el = sh * M4::translate(V3(0, 0, -0.30f)) * M4::rotY(-elbow);
        R.box3D(el, V3(-0.048f, -0.045f, -0.25f), V3(0.048f, 0.045f, 0.0f), suit);
        R.box3D(el, V3(-0.05f, -0.047f, -0.34f), V3(0.05f, 0.047f, -0.25f), glove);
    }
    // neck and helmet
    M4 head = body * M4::translate(V3(0.01f, 0, 0.60f + breathe));
    R.box3D(head, V3(-0.05f, -0.05f, -0.04f), V3(0.05f, 0.05f, 0.04f), suit);
    if (helmet) {
        R.box3D(head, V3(-0.15f, -0.13f, 0.02f), V3(0.14f, 0.13f, 0.30f), trim);
        R.box3D(head, V3(-0.151f, -0.03f, 0.18f), V3(0.141f, 0.03f, 0.305f), suit);           // the stripe over the top
        R.box3D(head, V3(0.10f, -0.105f, 0.11f), V3(0.147f, 0.105f, 0.19f), visor);
    } else {
        R.box3D(head, V3(-0.10f, -0.09f, 0.02f), V3(0.11f, 0.09f, 0.25f), RGBA(214, 170, 140));   // face
        R.box3D(head, V3(-0.11f, -0.10f, 0.22f), V3(0.12f, 0.10f, 0.29f), trim);                  // cap
        R.box3D(head, V3(0.10f, -0.09f, 0.22f), V3(0.20f, 0.09f, 0.24f), trim);                   // its peak
        R.box3D(head, V3(0.02f, -0.115f, 0.10f), V3(0.07f, 0.115f, 0.18f), RGBA(30, 30, 34));     // headset
    }
}

void Walker::marker(Renderer& R, const M4& place, float t, bool active) {
    float k = active ? 0.11f : 0.08f;
    float hover = sinf(t * 2.2f) * 0.06f;
    M4 m = place * M4::translate(V3(0, 0, hover)) * M4::rotZ(t * 1.6f) * M4::rotX(0.6155f) * M4::rotY(0.7854f);
    R.box3D(m, V3(-k, -k, -k), V3(k, k, k), active ? W_GOLD : W_ACC);
}

void walkHud(Renderer& R, const char* prompt, const char* help, const char* info) {
    gfx::setDepthTest(false); gfx::setBlend(true); gfx::setFog(false, 0, 1, 0);
    if (info && *info) {
        float w = R.font.width(info, 0.72f) + 14;
        gfx::drawFill2D(6, 6, w, 16, RGBA(0, 0, 0, 150));
        R.font.draw(13, 7, info, W_WHITE, 0.72f);
    }
    if (prompt && *prompt) {
        char b[96]; snprintf(b, sizeof b, "X   %s", prompt);
        float w = R.font.width(b, 0.95f) + 28;
        gfx::drawFill2D(SCREEN_W / 2 - w / 2, SCREEN_H - 58, w, 22, RGBA(0, 0, 0, 205));
        gfx::drawFill2D(SCREEN_W / 2 - w / 2, SCREEN_H - 58, w, 2, W_ACC);
        R.font.drawCentre(SCREEN_W / 2, SCREEN_H - 55, b, W_ACC, 0.95f);
    }
    if (help && *help) {
        gfx::drawFill2D(0, SCREEN_H - 18, SCREEN_W, 18, RGBA(0, 0, 0, 205));
        R.font.drawCentre(SCREEN_W / 2, SCREEN_H - 15, help, W_DIM, 0.6f);
    }
    gfx::setBlend(false); gfx::setDepthTest(true);
}

// a label floating over a station, turned to the camera
static void label3D(Renderer& R, const V3& at, const V3& eye, const V3& fwd, const char* s, bool active, bool plate = false) {
    M4 face = M4::translate(at - eye) * M4::basis(R.camRight, R.camUp, fwd * -1.0f, V3(0, 0, 0));
    float d = len(at - eye);
    float h = (active ? 0.20f : 0.14f) * fmaxf(1.0f, d / 6.0f);     // (far ones a little bigger, to stay readable)
    if (plate) {     // a dark plate under the words: the headquarters' walls are white, so white text needs it
        float w = (float)R.font.width(s) * (h / (float)R.font.lineH);
        R.quad3D(face * M4::translate(V3(0, 0, -0.004f)), -w * 0.5f - h * 0.35f, -h * 0.62f, w * 0.5f + h * 0.35f, h * 0.62f, RGBA(8, 10, 14, 175));
    }
    R.text3D(face, s, h, active ? W_GOLD : W_WHITE, true);
}

// ------------------------------------------------------------------ the main menu: the garage on foot
// the monitors on stands in the menu garage (menu.cpp): screen centres and the way they face
int menuStands(V3* pos, V3* facing, int max);

namespace {
struct HubSpot { float x, y, face, z; int id; const char* label; };
// each main menu item on a monitor on the garage's walls (x, y: the screen; face: the way it looks; z its
// height); you stand a metre in front of it (title item ids, see TITLE_ORDER)
const HubSpot HUB[] = {
    {-6.93f, -4.0f, 0.0f, 1.55f, 0, "QUICK RACE"},        // the left wall, from the door
    {-6.93f, -1.8f, 0.0f, 1.55f, 6, "TIME TRIAL"},
    {-6.93f, 1.9f, 0.0f, 1.75f, 1, "CHAMPIONSHIP"},
    {-6.93f, 3.25f, 0.0f, 1.75f, 2, "CAREER"},
    {-2.6f, 4.86f, -1.5708f, 2.0f, 3, "LOAD RACE"},       // the big screen on the back wall
    {6.93f, 3.4f, 3.14159f, 2.05f, 4, "SETTINGS"},        // the right wall, over the tool chest
    {6.93f, 1.0f, 3.14159f, 1.6f, 8, "SHOWROOM"},
    {6.93f, 2.2f, 3.14159f, 1.75f, 10, "RECORDS"},        //   (by the tool chest)
    {6.93f, -1.0f, 3.14159f, 2.45f, 7, "TROPHIES"},       //   (over the trophy cabinet)
    {6.93f, -3.0f, 3.14159f, 1.6f, 5, "CREDITS"},
    {5.0f, -4.93f, 1.5708f, 1.9f, 9, "HEADQUARTERS"},     // by the door
};
int hubStands = 0;
}   // namespace

void Game::walkHubLayout() {
    Walker& w = walker;
    w.clear(); w.scene = WALK_HUB;
    // the garage (its front open: the door out to the pit lane, where the camera can stand back)
    w.minX = -7; w.maxX = 7; w.minY = -9.0f; w.maxY = 5;
    w.roofs.push_back({-7, -5, 7, 5, 4.6f});
    w.boxes.push_back({-7.5f, -5.15f, -4.2f, -4.95f, 4.6f});  // the front wall either side of the door
    w.boxes.push_back({4.2f, -5.15f, 7.5f, -4.95f, 4.6f});
    w.boxes.push_back({5.6f, 2.4f, 6.7f, 4.4f, 1.5f});        // tool chest
    w.boxes.push_back({2.2f, 4.3f, 5.2f, 4.95f, 0.92f});      // workbench
    w.boxes.push_back({-6.9f, -1.0f, -6.3f, 1.4f, 2.1f});     // shelves
    w.boxes.push_back({5.95f, -2.0f, 6.95f, 0.0f, 2.0f});     // the trophy cabinet and its shelves (drawn here)
    for (const V3& p : {V3(-5.9f, 3.9f, 0), V3(-5.9f, 2.5f, 0), V3(6.0f, -3.9f, 0)}) w.posts.push_back({p.x, p.y, 0.42f});   // tyres
    w.posts.push_back({-5.0f, -2.8f, 0.5f});                  // fuel rig
    for (const V3& p : {V3(-5.5f, 0.9f, 0), V3(1.5f, 3.9f, 0), V3(-3.9f, -1.6f, 0)}) w.posts.push_back({p.x, p.y, 0.28f});   // the crew
    // the car in its box (as the menu garage turns it)
    float a = 0.32f;
    w.obbs.push_back({0, 0, atan2f(-cosf(a), sinf(a)), 2.45f, 1.0f});
    // the monitors on stands, and the main menu monitor as a station (the old list)
    V3 pos[8], fac[8];
    hubStands = menuStands(pos, fac, 8);
    for (int i = 0; i < hubStands; i++) w.posts.push_back({pos[i].x - fac[i].x * 0.05f, pos[i].y - fac[i].y * 0.05f, 0.27f});
    for (const HubSpot& h : HUB) w.stations.push_back({h.x + cosf(h.face) * 1.05f, h.y + sinf(h.face) * 1.05f, 1.0f, h.id, h.label, h.z});
    if (hubStands > 0) {
        V3 f = norm(V3(fac[0].x, fac[0].y, 0));
        w.stations.push_back({pos[0].x + f.x * 0.95f, pos[0].y + f.y * 0.95f, 1.0f, WST_LIST, "MAIN MENU LIST", pos[0].z + 0.85f});
    }
    if (hubArrive) { w.place(0.0f, -4.25f, PI_ * 0.5f); hubArrive = 0; }   // in at the corridor door, off the garage level
    else w.place(0.6f, -3.0f, PI_ * 0.5f);
}

int Game::updateWalkHub(float dt, const Pad& p) {
    if (walker.scene != WALK_HUB) walkHubLayout();
    else if (hubStands == 0) {      // (the garage is built on the first draw: its monitors come in then)
        V3 pos[8], fac[8];
        if (menuStands(pos, fac, 8) > 0) { float px = walker.x, py = walker.y, pyw = walker.yaw; walkHubLayout(); walker.place(px, py, pyw); }
    }
    walker.floorKind = FLOOR_HARD;   // (the footsteps' floor)
    walker.echo = 0;                 // (the open main hall: no echo to speak of)
    bool use = walker.update(dt, p, prev);
    if (walker.moving || fabsf(p.rstickX) > 0.15f || fabsf(p.rstickY) > 0.15f) idle = 0;
    if (walker.nearSt >= 0) { int id = walker.stations[walker.nearSt].id; if (id >= 0 && id < TITLE_N) sel = id; }
    if (use) {
        int id = walker.stations[walker.nearSt].id;
        if (id == WST_LIST) { walkList = true; return -1; }
        return id;
    }
    if (pressed(p, &Pad::circle)) return -2;    // O: back out to the corridor (the garage level)
    return -1;
}

void Game::walkMenuCamera(V3& eye, V3& fwd, float& fov) const {
    V3 target;
    walker.camera(eye, target);
    fwd = norm(target - eye);
    fov = 70.0f;                 // (first person)
}

void Game::drawWalkHub(const V3& eye, const V3& fwd) {
    gfx::setDepthTest(true); gfx::setDepthWrite(true); gfx::setBlend(false); gfx::bindTexture(nullptr);
    // the class over the way out: this is that class's garage, one floor under the lobby
    {
        M4 f = M4::translate(V3(0, 0, 0) - eye) * M4::basis(V3(1, 0, 0), V3(0, 0, 1), V3(0, 1, 0), V3(0.0f, -4.96f, 3.10f));
        u32 col = era == ERA_HYPER ? RGBA(205, 25, 35) : RGBA(30, 125, 60);
        R.quad3D(f, -1.52f, -0.27f, 1.52f, 0.27f, RGBA(24, 27, 33));
        R.quad3D(f * M4::translate(V3(0, -0.27f, 0.004f)), -1.52f, 0.0f, 1.52f, 0.055f, col);
        char b2[32]; snprintf(b2, sizeof b2, "%s GARAGE", ERA_SHORT[era]);
        R.text3D(f * M4::translate(V3(0, -0.03f, 0.008f)), b2, 0.24f, RGBA(248, 248, 246), true);
    }
    // the trophy cabinet: dark wood, glass shelves, gold cups
    M4 rel = M4::translate(V3(0, 0, 0) - eye);
    R.box3D(rel, V3(6.25f, -2.0f, 0), V3(6.95f, 0.0f, 2.0f), RGBA(46, 32, 24));
    for (int s = 0; s < 3; s++) {
        float zz = 0.45f + s * 0.5f;
        R.box3D(rel, V3(5.95f, -1.9f, zz), V3(6.25f, -0.1f, zz + 0.03f), RGBA(150, 150, 160));       // (shelves out in front)
        for (int k = 0; k < 4; k++) {
            float yy = -1.7f + k * 0.45f, hh = 0.14f + ((k + s) % 3) * 0.05f;
            R.box3D(rel, V3(6.06f, yy - 0.03f, zz + 0.03f), V3(6.14f, yy + 0.03f, zz + 0.03f + hh), RGBA(230, 185, 60));
            R.box3D(rel, V3(6.03f, yy - 0.06f, zz + 0.03f + hh), V3(6.17f, yy + 0.06f, zz + 0.09f + hh), RGBA(250, 205, 80));
        }
    }
    // clutter: the car up on stands, cables across the floor, more tyres
    for (int k = 0; k < 4; k++) {
        float a = 0.32f, fx = sinf(a), fy = -cosf(a), lx = cosf(a), ly = sinf(a);
        float u = k < 2 ? 1.6f : -1.6f, v = (k & 1) ? 0.75f : -0.75f;
        V3 p(fx * u + lx * v, fy * u + ly * v, 0);
        R.box3D(rel, V3(p.x - 0.12f, p.y - 0.12f, 0), V3(p.x + 0.12f, p.y + 0.12f, 0.30f), RGBA(200, 40, 36));
    }
    R.box3D(rel, V3(-3.0f, -0.05f, 0), V3(-1.2f, 0.05f, 0.03f), RGBA(20, 20, 22));
    R.box3D(rel, V3(-3.05f, -0.05f, 0), V3(-2.95f, 3.4f, 0.03f), RGBA(20, 20, 22));
    R.box3D(rel, V3(1.2f, -2.0f, 0), V3(4.6f, -1.92f, 0.03f), RGBA(230, 170, 30));
    for (int k = 0; k < 3; k++) {
        R.box3D(rel, V3(-6.6f, -3.6f, k * 0.3f), V3(-6.0f, -3.0f, k * 0.3f + 0.28f), RGBA(28, 28, 30));
        R.box3D(rel, V3(-6.48f, -3.48f, k * 0.3f + 0.28f), V3(-6.12f, -3.12f, k * 0.3f + 0.3f), RGBA(150, 152, 158));
    }
    // the menu monitors on the walls: the item on its screen, lit orange when you're at it
    for (const HubSpot& h : HUB) {
        int si = -1;
        for (int i = 0; i < (int)walker.stations.size(); i++) if (walker.stations[i].id == h.id) si = i;
        bool on = si >= 0 && si == walker.nearSt;
        V3 n(cosf(h.face), sinf(h.face), 0), r = cross(n, V3(0, 0, 1)) * -1.0f;      // (r: the screen's right, seen from the front)
        M4 face = rel * M4::basis(r, V3(0, 0, 1), n, V3(h.x, h.y, h.z));
        if (h.id != 3) {           // (load race: the big wall screen is already there)
            R.box3D(face, V3(-0.5f, -0.31f, -0.05f), V3(0.5f, 0.31f, 0.0f), on ? RGBA(255, 150, 40) : RGBA(30, 32, 38));
            R.quad3D(face * M4::translate(V3(0, 0, 0.003f)), -0.46f, -0.27f, 0.46f, 0.27f, on ? RGBA(40, 60, 96) : RGBA(14, 20, 34));
        }
        gfx::setBlend(true); gfx::setDepthWrite(false);
        R.text3D(face * M4::translate(V3(0, -0.04f, 0.008f)), h.label, h.id == 3 ? 0.22f : 0.11f, on ? W_GOLD : W_WHITE, true);
        gfx::setBlend(false); gfx::setDepthWrite(true);
    }
    // the old list's monitor
    for (int i = 0; i < (int)walker.stations.size(); i++) if (walker.stations[i].id == WST_LIST) {
        const WalkStation& s = walker.stations[i];
        bool on = i == walker.nearSt;
        Walker::marker(R, M4::translate(V3(s.x, s.y, s.labelZ) - eye), walker.t, on);
        if (on) { gfx::setBlend(true); gfx::setDepthWrite(false); label3D(R, V3(s.x, s.y, s.labelZ + 0.22f), eye, fwd, s.label, true, true); gfx::setBlend(false); gfx::setDepthWrite(true); }
    }
    char info[48]; snprintf(info, sizeof info, "%s GARAGE", ERA_SHORT[era]);
    walkHud(R, walker.nearSt >= 0 ? walker.stations[walker.nearSt].label : nullptr,
            walker.run ? "Move: d-pad / left stick   L: walk   Right stick: look   X: open"
                       : "Move: d-pad / left stick   L: run   Right stick: look   X: open", info);
}

// ------------------------------------------------------------------ headquarters on foot
// The headquarters is the spawn, and nothing else happens up here: one clean white room with the team
// computer in the middle of it (your class, and the settings) and the stairs down to the garage level on
// the right wall. The flight drops you on the landing in the middle of a straight corridor: Hypercars to
// the left, GT3 to the right, each at the end of its own walk. The room is built once (menu.cpp buildHQ);
// only the words on the monitor are drawn each frame. The stairwell's numbers are shared with the room
// and with the trigger below (stairwell.h).
void Game::walkHQLayout() {
    Walker& w = walker;
    w.clear(); w.scene = WALK_HQ;
    w.minX = -7.6f; w.maxX = 7.6f; w.minY = -6.1f; w.maxY = 6.1f; w.ceiling = 3.9f;
    w.boxes.push_back({-1.68f, -0.10f, 1.68f, 1.26f, 0.80f});   // the computer's desk (walk round it)
    w.boxes.push_back({-0.36f, 1.48f, 0.36f, 2.04f, 1.10f});    // the chair behind it
    w.boxes.push_back({-7.36f, -2.66f, -6.56f, 1.66f, 0.46f});  // the bench along the window
    w.boxes.push_back({4.04f, 2.99f, 5.96f, 4.11f, 0.56f});     // the plinth with the car
    w.boxes.push_back({-5.36f, 5.86f, -3.14f, 6.48f, 0.95f});   // the coffee counter
    // the glass parapet along the stairwell's room side is solid: the only way into the well is its open
    // end, at the top of the flight (walking through the glass dropped you down anywhere along the stairs)
    w.boxes.push_back({stair::X0 + stair::RAIL - stair::PARAPET * 0.5f, stair::Y0 + stair::OPEN,
                       stair::X0 + stair::RAIL + stair::PARAPET * 0.5f, stair::Y1 - 0.02f, stair::PARAPET});
    w.posts.push_back({-6.86f, -3.20f, 0.34f});                 // the two planters
    w.posts.push_back({-6.86f, 2.18f, 0.34f});
    w.stations.push_back({0.0f, -0.58f, 1.15f, WST_COMPUTER, "TEAM COMPUTER", 1.86f});
    w.stations.push_back({6.10f, -1.90f, 1.20f, WST_STAIRS, "STAIRS  -  GARAGES", 2.60f});
    if (hqArrive == 1) {
        w.place(5.95f, -2.30f, PI_);                    // up the stairs, just clear of the well, facing the room
    } else {
        w.place(0.0f, -4.40f, PI_ * 0.5f);              // in through the front door: a visit
        hqSpoke = false;                                // (one visit, one welcome: coming back up stays quiet)
        hqSay("office", "The stairs on your right go down to the garages.");
    }
    hqArrive = 0;
}

// a voice in the headquarters: a person in the room, not the radio (no filter), on the garage's voice
// channel -- DATA/sfx/hq_<clip>.raw. The words show on the screen while it speaks; a clip that isn't
// made yet is skipped and only the words show (the same as the engineer's radio)
void Game::hqSay(const char* clip, const char* subtitle) {
    if (subtitle) { snprintf(note, sizeof note, "%s", subtitle); noteT = 4.0f; }
    snprintf(hqClip, sizeof hqClip, "hq_%s", clip);
    sound::voice(hqClip);
}

// ---- the stairs between the two floors. There is nothing to animate: the flight is drawn in both rooms,
// and stepping into the stairwell at either end puts you at the other end of it, already facing the room.
void Game::updateWalkHQ(float dt, const Pad& p) {
    if (walker.scene != WALK_HQ) walkHQLayout();
    // the computer's screen has the pad while it is open: the walker stands still. It is the settings
    // and nothing else -- the class is not chosen at it any more: it comes from the garage you walk into
    // (the end of the corridor below), and the main menu's showroom for a quick look
    if (hqMenu) {
        if (pressed(p, &Pad::cross)) {
            // settings live in one place: open the real Settings screen (O comes back to the computer)
            hqMenu = false;
            screen = SCR_OPTIONS; optionsFrom = SCR_HQ; optCat = -1; sel = 0;
            hqSay("settings", "Settings. O comes back to the computer.");
            return;
        }
        if (pressed(p, &Pad::circle)) hqMenu = false;
        return;
    }
    walker.floorKind = FLOOR_SOFT;   // (the footsteps' floor)
    {   // the carpet: no echo, but by the open stairwell its hard walls ring a little
        float sd = sqrtf((walker.x - 6.10f) * (walker.x - 6.10f) + (walker.y + 1.90f) * (walker.y + 1.90f));
        walker.echo = sd < 3.0f ? 0.7f * (1 - sd / 3.0f) : 0; walker.echoGap = 0.08f; walker.echoTaps = 1;
    }
    bool use = walker.update(dt, p, prev);
    if (walker.moving || fabsf(p.rstickX) > 0.15f || fabsf(p.rstickY) > 0.15f) idle = 0;
    // walking into the stairwell takes you down -- no button, no cut, the flight is in both rooms. Where
    // that opens onto the room is the room geometry's business (stairwell.h), so the trigger is the same
    // numbers the well is drawn from: anywhere by the stairs takes you down
    bool intoStairs = stair::atTop(walker.x, walker.y);
    // walking into the glass parapet (it is solid): one line says where the way down is, instead of the
    // walker just stopping there -- the arrow on the floor points the same way
    {
        float glassX = stair::X0 + stair::RAIL - stair::PARAPET * 0.5f;
        bool atGlass = walker.moving && walker.x > glassX - 0.45f && walker.y > stair::Y0 + stair::OPEN && walker.y < stair::Y1;
        if (atGlass && noteT <= 0) { snprintf(note, sizeof note, "The way down is at the near end of the stairs"); noteT = 3.0f; }
    }
    if (use && t > 0.3f) {
        int id = walker.stations[walker.nearSt].id;
        if (id == WST_COMPUTER) {
            hqMenu = true; hqSel = era;
            hqSay("console", "Settings. X opens them.");
            return;
        }
        if (id == WST_STAIRS) intoStairs = true;
    }
    if (intoStairs) {
        if (cfg.steps > 0) sound::play("hq_stairs_down", 0.8f * cfg.steps / 7.0f, 0);   // (the flight is not walked: its steps are heard on the way)
        hallArrive = 0; screen = SCR_HALL; walker.scene = -1; t = 0; idle = 0;
        note[0] = 0; noteT = 0; hqSay("hall", "Garage level. Hypercars to the left, GT3 to the right.");
        return;
    }
    if (cfg.attractOn && idle > cfg.attract && !aiDrivesPlayer) { idle = 0; introBegin(1); }
}

void Game::drawWalkHQ(const V3& eye, const V3& fwd) {
    gfx::setDepthTest(true); gfx::setDepthWrite(true); gfx::setBlend(false); gfx::bindTexture(nullptr);
    M4 rel = M4::translate(V3(0, 0, 0) - eye);
    // the team computer's monitor, facing the front of the desk (its glass is 1.16 m by 0.36 m)
    M4 mon = rel * M4::basis(V3(1, 0, 0), V3(0, 0, 1), V3(0, -1, 0), V3(0.0f, 0.548f, 1.20f));
    auto line = [&](float y, const char* s, float size, u32 col) { R.text3D(mon * M4::translate(V3(0, y, 0.006f)), s, size, col, true); };
    if (!hqMenu) {
        line(0.155f, "TEAM HEADQUARTERS", 0.050f, W_GOLD);
        // (the small lines bigger and brighter than before: at the Vita's size, from where you stand, the
        // track's name was too faint to read)
        line(0.090f, "YOUR CLASS", 0.046f, RGBA(215, 222, 232));
        line(-0.008f, ERA_SHORT[era], 0.140f, W_WHITE);
        line(-0.088f, TRACKS[set.track % TRACK_COUNT].name, 0.054f, RGBA(225, 232, 242));
        line(-0.140f, "X  SETTINGS", 0.046f, W_ACC);
    } else {
        // the settings, and only the settings (the class is not chosen here)
        line(0.150f, "TEAM COMPUTER", 0.046f, W_GOLD);
        line(0.070f, "SETTINGS", 0.080f, W_WHITE);
        line(-0.010f, "Sound, controls, realism", 0.042f, W_DIM);
        line(-0.058f, "and how the game looks", 0.042f, W_DIM);
        line(-0.145f, "X  OPEN", 0.046f, W_ACC);
    }
    // the sign over the stairs: where they go
    {
        M4 face = rel * M4::basis(V3(0, -1, 0), V3(0, 0, 1), V3(-1, 0, 0), V3(7.932f, 0.25f, 2.56f));
        R.text3D(face * M4::translate(V3(0, 0.060f, 0.006f)), "GARAGES", 0.105f, RGBA(250, 250, 248), true);
        R.text3D(face * M4::translate(V3(0, -0.098f, 0.006f)), "GROUND FLOOR", 0.058f, RGBA(255, 150, 40), true);
    }
    // the stations (the computer and the stairs): a marker and a label, or the prompt below when in reach
    for (int i = 0; i < (int)walker.stations.size(); i++) {
        const WalkStation& s = walker.stations[i];
        bool on = i == walker.nearSt;
        V3 at(s.x, s.y, s.labelZ);
        if (on) continue;                       // (at the station the prompt below is enough: no huge marker)
        if ((at.x - eye.x) * fwd.x + (at.y - eye.y) * fwd.y + (at.z - eye.z) * fwd.z < 0.25f) continue;   // (behind you)
        Walker::marker(R, M4::translate(at - eye) * M4::scale(0.6f, 0.6f, 0.6f), walker.t + i, on);
        gfx::setBlend(true); gfx::setDepthWrite(false);
        label3D(R, at + V3(0, 0, 0.22f), eye, fwd, s.label, on, true);
        gfx::setBlend(false); gfx::setDepthWrite(true);
    }
    // what the headquarters is saying (the voice's words: the clip, or just these while it isn't made)
    if (noteT > 0) {
        gfx::setDepthTest(false); gfx::setBlend(true);
        float w = R.font.width(note, 0.8f) + 20;      // (a dark pill: the room is white)
        gfx::drawFill2D(SCREEN_W / 2 - w / 2, SCREEN_H - 38, w, 16, RGBA(8, 10, 14, 190));
        R.font.drawCentre(SCREEN_W / 2, SCREEN_H - 34, note, W_GOLD, 0.8f);
        gfx::setBlend(false); gfx::setDepthTest(true);
    }
}

// ------------------------------------------------------------------ the garage level on foot
// One straight white corridor under the lobby: the stairs up in the middle of its side wall, and a garage
// at each end -- Hypercars to the left, GT3 to the right (the floor's line runs that way in the class's
// colour). Built once, in strips: floor, walls, ceiling lights, the two roller doors and the stairs.
namespace {
std::vector<WorldVertex> hallGeom;
bool hallBuilt = false;
const float HALL_HY = 1.85f;         // the corridor's half width: the landing's near wall is at -HALL_HY
void hallBuild();
}   // namespace

void Game::walkHallLayout() {
    Walker& w = walker;
    w.clear(); w.scene = WALK_HALL;
    w.minX = -12.9f; w.maxX = 12.9f; w.minY = -1.55f; w.maxY = 4.70f; w.ceiling = 3.05f;
    // the landing is open, the arms run left and right: the corners it doesn't use are walls
    w.boxes.push_back({-13.2f, 1.78f, -3.55f, 4.85f, 3.0f});
    w.boxes.push_back({3.55f, 1.78f, 13.2f, 4.85f, 3.0f});
    w.boxes.push_back({-2.96f, 4.34f, -0.64f, 4.90f, 0.46f});    // the bench on the far wall
    w.boxes.push_back({5.86f, 1.60f, 6.74f, 1.85f, 1.68f});      // the hose cabinet
    w.posts.push_back({-3.00f, 3.00f, 0.32f});                   // the planters
    w.posts.push_back({3.00f, 3.00f, 0.32f});
    w.posts.push_back({-11.6f, -1.21f, 0.40f});                  // the tyre stacks
    w.posts.push_back({11.6f, -1.21f, 0.40f});
    w.stations.push_back({0.0f, -1.10f, 1.10f, WST_HALL_STAIRS, "STAIRS  -  UPSTAIRS", 2.86f});
    w.stations.push_back({-12.35f, 0.0f, 1.25f, WST_HALL_HYPER, "HYPERCAR GARAGE", 2.78f});
    w.stations.push_back({12.35f, 0.0f, 1.25f, WST_HALL_GT3, "GT3 GARAGE", 2.78f});
    if (hallArrive == 1) w.place(-11.30f, 0.0f, 0.0f);           // out of the Hypercar garage
    else if (hallArrive == 2) w.place(11.30f, 0.0f, PI_);        // out of the GT3 one
    else w.place(0.0f, -0.90f, PI_ * 0.5f);                      // at the foot of the stairs, facing the arms
    hallArrive = 0;
}

void Game::enterGarage(int e) {
    bool changed = !hqChosen || era != e;
    if (changed) {
        chooseEra(e);
        principal(e == ERA_HYPER ? "hq_hyper" : "hq_gt3");
    }
    hqChosen = true;
    screen = SCR_TITLE; walkList = false; sel = 0; t = 0; walker.scene = -1; hubArrive = 1;
    note[0] = 0; noteT = 0;
}

void Game::updateWalkHall(float dt, const Pad& p) {
    if (walker.scene != WALK_HALL) walkHallLayout();
    walker.floorKind = FLOOR_HARD;   // (the footsteps' floor)
    walker.echo = 0.8f; walker.echoGap = 0.07f; walker.echoTaps = 1;   // a long bare corridor, the stairwell in its side
    bool use = walker.update(dt, p, prev);
    if (walker.moving || fabsf(p.rstickX) > 0.15f || fabsf(p.rstickY) > 0.15f) idle = 0;
    // the foot of the stairs: walk into it and you are upstairs (where it is comes from the stair head the
    // room is built to, so the trigger cannot end up out of reach the way it once did)
    bool upStairs = stair::atFoot(walker.x, walker.y, -HALL_HY);
    if (use) {
        int id = walker.stations[walker.nearSt].id;
        if (id == WST_HALL_STAIRS) upStairs = true;
        else if (id == WST_HALL_HYPER) { enterGarage(ERA_HYPER); return; }
        else if (id == WST_HALL_GT3) { enterGarage(ERA_GT3); return; }
    }
    if (pressed(p, &Pad::circle)) upStairs = true;                 // O: upstairs too
    if (upStairs) {
        if (cfg.steps > 0) sound::play("hq_stairs_up", 0.8f * cfg.steps / 7.0f, 0);
        screen = SCR_HQ; walker.scene = -1; t = 0; idle = 0; hqArrive = 1;
        note[0] = 0; noteT = 0; hqSay("office", "The stairs on your right go down to the garages.");
        return;
    }
    if (cfg.attractOn && idle > cfg.attract && !aiDrivesPlayer) { idle = 0; introBegin(1); }
}

void Game::drawWalkHall() {
    if (!hallBuilt) hallBuild();
    V3 eye, target;
    walker.camera(eye, target);
    V3 fwd = norm(target - eye);
    gfx::beginFrame(RGBA(233, 236, 240));
    M4 proj = M4::perspective(70.0f, (float)SCREEN_W / SCREEN_H, 0.05f, 90.0f), view = M4::lookDir(V3(0, 0, 0), fwd, V3(0, 0, 1));
    gfx::setProjection(proj); gfx::setView(view); clip::setMatrices(proj, view);
    gfx::setFog(false, 0, 1, 0);
    gfx::setDepthTest(true); gfx::setDepthWrite(true); gfx::setBlend(false);
    gfx::bindTexture(nullptr);
    clip::drawWorld(hallGeom.data(), (int)hallGeom.size(), M4::translate(V3(0, 0, 0) - eye));
    R.camRight = norm(cross(fwd, V3(0, 0, 1))); R.camUp = cross(R.camRight, fwd);
    M4 rel = M4::translate(V3(0, 0, 0) - eye);
    // the signs over the two doors, and the stairs' own
    auto sign = [&](const V3& at, const V3& n, const V3& r, const char* a, const char* b, u32 accent) {
        M4 face = rel * M4::basis(r, V3(0, 0, 1), n, at);
        R.quad3D(face, -1.34f, -0.30f, 1.34f, 0.30f, RGBA(26, 29, 35));
        R.quad3D(face * M4::translate(V3(0, -0.30f, 0.004f)), -1.34f, 0.0f, 1.34f, 0.055f, accent);
        R.text3D(face * M4::translate(V3(0, 0.07f, 0.008f)), a, 0.185f, RGBA(248, 248, 246), true);
        R.text3D(face * M4::translate(V3(0, -0.135f, 0.008f)), b, 0.085f, RGBA(196, 200, 206), true);
    };
    {
        M4 face = rel * M4::basis(V3(1, 0, 0), V3(0, 0, 1), V3(0, -1, 0), V3(0, 4.955f, 2.30f));
        R.quad3D(face, -2.60f, -0.52f, 2.60f, 0.52f, RGBA(26, 29, 35));
        R.text3D(face * M4::translate(V3(0, 0.20f, 0.008f)), "GARAGE LEVEL", 0.20f, RGBA(248, 248, 246), true);
        R.text3D(face * M4::translate(V3(-1.15f, -0.20f, 0.008f)), "LEFT:  HYPERCAR", 0.100f, RGBA(232, 96, 96), true);
        R.text3D(face * M4::translate(V3(1.15f, -0.20f, 0.008f)), "GT3:  RIGHT", 0.100f, RGBA(120, 200, 140), true);
    }
    sign(V3(-13.13f, 0, 2.95f), V3(1, 0, 0), V3(0, 1, 0), "HYPERCAR", "GARAGE  -  TURN LEFT", RGBA(205, 25, 35));
    sign(V3(13.13f, 0, 2.95f), V3(-1, 0, 0), V3(0, -1, 0), "GT3", "GARAGE  -  TURN RIGHT", RGBA(30, 125, 60));
    {
        M4 face = rel * M4::basis(V3(1, 0, 0), V3(0, 0, 1), V3(0, 1, 0), V3(0, -1.795f, 2.72f));
        R.text3D(face * M4::translate(V3(0, 0.055f, 0.006f)), "HEADQUARTERS", 0.105f, RGBA(250, 250, 248), true);
        R.text3D(face * M4::translate(V3(0, -0.070f, 0.006f)), "2ND FLOOR   -   STAIRS UP", 0.052f, RGBA(255, 150, 40), true);
    }
    // the stations: a marker and a label, or the prompt below when in reach
    for (int i = 0; i < (int)walker.stations.size(); i++) {
        const WalkStation& s = walker.stations[i];
        bool on = i == walker.nearSt;
        V3 at(s.x, s.y, s.labelZ);
        if (on) continue;
        if ((at.x - eye.x) * fwd.x + (at.y - eye.y) * fwd.y + (at.z - eye.z) * fwd.z < 0.25f) continue;   // (behind you)
        Walker::marker(R, M4::translate(at - eye) * M4::scale(0.6f, 0.6f, 0.6f), walker.t + i, on);
        gfx::setBlend(true); gfx::setDepthWrite(false);
        label3D(R, at + V3(0, 0, 0.22f), eye, fwd, s.label, on, true);
        gfx::setBlend(false); gfx::setDepthWrite(true);
    }
    walkHud(R, walker.nearSt >= 0 ? walker.stations[walker.nearSt].label : nullptr,
            "d-pad: move   L: run   R stick: look   X: use   O: upstairs",
            "GARAGE LEVEL  -  GROUND FLOOR");
    if (noteT > 0) {
        gfx::setDepthTest(false); gfx::setBlend(true);
        float w = R.font.width(note, 0.8f) + 20;
        gfx::drawFill2D(SCREEN_W / 2 - w / 2, SCREEN_H - 38, w, 16, RGBA(8, 10, 14, 190));
        R.font.drawCentre(SCREEN_W / 2, SCREEN_H - 34, note, W_GOLD, 0.8f);
        gfx::setBlend(false); gfx::setDepthTest(true);
    }
}

// ------------------------------------------------------------------ the R&D headquarters on foot
// A building of its own beyond the factory: the office where the projects are run, and the four test
// rigs around it -- the wind tunnel, the simulator, the machine shop and the test bench. Each rig runs
// one test day between races (Career::runTest) and its machinery works while it does: the tunnel's fan
// and smoke over the car, the simulator's laps, the mill's sparks, the engine on the bench.
static const float RND_TEST_LEN = 9.0f;      // how long a test run shows on the rigs (seconds)
// the four rigs, in RDT_* order (career.h): the station each stands at (walk.h) and its label
struct RndRigDef { int id; float x, y, r, labelZ; const char* label; };
static const RndRigDef RND_RIGS[RDT_COUNT] = {
    {WST_RND_TUNNEL,  0.0f,  2.45f, 1.35f, 2.9f, "WIND TUNNEL"},
    {WST_RND_SIM,     8.6f,  3.60f, 1.15f, 2.5f, "SIMULATOR"},
    {WST_RND_SHOP,    8.4f, -1.70f, 1.20f, 2.3f, "MACHINE SHOP"},
    {WST_RND_DYNO,   -3.8f, -2.20f, 1.15f, 2.3f, "TEST BENCH"},
};
static int rndRig(int station) {             // the RDT_* rig standing at a station (else -1)
    for (int i = 0; i < RDT_COUNT; i++) if (RND_RIGS[i].id == station) return i;
    return -1;
}

namespace {
std::vector<WorldVertex> rndGeom;
bool rndBuilt = false;
std::vector<WorldVertex>* geomOut = &rndGeom;   // which mesh rq / rb write (the R&D hall, or the garage level)
u32 shadeR(u32 c, float k) { return RGBA((int)((c & 255) * k), (int)(((c >> 8) & 255) * k), (int)(((c >> 16) & 255) * k)); }

void rq(const V3& a, const V3& b, const V3& c, const V3& d, u32 ca, u32 cb) {
    WorldVertex A{0, 0, ca, a.x, a.y, a.z}, B{0, 0, ca, b.x, b.y, b.z}, C{0, 0, cb, c.x, c.y, c.z}, D{0, 0, cb, d.x, d.y, d.z};
    WorldVertex v[6] = {A, B, C, A, C, D};
    for (int i = 0; i < 6; i++) geomOut->push_back(v[i]);
}
// a box on the ground: its five faces (no bottom), each lit by which way it faces
void rb(const V3& lo, const V3& hi, u32 col) {
    V3 c[8];
    for (int i = 0; i < 8; i++) c[i] = V3(i & 1 ? hi.x : lo.x, i & 2 ? hi.y : lo.y, i & 4 ? hi.z : lo.z);
    static const int F[5][4] = {{4, 5, 7, 6}, {1, 3, 7, 5}, {0, 4, 6, 2}, {2, 6, 7, 3}, {0, 1, 5, 4}};
    static const float L[5] = {1.0f, 0.85f, 0.7f, 0.78f, 0.62f};
    for (int f = 0; f < 5; f++) {
        u32 k = shadeR(col, L[f]);
        const int* q = F[f];
        int idx[6] = {q[0], q[1], q[2], q[0], q[2], q[3]};
        for (int i : idx) geomOut->push_back(WorldVertex{0, 0, k, c[i].x, c[i].y, c[i].z});
    }
}
// a line on a screen: the face's local frame (x along the screen, y up, z out towards us)
void rs(Renderer& R, const M4& face, float y, const char* s, float size, u32 col) {
    R.text3D(face * M4::translate(V3(0, y, 0.008f)), s, size, col, true);
}

void hallBuild() {
    hallBuilt = true; hallGeom.clear();
    std::vector<WorldVertex>* save = geomOut; geomOut = &hallGeom;
    const float HX = 13.2f, HY = HALL_HY, H = 3.05f;    // the corridor's half length, half width, height
    const float LX = 3.60f, LY = 5.00f;                 // the landing: half width, depth (the stairs are behind)
    const u32 FLOOR = RGBA(224, 227, 232), JOINT = RGBA(205, 209, 214);
    const u32 WALL = RGBA(247, 248, 250), LOW = RGBA(232, 235, 239);
    const u32 DARK = RGBA(36, 40, 47);
    const u32 RED = RGBA(205, 25, 35), GREEN = RGBA(30, 125, 60);
    // the floor: the landing you come down the stairs into, and an arm each way for the two classes
    rq(V3(-LX, -HY, 0), V3(LX, -HY, 0), V3(LX, LY, 0), V3(-LX, LY, 0), FLOOR, FLOOR);
    rq(V3(-HX, -HY, 0), V3(-LX, -HY, 0), V3(-LX, HY, 0), V3(-HX, HY, 0), FLOOR, FLOOR);
    rq(V3(LX, -HY, 0), V3(HX, -HY, 0), V3(HX, HY, 0), V3(LX, HY, 0), FLOOR, FLOOR);
    for (float x = -HX + 1.2f; x < HX - 0.2f; x += 1.2f) {          // the tile joints, hairline
        float y0 = (x > -LX && x < LX) ? -HY : -HY, y1 = (x > -LX && x < LX) ? LY : HY;
        rq(V3(x - 0.006f, y0, 0.002f), V3(x + 0.006f, y0, 0.002f), V3(x + 0.006f, y1, 0.002f), V3(x - 0.006f, y1, 0.002f), JOINT, JOINT);
    }
    for (float y = 1.2f; y < LY - 0.2f; y += 1.2f)
        rq(V3(-LX, y - 0.006f, 0.002f), V3(LX, y - 0.006f, 0.002f), V3(LX, y + 0.006f, 0.002f), V3(-LX, y + 0.006f, 0.002f), JOINT, JOINT);
    // the two class lines: red to the left door, green to the right
    rq(V3(-12.7f, -0.62f, 0.004f), V3(-LX - 0.10f, -0.62f, 0.004f), V3(-LX - 0.10f, -0.45f, 0.004f), V3(-12.7f, -0.45f, 0.004f), RED, RED);
    rq(V3(LX + 0.10f, 0.45f, 0.004f), V3(12.7f, 0.45f, 0.004f), V3(12.7f, 0.62f, 0.004f), V3(LX + 0.10f, 0.62f, 0.004f), GREEN, GREEN);
    // ---- the walls: the far side of the landing, its two sides, the arms, the stair wall
    rq(V3(-LX, LY, 0), V3(LX, LY, 0), V3(LX, LY, H), V3(-LX, LY, H), LOW, WALL);
    rq(V3(-LX, HY, 0), V3(-LX, LY, 0), V3(-LX, LY, H), V3(-LX, HY, H), LOW, WALL);
    rq(V3(LX, HY, 0), V3(LX, LY, 0), V3(LX, LY, H), V3(LX, HY, H), LOW, WALL);
    rq(V3(-HX, HY, 0), V3(-LX, HY, 0), V3(-LX, HY, H), V3(-HX, HY, H), LOW, WALL);
    rq(V3(LX, HY, 0), V3(HX, HY, 0), V3(HX, HY, H), V3(LX, HY, H), LOW, WALL);
    rq(V3(-HX, -HY, 0), V3(-LX, -HY, 0), V3(-LX, -HY, H), V3(-HX, -HY, H), LOW, shadeR(WALL, 0.97f));
    rq(V3(LX, -HY, 0), V3(HX, -HY, 0), V3(HX, -HY, H), V3(LX, -HY, H), LOW, shadeR(WALL, 0.97f));
    rq(V3(-LX, -HY, 0), V3(-1.06f, -HY, 0), V3(-1.06f, -HY, H), V3(-LX, -HY, H), LOW, shadeR(WALL, 0.97f));
    rq(V3(1.06f, -HY, 0), V3(LX, -HY, 0), V3(LX, -HY, H), V3(1.06f, -HY, H), LOW, shadeR(WALL, 0.97f));
    rq(V3(-1.06f, -HY, 2.38f), V3(1.06f, -HY, 2.38f), V3(1.06f, -HY, H), V3(-1.06f, -HY, H), shadeR(WALL, 0.92f), shadeR(WALL, 0.95f));
    // the shadow gap where every wall meets the floor
    for (int i = 0; i < 6; i++) {
        float y0 = HY, y1 = HY, x0 = -HX, x1 = -LX;
        switch (i) {
        case 0: x0 = -LX; x1 = LX; y0 = LY; y1 = LY; break;
        case 1: x0 = -LX; x1 = -LX; y0 = HY; y1 = LY; break;
        case 2: x0 = LX; x1 = LX; y0 = HY; y1 = LY; break;
        case 3: x0 = LX; x1 = HX; y0 = HY; y1 = HY; break;
        case 4: x0 = -HX; x1 = -LX; y0 = -HY; y1 = -HY; break;
        default: x0 = LX; x1 = HX; y0 = -HY; y1 = -HY; break;
        }
        rq(V3(x0, y0, 0), V3(x1, y1, 0), V3(x1, y1, 0.045f), V3(x0, y0, 0.045f), RGBA(198, 202, 207), RGBA(198, 202, 207));
    }
    rq(V3(-LX, -HY, 0), V3(-1.06f, -HY, 0), V3(-1.06f, -HY, 0.045f), V3(-LX, -HY, 0.045f), RGBA(198, 202, 207), RGBA(198, 202, 207));
    rq(V3(1.06f, -HY, 0), V3(LX, -HY, 0), V3(LX, -HY, 0.045f), V3(1.06f, -HY, 0.045f), RGBA(198, 202, 207), RGBA(198, 202, 207));
    // the ceiling and its light lines
    rq(V3(-LX, -HY, H), V3(LX, -HY, H), V3(LX, LY, H), V3(-LX, LY, H), RGBA(240, 242, 245), RGBA(240, 242, 245));
    rq(V3(-HX, -HY, H), V3(-LX, -HY, H), V3(-LX, HY, H), V3(-HX, HY, H), RGBA(240, 242, 245), RGBA(240, 242, 245));
    rq(V3(LX, -HY, H), V3(HX, -HY, H), V3(HX, HY, H), V3(LX, HY, H), RGBA(240, 242, 245), RGBA(240, 242, 245));
    auto light = [&](float x0, float x1, float y0, float y1) {
        rq(V3(x0, y0, H - 0.012f), V3(x1, y0, H - 0.012f), V3(x1, y1, H - 0.012f), V3(x0, y1, H - 0.012f), RGBA(255, 255, 250), RGBA(255, 255, 250));
    };
    light(-0.09f, 0.09f, -1.45f, 4.55f);
    for (float x = -12.0f; x <= 12.0f; x += 3.0f) if (x < -LX || x > LX) light(x - 0.09f, x + 0.09f, -1.55f, 1.55f);
    // ---- a roller door at each end: slats, a frame and the class's colour across the top
    auto door = [&](float x, u32 col) {
        float inward = x < 0 ? 0.06f : -0.06f;
        for (int s2 = 0; s2 < 11; s2++) {
            float z = 0.05f + s2 * 0.225f;
            rb(V3(x + inward - 0.02f, -1.24f, z), V3(x + inward, 1.24f, z + 0.20f), s2 % 2 ? RGBA(206, 210, 216) : RGBA(214, 218, 224));
        }
        rb(V3(x + inward - 0.03f, -1.32f, 0), V3(x + inward + 0.01f, -1.24f, 2.62f), RGBA(178, 184, 192));
        rb(V3(x + inward - 0.03f, 1.24f, 0), V3(x + inward + 0.01f, 1.32f, 2.62f), RGBA(178, 184, 192));
        rb(V3(x + inward - 0.03f, -1.32f, 2.52f), V3(x + inward + 0.01f, 1.32f, 2.66f), RGBA(178, 184, 192));
        rq(V3(x + inward - 0.031f, -1.24f, 2.44f), V3(x + inward - 0.031f, 1.24f, 2.44f), V3(x + inward - 0.031f, 1.24f, 2.52f), V3(x + inward - 0.031f, -1.24f, 2.52f), col, col);
        rb(V3(x + inward - 0.04f, -1.40f, 0), V3(x + inward + 0.02f, 1.40f, 0.05f), RGBA(120, 126, 134));
    };
    door(-HX, RED); door(HX, GREEN);
    // ---- the stairs up to headquarters in the middle of the landing's near wall: the flight climbs away
    // from the landing, under its own ceiling, with the light of the floor above at the top
    {
        const float SX0 = stair::HX0, SX1 = stair::HX1;         // the opening (stairwell.h: the same flight's head)
        const float SYB = -HY - stair::HDEPTH;                  // the shaft's back wall
        const float TT = stair::HEAD;                           // the top of the opening (the wall's own gap)
        const u32 jam = RGBA(178, 184, 192);
        // the shaft: its sides, its back wall, its ceiling and its floor
        rq(V3(SX0, -HY, 0), V3(SX0, SYB, 0), V3(SX0, SYB, TT + 0.75f), V3(SX0, -HY, TT + 0.75f), shadeR(WALL, 0.90f), shadeR(WALL, 0.94f));
        rq(V3(SX1, -HY, 0), V3(SX1, SYB, 0), V3(SX1, SYB, TT + 0.75f), V3(SX1, -HY, TT + 0.75f), shadeR(WALL, 0.88f), shadeR(WALL, 0.92f));
        rq(V3(SX0, SYB, 0), V3(SX1, SYB, 0), V3(SX1, SYB, TT + 0.75f), V3(SX0, SYB, TT + 0.75f), RGBA(234, 237, 241), RGBA(238, 240, 244));
        rq(V3(SX0, -HY, TT + 0.75f), V3(SX1, -HY, TT + 0.75f), V3(SX1, SYB, TT + 0.75f), V3(SX0, SYB, TT + 0.75f), RGBA(206, 210, 216), RGBA(210, 214, 220));
        rq(V3(SX0, -HY, 0), V3(SX1, -HY, 0), V3(SX1, SYB, 0), V3(SX0, SYB, 0), RGBA(224, 227, 231), RGBA(220, 223, 227));
        // the flight: twelve treads climbing away from the landing
        const int STEPS = stair::HSTEPS;
        const float RUN = stair::HDEPTH / STEPS, RISE = stair::HRISE / STEPS;
        for (int k = 0; k < STEPS; k++) {
            float ya = -HY - k * RUN, yb = ya - RUN, z = RISE * (k + 1);
            rq(V3(SX0 + 0.02f, ya, z), V3(SX1 - 0.02f, ya, z), V3(SX1 - 0.02f, yb, z), V3(SX0 + 0.02f, yb, z), RGBA(236, 239, 243), RGBA(230, 233, 237));
            rq(V3(SX0 + 0.02f, ya, z - RISE - 0.02f), V3(SX1 - 0.02f, ya, z - RISE - 0.02f), V3(SX1 - 0.02f, ya, z), V3(SX0 + 0.02f, ya, z), RGBA(214, 218, 223), RGBA(210, 214, 219));
        }
        // the light of the floor above, at the top of the flight
        rq(V3(SX0 + 0.26f, SYB + 0.012f, 0.15f), V3(SX1 - 0.26f, SYB + 0.012f, 0.15f),
           V3(SX1 - 0.26f, SYB + 0.012f, 2.55f), V3(SX0 + 0.26f, SYB + 0.012f, 2.55f), RGBA(255, 250, 236), RGBA(255, 248, 228));
        // the handrails on both sides
        for (int side = 0; side < 2; side++) {
            float x = side ? SX1 - 0.09f : SX0 + 0.09f;
            rq(V3(x, -HY, 1.02f), V3(x, SYB, 1.02f + stair::HRISE), V3(x, SYB, 1.07f + stair::HRISE), V3(x, -HY, 1.07f), RGBA(158, 164, 172), RGBA(170, 176, 184));
            for (int k = 0; k <= STEPS; k += 4) {
                float y = -HY - k * RUN, z = RISE * k;
                rb(V3(x - 0.022f, y - 0.022f, z), V3(x + 0.022f, y + 0.022f, z + 1.02f), RGBA(150, 156, 164));
            }
        }
        // the jambs, the threshold and the sign over the opening
        rb(V3(-1.17f, -HY - 0.10f, 0), V3(-1.06f, -HY + 0.02f, TT + 0.12f), jam);
        rb(V3(1.06f, -HY - 0.10f, 0), V3(1.17f, -HY + 0.02f, TT + 0.12f), jam);
        rb(V3(-1.17f, -HY - 0.10f, TT), V3(1.17f, -HY + 0.02f, TT + 0.12f), RGBA(170, 176, 184));
        rq(V3(-1.06f, -HY + 0.004f, 0.0f), V3(1.06f, -HY + 0.004f, 0.0f), V3(1.06f, -HY + 0.004f, 0.03f), V3(-1.06f, -HY + 0.004f, 0.03f), RGBA(96, 102, 110), RGBA(96, 102, 110));
        rb(V3(-1.25f, -HY + 0.005f, TT + 0.04f), V3(1.25f, -HY + 0.055f, TT + 0.56f), DARK);
        rq(V3(-1.25f, -HY + 0.056f, TT + 0.08f), V3(1.25f, -HY + 0.056f, TT + 0.08f),
           V3(1.25f, -HY + 0.056f, TT + 0.125f), V3(-1.25f, -HY + 0.056f, TT + 0.125f), RGBA(255, 150, 40), RGBA(255, 150, 40));
    }
    // ---- what the landing has: a bench on the far wall, two planters, the way the classes are split
    rb(V3(-2.90f, 4.40f, 0.40f), V3(-0.70f, 4.84f, 0.46f), RGBA(246, 248, 250));
    rb(V3(-2.70f, 4.42f, 0), V3(-2.60f, 4.82f, 0.40f), RGBA(206, 210, 215));
    rb(V3(-1.00f, 4.42f, 0), V3(-0.90f, 4.82f, 0.40f), RGBA(206, 210, 215));
    for (int p2 = 0; p2 < 2; p2++) {
        float px = p2 ? 3.00f : -3.00f;
        rb(V3(px - 0.26f, 3.00f - 0.26f, 0), V3(px + 0.26f, 3.00f + 0.26f, 0.50f), RGBA(244, 246, 248));
        for (int b2 = 0; b2 < 4; b2++) {
            float ox = (b2 - 1.5f) * 0.07f, oy = ((b2 * 5) % 4 - 1.5f) * 0.05f, hh = 0.96f + (b2 % 3) * 0.14f;
            rb(V3(px + ox - 0.010f, 3.00f + oy - 0.010f, 0.50f), V3(px + ox + 0.010f, 3.00f + oy + 0.010f, hh), RGBA(96, 124, 92));
        }
    }
    // the arms: a bench each, the hose cabinet, a pair of tyre stacks at the far ends
    rb(V3(-7.40f, 1.38f, 0.40f), V3(-5.60f, 1.80f, 0.46f), RGBA(246, 248, 250));
    rb(V3(-7.20f, 1.40f, 0), V3(-7.10f, 1.78f, 0.40f), RGBA(206, 210, 215));
    rb(V3(-5.90f, 1.40f, 0), V3(-5.80f, 1.78f, 0.40f), RGBA(206, 210, 215));
    rb(V3(5.90f, HY - 0.20f, 0.95f), V3(6.70f, HY - 0.02f, 1.65f), RGBA(196, 40, 36));
    rb(V3(5.96f, HY - 0.21f, 1.02f), V3(6.64f, HY - 0.19f, 1.58f), RGBA(238, 240, 243));
    for (int side = -1; side <= 1; side += 2) {
        float x = side * 11.6f;
        for (int k = 0; k < 3; k++) rb(V3(x - 0.34f, -1.55f, k * 0.28f), V3(x + 0.34f, -0.87f, k * 0.28f + 0.27f), k % 2 ? RGBA(30, 30, 33) : RGBA(40, 40, 44));
    }
    geomOut = save;
}
void rndBuild() {
    rndBuilt = true; rndGeom.clear();
    const float W = 12, D = 9, H = 6, door = 1.15f;
    const u32 FLOOR = RGBA(98, 102, 110), WALL = RGBA(196, 200, 208), WALLD = RGBA(150, 154, 162);
    const u32 DESK = RGBA(120, 78, 48), METAL = RGBA(120, 126, 136), DARK = RGBA(38, 40, 46), RED = RGBA(190, 40, 36);
    // the floor in strips, and the walkway in from the door
    for (int i = 0; i < 8; i++) {
        float x0 = -W + i * 3.0f, x1 = x0 + 3.0f;
        u32 c = shadeR(FLOOR, 0.86f + 0.14f * (i % 2));
        rq(V3(x0, -D, 0), V3(x1, -D, 0), V3(x1, D, 0), V3(x0, D, 0), shadeR(c, 1.08f), shadeR(c, 0.8f));
    }
    rq(V3(-1.2f, -D, 0.004f), V3(1.2f, -D, 0.004f), V3(1.2f, 1.2f, 0.004f), V3(-1.2f, 1.2f, 0.004f), RGBA(226, 168, 42), RGBA(226, 168, 42));
    // the walls (the south one has the way out to the team's screen) and the ceiling's lights
    rq(V3(-W, D, 0), V3(W, D, 0), V3(W, D, H), V3(-W, D, H), WALLD, WALL);
    rq(V3(-W, -D, 0), V3(-W, D, 0), V3(-W, D, H), V3(-W, -D, H), shadeR(WALLD, 0.85f), shadeR(WALL, 0.85f));
    rq(V3(W, -D, 0), V3(W, D, 0), V3(W, D, H), V3(W, -D, H), shadeR(WALLD, 0.92f), shadeR(WALL, 0.92f));
    for (int s = -1; s <= 1; s += 2)
        rq(V3(s * W, -D, 0), V3(s * door, -D, 0), V3(s * door, -D, H), V3(s * W, -D, H), shadeR(WALLD, 0.7f), shadeR(WALL, 0.7f));
    rq(V3(-door, -D, 2.5f), V3(door, -D, 2.5f), V3(door, -D, H), V3(-door, -D, H), shadeR(WALL, 0.65f), shadeR(WALL, 0.7f));
    rq(V3(-W, -D, H), V3(W, -D, H), V3(W, D, H), V3(-W, D, H), RGBA(50, 52, 60), RGBA(44, 46, 54));
    for (int i = -1; i <= 1; i++)
        rq(V3(i * 6.0f - 0.25f, -7.6f, H - 0.03f), V3(i * 6.0f + 0.25f, -7.6f, H - 0.03f), V3(i * 6.0f + 0.25f, 7.6f, H - 0.03f), V3(i * 6.0f - 0.25f, 7.6f, H - 0.03f), RGBA(255, 255, 245), RGBA(255, 255, 245));
    // ---- the R&D office, down the west wall: the desk, its monitors, the whiteboard of projects
    rb(V3(-11.4f, -3.7f, 0), V3(-10.2f, -0.9f, 0.78f), DESK);
    rb(V3(-11.3f, -3.2f, 0.78f), V3(-11.1f, -2.5f, 1.12f), DARK);
    rb(V3(-11.3f, -1.9f, 0.78f), V3(-11.1f, -1.2f, 1.12f), DARK);
    rb(V3(-11.4f, 0.2f, 0), V3(-10.4f, 0.55f, 0.55f), RGBA(62, 64, 72));
    rb(V3(-11.95f, 0.9f, 1.15f), V3(-11.88f, 3.9f, 2.75f), RGBA(238, 238, 240));
    rb(V3(-9.9f, -3.1f, 0), V3(-9.4f, -2.5f, 0.48f), RGBA(58, 62, 72));
    rb(V3(-9.9f, -2.55f, 0.48f), V3(-9.4f, -2.3f, 1.05f), RGBA(58, 62, 72));
    rb(V3(-9.9f, -0.9f, 0), V3(-9.4f, -0.3f, 0.48f), RGBA(58, 62, 72));
    rb(V3(-9.9f, -1.35f, 0.48f), V3(-9.4f, -1.1f, 1.05f), RGBA(58, 62, 72));
    // ---- the wind tunnel across the middle of the hall: an enclosed test section, the fan at the back
    rb(V3(-3.4f, 3.2f, -0.2f), V3(3.4f, 8.8f, 0.28f), RGBA(68, 72, 80));
    rb(V3(-3.55f, 3.2f, 0.28f), V3(-3.4f, 8.8f, 3.95f), RGBA(146, 152, 162));
    rb(V3(3.4f, 3.2f, 0.28f), V3(3.55f, 8.8f, 3.95f), RGBA(146, 152, 162));
    rb(V3(-3.55f, 3.2f, 3.8f), V3(3.55f, 8.8f, 3.95f), RGBA(118, 124, 134));
    rq(V3(-3.55f, 3.2f, 3.8f), V3(3.55f, 3.2f, 3.8f), V3(3.55f, 8.8f, 3.8f), V3(-3.55f, 8.8f, 3.8f), RGBA(188, 194, 202), RGBA(152, 158, 166));   // its ceiling, seen from inside
    rb(V3(-3.55f, 8.6f, 0.28f), V3(3.55f, 8.8f, 3.95f), RGBA(94, 100, 110));
    rb(V3(-1.5f, 4.2f, 0.28f), V3(1.5f, 8.5f, 0.34f), RGBA(28, 30, 34));
    for (int i = 0; i < 5; i++) {
        float y = 3.6f + i * 1.1f;
        rb(V3(-3.5f, y, 0.3f), V3(-3.42f, y + 0.08f, 3.9f), RGBA(255, 150, 40));
        rb(V3(3.42f, y, 0.3f), V3(3.5f, y + 0.08f, 3.9f), RGBA(255, 150, 40));
    }
    rb(V3(3.8f, 2.9f, 0), V3(4.9f, 3.6f, 1.0f), METAL);
    // ---- the simulator in the north-east corner: the platform, the screen rig, the seat and wheel
    rb(V3(6.3f, 2.6f, 0), V3(10.9f, 8.4f, 0.14f), RGBA(46, 50, 58));
    rb(V3(6.6f, 7.9f, 0.14f), V3(6.8f, 8.1f, 3.2f), METAL);
    rb(V3(10.4f, 7.9f, 0.14f), V3(10.6f, 8.1f, 3.2f), METAL);
    rb(V3(6.6f, 7.9f, 3.1f), V3(10.6f, 8.1f, 3.25f), METAL);
    for (int k = 0; k < 3; k++) rb(V3(7.0f + k * 1.3f, 7.78f, 1.75f), V3(8.2f + k * 1.3f, 7.86f, 2.95f), DARK);
    rb(V3(8.0f, 5.5f, 0.14f), V3(9.0f, 6.2f, 0.55f), RGBA(40, 44, 52));
    rb(V3(8.0f, 6.05f, 0.55f), V3(9.0f, 6.25f, 1.25f), RGBA(40, 44, 52));
    rb(V3(8.35f, 5.0f, 0.14f), V3(8.65f, 5.2f, 1.05f), METAL);
    rb(V3(8.1f, 4.8f, 1.0f), V3(8.9f, 5.1f, 1.35f), DARK);
    rb(V3(8.2f, 4.4f, 0.14f), V3(8.8f, 4.9f, 0.3f), RGBA(70, 74, 84));
    rb(V3(5.6f, 3.2f, 0), V3(6.2f, 4.4f, 1.9f), RGBA(70, 76, 88));
    // ---- the machine shop in the south-east corner: the bench, the mill, the lathe, the parts rack
    rb(V3(10.1f, -7.0f, 0.78f), V3(11.5f, -1.0f, 0.88f), RGBA(122, 100, 70));
    rb(V3(10.2f, -6.9f, 0), V3(11.4f, -6.7f, 0.78f), METAL);
    rb(V3(10.2f, -1.3f, 0), V3(11.4f, -1.1f, 0.78f), METAL);
    rb(V3(8.9f, -5.8f, 0), V3(9.7f, -5.0f, 1.95f), RGBA(88, 94, 106));
    rb(V3(8.85f, -5.85f, 1.95f), V3(9.85f, -4.95f, 2.2f), RGBA(68, 74, 86));
    rb(V3(8.9f, -5.75f, 1.05f), V3(9.9f, -4.95f, 1.15f), METAL);
    rb(V3(7.1f, -3.8f, 0), V3(9.3f, -2.5f, 0.95f), RGBA(96, 102, 114));
    rb(V3(7.3f, -3.6f, 0.95f), V3(8.0f, -2.7f, 1.25f), METAL);
    rb(V3(6.4f, -7.3f, 0), V3(7.2f, -4.2f, 1.9f), RGBA(80, 86, 98));
    rb(V3(8.3f, -7.3f, 0), V3(9.5f, -6.6f, 1.1f), RED);
    rb(V3(9.6f, -2.7f, 0.88f), V3(9.9f, -1.9f, 1.35f), DARK);
    // ---- the test bench in the south-west corner: the engine on its cart, the absorber, the extractor
    rb(V3(-4.7f, -6.5f, 0), V3(-2.5f, -4.4f, 0.5f), RGBA(64, 68, 78));
    rb(V3(-4.4f, -6.2f, 0.5f), V3(-3.0f, -4.7f, 1.2f), RGBA(74, 78, 88));
    for (int k = 0; k < 4; k++) rb(V3(-4.3f + k * 0.32f, -6.3f, 1.2f), V3(-4.15f + k * 0.32f, -4.6f, 1.42f), METAL);
    rb(V3(-3.1f, -5.2f, 0.5f), V3(-1.7f, -4.6f, 1.05f), RGBA(110, 116, 126));
    rb(V3(-6.1f, -6.6f, 0), V3(-5.3f, -5.8f, H - 0.06f), RGBA(118, 124, 134));
    rb(V3(-5.9f, -5.95f, 1.1f), V3(-5.5f, -5.55f, 1.5f), RGBA(58, 62, 70));
    rb(V3(-3.15f, -3.5f, 0), V3(-2.35f, -3.1f, 1.1f), METAL);
    // the way out: the frame of the door to the team's screens
    rb(V3(-1.35f, -9.0f, 0), V3(-1.15f, -8.82f, 2.6f), RGBA(70, 74, 82));
    rb(V3(1.15f, -9.0f, 0), V3(1.35f, -8.82f, 2.6f), RGBA(70, 74, 82));
    rb(V3(-1.35f, -8.96f, 2.4f), V3(1.35f, -8.8f, 2.62f), RGBA(70, 74, 82));
    gfx::flushCache(rndGeom.data(), (int)rndGeom.size() * (int)sizeof(WorldVertex));
}
}   // namespace

void Game::walkRndLayout() {
    Walker& w = walker;
    w.clear(); w.scene = WALK_RND;
    w.minX = -12; w.maxX = 12; w.minY = -9; w.maxY = 9; w.ceiling = 6;
    w.roofs.push_back({-12, -9, 12, 9, 6});
    w.boxes.push_back({-12.3f, -9, -11.95f, 9, 6});           // west wall
    w.boxes.push_back({11.95f, -9, 12.3f, 9, 6});             // east wall
    w.boxes.push_back({-12, 8.9f, 12, 9.3f, 6});              // north wall
    w.boxes.push_back({-12, -9.3f, -1.15f, -8.9f, 6});        // the south wall, either side of the door
    w.boxes.push_back({1.15f, -9.3f, 12, -8.9f, 6});
    w.boxes.push_back({-11.4f, -3.7f, -10.2f, -0.9f, 0.78f}); // the office desk
    w.boxes.push_back({-11.4f, 0.2f, -10.4f, 0.55f, 0.55f});  // the printer
    w.boxes.push_back({-9.9f, -3.1f, -9.4f, -2.3f, 1.05f});   // the chairs
    w.boxes.push_back({-9.9f, -1.35f, -9.4f, -0.3f, 1.05f});
    w.boxes.push_back({-3.55f, 3.2f, -3.4f, 8.8f, 4});       // the tunnel's west wall
    w.boxes.push_back({3.4f, 3.2f, 3.55f, 8.8f, 4});          // its east wall
    w.boxes.push_back({-3.55f, 8.6f, 3.55f, 8.8f, 4});        // the fan wall
    w.boxes.push_back({-3.55f, 3.2f, 3.55f, 3.4f, 4});        // its glass front
    w.boxes.push_back({-1.5f, 4.2f, 1.5f, 8.5f, 0.34f});      // the rolling road (a step)
    w.boxes.push_back({3.8f, 2.9f, 4.9f, 3.6f, 1.0f});        // the tunnel's console
    w.boxes.push_back({6.3f, 2.6f, 10.9f, 8.4f, 0.14f});      // the simulator's platform (a step)
    w.boxes.push_back({8.0f, 5.5f, 9.0f, 6.25f, 1.25f});      // its seat
    w.boxes.push_back({6.6f, 7.9f, 10.6f, 8.1f, 3.2f});       // the screen rig's frame
    w.boxes.push_back({5.6f, 3.2f, 6.2f, 4.4f, 1.9f});        // the sim's hardware cabinet
    w.boxes.push_back({10.1f, -7.0f, 11.5f, -1.0f, 0.88f});   // the machine shop's bench
    w.boxes.push_back({8.85f, -5.85f, 9.85f, -4.95f, 2.2f});  // the mill
    w.boxes.push_back({7.1f, -3.8f, 9.3f, -2.5f, 1.25f});     // the lathe
    w.boxes.push_back({6.4f, -7.3f, 7.2f, -4.2f, 1.9f});      // the parts rack
    w.boxes.push_back({8.3f, -7.3f, 9.5f, -6.6f, 1.1f});      // the tool chest
    w.boxes.push_back({-4.7f, -6.5f, -2.5f, -4.4f, 0.5f});    // the engine cart
    w.boxes.push_back({-4.4f, -6.2f, -3.0f, -4.7f, 1.42f});   // the engine
    w.boxes.push_back({-6.1f, -6.6f, -5.3f, -5.8f, 6});       // the extractor duct
    w.boxes.push_back({-3.15f, -3.5f, -2.35f, -3.1f, 1.1f});  // the dyno's screen stand
    w.stations.push_back({-9.3f, -2.3f, 1.15f, WST_RND_OFFICE, "R&D OFFICE", 1.95f});
    for (const RndRigDef& g : RND_RIGS) w.stations.push_back({g.x, g.y, g.r, g.id, g.label, g.labelZ});
    w.stations.push_back({0.0f, -8.15f, 1.0f, WST_RND_EXIT, "BACK TO THE TEAM", 2.7f});
    // back from the simulator's run: standing at the simulator, nothing said; else in at the door
    if (simBack) { w.place(8.6f, 2.9f, PI_ * 0.5f); simBack = false; return; }
    w.place(0.0f, -6.6f, PI_ * 0.5f);
    hqSay("rnd_hello", "Research and development. Four rigs, one test day between races.");
}

int Game::rndRunTest(int station) {
    int st = rndRig(station);
    if (st < 0 || !career.active) return -1;
    int d = career.rdTestDept(st);
    if (!career.canTest(st)) {
        const char* clip = "rig_none";
        if (career.testUsed[st]) { snprintf(note, sizeof note, "That rig's been used since the last race"); clip = "rig_used"; }
        else if (d >= 0) { snprintf(note, sizeof note, "%s level %d: %d race%s to go", RD_DEPT_NAMES[d], career.rd[d].active + 1, career.rd[d].left, career.rd[d].left == 1 ? "" : "s"); clip = "test_running"; }
        else snprintf(note, sizeof note, "Nothing in the works for that rig to test");
        noteT = 3.0f;
        hqSay(clip);
        return -1;
    }
    // the simulator: not a day on the rig any more but a quali lap you drive, its gates making the
    // research quicker (startSimRun; the project moves on when the lap is done)
    if (st == RDT_SIM) { simAsk = true; return d; }      // (first: dry or rain)
    int lv = career.rd[d].active + 1;
    bool research = career.rd[d].research != 0, last = career.rd[d].left <= 1;
    career.runTest(st);
    career.apply();
    career.save(eraSave("career", career.cls));
    rndStation = station; rndT = 0;
    const char* clip = "test_running";
    if (last && research) { snprintf(note, sizeof note, "%s level %d is researched: the build is cheaper now", RD_DEPT_NAMES[d], lv); clip = "test_research"; }
    else if (last) { snprintf(note, sizeof note, "%s level %d is ready", RD_DEPT_NAMES[d], career.rdLevel(d)); clip = "test_ready"; }
    else snprintf(note, sizeof note, "%s test: level %d in %d race%s", RD_DEPT_NAMES[d], lv, career.rd[d].left, career.rd[d].left == 1 ? "" : "s");
    noteT = 4.0f;
    hqSay(clip);
    return d;
}

// ------------------------------------------------------------------ the simulator's quali run
// The simulator at the R&D headquarters runs a qualifying lap: the next round's circuit, the team's car,
// alone, dry or in the rain (a time trial underneath, so nothing about the championship changes). The car goes
// straight onto a flying lap; SIM_GATES gates stand across the racing line round the timed lap, and each
// one driven through (the car's middle within Race::SIM_GATE_HW of the line) makes the research 5 %
// quicker, 50 % at most (SIM_GATE_BOOST, SIM_BOOST_MAX in career.h). When the lap is done, the project
// with the most races to go gets the test day (a race on) and then that share of what is left; leaving
// the run before the lap is done calls it off, and the rig stays free. In the rain each gate is worth
// 7.5 % and the cap is 75 % (SIM_GATE_BOOST_WET, SIM_BOOST_MAX_WET): harder, so it pays more.
void Game::startSimRun(bool wet) {
    if (!career.active || !career.canTest(RDT_SIM)) return;
    simSavedSet = set; simSavedCareer = careerMode;
    simDept = career.rdTestDept(RDT_SIM);
    simLevel = career.rd[simDept].active + 1; simLeftBefore = career.rd[simDept].left;
    simHit = 0; simLap = 0; simBoost = 0; simLapBad = false; simDone = false; simFinished = false;
    simWet = wet; simAsk = false;
    RaceSettings s = career.champ.roundSettings();
    s.car = career.carIndex(); s.weather = wet ? WX_WET : WX_DRY; s.opponents = 0; s.weekend = false;   // (the rain: Race::ttRain, set in sessionPrep)
    setups.get(s.track, CARS[s.car].era, s.setup, race.playerChassis);    // the setup the team runs there
    set = s;
    ttMode = true; simRun = true;
    walker.scene = -1;                    // (the hall is laid out again on the way back)
    startSession(SES_PRACTICE);
}

void Game::simBegin() {
    if (!simRun || !raceLoaded || race.cars.empty()) return;
    race.toGarage();                      // (flyingLap starts from the garage: the car is put there first)
    race.flyingLap(set.setup);
    race.timeAccel = 1; screen = SCR_RACE; R.camInit = false;
    const Car& me = race.player();
    const float L = race.track.length;
    simT0 = ceilf(me.total / L) * L;      // (flyingLap: 900 m before the line, the timed lap starts there)
    race.simGates.clear();
    // spread round the lap, clear of the line at both ends
    for (int k = 0; k < SIM_GATES; k++) {
        Race::SimGate g;
        g.at = 120 + k * (L - 240) / (SIM_GATES - 1);
        g.s = race.track.wrap(g.at);
        int i = race.track.index(g.s);
        g.d = race.line.empty() ? 0 : race.line[i];
        race.simGates.push_back(g);
    }
}

void Game::simUpdate() {
    if (!simRun || !raceLoaded || race.cars.empty() || simFinished) return;
    const Car& me = race.player();
    float into = me.total - simT0;        // metres into the timed lap
    for (auto& g : race.simGates) {
        if (g.state != 0 || into < g.at) continue;
        bool in = fabsf(me.d - g.d) <= Race::SIM_GATE_HW;
        g.state = in ? 1 : 2;
        if (in) simHit++;
        sound::play(in ? "sim_gate" : "sim_miss", in ? 0.75f : 0.6f, 0);
    }
    if (into >= race.track.length) {      // the line: the lap is done
        simLap = me.lastLap; simLapBad = race.lapInvalid || me.lastLap <= 0;
        simEnd(true);
    }
}

// the best simulator lap at each circuit (simbest.txt: "<track id> <seconds> <gates>" a line each, the
// rain's as "<track id>_wet"); a lap off the track does not count
static void simKey(char* out, int n, int track, bool wet) { snprintf(out, n, "%s%s", TRACKS[track % TRACK_COUNT].id, wet ? "_wet" : ""); }

float Game::simBestAt(int track, int* gates, bool wet) {
    float best = 0;
    char key[40]; simKey(key, sizeof key, track, wet);
    if (FILE* f = fopen("simbest.txt", "rb")) {
        char id[40]; float s; int gt;
        while (fscanf(f, "%39s %f %d", id, &s, &gt) == 3)
            if (!strcmp(id, key) && s > 0 && (best <= 0 || s < best)) { best = s; if (gates) *gates = gt; }
        fclose(f);
    }
    return best;
}

void Game::simKeepBest(int track, float lap, int gates, bool wet) {
    std::vector<std::string> lines;
    char key[40]; simKey(key, sizeof key, track, wet);
    if (FILE* f = fopen("simbest.txt", "rb")) {
        char id[40]; float s; int gt;
        while (fscanf(f, "%39s %f %d", id, &s, &gt) == 3)
            if (strcmp(id, key)) { char l[80]; snprintf(l, sizeof l, "%s %.3f %d", id, s, gt); lines.push_back(l); }
        fclose(f);
    }
    char l[80]; snprintf(l, sizeof l, "%s %.3f %d", key, lap, gates); lines.push_back(l);
    if (FILE* f = fopen("simbest.txt", "wb")) { for (auto& s : lines) fprintf(f, "%s\n", s.c_str()); fclose(f); }
}

void Game::simEnd(bool done) {
    if (!simRun) return;
    simFinished = true; simDone = done;
    // the lap against this circuit's best (a valid lap only)
    simTrack = set.track; simNewBest = false;
    simPrevBest = simBestAt(simTrack, nullptr, simWet);
    if (done && !simLapBad && simLap > 0 && (simPrevBest <= 0 || simLap < simPrevBest)) { simNewBest = true; simKeepBest(simTrack, simLap, simHit, simWet); }
    simBoost = std::min(simBoostMax(), simHit * simGateBoost());
    if (done && career.active && career.canTest(RDT_SIM)) {
        simDept = career.rdTestDept(RDT_SIM);
        simLevel = career.rd[simDept].active + 1; simLeftBefore = career.rd[simDept].left;
        career.runTest(RDT_SIM, simBoost);
        simLeftAfter = career.rd[simDept].active >= 0 ? career.rd[simDept].left : 0;
        career.apply();
        career.save(eraSave("career", career.cls));
    }
    race.simGates.clear();
    leaveRace();
    simRun = false; ttMode = false;
    set = simSavedSet; careerMode = simSavedCareer;
    rndCarShown = -1;                     // (the hall's car was let go for the circuit)
    simBack = true;
    if (done) { screen = SCR_SIMRES; t = 0; }
    else { screen = SCR_RND; walker.scene = -1; t = 0; snprintf(note, sizeof note, "Simulator run called off: the rig is still free"); noteT = 3; }
}

// the line across the top while the run is on
void Game::drawSimHud() {
    if (!simRun || screen != SCR_RACE || !raceLoaded) return;
    gfx::setDepthTest(false); gfx::setBlend(true); gfx::bindTexture(nullptr);
    char b[96];
    int boost = (int)(std::min(simBoostMax(), simHit * simGateBoost()) * 100 + 0.5f), cap = (int)(simBoostMax() * 100 + 0.5f);
    int passed = 0; for (auto& g : race.simGates) if (g.state) passed++;
    snprintf(b, sizeof b, "SIMULATOR%s  GATES %d / %d   RESEARCH +%d%%%s", simWet ? " (RAIN)" : "", simHit, SIM_GATES, boost, boost >= cap ? " (MAX)" : "");
    float w = (float)R.font.width(b, 0.62f) + 16;
    gfx::drawFill2D(SCREEN_W / 2 - w / 2, 44, w, 14, RGBA(0, 30, 45, 200));
    R.font.drawCentre(SCREEN_W / 2, 46, b, RGBA(110, 230, 255), 0.62f);
    // (below the "YOUR CAR IN" box while the team still drives)
    if (passed == 0 && race.player().total < simT0) {
        const char* hint = "The timed lap starts at the line";
        float hy = race.handing() || race.handGo > 0 ? 106 : 60, hw = (float)R.font.width(hint, 0.55f) + 12;
        gfx::drawFill2D(SCREEN_W / 2 - hw / 2, hy - 1, hw, 12, RGBA(0, 0, 0, 150));
        R.font.drawCentre(SCREEN_W / 2, hy, hint, W_DIM, 0.55f);
    }
    gfx::setBlend(false); gfx::setDepthTest(true);
}

void Game::drawSimResult() {
    gfx::setDepthTest(false); gfx::setBlend(true); gfx::setFog(false, 0, 1, 0); gfx::bindTexture(nullptr);
    gfx::drawFill2D(0, 0, SCREEN_W, SCREEN_H, RGBA(8, 14, 22));
    gfx::drawFill2D(0, 22, SCREEN_W, 2, RGBA(60, 220, 255));
    R.font.drawCentre(SCREEN_W / 2, 30, simWet ? "SIMULATOR: QUALI RUN IN THE RAIN" : "SIMULATOR: QUALI RUN", RGBA(110, 230, 255), 1.0f);
    char b[96];
    const char* trk = TRACKS[simTrack % TRACK_COUNT].name;
    if (simLapBad) snprintf(b, sizeof b, "%s   lap invalid (off the track)", trk);
    else { char tm[16]; formatTime(tm, simLap); snprintf(b, sizeof b, "%s   lap %s", trk, tm); }
    R.font.drawCentre(SCREEN_W / 2, 50, b, W_WHITE, 0.7f);
    // the best simulator lap here
    if (simNewBest) R.font.drawCentre(SCREEN_W / 2, 64, simPrevBest > 0 ? "NEW BEST SIMULATOR LAP HERE" : "FIRST SIMULATOR LAP HERE: THE ONE TO BEAT", W_GOLD, 0.6f);
    else if (simPrevBest > 0) { char tm[16]; formatTime(tm, simPrevBest); snprintf(b, sizeof b, "best here %s", tm); R.font.drawCentre(SCREEN_W / 2, 64, b, W_DIM, 0.6f); }
    // the gates: one box each, green when driven through
    float bw = 22, gap = 6, x0 = SCREEN_W / 2 - (SIM_GATES * (bw + gap) - gap) / 2;
    for (int i = 0; i < SIM_GATES; i++)
        gfx::drawFill2D(x0 + i * (bw + gap), 82, bw, 14, i < simHit ? RGBA(80, 230, 120) : RGBA(70, 40, 40));
    snprintf(b, sizeof b, "Gates driven through: %d of %d", simHit, SIM_GATES);
    R.font.drawCentre(SCREEN_W / 2, 104, b, W_WHITE, 0.7f);
    int pct = (int)(simBoost * 100 + 0.5f);
    snprintf(b, sizeof b, "Research %d%% faster%s", pct, pct >= (int)(simBoostMax() * 100 + 0.5f) ? (simWet ? "  (the most a wet run can give)" : "  (the most a run can give)") : "");
    R.font.drawCentre(SCREEN_W / 2, 128, b, pct > 0 ? RGBA(80, 255, 140) : W_DIM, 0.85f);
    if (simDept >= 0) {
        if (simLeftAfter <= 0) snprintf(b, sizeof b, "%s level %d: done", RD_DEPT_NAMES[simDept], simLevel);
        else snprintf(b, sizeof b, "%s level %d: %d race%s to go (was %d)", RD_DEPT_NAMES[simDept], simLevel, simLeftAfter, simLeftAfter == 1 ? "" : "s", simLeftBefore);
        R.font.drawCentre(SCREEN_W / 2, 156, b, W_GOLD, 0.75f);
    }
    R.font.drawCentre(SCREEN_W / 2, SCREEN_H - 18, "X  back to R&D      SQUARE  best laps, every circuit", W_DIM, 0.7f);
    gfx::setBlend(false); gfx::setDepthTest(true);
}

void Game::updateWalkRnd(float dt, const Pad& p) {
    if (walker.scene != WALK_RND) walkRndLayout();
    if (rndStation >= 0 && (rndT += dt) > RND_TEST_LEN) { rndStation = -1; rndT = 0; }
    if (simAsk) {                    // at the simulator: dry or rain (the walker stands still meanwhile)
        idle = 0;
        if (pressed(p, &Pad::cross)) { startSimRun(false); return; }
        if (pressed(p, &Pad::square)) { startSimRun(true); return; }
        if (pressed(p, &Pad::circle)) simAsk = false;
        return;
    }
    walker.floorKind = FLOOR_HARD;   // (the footsteps' floor)
    walker.echo = 1.0f; walker.echoGap = 0.12f; walker.echoTaps = 2;   // the big bare R&D hall rings
    bool use = walker.update(dt, p, prev);
    if (walker.moving || fabsf(p.rstickX) > 0.15f || fabsf(p.rstickY) > 0.15f) idle = 0;
    // out of the hall, both ways: the R&D page, with the hall's notes cleared (a rig's message belongs
    // to the rig, not to the page it would otherwise still be showing)
    auto leave = [&]() {
        screen = SCR_CAREER; careerPage = 3; sel = RD_DEPTS + 1; careerFromRnd = false; t = 0;
        walker.scene = -1; note[0] = 0; noteT = 0; rndStation = -1; rndT = 0;
    };
    if (pressed(p, &Pad::circle)) { leave(); return; }      // O: back to the team's screens
    if (!use) return;
    int id = walker.stations[walker.nearSt].id;
    if (id == WST_RND_EXIT) { leave(); return; }
    if (id == WST_RND_OFFICE) {             // the office desk: the project screen, and O comes back here
        careerFromRnd = true; screen = SCR_CAREER; careerPage = 3; sel = 0; t = 0; walker.scene = -1;
        note[0] = 0; noteT = 0; rndStation = -1; rndT = 0;
        hqSay("rnd_office", "Projects. That's where the money goes.");
        return;
    }
    rndRunTest(id);
}

void Game::drawWalkRnd() {
    if (!rndBuilt) rndBuild();
    int carIdx = career.active ? career.carIndex() : eraFirstCar(era % ERA_COUNT);
    if (carIdx != rndCarShown) { R.freeCarsExcept(carIdx); rndCarShown = carIdx; }
    V3 eye, target;
    walker.camera(eye, target);
    V3 fwd = norm(target - eye);
    gfx::beginFrame(RGBA(26, 30, 38));
    M4 proj = M4::perspective(70.0f, (float)SCREEN_W / SCREEN_H, 0.05f, 120.0f), view = M4::lookDir(V3(0, 0, 0), fwd, V3(0, 0, 1));
    gfx::setProjection(proj); gfx::setView(view); clip::setMatrices(proj, view);
    gfx::setFog(false, 0, 1, 0);
    gfx::setDepthTest(true); gfx::setDepthWrite(true); gfx::setBlend(false);
    gfx::bindTexture(nullptr);
    clip::drawWorld(rndGeom.data(), (int)rndGeom.size(), M4::translate(V3(0, 0, 0) - eye));
    R.camRight = norm(cross(fwd, V3(0, 0, 1))); R.camUp = cross(R.camRight, fwd);
    M4 rel = M4::translate(V3(0, 0, 0) - eye);
    const bool tun = rndStation == WST_RND_TUNNEL, sim = rndStation == WST_RND_SIM;
    const bool shop = rndStation == WST_RND_SHOP, dyno = rndStation == WST_RND_DYNO;
    const float tt = rndT;
    // ---- the car in the tunnel, on its rolling road, nose to the fan
    R.drawCarModel(carIdx, rel * M4::translate(V3(0, 6.05f, 0.34f)) * M4::rotZ(PI_ * 0.5f), false);
    // the fan: a hub and its blades, turning while a test runs
    {
        float a = tun ? tt * 16.0f : 0.35f;
        M4 hub = rel * M4::translate(V3(0, 8.5f, 2.05f));
        R.box3D(hub, V3(-0.24f, -0.12f, -0.24f), V3(0.24f, 0.12f, 0.24f), RGBA(78, 84, 94));
        for (int k = 0; k < 6; k++) {
            M4 b = hub * M4::rotY(a + k * 0.5236f);
            R.box3D(b, V3(-1.25f, -0.03f, -0.13f), V3(1.25f, 0.03f, 0.13f), RGBA(122, 130, 142));
        }
    }
    // the glass of the test section, and the control room's screen
    gfx::setBlend(true); gfx::setDepthWrite(false);
    R.quad3D(rel * M4::basis(V3(1, 0, 0), V3(0, 0, 1), V3(0, -1, 0), V3(0, 3.28f, 2.1f)), -3.4f, -1.78f, 3.4f, 1.78f, RGBA(150, 200, 235, tun ? 52 : 34));
    if (tun) {      // the smoke, streaking back over the car
        for (int i = 0; i < 36; i++) {
            float ph = fmodf(tt * 0.5f + i * 0.137f, 1.0f);
            float y = 8.3f - ph * 4.4f;
            float x = -2.9f + fmodf(i * 0.61f, 5.8f);
            float z = 0.55f + fmodf(i * 0.37f, 2.9f);
            R.box3D(rel * M4::translate(V3(x, y, z)), V3(-0.02f, 0, -0.02f), V3(0.02f, 0.45f, 0.02f), RGBA(226, 236, 250, 110));
        }
    }
    gfx::setBlend(false); gfx::setDepthWrite(true);
    {
        M4 face = rel * M4::basis(V3(1, 0, 0), V3(0, 0, 1), V3(0, -1, 0), V3(4.35f, 2.89f, 1.05f));
        R.quad3D(face, -0.5f, -0.32f, 0.5f, 0.32f, tun ? RGBA(22, 48, 42) : RGBA(12, 16, 24));
        char b[24];
        rs(R, face, 0.17f, "WIND TUNNEL", 0.09f, RGBA(140, 200, 255));
        snprintf(b, sizeof b, tun ? "%.0f m/s" : "READY", tun ? 44.0f + 20.0f * sinf(tt * 1.7f) : 0.0f);
        rs(R, face, -0.02f, b, 0.14f, tun ? RGBA(160, 255, 190) : RGBA(150, 170, 190));
        snprintf(b, sizeof b, "CD %.2f", 0.74f + 0.05f * sinf(tt * 2.3f));
        rs(R, face, -0.2f, b, 0.09f, RGBA(160, 255, 190));
    }
    // ---- the whiteboard of projects (always up, the department levels and what is in the works)
    {
        M4 face = rel * M4::basis(V3(0, 1, 0), V3(0, 0, 1), V3(1, 0, 0), V3(-11.86f, 2.4f, 1.95f));
        rs(R, face, 0.62f, "R&D", 0.2f, RGBA(40, 60, 120));
        char b[48];
        for (int d = 0; d < RD_DEPTS; d++) {
            int lv = career.active ? career.rdLevel(d) : 0;
            if (career.active && career.rd[d].active >= 0) {
                const RdProj& q = career.rd[d];
                snprintf(b, sizeof b, "%s %d/5  %s%d: %d race%s", RD_DEPT_NAMES[d], lv, q.research ? "RES" : "LV", q.active + 1, q.left, q.left == 1 ? "" : "s");
            } else snprintf(b, sizeof b, "%s %d/5  idle", RD_DEPT_NAMES[d], lv);
            rs(R, face, 0.38f - d * 0.2f, b, 0.1f, career.active && career.ruleDept == d ? RGBA(190, 60, 40) : RGBA(40, 60, 120));
        }
    }
    // ---- the simulator's three screens and its wheel
    {
        char b[32];
        for (int k = 0; k < 3; k++) {
            M4 face = rel * M4::basis(V3(1, 0, 0), V3(0, 0, 1), V3(0, -1, 0), V3(7.6f + k * 1.3f, 7.75f, 2.35f));
            R.quad3D(face, -0.56f, -0.56f, 0.56f, 0.56f, sim ? RGBA(24, 44, 74) : RGBA(10, 14, 22));
            if (!sim) continue;
            if (k == 0) {
                rs(R, face, 0.3f, "SIM LAP", 0.1f, RGBA(140, 200, 255));
                snprintf(b, sizeof b, "1:%02d.%03d", 29 + (int)(tt * 0.3f) % 5, (int)fmodf(tt * 37.0f, 1000.0f));
                rs(R, face, 0.04f, b, 0.16f, RGBA(255, 255, 255));
                snprintf(b, sizeof b, "DELTA %+.2f", -0.18f + 0.05f * sinf(tt));
                rs(R, face, -0.24f, b, 0.09f, RGBA(160, 255, 190));
            } else if (k == 1) {
                rs(R, face, 0.4f, "STINT", 0.09f, RGBA(140, 200, 255));
                for (int i = 0; i < 10; i++) {
                    bool on = (int)(tt * 2.0f) % 10 >= i;
                    R.quad3D(face * M4::translate(V3(-0.42f + i * 0.09f, -0.05f, 0.004f)), 0, 0, 0.07f, 0.42f, on ? RGBA(90, 230, 120) : RGBA(40, 46, 56));
                }
                rs(R, face, -0.28f, "PIT CREW DRILL", 0.075f, RGBA(200, 220, 255));
            } else {
                rs(R, face, 0.32f, "STOP", 0.09f, RGBA(140, 200, 255));
                snprintf(b, sizeof b, "%.1f s", 20.8f - 1.4f * fminf(tt / RND_TEST_LEN, 1.0f));
                rs(R, face, 0.05f, b, 0.16f, RGBA(255, 255, 255));
                snprintf(b, sizeof b, "CREW %d", 1 + (int)(tt / 2.0f) % 3);
                rs(R, face, -0.24f, b, 0.09f, RGBA(200, 220, 255));
            }
        }
        M4 wheel = rel * M4::translate(V3(8.5f, 4.95f, 1.18f)) * M4::rotZ(0.4f) * M4::rotY(sim ? 0.3f * sinf(tt * 2.4f) : 0.0f);
        R.box3D(wheel, V3(-0.32f, -0.07f, -0.32f), V3(0.32f, 0.07f, 0.32f), RGBA(28, 30, 36));
    }
    // ---- the machine shop: the mill's head working, and its sparks
    {
        if (shop) {
            M4 head = rel * M4::translate(V3(8.85f, -5.85f, 1.95f + 0.03f * sinf(tt * 9.0f)));
            R.box3D(head, V3(0.02f, 0, 0.02f), V3(1.0f, 0.9f, 0.28f), RGBA(68, 74, 86));
            for (int i = 0; i < 26; i++) {
                float ph = fmodf(tt * 1.7f + i * 0.19f, 1.0f);
                float ang = i * 2.399f, sp = 0.7f + (i % 5) * 0.22f;
                float x = 9.45f + cosf(ang) * sp * ph;
                float y = -5.25f + sinf(ang) * sp * ph;
                float z = 1.45f + 0.9f * ph - 2.4f * ph * ph;
                R.box3D(rel * M4::translate(V3(x, y, z)), V3(-0.02f, -0.02f, -0.02f), V3(0.02f, 0.02f, 0.02f), RGBA(255, 210, 90, 230));
            }
        }
        M4 face = rel * M4::basis(V3(0, -1, 0), V3(0, 0, 1), V3(-1, 0, 0), V3(9.6f, -2.3f, 1.35f));
        R.quad3D(face, -0.28f, -0.2f, 0.28f, 0.2f, shop ? RGBA(20, 44, 36) : RGBA(12, 16, 24));
        rs(R, face, 0.06f, shop ? "PART 7/9" : "CNC", 0.09f, shop ? RGBA(160, 255, 190) : RGBA(150, 170, 190));
        if (shop) rs(R, face, -0.1f, "-0.04 kg", 0.07f, RGBA(160, 255, 190));
    }
    // ---- the test bench: the engine running, its extractor, and the dyno's screen
    {
        if (dyno) {
            M4 e = rel * M4::translate(V3(0.008f * sinf(tt * 55.0f), -0.006f * sinf(tt * 47.0f), 0));
            R.box3D(e, V3(-4.4f, -6.2f, 0.5f), V3(-3.0f, -4.7f, 1.2f), RGBA(80, 84, 94));
            gfx::setBlend(true); gfx::setDepthWrite(false);
            for (int i = 0; i < 6; i++) {
                float ph = fmodf(tt * 1.8f + i * 0.17f, 1.0f);
                R.box3D(rel * M4::translate(V3(-5.65f + 0.05f * sinf(i * 2.1f), -5.75f + 0.04f * cosf(i * 1.7f), 1.7f + ph * 0.9f)),
                        V3(-0.055f, -0.055f, -0.055f), V3(0.055f, 0.055f, 0.055f), RGBA(255, 150, 50, (u32)(200 * (1 - ph))));
            }
            gfx::setBlend(false); gfx::setDepthWrite(true);
        }
        M4 face = rel * M4::basis(V3(-1, 0, 0), V3(0, 0, 1), V3(0, 1, 0), V3(-2.75f, -3.45f, 1.1f));
        R.quad3D(face, -0.55f, -0.34f, 0.55f, 0.34f, RGBA(20, 22, 26));
        R.quad3D(face * M4::translate(V3(0, 0, 0.006f)), -0.5f, -0.29f, 0.5f, 0.29f, dyno ? RGBA(26, 48, 30) : RGBA(12, 16, 24));
        char b[24];
        snprintf(b, sizeof b, dyno ? "%d rpm" : "IDLE", dyno ? (int)(4200 + 2400 * (0.5f + 0.5f * sinf(tt * 2.0f))) : 0);
        rs(R, face, 0.09f, b, 0.1f, dyno ? RGBA(160, 255, 160) : RGBA(150, 170, 190));
        snprintf(b, sizeof b, dyno ? "%.0f kW" : "BENCH", dyno ? 470.0f + 24.0f * sinf(tt * 2.0f) : 0.0f);
        rs(R, face, -0.1f, b, 0.075f, dyno ? RGBA(160, 255, 160) : RGBA(150, 170, 190));
    }
    // ---- the stations: a marker and its label (with the rig's state)
    {
        char lab[64];
        for (int i = 0; i < (int)walker.stations.size(); i++) {
            const WalkStation& s = walker.stations[i];
            bool on = i == walker.nearSt;
            V3 m(s.x, s.y, s.labelZ);
            float dx = s.x - walker.x, dy = s.y - walker.y;
            if (!on && dx * dx + dy * dy > 400) continue;
            float ms = clampW(len(m - eye) / 7.0f, 1.0f, 4.0f);
            Walker::marker(R, M4::translate(m - eye) * M4::scale(ms, ms, ms), walker.t + i, on);
            int st = rndRig(s.id);
            if (st >= 0 && career.active && career.canTest(st)) snprintf(lab, sizeof lab, "%s  TEST READY", s.label);
            else if (st >= 0 && career.active && career.testUsed[st]) snprintf(lab, sizeof lab, "%s  USED", s.label);
            else snprintf(lab, sizeof lab, "%s", s.label);
            gfx::setBlend(true); gfx::setDepthTest(false);
            label3D(R, m + V3(0, 0, 0.3f), eye, fwd, lab, on);
            gfx::setBlend(false); gfx::setDepthTest(true);
        }
    }
    // the words
    {
        char info[64], prompt[96] = "";
        snprintf(info, sizeof info, "R&D HEADQUARTERS  -  %s", career.active ? TEAM_NAMES[career.name % TEAM_NAME_COUNT] : "no career");
        if (walker.nearSt >= 0) {
            const WalkStation& s = walker.stations[walker.nearSt];
            int st = rndRig(s.id);
            if (st >= 0 && career.active && career.canTest(st)) {
                int d = career.rdTestDept(st);       // (canTest: a project is running, so there is one)
                snprintf(prompt, sizeof prompt, "Run the test: %s level %d in %d race%s", RD_DEPT_NAMES[d], career.rd[d].active + 1, career.rd[d].left, career.rd[d].left == 1 ? "" : "s");
            } else if (st >= 0 && career.active && career.testUsed[st]) snprintf(prompt, sizeof prompt, "%s: used since the last race", s.label);
            else if (st >= 0) snprintf(prompt, sizeof prompt, "%s: nothing in the works", s.label);
            else snprintf(prompt, sizeof prompt, "%s", s.label);
        }
        walkHud(R, prompt[0] && !simAsk ? prompt : nullptr,
                walker.run ? "Move: d-pad / left stick   L: walk   Right stick: look   X: use   O: team screens"
                           : "Move: d-pad / left stick   L: run   Right stick: look   X: use   O: team screens", info);
    }
    if (simAsk) {                                     // the simulator: dry or rain
        gfx::setDepthTest(false); gfx::setBlend(true); gfx::bindTexture(nullptr);
        char b[96];
        const float x = SCREEN_W / 2 - 150, y = 78;
        gfx::drawFill2D(x, y, 300, 96, RGBA(8, 14, 22, 235));
        gfx::drawFill2D(x, y, 300, 2, RGBA(60, 220, 255));
        R.font.drawCentre(SCREEN_W / 2, y + 8, "SIMULATOR: QUALI LAP", RGBA(110, 230, 255), 0.85f);
        snprintf(b, sizeof b, "X  Dry: %d%% a gate, up to %d%%", (int)(SIM_GATE_BOOST * 100 + 0.5f), (int)(SIM_BOOST_MAX * 100 + 0.5f));
        R.font.draw(x + 24, y + 32, b, W_WHITE, 0.7f);
        snprintf(b, sizeof b, "SQUARE  Rain: %.1f%% a gate, up to %d%%", SIM_GATE_BOOST_WET * 100, (int)(SIM_BOOST_MAX_WET * 100 + 0.5f));
        R.font.draw(x + 24, y + 50, b, RGBA(120, 190, 255), 0.7f);
        R.font.drawCentre(SCREEN_W / 2, y + 76, "O  not now", W_DIM, 0.65f);
        gfx::setBlend(false); gfx::setDepthTest(true);
    }
    if (noteT > 0) {
        gfx::setDepthTest(false); gfx::setBlend(true);
        float w = R.font.width(note, 0.8f) + 20;      // (a dark pill: the room is white now)
        gfx::drawFill2D(SCREEN_W / 2 - w / 2, SCREEN_H - 38, w, 16, RGBA(8, 10, 14, 190));
        R.font.drawCentre(SCREEN_W / 2, SCREEN_H - 34, note, W_GOLD, 0.8f);
        gfx::setBlend(false); gfx::setDepthTest(true);
    }
    if (cfg.showFps) drawFps();
    finishFrame();
}

// ------------------------------------------------------------------ the pits on foot
// the local frame: x metres from the pit entry along the lap, y metres to the left of the centre line
V3 Game::walkPitWorld(float x, float y, float z) const { return race.track.world(race.pitIn + x, y, z); }

// the garages' furniture, built once per layout: one vertex list (relative to `sceneryOrigin`), one range
// per garage so far ones are left out; our garage's desks and the setup engineer's place
namespace {
std::vector<WorldVertex> scenery;
V3 sceneryOrigin;
struct SceneryRange { V3 centre; int first, count; };
std::vector<SceneryRange> sceneryRanges;
// our garage's desks: monitor centre (local x, y, z) facing -y (towards the car), what it shows
struct Desk { float x, y, z; int id; };
Desk desks[3]; int deskCount = 0;
float npcX = 0, npcY = 0;                  // the setup engineer
char engLabel[40] = "SETUP ENGINEER";      // her station's label, with the clean laps she has (updated each frame)
// our garage's furniture as boxes (local x, y, z), every one, for the line-of-sight test
struct Box3 { float x0, y0, z0, x1, y1, z1; };
std::vector<Box3> ourBoxes;
// does the segment p -> q pass through the box? (slabs)
bool segHits(const Box3& b, V3 p, V3 q) {
    float t0 = 0, t1 = 1;
    const float P[3] = {p.x, p.y, p.z}, D[3] = {q.x - p.x, q.y - p.y, q.z - p.z};
    const float lo[3] = {b.x0, b.y0, b.z0}, hi[3] = {b.x1, b.y1, b.z1};
    for (int i = 0; i < 3; i++) {
        if (fabsf(D[i]) < 1e-6f) { if (P[i] < lo[i] || P[i] > hi[i]) return false; continue; }
        float a = (lo[i] - P[i]) / D[i], c = (hi[i] - P[i]) / D[i];
        if (a > c) std::swap(a, c);
        t0 = fmaxf(t0, a); t1 = fminf(t1, c);
        if (t0 > t1) return false;
    }
    return true;
}
u32 shadeW(u32 c, float k) { return RGBA((int)((c & 255) * k), (int)(((c >> 8) & 255) * k), (int)(((c >> 16) & 255) * k)); }
}   // namespace

void Game::walkPitLayout() {
    Walker& w = walker;
    w.clear(); w.scene = WALK_PIT;
    w.boundsAreWalls = false;
    float hw = race.track.pts[0].hw;
    float wallD = hw + 2.3f, garage = race.boxD + 3.6f;
    int slots = GARAGES;
    float first = PIT_BOX0 - 7.5f, last = PIT_BOX0 + (slots - 1) * 16.0f + 7.5f;
    w.minX = first - 14; w.maxX = last + 14;
    w.minY = wallD + 0.25f; w.maxY = garage + 11.9f;
    const Car& me = race.player();
    int mine = pitSlot(me.def);
    // the furniture, in the world (relative to the origin), and as obstacles
    scenery.clear(); sceneryRanges.clear(); ourBoxes.clear();
    bool inOurs = false;
    sceneryOrigin = walkPitWorld(PIT_BOX0, garage, 0);
    auto box = [&](float x0, float y0, float z0, float x1, float y1, float z1, u32 col, bool solid) {
        V3 c[8];
        for (int i = 0; i < 8; i++) c[i] = walkPitWorld(i & 1 ? x1 : x0, i & 2 ? y1 : y0, i & 4 ? z1 : z0) - sceneryOrigin;
        static const int F[5][4] = {{4, 5, 7, 6}, {1, 3, 7, 5}, {0, 4, 6, 2}, {2, 6, 7, 3}, {0, 1, 5, 4}};   // (no bottom)
        static const float L[5] = {1.0f, 0.85f, 0.7f, 0.78f, 0.62f};
        for (int f = 0; f < 5; f++) {
            u32 k = shadeW(col, L[f]);
            const int* q = F[f];
            int idx[6] = {q[0], q[1], q[2], q[0], q[2], q[3]};
            for (int i : idx) scenery.push_back(WorldVertex{0, 0, k, c[i].x, c[i].y, c[i].z});
        }
        if (solid) w.boxes.push_back({x0, y0, x1, y1, z1});
        if (inOurs) ourBoxes.push_back({x0, y0, z0, x1, y1, z1});
    };
    const u32 DESK = RGBA(70, 74, 82), SCREEN = RGBA(18, 22, 30), CHEST = RGBA(190, 40, 36), RUBBER = RGBA(28, 28, 30), RIM = RGBA(150, 152, 158), RIG = RGBA(110, 116, 124);
    for (int team = 0; team < slots; team++) {
        float a = PIT_BOX0 + team * 16.0f - 7.5f, b = a + 15.0f, g = garage;
        int f0 = (int)scenery.size();
        // the garage's walls (the side wall and the pillar to the next one), its ceiling
        w.boxes.push_back({b, g, b + 1.0f, g + 12.0f, 4.6f});
        if (team == 0) w.boxes.push_back({a - 0.3f, g, a, g + 12.0f, 4.6f});
        w.roofs.push_back({a, g, b + 1.0f, g + 12.0f, 4.6f});
        // the team's pit wall stand: the desk with its screens, the raised floor behind it, posts, canopy
        float sa = a + 3.5f, sb = b - 3.5f, d0 = wallD + 0.25f, d1 = wallD + 2.5f;
        w.boxes.push_back({sa, d0, sb, d0 + 0.75f, 2.05f});
        w.boxes.push_back({sa, d0 + 0.75f, sb, d1, 0.5f});
        w.posts.push_back({sa + 0.06f, d1 - 0.05f, 0.08f});
        w.posts.push_back({sb + 0.06f, d1 - 0.05f, 0.08f});
        w.roofs.push_back({sa - 0.3f, d0 - 0.4f, sb + 0.3f, d1 + 0.3f, 3.0f});
        // furniture along the back wall: desks with monitors, a tool chest, tyre stacks, the fuel rig
        bool ours = team == mine;
        inOurs = ours;
        float deskXs[3] = {a + 2.5f, a + 7.5f, a + 12.5f};
        int nd = ours ? 3 : 1;
        for (int k = 0; k < nd; k++) {
            float dx = ours ? deskXs[k] : a + 2.5f;
            box(dx - 1.0f, g + 11.1f, 0, dx + 1.0f, g + 11.85f, 0.76f, DESK, true);
            box(dx - 0.53f, g + 11.45f, 0.98f, dx + 0.53f, g + 11.55f, 1.74f, SCREEN, false);     // the monitor, landscape (its picture drawn live on ours)
            box(dx - 0.06f, g + 11.55f, 0.76f, dx + 0.06f, g + 11.65f, 1.0f, DESK, false);
        }
        if (!ours) {
            box(a + 6.0f, g + 11.0f, 0, a + 7.3f, g + 11.85f, 1.05f, CHEST, true);
            box(a + 6.05f, g + 11.05f, 1.05f, a + 7.25f, g + 11.8f, 1.45f, shadeW(CHEST, 0.85f), false);
        } else box(a + 1.2f, g + 8.9f, 0, a + 2.4f, g + 9.8f, 1.05f, CHEST, true);   // (ours: by the side wall)
        for (int st = 0; st < 2; st++) {                       // two stacks of four tyres
            // ours: against the side wall between the tool chest and the desks, clear of the PIT PLANS
            // desk and the way to it (they stood in front of its monitor: the Vita report)
            float tx = ours ? b - 0.55f : b - 1.6f - st * 0.75f, ty = ours ? g + 8.75f + st * 0.8f : g + 11.3f;
            for (int k = 0; k < 4; k++) {
                float z = k * 0.3f;
                box(tx - 0.33f, ty - 0.33f, z, tx + 0.33f, ty + 0.33f, z + 0.28f, RUBBER, false);
                box(tx - 0.2f, ty - 0.2f, z + 0.28f, tx + 0.2f, ty + 0.2f, z + 0.3f, RIM, false);
            }
            w.posts.push_back({tx, ty, 0.36f});
        }
        box(a + 0.3f, g + 4.0f, 0, a + 0.9f, g + 4.7f, 1.8f, RIG, true);          // fuel rig by the side wall
        box(a + 0.35f, g + 4.05f, 1.8f, a + 0.85f, g + 4.65f, 2.0f, RGBA(230, 190, 40), false);
        int f1 = (int)scenery.size();
        sceneryRanges.push_back({walkPitWorld((a + b) * 0.5f, g + 6, 1), f0, f1 - f0});
        if (ours) {
            static const int IDS[3] = {WST_SETUP, WST_SESSION, WST_PLANS};
            static const char* LAB[3] = {"CAR SETUP", "SESSION", "PIT PLANS"};
            deskCount = 3;
            for (int k = 0; k < 3; k++) {
                desks[k] = {deskXs[k], g + 11.43f, 1.36f, IDS[k]};
                w.stations.push_back({deskXs[k], g + 10.45f, 1.0f, IDS[k], LAB[k], 2.25f});
            }
            // the setup engineer: a small desk with her laptop by the fuel-rig side wall. The two cars park
            // across the garage at a + 7.5 and a + 13.5 (boxS: the number's odd/even), nose to the lane,
            // from about g + 3 to g + 7.8 -- she and the tool chest used to stand by the far wall, inside
            // the second car (the Vita report); the strip between this wall and the first car is free
            npcX = a + 1.1f; npcY = g + 6.9f;
            box(a + 1.3f, g + 6.2f, 0, a + 1.9f, g + 7.6f, 0.76f, DESK, true);
            box(a + 1.45f, g + 6.7f, 0.76f, a + 1.8f, g + 7.1f, 0.79f, RGBA(40, 42, 48), false);       // laptop base
            box(a + 1.45f, g + 6.7f, 0.79f, a + 1.48f, g + 7.1f, 1.05f, RGBA(60, 110, 170), false);    // its screen
            w.posts.push_back({npcX, npcY, 0.28f});
            w.stations.push_back({a + 2.6f, g + 6.9f, 1.0f, WST_SETUPENG, engLabel, 2.3f});
        }
    }
    inOurs = false;
    gfx::flushCache(scenery.data(), (int)scenery.size() * (int)sizeof(WorldVertex));
    // our car in the garage: in at the driver's door
    float cx = race.pitRel(me.s), cy = me.d;
    w.obbs.push_back({cx, cy, -PI_ * 0.5f, me.def->lengthM * 0.5f, 1.0f});
    w.stations.push_back({cx + 1.35f, cy + 0.2f, 1.0f, WST_CAR, "GET IN", 2.0f});
    // and the pit wall: the plans can be made at our stand too
    float a = PIT_BOX0 + mine * 16.0f - 7.5f, b = a + 15.0f;
    float d0 = wallD + 0.25f, d1 = wallD + 2.5f;
    w.stations.push_back({(a + b) * 0.5f, (d0 + 0.75f + d1) * 0.5f, 2.1f, WST_PLANS, "PIT PLANS", 3.7f});
}

// (tests) the garage's desks: how many of the sight lines to their monitors pass through furniture.
// For each desk: from the focus camera, from where you stand at it (eye height) and from 3 m back
// (walking up to it); each to the monitor's centre. Prints what blocks what.
int Game::walkSightBlocked() const {
    int bad = 0;
    for (int k = 0; k < deskCount; k++) {
        const Desk& d = desks[k];
        V3 mon(d.x, d.y, d.z);
        V3 eyes[3] = {V3(d.x, d.y - 0.98f, d.z + 0.02f), V3(d.x, d.y - 0.98f, 1.65f), V3(d.x - 0.6f, d.y - 4.0f, 1.65f)};
        for (const V3& e : eyes)
            for (const Box3& b : ourBoxes) {
                bool own = fabsf((b.x0 + b.x1) * 0.5f - d.x) < 1.2f && b.y0 >= d.y - 0.4f;   // the desk, its stand and monitor
                if (own) continue;
                if (segHits(b, e, mon)) { bad++; sys::log("sight: desk %d blocked from (%.1f %.1f %.1f) by box x %.2f..%.2f y %.2f..%.2f z %.2f..%.2f\n", d.id, e.x, e.y, e.z, b.x0, b.x1, b.y0, b.y1, b.z0, b.z1); }
            }
    }
    // the setup engineer: from his station to him (head height)
    for (const Box3& b : ourBoxes) {
        V3 e(npcX + 1.5f, npcY, 1.65f), t(npcX, npcY, 1.55f);   // (from her station, on the garage side)
        bool own = b.x0 > npcX - 1.0f && b.y0 > npcY - 1.0f && b.y1 < npcY + 1.0f;   // his desk and laptop
        if (!own && segHits(b, e, t)) { bad++; sys::log("sight: the setup engineer blocked by box x %.2f..%.2f y %.2f..%.2f\n", b.x0, b.x1, b.y0, b.y1); }
    }
    // nothing of ours stands where either of the team's two cars parks (boxS: a + 7.5 and a + 13.5,
    // across the garage at garageD, nose to the lane), and neither does the engineer or her station
    {
        int mine = pitSlot(race.player().def);
        float a = PIT_BOX0 + mine * 16.0f - 7.5f, cy = race.garageD();
        float half = 0;
        for (const Car& c : race.cars) half = fmaxf(half, c.def->lengthM * 0.5f);
        for (int k = 0; k < 2; k++) {
            float cx = a + 7.5f + k * 6.0f;
            float x0 = cx - 1.05f, x1 = cx + 1.05f, y0 = cy - half, y1 = cy + half;
            for (const Box3& b : ourBoxes)
                if (b.z0 < 1.2f && b.x1 > x0 && b.x0 < x1 && b.y1 > y0 && b.y0 < y1) { bad++; sys::log("garage: box x %.2f..%.2f y %.2f..%.2f stands in car spot %d\n", b.x0, b.x1, b.y0, b.y1, k); }
            if (npcX > x0 - 0.3f && npcX < x1 + 0.3f && npcY > y0 - 0.3f && npcY < y1 + 0.3f) { bad++; sys::log("garage: the setup engineer stands in car spot %d\n", k); }
            for (const auto& st : walker.stations)
                if (st.id == WST_SETUPENG && st.x > x0 && st.x < x1 && st.y > y0 && st.y < y1) { bad++; sys::log("garage: the engineer's station is in car spot %d\n", k); }
        }
    }
    return bad;
}

void Game::walkPitBegin(bool climbOut) {
    // (only from the practice / qualifying garage: race stops run the called plan); climbOut: back in from
    // the track, so out of the car through its door -- a new session starts on foot already
    Car& me = race.player();
    walkGarage = true; walkFocus = -1; walkFocusK = 0;
    pitPlansLoad(race.era);
    walkPitLayout();
    float cx = race.pitRel(me.s), cy = me.d;
    walker.place(cx + 2.6f, cy + 1.2f, PI_);                 // out of the car, standing beside it
    walker.camYaw = PI_ - 0.6f;
    walkDoor = climbOut ? 2 : 0; walkDoorT = 0; me.doorHold = climbOut ? 1.0f : -1.0f;
    doorSeq = R.carHasDoors((int)(me.def - CARS)) ? DOOR_SEQ : STEP_SEQ;   // climbing out: the door opens, out, it shuts
    race.timeAccel = 1;
    screen = SCR_WALK; t = 0;
}

void Game::driveOut() {
    walkDoor = 0; race.player().doorHold = -1;
    if (!ttMode) setups.put(set.track, CARS[set.car].era, set.setup, race.playerChassis);
    walkFocus = -1;
    race.leaveGarage(set.setup); race.timeAccel = 1; screen = SCR_RACE; R.camInit = false;
}

// the setup engineer at her laptop: she reads the laps and offers one change (src/setupeng.h); the
// conversation has the pad until it's over: X takes the change, O leaves the car as it is
void Game::askSetupEngineer() {
    setupeng::Strategy st = setupeng::strategy(race);
    engUi.ask(set.setup, set.setup.tyre, parcFerme(), &st);
    walkFocus = WST_SETUPENG;
}

void Game::updateWalkPit(float dt, const Pad& p, bool onFoot) {
    {   // her label: the clean laps she has to work with (she needs two)
        int n = setupeng::cleanLaps();
        if (n < 2) snprintf(engLabel, sizeof engLabel, "SETUP ENGINEER  %d/2 clean laps", n);
        else snprintf(engLabel, sizeof engLabel, "SETUP ENGINEER  %d laps of data", n);
    }
    // the session carries on round us (our car waits in the garage)
    {
        int accel = (int)race.timeAccel;
        float STEP = accel >= 4 ? 1.0f / 30 : 1.0f / 60;
        accum += dt * accel;
        int guard = 0;
        while (accum >= STEP && guard++ < 40) { race.update(STEP, 0, 0, 0, 0, false); accum -= STEP; }
    }
    raceAudio();
    race.sfxEvents.clear();
    if (race.over) { finishRace(); return; }
    if (walker.scene != WALK_PIT) walkPitLayout();
    engUi.update(dt);
    walkFocusK += ((walkFocus >= 0 && walkFocus != WST_SETUPENG ? 1.0f : 0.0f) - walkFocusK) * fminf(1, dt * 5);
    if (pressed(p, &Pad::start)) { screen = SCR_PAUSE; sel = 0; return; }
    // getting in / out: the door opens (0.6 s), we step in / out (0.6 s), it shuts (0.6 s); X skips it
    if (walkDoor) {
        Car& me = race.player();
        walkDoorT += dt;
        bool skip = pressed(p, &Pad::cross);
        me.doorHold = walkDoorT < 1.2f * doorSeq / DOOR_SEQ ? 1.0f : 0.0f;
        if (skip || walkDoorT >= doorSeq) {
            if (skip) me.door = 0;
            me.doorHold = -1;
            if (walkDoor == 1) driveOut(); else walkDoor = 0;
        }
        return;
    }
    int dy = (pressed(p, &Pad::down) ? 1 : 0) - (pressed(p, &Pad::up) ? 1 : 0);
    int dx = (pressed(p, &Pad::right) ? 1 : 0) - (pressed(p, &Pad::left) ? 1 : 0);
    bool ok = pressed(p, &Pad::cross), back = pressed(p, &Pad::circle);
    // a desk in use: its menu has the pad (up / down rows, left / right values), O back on foot
    if (walkFocus >= 0) {
        if (walkFocus == WST_SETUP) {
            // the computer's "Ask the engineer" row: her offer takes X / O while it stands
            if (engUi.pending()) {
                if (ok) { if (engUi.accept(set.setup) && !ttMode) setups.put(set.track, CARS[set.car].era, set.setup, race.playerChassis); }
                else if (back) engUi.dismiss();
                return;
            }
            int keep = setupTab; setupTab = 0;
            int act = updateSetup(dx, dy, ok, false, true);
            setupTab = keep;
            if ((act == 1 || act == 2) && !race.mayDrive()) { race.message("Not in the Hyperpole top ten: watch, or skip the session", RGBA(255, 220, 80)); return; }
            if (act == 1) { driveOut(); return; }
            if (act == 2) { walkFocus = -1; race.flyingLap(set.setup); race.timeAccel = 1; screen = SCR_RACE; R.camInit = false; return; }
            if (act == 3) { walkFocus = -1; race.timeAccel = 1; race.endSession(); if (race.over) finishRace(); return; }
        } else if (walkFocus == WST_SESSION) {
            int tabs = dx + (pressed(p, &Pad::r) ? 1 : 0) - (pressed(p, &Pad::l) ? 1 : 0);
            if (tabs) sessionTab = sessionTab == 1 ? 2 : 1;
            if (sessionTab == 2 && pressed(p, &Pad::square)) timingOverall = !timingOverall;
        } else if (walkFocus == WST_SETUPENG) {
            if (engUi.pending()) {
                if (ok) { if (engUi.accept(set.setup) && !ttMode) setups.put(set.track, CARS[set.car].era, set.setup, race.playerChassis); }
                else if (back) { engUi.dismiss(); }
                return;
            }
            if (!engUi.open || back) walkFocus = -1;
            return;
        } else if (walkFocus == WST_PLANS) {
            updatePlans(dx, dy, ok, back);
            if (screen == SCR_WALK && planDone) { planDone = false; walkFocus = -1; }
            return;
        }
        if (back) walkFocus = -1;
        return;
    }
    if (!onFoot) return;
    // the cars nearby are in the way (turned boxes along the lane); ours stands in the garage
    while (walker.obbs.size() > 1) walker.obbs.pop_back();
    for (const Car& c : race.cars) {
        if (&c == &race.player()) continue;
        float rx = race.pitRel(c.s);
        if (rx < walker.minX - 5 || rx > walker.maxX + 5 || c.d < walker.minY - 3) continue;
        V3 t0 = walkPitWorld(rx, c.d, 0), t1 = walkPitWorld(rx + 1, c.d, 0), l1 = walkPitWorld(rx, c.d + 1, 0);
        float a = atan2f(dot(c.fwd, norm(l1 - t0)), dot(c.fwd, norm(t1 - t0)));
        walker.obbs.push_back({rx, c.d, a, c.def->lengthM * 0.5f, 1.0f});
    }
    walker.floorKind = walker.y < race.boxD + 3.6f ? FLOOR_TARMAC : FLOOR_HARD;   // (out of the garage: the pit lane's tarmac)
    walker.echo = 0;
    bool use = walker.update(dt, p, prev);
    int id = walker.nearSt >= 0 ? walker.stations[walker.nearSt].id : -1;
    if (!use) return;
    if (id == WST_CAR && !race.mayDrive()) race.message("Not in the Hyperpole top ten: watch, or skip the session", RGBA(255, 220, 80));
    else if (id == WST_CAR) {
        walkDoor = 1; walkDoorT = 0; race.player().doorHold = 1;   // the door opens, in we get
        doorSeq = R.carHasDoors((int)(race.player().def - CARS)) ? DOOR_SEQ : STEP_SEQ;   // (no door to watch: straight in)
    }   // the door opens, in we get
    else if (id == WST_SETUPENG) askSetupEngineer();
    else if (id == WST_SETUP || id == WST_SESSION || id == WST_PLANS) {
        walkFocus = id; planRow = 0; planDone = false; setupSel = 0;
        if (id == WST_SESSION && sessionTab != 2) sessionTab = 1;
    }
}

// ------------------------------------------------------------------ the pit plans
void Game::pitPlansLoad(int e) {
    if (pitPlansEra == e) return;
    pitPlansEra = e;
    // the defaults: 1 mediums and a full tank, 2 softs, 3 the driver change (hards), 4 intermediates
    static const int TY[PLANS] = {TY_MEDIUM, TY_SOFT, TY_HARD, TY_INTER};
    for (int i = 0; i < PLANS; i++) {
        PitPlan d; d.tyres = true; d.tyre = TY[i]; d.fuel = 1; d.repair = true;
        d.swapDriver = i == 2; d.nextDriver = i == 2 ? 1 : 0; d.aiDrives = d.nextDriver != 0;
        pitPlans[i] = d; pitPlanSet[i] = true;
    }
    FILE* f = fopen(eraSave("pitplans", e), "rb");
    if (!f) return;
    int head[2] = {0, 0};
    if (fread(head, 4, 2, f) == 2 && head[0] == 0x4E4C5050 && head[1] == PLANS) {   // "PPLN"
        for (int i = 0; i < PLANS; i++) {
            int v[6]; float fu;
            if (fread(v, 4, 6, f) != 6 || fread(&fu, 4, 1, f) != 1) break;
            pitPlanSet[i] = v[0] != 0;
            PitPlan& q = pitPlans[i];
            q.tyres = v[1] != 0; q.tyre = v[2] >= 0 && v[2] < TY_COUNT ? v[2] : TY_MEDIUM; q.repair = v[3] != 0;
            q.swapDriver = v[4] != 0; q.nextDriver = v[5] >= 0 && v[5] < DRIVERS_PER_CAR ? v[5] : 0;
            q.fuel = fu < 0 ? 0 : (fu > 1 ? 1 : fu); q.aiDrives = q.swapDriver && q.nextDriver != 0;
        }
    }
    fclose(f);
}

void Game::pitPlansSave() const {
    if (pitPlansEra < 0) return;
    FILE* f = fopen(eraSave("pitplans", pitPlansEra), "wb");
    if (!f) return;
    int head[2] = {0x4E4C5050, PLANS};
    fwrite(head, 4, 2, f);
    for (int i = 0; i < PLANS; i++) {
        const PitPlan& q = pitPlans[i];
        int v[6] = {pitPlanSet[i] ? 1 : 0, q.tyres ? 1 : 0, q.tyre, q.repair ? 1 : 0, q.swapDriver ? 1 : 0, q.nextDriver};
        fwrite(v, 4, 6, f); fwrite(&q.fuel, 4, 1, f);
    }
    fclose(f);
}

static const char* fuelClip(float f) {
    return f >= 0.9f ? "fuel_full" : f >= 0.65f ? "fuel_three_quarter" : f >= 0.4f ? "fuel_half" : f >= 0.2f ? "fuel_quarter" : f > 0 ? "fuel_splash" : "fuel_none";
}
static const char* fuelWords(float f) {
    return f >= 0.9f ? "fuel full" : f >= 0.65f ? "three-quarter fuel" : f >= 0.4f ? "half a tank" : f >= 0.2f ? "a quarter tank" : f > 0 ? "a splash of fuel" : "no fuel";
}
static const char* TYRE_CLIP[TY_COUNT] = {"tyres_soft", "tyres_medium", "tyres_hard", "tyres_inter", "tyres_wet"};
static const char* TYRE_WORDS[TY_COUNT] = {"four new softs", "four new mediums", "four new hards", "four new inters", "four new wets"};

// the pit radio's "Plan n" (game.cpp): called for the stop, read back by the engineer, box this lap
void Game::callPitPlan(int c) {
    if (c < 0 || c >= PLANS || !raceLoaded || race.session != SES_RACE || race.set.timeTrial) return;
    Car& me = race.player();
    if (me.finished || (me.pit == PIT_STOP && me.pitPhase >= 0)) { race.message("Not now - the stop's under way", RGBA(255, 160, 60)); return; }
    pitPlansLoad(race.era);
    radioQ.clear();
    char b[64];
    if (!pitPlanSet[c]) {
        snprintf(b, sizeof b, "Plan %d is empty - set it up in practice", c + 1);
        radioQ.push_back("16_plan_empty");
        race.message(b, RGBA(255, 160, 60));
        return;
    }
    pitPlanSel = c;
    // (behind the pace car the box call waits for the green: no pit entry on the formation lap)
    if (race.formation || race.countdown > 0) pitPlanArm = true;
    else if (me.pit == PIT_NONE) me.wantPit = true;
    const PitPlan& q = pitPlans[c];
    snprintf(b, sizeof b, "16_plan_%d", c + 1); radioQ.push_back(b);
    radioQ.push_back(q.tyres ? std::string("16_") + TYRE_CLIP[q.tyre] : std::string("16_tyres_none"));
    bool fuel = race.ep().refuel;
    if (fuel) radioQ.push_back(std::string("16_") + fuelClip(q.fuel));
    bool fix = q.repair && me.damage() > 0.01f;
    if (fix) radioQ.push_back("16_repair");
    radioQ.push_back(q.swapDriver ? "16_swap" : "16_no_swap");
    radioQ.push_back("16_box_plan");
    // the same as words on the screen (two lines: one line each in the message queue)
    char l1[64], l2[64];
    snprintf(l1, sizeof l1, "Plan %d: %s%s%s", c + 1, q.tyres ? TYRE_WORDS[q.tyre] : "tyres stay on", fuel ? ", " : "", fuel ? fuelWords(q.fuel) : "");
    snprintf(l2, sizeof l2, "%s%s - box this lap", fix ? "Fix the damage, " : "", q.swapDriver ? "driver change" : "you're staying in");
    race.message(l1, RGBA(255, 220, 60));
    race.message(l2, RGBA(255, 220, 60));
}

// the pit radio's "Cancel plan": the called plan (and its box call) off
void Game::cancelPitPlan() {
    if (!raceLoaded) return;
    Car& me = race.player();
    radioQ.clear();
    if (pitPlanSel < 0) { race.message("No plan called", RGBA(255, 160, 60)); return; }
    if (me.pit == PIT_STOP && me.pitPhase >= 0) { race.message("Too late - the stop's under way", RGBA(255, 160, 60)); return; }
    pitPlanSel = -1; pitPlanArm = false;
    if (me.pit == PIT_NONE) me.wantPit = false;
    radioQ.push_back("16_cancel");
    race.message("Copy, stop cancelled", RGBA(255, 220, 60));
}

void Game::pitPlanApply() {
    Car& me = race.player();
    PitPlan& pl = me.plan;
    const PitPlan& q = pitPlans[pitPlanSel < 0 ? 0 : pitPlanSel];
    pl.tyres = q.tyres; pl.tyre = q.tyre; pl.repair = q.repair;
    if (race.ep().refuel) pl.fuel = fminf(1.0f, fmaxf(q.fuel, fmaxf(me.fuel, 0.1f)));     // (never drained)
    // the driver: the plan's team-mate (or the next one who may still drive), else whoever is in
    int k = me.driver;
    if (q.swapDriver) {
        k = q.nextDriver;
        for (int tries = 0; tries < DRIVERS_PER_CAR && (k == me.driver || me.drv[k].hours >= MAX_DRIVE_H - 0.05f); tries++) k = (k + 1) % DRIVERS_PER_CAR;
    }
    pl.nextDriver = k; pl.swapDriver = k != me.driver; pl.aiDrives = k != 0;
    pitPlanSel = -1;
    race.releasePlayer();
    if (!pl.aiDrives) race.timeAccel = 1;
    else { mgrCam = 0; mgrSel = 0; mgrFocus = 1; mgrRow = 0; snprintf(note, sizeof note, "On the pit wall: you're managing the team"); noteT = 3.0f; }
}

void Game::radioTick() {
    if (pitPlanArm && raceLoaded && !race.formation && race.countdown <= 0) {      // the green: now the box call
        pitPlanArm = false;
        if (pitPlanSel >= 0 && race.player().pit == PIT_NONE) race.player().wantPit = true;
    }
    if (radioQ.empty() || sound::radioBusy()) return;
    std::string n = radioQ.front();
    radioQ.erase(radioQ.begin());
    sound::radio(n.c_str());          // (a clip not made yet: skipped, the words are on the screen)
}

// the plan editor at the engineer's place: which plan (1-4, as the pit radio lists them), its tyres, fuel,
// repairs and the driver for the next stint
void Game::updatePlans(int dx, int dy, bool ok, bool back) {
    const int ROWS = 8;          // plan, tyres, fuel, repair, driver, in use, let the engineer decide, done
    planRow = (planRow + dy + ROWS) % ROWS;
    PitPlan& q = pitPlans[planEdit];
    bool changed = false;
    if (dx) {
        switch (planRow) {
            case 0: planEdit = (planEdit + dx + PLANS) % PLANS; break;
            case 1: { int v = q.tyres ? q.tyre + 1 : 0; v = (v + dx + TY_COUNT + 1) % (TY_COUNT + 1); q.tyres = v > 0; if (v) q.tyre = v - 1; changed = true; break; }
            case 2: q.fuel = fminf(1, fmaxf(0, roundf(q.fuel * 10 + dx) / 10)); changed = true; break;
            case 3: q.repair = !q.repair; changed = true; break;
            case 4: { int v = q.swapDriver ? q.nextDriver : 0;      // 0 stay in, 1-2 a team-mate (k 1..2)
                      v = (v + dx + DRIVERS_PER_CAR) % DRIVERS_PER_CAR;
                      q.swapDriver = v != 0; q.nextDriver = v; q.aiDrives = v != 0; changed = true; break; }
            case 5: pitPlanSet[planEdit] = !pitPlanSet[planEdit]; changed = true; break;
            default: break;
        }
        if (planRow >= 1 && planRow <= 4) pitPlanSet[planEdit] = true;     // (editing a plan puts it in use)
    }
    if (ok && planRow == 5) { pitPlanSet[planEdit] = !pitPlanSet[planEdit]; changed = true; }
    if (ok && planRow == 6) {
        // the setup engineer fills all four from the laps so far (or her estimate before there are any);
        // each can still be changed by hand afterwards
        setupeng::Strategy st = setupeng::strategy(race);
        for (int i = 0; i < PLANS; i++) { pitPlans[i] = st.plan[i]; pitPlanSet[i] = true; }
        changed = true;
        char b[96]; snprintf(b, sizeof b, "Plans in. %s.", st.line[0]);
        engUi.announce(b);
    }
    if (changed) pitPlansSave();
    if (back || (ok && planRow == 7)) planDone = true;      // (back to walking: the desk lets go)
}

void Game::drawPlans() {
    gfx::setDepthTest(false); gfx::setBlend(true); gfx::setFog(false, 0, 1, 0);
    float x0 = SCREEN_W / 2 - 150, y0 = 36, w = 300, h = 216;
    gfx::drawFill2D(x0, y0, w, h, RGBA(8, 12, 20, 225));
    gfx::drawFill2D(x0, y0, w, 2, W_ACC);
    R.font.drawCentre(SCREEN_W / 2, y0 + 6, "PIT PLANS", W_WHITE, 1.1f);
    // the four plans (the pit radio's Plan 1-4)
    for (int i = 0; i < PLANS; i++) {
        float bx = x0 + 18 + i * 68, by = y0 + 28;
        u32 c = i == planEdit ? W_ACC : (pitPlanSet[i] ? RGBA(60, 70, 90) : RGBA(30, 34, 44));
        gfx::drawFill2D(bx, by, 60, 20, c);
        char b[8]; snprintf(b, sizeof b, "%d", i + 1);
        R.font.drawCentre(bx + 30, by + 3, b, i == planEdit ? RGBA(20, 20, 20) : W_WHITE, 0.9f);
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
        float y = y0 + 54 + r * 16;
        if (r == planRow) gfx::drawFill2D(x0 + 8, y - 2, w - 16, 15, RGBA(255, 150, 40, 220));
        u32 col = r == planRow ? RGBA(20, 20, 20) : (r >= 1 && r <= 4 && !pitPlanSet[planEdit] ? W_DIM : (r == 6 ? RGBA(150, 210, 255) : W_WHITE));
        R.font.drawCentre(SCREEN_W / 2, y, v[r], col, 0.74f);
    }
    // the engineer's strategy: when to stop, the tyres, the driver changes
    if (raceLoaded) {
        setupeng::Strategy st = setupeng::strategy(race);
        gfx::drawFill2D(x0 + 8, y0 + 183, w - 16, 1, RGBA(60, 70, 90));
        R.font.drawCentre(SCREEN_W / 2, y0 + 186, st.line[0], RGBA(150, 210, 255), 0.56f);
        char l2[150]; snprintf(l2, sizeof l2, "%s  |  %s", st.line[1], st.line[2]);
        R.font.drawCentre(SCREEN_W / 2, y0 + 196, l2, RGBA(150, 210, 255), 0.5f);
    }
    R.font.drawCentre(SCREEN_W / 2, y0 + h - 10, "In the race: the PIT RADIO (right stick left, or hold SELECT) calls a plan", W_DIM, 0.5f);
    gfx::drawFill2D(0, SCREEN_H - 18, SCREEN_W, 18, RGBA(0, 0, 0, 205));
    R.font.drawCentre(SCREEN_W / 2, SCREEN_H - 15, "UP/DOWN  row     LEFT/RIGHT  change     X  select     O  back to the pits", W_DIM, 0.6f);
    gfx::setBlend(false); gfx::setDepthTest(true);
}

Camera Game::walkPitCamera() const {
    V3 e, tg; walker.camera(e, tg);
    // at a desk: the camera goes round to look at its monitor
    if (walkFocus >= 0 && walkFocusK > 0.001f) {
        for (int k = 0; k < deskCount; k++) if (desks[k].id == walkFocus || (walkFocus == WST_PLANS && desks[k].id == WST_PLANS)) {
            V3 fe(desks[k].x, desks[k].y - 0.98f, desks[k].z + 0.02f), ft(desks[k].x, desks[k].y, desks[k].z);
            float s = walkFocusK * walkFocusK * (3 - 2 * walkFocusK);
            e = e + (fe - e) * s; tg = tg + (ft - tg) * s;
        }
    }
    Camera c;
    c.eye = walkPitWorld(e.x, e.y, e.z);
    c.fwd = norm(walkPitWorld(tg.x, tg.y, tg.z) - c.eye);
    c.up = V3(0, 0, 1); c.fov = 70;
    // getting in (out: the same backwards): look at the seat while the door opens, into the cockpit, the
    // door shuts behind us
    if (walkDoor) {
        const Car& me = race.player();
        int idx = (int)(me.def - CARS);
        M4 place = M4::basis(me.fwd, me.left, me.up, me.pos);
        V3 eyeC = place.point(R.carLoaded[idx] ? R.cockpitEye(idx) : V3(0, 0, 0.95f));
        V3 fwdC = norm(me.fwd - me.up * 0.10f);
        float u = (walkDoor == 1 ? walkDoorT : doorSeq - walkDoorT) * (DOOR_SEQ / doorSeq);
        auto ease = [](float k) { k = clampW(k, 0, 1); return k * k * (3 - 2 * k); };
        V3 seat = norm(eyeC - c.eye);
        if (u < 0.6f) c.fwd = norm(c.fwd + (seat - c.fwd) * ease(u / 0.6f));
        else {
            float k = ease((u - 0.6f) / 0.6f);
            c.eye = c.eye + (eyeC - c.eye) * k;
            c.fwd = norm(seat + (fwdC - seat) * k);
        }
    }
    return c;
}

void Game::drawWalkPit() {
    gfx::beginFrame(R.skyColour(race));
    Camera c = walkPitCamera();
    R.mirrorsLive = false;
    R.sceneNear = 0.12f;                 // (first person: the walls and the desks come close)
    // on foot the other cars are parked in their garages, seen past the walls and through the doors: the
    // race's own levels of detail are plenty (the PC's further-out close-up models are for the track)
    Perf keepPerf = perf;
    if (perf.lodBias > 1.0f) perf.lodBias = 1.0f;
    // well inside our garage (2 m back from its door line), the other garages' cars and crews are behind its
    // side walls: not drawn. At the door and out in the pit lane, everything is
    {
        V3 we, wt; walker.camera(we, wt);
        R.walkInGarage = !walkDoor && we.y > race.boxD + 3.6f + 2.0f;
    }
    R.drawScene(race, c, false);
    R.walkInGarage = false;
    perf = keepPerf;
    R.sceneNear = 0.8f;
    M4 proj = M4::perspective(c.fov, (float)SCREEN_W / SCREEN_H, 0.12f, 1600.0f), view = M4::lookDir(V3(0, 0, 0), c.fwd, c.up);
    // (at a desk the monitor is close: the near plane comes in, the depth from the scene no longer matters there)
    gfx::setProjection(proj); gfx::setView(view); clip::setMatrices(proj, view);
    gfx::setFog(false, 0, 1, 0);
    gfx::setDepthTest(true); gfx::setDepthWrite(true); gfx::setBlend(false);
    gfx::bindTexture(nullptr);
    R.camRight = norm(cross(c.fwd, V3(0, 0, 1))); R.camUp = cross(R.camRight, c.fwd);
    // the garages' furniture: the near ones (far ones aren't seen inside their garages anyway)
#ifdef PLATFORM_DESKTOP
    float farD = 90.0f;
#else
    float farD = 45.0f;          // (the Vita: only the garages close by)
#endif
    for (const SceneryRange& r : sceneryRanges) {
        float dr = len(r.centre - c.eye);
        if (dr >= farD) continue;
        // (cut against the near plane on the CPU only in the garage we stand in: the rest goes straight
        // to the GPU, which keeps it in a buffer)
        if (dr < 12) clip::drawWorld(scenery.data() + r.first, r.count, M4::translate(sceneryOrigin - c.eye));
        else gfx::drawWorld(scenery.data() + r.first, r.count, PRIM_TRIANGLES, M4::translate(sceneryOrigin - c.eye));
    }
    // the setup engineer, the markers over the stations (first person: no body of our own)
    {
        Walker npc; npc.x = npcX; npc.y = npcY; npc.t = race.time; npc.helmet = false;
        V3 at = walkPitWorld(npcX, npcY, 0), ahead = walkPitWorld(npcX + 0.5f, npcY, 0);   // (she faces into the garage)
        V3 f = norm(ahead - at), l = norm(cross(V3(0, 0, 1), f));
        if (len(at - c.eye) < 60) npc.draw(R, M4::translate(at - c.eye) * M4::basis(f, l, V3(0, 0, 1), V3(0, 0, 0)), RGBA(38, 40, 48), RGBA(230, 230, 235));
    }
    // our desks' monitors: the setup and session screens live on them
    for (int k = 0; k < deskCount; k++) {
        V3 pos = walkPitWorld(desks[k].x, desks[k].y, desks[k].z);
        V3 n = norm(walkPitWorld(desks[k].x, desks[k].y - 1, desks[k].z) - pos);
        float d = len(pos - c.eye);
        if (d > 14) continue;
        int which = desks[k].id == WST_SETUP ? 0 : (desks[k].id == WST_SESSION ? 1 : 2);
        drawGarageDesk(which, pos, n, c.eye, d < 7 || walkFocus == desks[k].id);
        gfx::setProjection(proj); gfx::setView(view);
        gfx::setDepthTest(true); gfx::setDepthWrite(true); gfx::setBlend(false); gfx::bindTexture(nullptr);
    }
    char lab[48] = "";
    if (walkFocus < 0 && !walkDoor) for (int i = 0; i < (int)walker.stations.size(); i++) {
        const WalkStation& s = walker.stations[i];
        bool on = i == walker.nearSt;
        V3 m = walkPitWorld(s.x, s.y, s.labelZ);
        float dist = sqrtf((s.x - walker.x) * (s.x - walker.x) + (s.y - walker.y) * (s.y - walker.y));
        if (!on && dist > 20) continue;
        float ms = clampW(len(m - c.eye) / 7.0f, 1.0f, 4.0f);   // (seen from far off: bigger)
        Walker::marker(R, M4::translate(m - c.eye) * M4::scale(ms, ms, ms), walker.t + i, on);
        if (on) snprintf(lab, sizeof lab, "%s", s.label);
        else snprintf(lab, sizeof lab, "%s  %.0f m", s.label, dist);
        gfx::setBlend(true); gfx::setDepthTest(false);
        label3D(R, m + V3(0, 0, 0.30f), c.eye, c.fwd, lab, on);
        gfx::setBlend(false); gfx::setDepthTest(true);
    }
    R.drawNight(race, 0);
    gfx::setProjection(proj); gfx::setView(view);
    gfx::setFog(false, 0, 1, 0);
    R.drawBeam(race, c);
    R.drawEffects(race, c);
    {   // under the pit building's roof (anywhere back from the garage doors) it doesn't rain
        V3 we, wt; walker.camera(we, wt);
        R.sheltered = we.y > race.boxD + 3.6f;
        R.drawWeather(race, false);
        R.sheltered = false;
    }
    // the words (or the plan editor, framed over its monitor)
    if (walkFocus == WST_PLANS) walkHud(R, nullptr, "UP / DOWN  row     LEFT / RIGHT  change     X  select     O  back", nullptr);   // (the editor is on the monitor)
    else if (walkFocus == WST_SETUPENG || (engUi.open && engUi.sub[0])) {
        walkHud(R, nullptr, engUi.pending() ? "X  make the change     O  leave it" : "", engUi.sub[0] ? "SETUP ENGINEER" : nullptr);
        if (engUi.sub[0]) {      // her words, as subtitles
            gfx::setDepthTest(false); gfx::setBlend(true);
            float w = fminf(SCREEN_W - 20.0f, R.font.width(engUi.sub, 0.72f) + 20);
            gfx::drawFill2D(SCREEN_W / 2 - w / 2, SCREEN_H - 62, w, 20, RGBA(0, 0, 0, 180));
            R.font.drawCentre(SCREEN_W / 2, SCREEN_H - 59, engUi.sub, W_WHITE, 0.72f);
            gfx::setBlend(false); gfx::setDepthTest(true);
        }
    }
    else if (walkDoor) walkHud(R, nullptr, "X  skip", nullptr);
    else if (walkFocus >= 0) {
        walkHud(R, nullptr, walkFocus == WST_SESSION ? "LEFT / RIGHT  weather / timing     SQUARE  class / overall     O  back"
                                                     : "UP / DOWN  row     LEFT / RIGHT  change     X  select     O  back", nullptr);
    } else {
        char info[64]; snprintf(info, sizeof info, "%s  #%d", race.hyperpole ? "HYPERPOLE  GARAGE" : (race.session == SES_QUALI ? "QUALIFYING  GARAGE" : "PRACTICE  GARAGE"), race.player().number);
        const char* prompt = walker.nearSt >= 0 ? walker.stations[walker.nearSt].label : nullptr;
        walkHud(R, prompt, walker.run ? "Move: d-pad / left stick   L: walk   Right stick: look   X: use   START: pause"
                                      : "Move: d-pad / left stick   L: run   Right stick: look   X: use   START: pause", info);
    }
    if (noteT > 0) {
        gfx::setDepthTest(false); gfx::setBlend(true);
        float w = R.font.width(note, 0.8f) + 20;      // (a dark pill: the room is white now)
        gfx::drawFill2D(SCREEN_W / 2 - w / 2, SCREEN_H - 38, w, 16, RGBA(8, 10, 14, 190));
        R.font.drawCentre(SCREEN_W / 2, SCREEN_H - 34, note, W_GOLD, 0.8f);
        gfx::setBlend(false); gfx::setDepthTest(true);
    }
    if (cfg.showFps) drawFps();
    finishFrame();
}
