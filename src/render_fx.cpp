// Race extras on screen: the pit lane (wall, garages, crews, fuel rig), parts that come off the cars,
// smoke / spray / carbon shards, the safety car, night lighting, rain and lightning, TV cameras,
// and the race-control part of the HUD (flags, messages, tyres / fuel / damage).
#include <algorithm>
#include "render.h"
#include "settings.h"
extern const float FRONT_W[ERA_COUNT];     // (render.cpp) the front tyres are narrower
#include "clip.h"
#include <cstdio>
#include <cstring>
#include <vector>

static const float ASPECT = (float)SCREEN_W / SCREEN_H;

// ------------------------------------------------------------------ cars come apart
// Each car model is re-ordered at load time into body / nose / rear wing triangles so the nose and
// wing can be left off (and drawn flying through the air) once they break.
void Renderer::splitCar(int idx) {
    Model& m = carModel[idx];
    for (int li = 0; li < m.lodCount && li < 4; li++) {
        ModelLod& lod = m.lod[li];
        ModelVertex* v = (ModelVertex*)lod.verts;
        int n = (lod.count - lod.glass) / 3;      // the glass stays where it is, at the end
        const float k = 1.0f / 32768.0f;
        float zBot = m.offset[2] - m.scale[2], zTop = m.offset[2] + m.scale[2];
        std::vector<ModelVertex> body, nose, wing;
        body.reserve(lod.count);
        // (the PC's normals, 'EMN1', 4 bytes a vertex: re-ordered with their vertices)
        uint32_t* nv = (uint32_t*)lod.normals;
        std::vector<uint32_t> nBody, nNose, nWing;
        V3 nc(0, 0, 0), wc(0, 0, 0);
        for (int t = 0; t < n; t++) {
            V3 c(0, 0, 0);
            for (int j = 0; j < 3; j++) {
                const ModelVertex& q = v[t * 3 + j];
                c += V3(q.x * k * m.scale[0] + m.offset[0], q.y * k * m.scale[1] + m.offset[1], q.z * k * m.scale[2] + m.offset[2]);
            }
            c = c * (1.0f / 3);
            auto& dst = c.x > m.offset[0] + m.scale[0] * 0.78f ? nose
                      : (c.x < m.offset[0] - m.scale[0] * 0.70f && c.z > zBot + (zTop - zBot) * 0.55f) ? wing : body;
            for (int j = 0; j < 3; j++) dst.push_back(v[t * 3 + j]);
            if (nv) {
                auto& nd = &dst == &nose ? nNose : (&dst == &wing ? nWing : nBody);
                for (int j = 0; j < 3; j++) { uint32_t q; memcpy(&q, nv + t * 3 + j, 4); nd.push_back(q); }
            }
            if (&dst == &nose) nc += c; else if (&dst == &wing) wc += c;
        }
        PartSplit& ps = split[idx][li];
        ps.body = (int)body.size();
        ps.noseFirst = ps.body; ps.noseCount = (int)nose.size();
        ps.wingFirst = ps.noseFirst + ps.noseCount; ps.wingCount = (int)wing.size();
        ps.glassFirst = lod.count - lod.glass; ps.glassCount = lod.glass;
        ps.noseC = ps.noseCount ? nc * (3.0f / ps.noseCount) : V3(m.scale[0], 0, 0.4f);
        ps.wingC = ps.wingCount ? wc * (3.0f / ps.wingCount) : V3(-m.scale[0], 0, 1.0f);
        memcpy(v, body.data(), body.size() * sizeof(ModelVertex));
        if (!nose.empty()) memcpy(v + ps.noseFirst, nose.data(), nose.size() * sizeof(ModelVertex));
        if (!wing.empty()) memcpy(v + ps.wingFirst, wing.data(), wing.size() * sizeof(ModelVertex));
        gfx::flushCache(v, lod.count * (int)sizeof(ModelVertex));
        if (nv) {
            memcpy(nv, nBody.data(), nBody.size() * 4);
            if (!nNose.empty()) memcpy(nv + ps.noseFirst, nNose.data(), nNose.size() * 4);
            if (!nWing.empty()) memcpy(nv + ps.wingFirst, nWing.data(), nWing.size() * 4);
            gfx::attachNormals(lod.verts, lod.normals, lod.count);      // (the flush above forgot them)
        }
    }
}

// ------------------------------------------------------------------ pit lane
static void addBox(std::vector<WorldVertex>& o, const V3& a, const V3& b, const V3& c, const V3& d, u32 col) {
    WorldVertex A{0, 0, col, a.x, a.y, a.z}, B{0, 0, col, b.x, b.y, b.z}, C{0, 0, col, c.x, c.y, c.z}, D{0, 0, col, d.x, d.y, d.z};
    o.push_back(A); o.push_back(B); o.push_back(C); o.push_back(A); o.push_back(C); o.push_back(D);
}

void Renderer::buildPit(const Race& r) {
    pitVerts.clear();
    const Track& t = r.track;
    pitOrigin = t.world(r.pitIn, r.laneD);
    float hw = t.pts[0].hw;
    float wallD = hw + 2.3f, laneOut = r.boxD + 3.0f, garage = r.boxD + 3.6f;
    auto P = [&](float rel, float d, float z) { V3 p = t.world(r.pitIn + rel, d, z); return p - pitOrigin; };
    float wallFrom = r.pitRel(r.pitWallFrom), wallTo = r.pitRel(r.pitWallTo);
    const float STEP = 10;
    for (float a = -20; a < PIT_LANE_LEN + 20; a += STEP) {
        float b = a + STEP;
        // lane surface (narrower at the entry / exit), white line along the wall
        float in0 = a < wallFrom ? hw + 0.3f : wallD + 0.3f, in1 = b < wallFrom ? hw + 0.3f : wallD + 0.3f;
        if (a > wallTo) in0 = hw + 0.3f;
        if (b > wallTo) in1 = hw + 0.3f;
        addBox(pitVerts, P(a, in0, 0.07f), P(a, laneOut, 0.07f), P(b, laneOut, 0.07f), P(b, in1, 0.07f), RGBA(74, 76, 80));
        // the fast lane / working lane line
        addBox(pitVerts, P(a, r.laneD + 2.2f, 0.09f), P(a, r.laneD + 2.4f, 0.09f), P(b, r.laneD + 2.4f, 0.09f), P(b, r.laneD + 2.2f, 0.09f), RGBA(230, 230, 230));
        if (a >= wallFrom && b <= wallTo) {
            // pit wall: road side, top, lane side (painted in blocks)
            u32 c1 = ((int)(a / STEP) & 1) ? RGBA(205, 205, 200) : RGBA(190, 40, 40);
            addBox(pitVerts, P(a, wallD - 0.25f, 0), P(b, wallD - 0.25f, 0), P(b, wallD - 0.25f, 1.1f), P(a, wallD - 0.25f, 1.1f), c1);
            addBox(pitVerts, P(a, wallD - 0.25f, 1.1f), P(b, wallD - 0.25f, 1.1f), P(b, wallD + 0.25f, 1.1f), P(a, wallD + 0.25f, 1.1f), RGBA(225, 225, 220));
            addBox(pitVerts, P(a, wallD + 0.25f, 1.1f), P(b, wallD + 0.25f, 1.1f), P(b, wallD + 0.25f, 0), P(a, wallD + 0.25f, 0), RGBA(160, 160, 158));
            // debris fence on top
            addBox(pitVerts, P(a, wallD, 1.1f), P(b, wallD, 1.1f), P(b, wallD, 3.4f), P(a, wallD, 3.4f), RGBA(120, 130, 140, 255));
        }
    }
    // floodlight posts on the pit wall, every 40 m: an 8 m pole, an arm over the lane and the lamp head
    // (lit at night by drawPitGlow; pitLightRel keeps where they stand)
    pitLightRel.clear();
    for (float a = wallFrom + 12; a < wallTo - 6; a += PIT_LIGHT_STEP) {
        pitLightRel.push_back(a);
        u32 pole = RGBA(64, 68, 76), head = RGBA(36, 38, 44);
        addBox(pitVerts, P(a - 0.12f, wallD, 1.1f), P(a + 0.12f, wallD, 1.1f), P(a + 0.12f, wallD, PIT_LIGHT_H), P(a - 0.12f, wallD, PIT_LIGHT_H), pole);
        addBox(pitVerts, P(a, wallD - 0.12f, 1.1f), P(a, wallD + 0.12f, 1.1f), P(a, wallD + 0.12f, PIT_LIGHT_H), P(a, wallD - 0.12f, PIT_LIGHT_H), pole);
        addBox(pitVerts, P(a - 0.08f, wallD, PIT_LIGHT_H - 0.1f), P(a + 0.08f, wallD, PIT_LIGHT_H - 0.1f), P(a + 0.08f, wallD + PIT_LIGHT_ARM, PIT_LIGHT_H - 0.1f), P(a - 0.08f, wallD + PIT_LIGHT_ARM, PIT_LIGHT_H - 0.1f), pole);
        float hd = wallD + PIT_LIGHT_ARM;
        addBox(pitVerts, P(a - 0.6f, hd - 0.35f, PIT_LIGHT_H - 0.25f), P(a + 0.6f, hd - 0.35f, PIT_LIGHT_H - 0.25f), P(a + 0.6f, hd + 0.35f, PIT_LIGHT_H - 0.25f), P(a - 0.6f, hd + 0.35f, PIT_LIGHT_H - 0.25f), head);   // its glass, underneath
        addBox(pitVerts, P(a - 0.6f, hd - 0.35f, PIT_LIGHT_H), P(a + 0.6f, hd - 0.35f, PIT_LIGHT_H), P(a + 0.6f, hd + 0.35f, PIT_LIGHT_H), P(a - 0.6f, hd + 0.35f, PIT_LIGHT_H), head);
        addBox(pitVerts, P(a - 0.6f, hd - 0.35f, PIT_LIGHT_H - 0.25f), P(a + 0.6f, hd - 0.35f, PIT_LIGHT_H - 0.25f), P(a + 0.6f, hd - 0.35f, PIT_LIGHT_H), P(a - 0.6f, hd - 0.35f, PIT_LIGHT_H), head);
        addBox(pitVerts, P(a - 0.6f, hd + 0.35f, PIT_LIGHT_H - 0.25f), P(a + 0.6f, hd + 0.35f, PIT_LIGHT_H - 0.25f), P(a + 0.6f, hd + 0.35f, PIT_LIGHT_H), P(a - 0.6f, hd + 0.35f, PIT_LIGHT_H), head);
    }
    // garages: one 16 m box per team of this era (+ the career team), door in the team colour
    int era = r.era;
    for (int team = 0; team < GARAGES; team++) {
        float a = PIT_BOX0 + team * 16.0f - 7.5f, b = a + 15.0f;
        const CarDef& cd = garageCar(team, era);
        u32 door = cd.colour | 0xFF000000u;
        // open garage: team-colour lintel over the door, floor, side and back walls, ceiling
        addBox(pitVerts, P(a, garage, 3.6f), P(b, garage, 3.6f), P(b, garage, 4.6f), P(a, garage, 4.6f), door);
        addBox(pitVerts, P(a, garage, 0.03f), P(b, garage, 0.03f), P(b, garage + 12, 0.03f), P(a, garage + 12, 0.03f), RGBA(120, 124, 132));
        addBox(pitVerts, P(a, garage, 0), P(a, garage + 12, 0), P(a, garage + 12, 4.6f), P(a, garage, 4.6f), RGBA(200, 204, 212));
        addBox(pitVerts, P(a, garage + 11.9f, 0), P(b, garage + 11.9f, 0), P(b, garage + 11.9f, 4.6f), P(a, garage + 11.9f, 4.6f), RGBA(176, 180, 190));
        addBox(pitVerts, P(a + 1, garage + 11.85f, 1.2f), P(b - 1, garage + 11.85f, 1.2f), P(b - 1, garage + 11.85f, 1.7f), P(a + 1, garage + 11.85f, 1.7f), door);
        addBox(pitVerts, P(a, garage, 4.6f), P(b, garage, 4.6f), P(b, garage + 12, 4.6f), P(a, garage + 12, 4.6f), RGBA(150, 152, 158));
        addBox(pitVerts, P(a, garage + 12, 0), P(b + 1, garage + 12, 0), P(b + 1, garage + 12, 4.6f), P(a, garage + 12, 4.6f), RGBA(120, 122, 128));
        addBox(pitVerts, P(b, garage, 0), P(b + 1, garage, 0), P(b + 1, garage, 4.6f), P(b, garage, 4.6f), RGBA(230, 230, 232));
        // the side wall on the far side too: without it a slot a metre wide stood open between this garage and
        // the next (sky over it, the grass under it, the next team's car through it)
        addBox(pitVerts, P(b, garage + 12, 0), P(b, garage, 0), P(b, garage, 4.6f), P(b, garage + 12, 4.6f), RGBA(200, 204, 212));
        // the team's pit wall stand opposite its garage: a raised floor behind the wall, the desk and
        // its screens facing the track, a canopy with the team's colour along its edge
        {
            float sa = a + 3.5f, sb = b - 3.5f, d0 = wallD + 0.25f, d1 = wallD + 2.5f;
            u32 dark = RGBA(34, 36, 40), grey = RGBA(150, 152, 158);
            addBox(pitVerts, P(sa, d0, 0.5f), P(sb, d0, 0.5f), P(sb, d1, 0.5f), P(sa, d1, 0.5f), RGBA(95, 98, 104));     // floor
            addBox(pitVerts, P(sa, d1, 0), P(sb, d1, 0), P(sb, d1, 0.5f), P(sa, d1, 0.5f), grey);                       // its edge
            addBox(pitVerts, P(sa, d0 + 0.75f, 1.35f), P(sb, d0 + 0.75f, 1.35f), P(sb, d0 + 0.75f, 0.5f), P(sa, d0 + 0.75f, 0.5f), dark);  // desk front
            addBox(pitVerts, P(sa, d0, 1.35f), P(sb, d0, 1.35f), P(sb, d0 + 0.75f, 1.35f), P(sa, d0 + 0.75f, 1.35f), RGBA(58, 60, 66));   // desk top
            for (float m = sa + 0.6f; m + 1.1f < sb; m += 1.4f)      // the screens, facing the engineers
                addBox(pitVerts, P(m, d0 + 0.3f, 1.4f), P(m + 1.1f, d0 + 0.3f, 1.4f), P(m + 1.1f, d0 + 0.3f, 2.05f), P(m, d0 + 0.3f, 2.05f), RGBA(40, 90, 140));
            for (float x : {sa, sb})                                   // posts
                addBox(pitVerts, P(x, d1 - 0.1f, 0.5f), P(x, d1 - 0.1f, 3.0f), P(x + 0.12f, d1 - 0.1f, 3.0f), P(x + 0.12f, d1 - 0.1f, 0.5f), grey);
            addBox(pitVerts, P(sa - 0.3f, d0 - 0.4f, 3.0f), P(sb + 0.3f, d0 - 0.4f, 3.0f), P(sb + 0.3f, d1 + 0.3f, 3.0f), P(sa - 0.3f, d1 + 0.3f, 3.0f), RGBA(210, 212, 216));   // canopy
            addBox(pitVerts, P(sa - 0.3f, d1 + 0.3f, 2.7f), P(sb + 0.3f, d1 + 0.3f, 2.7f), P(sb + 0.3f, d1 + 0.3f, 3.0f), P(sa - 0.3f, d1 + 0.3f, 3.0f), door);   // team fascia
        }
        // painted box on the lane
        addBox(pitVerts, P(a + 2, r.boxD - 2.2f, 0.09f), P(a + 2.3f, r.boxD - 2.2f, 0.09f), P(a + 2.3f, r.boxD + 2.2f, 0.09f), P(a + 2, r.boxD + 2.2f, 0.09f), RGBA(250, 210, 40));
        addBox(pitVerts, P(b - 2.3f, r.boxD - 2.2f, 0.09f), P(b - 2, r.boxD - 2.2f, 0.09f), P(b - 2, r.boxD + 2.2f, 0.09f), P(b - 2.3f, r.boxD + 2.2f, 0.09f), RGBA(250, 210, 40));
    }
    // pit building above the garages
    for (float a = PIT_BOX0 - 20; a < PIT_BOX0 + 16 * GARAGES; a += 20)
        addBox(pitVerts, P(a, garage + 1, 4.6f), P(a + 20, garage + 1, 4.6f), P(a + 20, garage + 1, 11), P(a, garage + 1, 11), RGBA(70, 90, 120));
    // start-light gantry over the track just past the line (boxes where the Blender gantry is missing)
    if (!prop[PROP_GANTRY].lodCount) {
        float g = PIT_IN_BEFORE + 8;      // metres after the pit entry = 8 m past the line
        float hw0 = t.pts[t.index(8)].hw;
        for (int sd = -1; sd <= 1; sd += 2) {
            float d0 = sd * (hw0 + 0.8f);
            addBox(pitVerts, P(g, d0 - 0.15f, 0), P(g, d0 + 0.15f, 0), P(g, d0 + 0.15f, 6.4f), P(g, d0 - 0.15f, 6.4f), RGBA(70, 74, 82));
            addBox(pitVerts, P(g - 0.3f, d0, 0), P(g + 0.3f, d0, 0), P(g + 0.3f, d0, 6.4f), P(g - 0.3f, d0, 6.4f), RGBA(60, 64, 72));
        }
        addBox(pitVerts, P(g, -hw0 - 0.8f, 5.3f), P(g, hw0 + 0.8f, 5.3f), P(g, hw0 + 0.8f, 6.4f), P(g, -hw0 - 0.8f, 6.4f), RGBA(40, 42, 50));
    }
    gfx::flushCache(pitVerts.data(), (int)pitVerts.size() * (int)sizeof(WorldVertex));
    // the safety car: each era's own (loadEraParts); the Ashcombe Vanguard road car only where that's missing
    scModel = -1;
    for (int i = 0; i < CAR_COUNT; i++) if (!strcmp(CARS[i].id, "ashcombevanguard")) scModel = i;
    int scE = ERA_HYPER;          // one safety car for the whole field (safety_car_hyper.emm)
    loadEraParts(scE);
    if (scModel >= 0 && !safetyCar[scE].lodCount) loadCar(scModel);
}

void Renderer::drawPit(const Race& r, const Camera& cam) {
    if (pitVerts.empty()) return;
    V3 centre = r.track.world(r.pitIn + PIT_LANE_LEN * 0.5f, r.boxD);
    float d = len(centre - cam.eye);
    if (d > 900) return;
    gfx::bindTexture(nullptr);
    M4 m = M4::translate(pitOrigin - cam.eye);
    if (d < 400) clip::drawWorld(pitVerts.data(), (int)pitVerts.size(), m);
    else gfx::drawWorld(pitVerts.data(), (int)pitVerts.size(), PRIM_TRIANGLES, m);
    // the start lights on the gantry (red one by one, then green)
    if (r.session == SES_RACE && r.time < 6 && !r.formation) {
        bool waiting = false;
        for (const Car& o : r.cars) if (o.startDelay > 0) waiting = true;
        V3 gp, gt, gl; float ghw;
        r.track.frame(8.0f, gp, gt, gl, ghw);
        // the Blender gantry is scaled to the track (Track::gantryScale): its lamp panel is 4.6-5.32 m up at full size
        float sc = prop[PROP_GANTRY].lodCount ? r.track.gantryScale : 1.0f;
        V3 at = prop[PROP_GANTRY].lodCount ? gp - gt * (0.28f * sc) + V3(0, 0, 4.96f * sc) : gp - gt * 0.06f + V3(0, 0, 5.85f);
        M4 face = M4::translate(at - cam.eye) * M4::basis(gl * -1.0f, V3(0, 0, 1), gt * -1.0f, V3(0, 0, 0));
        int lit = r.countdown > 0 ? (int)(5 - (r.countdown - 0.5f) / 0.7f) : 0;
        for (int k = 0; k < 5; k++) {
            u32 col = r.countdown > 0 ? (k < lit && !waiting ? RGBA(255, 30, 20) : RGBA(50, 16, 16)) : (r.time < 3.5f ? RGBA(40, 240, 70) : RGBA(16, 50, 20));
            float x = (k - 2) * 1.0f * sc, h = 0.36f * sc;
            quad3D(face, x - h, -h, x + h, h, col);
        }
    }
    // Pit crews. They run out of the garage as their car comes down the pit lane, wait at their places
    // (lined up on the car as it rolls in), do the stop round the car where it stopped, and run back in
    // once it has gone.
    for (int ci = 0; ci < (int)r.cars.size(); ci++) {
        const Car& c = r.cars[ci];
        if (hiddenInGarage(c)) continue;          // [walk] another garage's crew, behind our garage's walls
        bool stopped = c.pit == PIT_STOP;
        float toBox = 1e9f, past = -1e9f;
        if (!stopped && c.pit == PIT_IN && c.pitPhase != -1 && r.session == SES_RACE)
            toBox = r.pitRel(r.boxS(c)) - r.pitRel(c.s);
        if (c.pit == PIT_OUT && c.pitPhase == 0 && r.session == SES_RACE) past = r.pitRel(c.s) - r.pitRel(r.boxS(c));
        bool ready = !stopped && toBox > -2 && toBox < 150;
        bool after = !stopped && past > -1 && past < 70;            // released: the crew go back in
        if (!stopped && !ready && !after) continue;
        // where the car is (stopped), will stop (coming in: drifting onto its line), or stopped (gone)
        StopSpot& spot = stopSpot[ci < 64 ? ci : 63];
        M4 place;
        V3 rel;
        if (stopped) {
            spot.pos = c.pos; spot.fwd = c.fwd; spot.left = c.left; spot.valid = true;
            rel = c.pos - cam.eye;
            place = M4::basis(c.fwd, c.left, V3(0, 0, 1), rel - V3(0, 0, c.lift));
        } else if (after && spot.valid) {
            rel = spot.pos - cam.eye;
            place = M4::basis(spot.fwd, spot.left, V3(0, 0, 1), rel);
        } else {
            float bs = r.track.wrap(r.boxS(c) - 0.6f);                 // (cars stop 0.6 m short of the mark)
            V3 p, t, l; float hw; r.track.frame(bs, p, t, l, hw);
            float k = clampf((30 - toBox) / 30, 0, 1);
            float d = r.boxD + (c.d - r.boxD) * k;
            rel = r.track.world(bs, d) - cam.eye;
            place = M4::basis(t, l, V3(0, 0, 1), rel);
            if (ready) spot.valid = false;
        }
        if (dot(rel, rel) > 70.0f * 70.0f) continue;
        float tt = r.time * 3.0f + c.number;
        u32 tm, ts; teamColours(c.def, tm, ts);        // the crew wear the team's colours
        int era = c.def->era % ERA_COUNT;
        if (stopped && c.pitPhase <= -2) {
            // in the garage: the crew round the car; when it goes out, two push at the back and one at each side
            bool pushing = c.pitPhase == -3 && c.pitTimer > 2.6f;
            float hl = c.def->lengthM * 0.5f;
            const float GX[4] = {-hl - 0.5f, -hl - 0.5f, 0.6f, 0.6f}, GY[4] = {0.45f, -0.45f, 1.35f, -1.35f};
            const float IX[4] = {-hl - 1.6f, 1.2f, -0.8f, 2.6f}, IY[4] = {1.6f, 1.9f, -1.9f, -0.4f};
            for (int k = 0; k < 4; k++) {
                float x = pushing ? GX[k] : IX[k], y = pushing ? GY[k] : IY[k];
                float yaw = pushing ? (k < 2 ? 0.0f : (y > 0 ? -1.5708f : 1.5708f)) : atan2f(-y, -x);
                bool animated = poseCount[pushing ? ANIM_PUSH : ANIM_IDLE] > 0;
                float lean = pushing && k < 2 && !animated ? 0.25f : 0;
                M4 p = place * M4::translate(V3(x, y, 0)) * M4::rotZ(yaw) * M4::rotY(lean);
                drawPerson(p, pushing ? ANIM_PUSH : ANIM_IDLE, tt * 0.33f + k * 0.4f, false, tm, ts);
            }
            continue;
        }
        // A Formula 1 crew. At each wheel: the gun man (crouched in close), the man who takes the old
        // wheel off and carries it away, and the man who brings the new one; the front and rear jack men
        // with their jacks; a man steadying each side; and the release: a lollipop man in front of the
        // car (1980) or the light gantry over its nose (2010 on: red while they work, green to go).
        int ph = stopped ? c.pitPhase : (after ? 3 : -9);       // -9: waiting for the car; after it leaves: 3
        bool wheels = ph == 1, done = (stopped || after) && ph >= 2 && !(ph == 2 && c.plan.repair);
        float sw = c.def->era == ERA_GT3 ? 7.6f : 7.0f;                  // as Race::pitStop
        float f = wheels ? clampf(c.pitTimer / sw, 0, 1) : (done ? 1.0f : 0.0f);
        bool gunReady = ph == -9 || ph == 0;           // crouched at the wheel before the car is up
        float in = wheels || gunReady ? 1.05f : 1.8f;
        const Model& body = carModel[c.def - CARS];
        float xf = body.axleF != 0 ? body.axleF : 1.6f, xr = body.axleR != 0 ? body.axleR : -1.6f;
        float hl = c.def->lengthM * 0.5f;
        const float WX[8] = {xf, xf, xr, xr, hl + 0.7f, -hl - 0.6f, 0.1f, 0.1f};
        const float WY[8] = {1, -1, 1, -1, 0, 0, 1.25f, -1.25f};
        const Model& wm = eraWheel[era].lodCount ? eraWheel[era] : wheel;
        float rad = wm.lodCount ? wm.scale[2] : 0.33f;
        // Out and back: 0 = in the garage, 1 = at their places. Out as the car comes from 135 to 70 m
        // away (about 3 s at the pit lane limit); back once it is 8 m clear, in again by 50 m.
        float run = stopped ? 1.0f : (ready ? clampf((135 - toBox) / 65, 0, 1) : 1 - clampf((past - 8) / 42, 0, 1));
        bool goingBack = after;
        const float GARAGE_Y = r.garageD() - r.boxD - 1.0f;     // the garage door, to the left of the box
        // one crew member: where he works (x, y, facing), or on his way there from the garage, running
        // (the push motion's stride). i staggers them; returns where he is.
        auto person = [&](float x, float y, float yaw, int anim, float at, int i, float squat) -> V3 {
            float u = clampf(run * 1.35f - (goingBack ? (17 - i) : i) * 0.02f, 0, 1);
            if (u <= 0) return V3(0, 0, -100);          // still inside
            if (u < 1) {
                float sx = x * 0.55f, sy = GARAGE_Y + (i % 4) * 0.5f;
                float e = u * u * (3 - 2 * u);
                float px = sx + (x - sx) * e, py = sy + (y - sy) * e;
                float hy = goingBack ? atan2f(sy - y, sx - x) : atan2f(y - sy, x - sx);
                M4 p = place * M4::translate(V3(px, py, 0)) * M4::rotZ(hy);
                drawPerson(p, ANIM_PUSH, tt * 0.5f + i * 0.37f, false, tm, ts);
                return V3(px, py, hy);
            }
            M4 p = place * M4::translate(V3(x, y, 0)) * M4::rotZ(yaw) * M4::scale(1, 1, squat);
            drawPerson(p, anim, at, false, tm, ts);
            return V3(x, y, yaw);
        };
        // the jack men keep out of the car's way: the rear one waits beside the box (garage side, away
        // from the fast lane) until the car has stopped, then steps in behind it; the front one -- and
        // the 1980 lollipop man -- pull out to the garage side as the car drops off its jacks to leave
        const float ASIDE = 1.7f;
        float rearIn = stopped ? clampf(c.pitTotal / 0.2f, 0, 1) : (after ? 1.0f : 0.0f);
        float frontOut = after ? 1.0f : (stopped && ph == 3 ? clampf(c.pitTimer / 0.3f, 0, 1) : 0.0f);
        rearIn = rearIn * rearIn * (3 - 2 * rearIn); frontOut = frontOut * frontOut * (3 - 2 * frontOut);
        V3 jackMan[2];
        for (int k = 0; k < 8; k++) {
            float y = (k < 4 ? WY[k] * in : WY[k]) + (wheels && k < 4 ? sinf(tt + k) * 0.05f : 0);
            float yaw = k < 4 || k >= 6 ? (WY[k] > 0 ? -1.57f : 1.57f) : (WX[k] > 0 ? 3.14f : 0);
            float xk = WX[k];
            if (k == 4) { y += frontOut * ASIDE; xk += frontOut * 0.6f; yaw -= frontOut * 1.2f; }   // front: out of the way
            if (k == 5) { y += (1 - rearIn) * ASIDE; xk -= (1 - rearIn) * 0.4f; }                  // rear: waits beside
            bool gun = (wheels || gunReady) && k < 4;
            float squat = gun && !poseCount[ANIM_WHEELGUN] ? 0.7f : 1.0f;
            // the gun only works while the car is up; waiting, they hold the first pose
            float at = gunReady ? 0.0f : tt * 0.33f + k * 0.3f;
            V3 me = person(xk, y, yaw, gun ? ANIM_WHEELGUN : ANIM_IDLE, at, k, squat);
            if (k == 4 || k == 5) jackMan[k - 4] = me;
            if (k < 4) {
                float sgn = WY[k] > 0 ? 1.0f : -1.0f, sy = sgn * (in + 0.75f);
                bool front = k < 2;
                // wheel off: in by the wheel, then away with the old one once the gun has done its work
                float offAway = clampf((f - 0.45f) / 0.4f, 0, 1);
                V3 offAt(WX[k] - 0.75f - offAway * 1.1f, sgn * (in + 0.75f + offAway * 0.6f), 0);
                // wheel on: waiting with the new one, in with it as the old one comes off
                float onIn = clampf((f - 0.3f) / 0.2f, 0, 1);
                V3 onAt(WX[k] + 0.75f - onIn * 0.25f, sy, 0);
                V3 a = person(offAt.x, offAt.y, sgn > 0 ? -2.2f : 2.2f, ANIM_IDLE, tt * 0.33f + k * 0.5f + 1.0f, 8 + k, 1);
                V3 b = person(onAt.x, onAt.y, sgn > 0 ? -1.2f : 1.2f, ANIM_IDLE, tt * 0.33f + k * 0.7f + 2.0f, 12 + k, 1);
                // the wheels they carry: the new one until it goes on (also on the run out), the old one after
                const ModelLod& wl = wm.lod[1 < wm.lodCount ? 1 : 0];
                bool carryNew = wm.lodCount && b.z > -50 && (ph == 0 || ph == -9 || (ph == 1 && f < 0.5f)) && (!stopped || c.plan.tyres);
                bool carryOld = wm.lodCount && a.z > -50 && wheels && f >= 0.5f;
                if (carryNew || carryOld) {
                    V3 who = carryNew ? b : a;
                    // held in front of him at the hub's height, across his body
                    float hy = who.z;
                    V3 at3(who.x + cosf(hy) * 0.42f, who.y + sinf(hy) * 0.42f, rad + 0.18f);
                    M4 w = place * M4::translate(at3) * M4::rotZ(hy - 1.5708f);
                    if (front) w = w * M4::scale(1, FRONT_W[era], 1);
                    gfx::bindTexture(&wl.tex);
                    gfx::drawModel(wl.verts, wl.count, wm.matrix(w));
                }
            }
        }
        if (ph == 0 || ph == -2) person(-0.8f, 1.6f, -1.57f, ANIM_IDLE, tt * 0.33f + 2.0f, 16, 1);
        // the jacks go where their men are: under the nose / the tail when in place, pushed ahead of them
        // on the way out and back
        {
            u32 steel = RGBA(70, 72, 78), handle = RGBA(30, 30, 34);
            float lift = stopped ? c.lift : 0;
            M4 g = place * M4::translate(V3(0, 0, lift));
            for (int e = 0; e < 2; e++) {
                V3 m = jackMan[e];
                if (m.z < -50) continue;
                // the trolley 0.85 m in front of him, the handle up to his hands
                float yaw = m.z;
                float x0 = m.x + cosf(yaw) * 0.85f, y0 = m.y + sinf(yaw) * 0.85f;
                bool under = stopped && (e == 0 ? frontOut < 0.01f : rearIn > 0.99f);
                float jl = under ? lift : 0.0f;
                box3D(g, V3(x0 - 0.2f, y0 - 0.2f, 0), V3(x0 + 0.2f, y0 + 0.2f, 0.1f + jl), steel);
                M4 h = g * M4::translate(V3(x0, y0, 0.1f + jl)) * M4::rotZ(yaw + 3.14159f) * M4::rotY(-0.62f);
                box3D(h, V3(0, -0.03f, -0.03f), V3(1.25f, 0.03f, 0.03f), handle);
            }
        }
        // the release
        bool go = done && ph == 3;
        if (era == 0) {
            // 1980: the lollipop man in front of the nose; the board comes up when the car may go, and he
            // steps aside with the front jack man
            float hx = hl + 1.4f, hy = 0.35f + frontOut * (ASIDE + 0.6f);
            V3 m = person(hx, hy, 3.14159f, ANIM_IDLE, tt * 0.33f + 3.0f, 17, 1);
            if (m.z > -50) {
                float up = go || after ? 0.75f : 0.0f;
                M4 pole = place * M4::translate(V3(m.x - 0.35f, m.y - 0.15f, 0));
                box3D(pole, V3(-0.02f, -0.02f, 0.95f + up), V3(0.02f, 0.02f, 1.55f + up), RGBA(30, 30, 30));
                box3D(pole, V3(-0.03f, -0.22f, 1.5f + up), V3(0.0f, 0.22f, 1.85f + up), go ? RGBA(240, 240, 235) : RGBA(210, 25, 20));
            }
        } else {
            // 2010 on: a light gantry from the garage side over the nose
            float gx = xf + 0.6f;
            u32 frame = RGBA(55, 57, 62);
            box3D(place, V3(gx - 0.06f, 2.3f, 0), V3(gx + 0.06f, 2.42f, 3.1f), frame);
            box3D(place, V3(gx - 0.06f, -0.2f, 2.98f), V3(gx + 0.06f, 2.42f, 3.1f), frame);
            box3D(place, V3(gx - 0.12f, -0.18f, 2.62f), V3(gx + 0.06f, 0.18f, 2.98f), RGBA(18, 18, 20));
            M4 face = place * M4::translate(V3(gx - 0.13f, 0, 2.8f)) * M4::basis(V3(0, -1, 0), V3(0, 0, 1), V3(-1, 0, 0), V3(0, 0, 0));
            u32 lamp = go || after ? RGBA(40, 240, 70) : RGBA(255, 30, 20);
            quad3D(face, -0.12f, -0.1f, 0.12f, 0.12f, lamp);
        }
        if (fuelRig.lodCount && r.ep().refuel && stopped) {    // refuelling only in the 1990s
            gfx::bindTexture(&fuelRig.lod[0].tex);
            M4 p = place * M4::translate(V3(-0.8f, 4.0f, 0)) * M4::rotZ(1.57f);
            gfx::drawModel(fuelRig.lod[0].verts, fuelRig.lod[0].count, fuelRig.matrix(p));
        }
    }
    // the race engineers in each team's pit wall stand (buildPit): three at the desk, watching the
    // track over the wall, in their team's colours
    {
        float wallD = r.track.pts[0].hw + 2.3f, d = wallD + 1.45f;
        for (int team = 0; team < GARAGES; team++) {
            float a = PIT_BOX0 + team * 16.0f - 7.5f, sa = a + 3.5f, sb = a + 11.5f;
            V3 mid = r.track.world(r.pitIn + (sa + sb) * 0.5f, d);
            V3 rel = mid - cam.eye;
            if (dot(rel, rel) > 60.0f * 60.0f) continue;
            const CarDef& cd = garageCar(team, r.era);
            u32 tm, ts; teamColours(&cd, tm, ts);
            for (int k = 0; k < 3; k++) {
                float rs = sa + 1.4f + k * 2.6f;
                V3 p, t, l; float hw; r.track.frame(r.pitIn + rs, p, t, l, hw);
                V3 at = r.track.world(r.pitIn + rs, d) + V3(0, 0, 0.5f) - cam.eye;
                M4 place = M4::basis(t, l, V3(0, 0, 1), at) * M4::rotZ(-1.5708f + (k - 1) * 0.25f);
                drawPerson(place, ANIM_IDLE, r.time + team * 1.7f + k * 0.9f, false, tm, ts);
            }
        }
    }
}

// ---- life at the trackside: marshal light panels and fans waving flags
void Renderer::drawTrackLife(const Race& r, const Camera& cam) {
    // The light panels (tools/blender/trackside.py flagpanel: the lamp face is 0.64 x 0.44 m, 2.18-2.62 m
    // up, facing the track). Flashing yellow round an incident (its slow zone, or one coming up within
    // 150 m), all round the lap under the VSC or the safety car; blue when a car here is being caught by
    // a faster one. Dark otherwise.
    bool flash = fmodf(r.time * 2.0f, 1.0f) < 0.6f;
    bool everywhere = r.sc.state || r.fcy > 0;
    for (const PropInst& p : r.track.props) {
        if (p.model != PROP_FLAGPANEL) continue;
        V3 rel = p.p - cam.eye;
        if (dot(rel, rel) > 260.0f * 260.0f || dot(rel, cam.fwd) < -2) continue;
        u32 col = 0;
        if (everywhere || r.zoneAt(p.s) || r.zoneAt(r.track.wrap(p.s + 150))) col = flash ? RGBA(255, 210, 20) : 0;
        if (!col && !everywhere) {
            for (const Car& c : r.cars) {
                if (c.blue <= 0) continue;
                float ahead = r.track.wrap(p.s - c.s);
                if (ahead < 90 || ahead > r.track.length - 10) { col = flash ? RGBA(40, 120, 255) : 0; break; }
            }
        }
        if (!col) continue;
        M4 face = M4::translate(rel) * M4::rotZ(p.yaw) * M4::translate(V3(0.225f, 0, 2.4f)) *
                  M4::basis(V3(0, 1, 0), V3(0, 0, 1), V3(1, 0, 0), V3(0, 0, 0));
        quad3D(face, -0.31f, -0.21f, 0.31f, 0.21f, col);
    }
    // Fans' flags: a few in each stand within 160 m, in the colours of the teams racing, waving.
    if (!perf.effects || r.cars.empty()) return;
    const int MAXF = 160;
    WorldVertex* v = (WorldVertex*)gfx::frameAlloc(MAXF * 12 * sizeof(WorldVertex));
    if (!v) return;
    int o = 0, nf = 0, nc = (int)r.cars.size();
    for (const PropInst& p : r.track.props) {
        bool stand = p.model == PROP_GRANDSTAND, bl = p.model == PROP_BLEACHER;
        if (!stand && !bl) continue;
        V3 rel = p.p - cam.eye;
        if (dot(rel, rel) > 160.0f * 160.0f || dot(rel, cam.fwd) < -16) continue;
        M4 m = M4::translate(rel) * M4::rotZ(p.yaw) * M4::scale(p.scale, p.scale, p.scale);
        int count = stand ? 14 : 5;
        u32 seed = (u32)(p.p.x * 13.0f) * 2654435761u + (u32)(p.p.y * 7.0f);
        for (int k = 0; k < count && nf < MAXF; k++) {
            seed = seed * 1664525u + 1013904223u;
            int row = stand ? (int)(seed >> 8) % 8 : (int)(seed >> 8) % 5;
            float yy = ((seed >> 16) & 1023) / 1023.0f * 2 - 1;
            // where a fan sits: the front of his row, his head's height (as the Blender stands)
            float x = stand ? 5.0f - row * 0.95f - 0.35f : -row * 0.9f - 0.45f;
            float z = stand ? 1.1f + row * 0.72f + 0.55f : 0.45f + row * 0.55f + 0.5f;
            float y = yy * (stand ? 14.5f : 4.4f);
            float ph = (seed & 255) / 40.0f, t = r.time;
            float sway = sinf(t * 3.1f + ph) * 0.18f;                // the arm waves it from side to side
            float flap = sinf(t * 9.0f + ph * 2) * 0.12f;            // the cloth flutters
            u32 col = r.cars[(k * 7 + row) % nc].def->colour | 0xFF000000u;
            V3 a(x + 0.05f, y + sway, z + 0.35f), b(x + 0.05f, y + sway, z + 0.75f);       // along the pole
            V3 c(x + 0.05f + flap, y + sway + 0.55f, z + 0.78f), d(x + 0.05f + flap, y + sway + 0.55f, z + 0.38f);
            V3 q[4] = {a, d, c, b};
            WorldVertex w[4];
            for (int i = 0; i < 4; i++) {
                V3 wp = m.point(q[i]);
                w[i] = WorldVertex{0, 0, i >= 1 && i <= 2 ? col : (col & 0xFFE0E0E0u), wp.x, wp.y, wp.z};
            }
            // both sides of the cloth
            v[o++] = w[0]; v[o++] = w[1]; v[o++] = w[2]; v[o++] = w[0]; v[o++] = w[2]; v[o++] = w[3];
            v[o++] = w[0]; v[o++] = w[2]; v[o++] = w[1]; v[o++] = w[0]; v[o++] = w[3]; v[o++] = w[2];
            nf++;
        }
    }
    if (!o) return;
    gfx::flushCache(v, o * (int)sizeof(WorldVertex));
    gfx::bindTexture(nullptr);
    gfx::drawWorld(v, o, PRIM_TRIANGLES, M4::identity());
}

// a solid box (place-space corners lo..hi), flat-coloured, lit from above, in one draw
void Renderer::box3D(const M4& place, const V3& lo, const V3& hi, u32 col) {
    WorldVertex* v = (WorldVertex*)gfx::frameAlloc(36 * sizeof(WorldVertex));
    if (!v) return;
    auto shade = [&](float k) {
        int r_ = (int)((col & 0xFF) * k), g_ = (int)(((col >> 8) & 0xFF) * k), b_ = (int)(((col >> 16) & 0xFF) * k);
        return RGBA(r_ > 255 ? 255 : r_, g_ > 255 ? 255 : g_, b_ > 255 ? 255 : b_);
    };
    V3 c[8];
    for (int i = 0; i < 8; i++) c[i] = V3(i & 1 ? hi.x : lo.x, i & 2 ? hi.y : lo.y, i & 4 ? hi.z : lo.z);
    // faces (counter-clockwise from outside) and their light: +Z, -Z, +X, -X, +Y, -Y
    static const int F[6][4] = {{4, 5, 7, 6}, {0, 2, 3, 1}, {1, 3, 7, 5}, {0, 4, 6, 2}, {2, 6, 7, 3}, {0, 1, 5, 4}};
    static const float L[6] = {1.15f, 0.45f, 0.9f, 0.75f, 0.85f, 0.7f};
    int o = 0;
    for (int f = 0; f < 6; f++) {
        u32 k = shade(L[f]);
        const int* q = F[f];
        int idx[6] = {q[0], q[1], q[2], q[0], q[2], q[3]};
        for (int i : idx) { v[o++] = WorldVertex{0, 0, k, c[i].x, c[i].y, c[i].z}; }
    }
    gfx::flushCache(v, 36 * sizeof(WorldVertex));
    gfx::bindTexture(nullptr);
    gfx::drawWorld(v, 36, PRIM_TRIANGLES, place);
}

// ------------------------------------------------------------------ debris, particles, safety car
void Renderer::drawEffects(const Race& r, const Camera& cam, bool ownLights) {
    // the safety car: the era's own (made in Blender), else the old road car
    int scEra = ERA_HYPER;
    const Model& scm = safetyCar[scEra];
    float scRoof = 1.35f;
    if (r.sc.state && scm.lodCount) {
        V3 rel = r.sc.pos - cam.eye;
        float d = len(rel);
        int li = d < 30 ? 0 : (d < 80 ? 1 : 2);
        if (li >= scm.lodCount) li = scm.lodCount - 1;
        M4 place = M4::basis(r.sc.fwd, r.sc.left, r.sc.up, rel);
        gfx::bindTexture(&scm.lod[li].tex);
        if (d < 9) clip::drawModel(scm.lod[li].verts, scm.lod[li].count, scm.matrix(place));
        else gfx::drawModel(scm.lod[li].verts, scm.lod[li].count, scm.matrix(place));
        scRoof = scm.offset[2] + scm.scale[2] - 0.04f;       // its light bar is the top of the model
    } else if (r.sc.state && scModel >= 0 && carLoaded[scModel]) {
        Car tmp;
        tmp.def = &CARS[scModel];
        tmp.pos = r.sc.pos; tmp.fwd = r.sc.fwd; tmp.left = r.sc.left; tmp.up = r.sc.up;
        float tanV = tanf(cam.fov * 3.14159f / 360.0f), tanH = tanV * ASPECT;
        drawCar(tmp, cam.eye, cam.fwd, tanH, tanV);
    }
    // flying noses and wings
    for (const Debris& d : r.debris) {
        const Car& c = r.cars[d.carIdx];
        int idx = (int)(c.def - CARS);
        if (!carLoaded[idx]) continue;
        V3 rel = d.p - cam.eye;
        if (dot(rel, rel) > 200.0f * 200.0f) continue;
        const Model& m = carModel[idx];
        int li = m.lodCount > 1 ? 1 : 0;
        const PartSplit& ps = split[idx][li];
        int first = d.part == DM_NOSE ? ps.noseFirst : ps.wingFirst, count = d.part == DM_NOSE ? ps.noseCount : ps.wingCount;
        if (!count) continue;
        V3 centre = d.part == DM_NOSE ? ps.noseC : ps.wingC;
        M4 place = M4::translate(rel) * M4::rotZ(d.yaw) * M4::rotY(d.pitch) * M4::translate(centre * -1.0f);
        gfx::bindTexture(&m.lod[li].tex);
        gfx::drawModel(m.lod[li].verts + first, count, m.matrix(place));
    }
    // smoke, spray, shards, and lights (safety car beacons, night head / tail lights)
    float night = r.nightLevel();
    int maxQ = (int)r.parts.size() + 8 * (int)r.cars.size() + 8;   // lamps (4), the rain light and brake discs (2) per car
    WorldVertex* v = (WorldVertex*)gfx::frameAlloc(maxQ * 6 * sizeof(WorldVertex));
    if (!v) return;
    int o = 0;
    auto quad = [&](const V3& rel, float s, u32 col) {
        if (o / 6 >= maxQ) return;
        V3 a = camRight * s, b = camUp * s;
        V3 p0 = rel - a - b, p1 = rel + a - b, p2 = rel + a + b, p3 = rel - a + b;
        WorldVertex q0{0, 1, col, p0.x, p0.y, p0.z}, q1{1, 1, col, p1.x, p1.y, p1.z}, q2{1, 0, col, p2.x, p2.y, p2.z}, q3{0, 0, col, p3.x, p3.y, p3.z};
        v[o++] = q0; v[o++] = q1; v[o++] = q2; v[o++] = q0; v[o++] = q2; v[o++] = q3;
    };
    int pi = 0;
    for (const Particle& p : r.parts) {
        if (!perf.effects && p.kind != 2 && (perf.potato || (pi++ & 1))) continue;      // reduced effects: every other puff (potato: none)
        V3 rel = p.p - cam.eye;
        if (dot(rel, cam.fwd) < 0.5f || dot(rel, rel) > 140.0f * 140.0f) continue;
        u32 col = p.color;
        if (p.kind == 3) {
            // a spark: a short streak along its flight (from where it was a moment ago), white-hot
            // when new, cooling to orange
            if (o / 6 >= maxQ) continue;
            V3 tail = rel - p.v * 0.014f;
            V3 dir = rel - tail, side = cross(dir, rel);
            float sl = len(side);
            if (sl < 1e-5f) continue;
            side = side * (p.size / sl);
            int a = (int)(255 * clampf(p.life * 4, 0, 1));
            u32 c2 = p.life > 0.3f ? RGBA(255, 235, 170, a) : RGBA(255, 150, 50, a);
            V3 p0 = tail - side, p1 = tail + side, p2 = rel + side, p3 = rel - side;
            WorldVertex q0{0.5f, 0.5f, c2, p0.x, p0.y, p0.z}, q1{0.5f, 0.5f, c2, p1.x, p1.y, p1.z}, q2{0.5f, 0.5f, c2, p2.x, p2.y, p2.z}, q3{0.5f, 0.5f, c2, p3.x, p3.y, p3.z};
            v[o++] = q0; v[o++] = q1; v[o++] = q2; v[o++] = q0; v[o++] = q2; v[o++] = q3;
            continue;
        }
        if (p.kind == 4) {
            // a flame: yellow-white at first, then orange, red and gone (blue for the exhaust pops)
            bool blue = (p.color & 0xFF0000u) > 0xC00000u;
            if (blue) { float k = clampf(p.life / 0.16f, 0, 1); quad(rel, p.size * 1.6f, RGBA(150 + (int)(105 * (1 - k)), 170, 255, (int)(220 * k + 20))); continue; }
            // young: a small white-yellow core; then a larger orange tongue; then dull red and gone
            float k = clampf(p.life / 0.7f, 0, 1);
            u32 c2 = k > 0.7f ? RGBA(255, 235, 150, 235) : (k > 0.35f ? RGBA(255, 140, 30, (int)(150 + 120 * k)) : RGBA(190, 45, 15, (int)(380 * k)));
            quad(rel, p.size * (0.9f + 1.4f * (1 - k)), c2);
            continue;
        }
        if (p.kind != 2) {
            float a = (float)(col >> 24) * clampf(p.life, 0, 1);
            col = (col & 0xFFFFFFu) | ((u32)a << 24);
        }
        quad(rel, p.size * (p.kind == 2 ? 1.0f : 1.6f), col);
    }
    // brake discs: hard braking from speed heats them; they glow orange through the wheel spokes
    {
        float hdt = heatLastT < 0 ? 0 : clampf(r.time - heatLastT, 0, 0.1f);
        if (ownLights) heatLastT = r.time;           // (the mirror pass doesn't advance them)
        float night = r.nightLevel();
        for (int i = 0; i < (int)r.cars.size() && i < 64; i++) {
            const Car& c = r.cars[i];
            float& h = brakeHeat[i];
            if (ownLights) h = clampf(h + (c.brake * fminf(c.v, 85.0f) / 85.0f * 0.9f - 0.22f) * hdt, 0, 1);
            if (h < 0.15f) continue;
            V3 rel = c.pos - cam.eye;
            if (dot(rel, rel) > 60.0f * 60.0f || dot(rel, cam.fwd) < 0) continue;
            float half = c.def->lengthM * 0.5f;
            int a = (int)(255 * clampf((h - 0.15f) * 1.6f, 0, 1) * (0.35f + 0.65f * night));
            for (int sgn = -1; sgn <= 1; sgn += 2) {
                V3 w = rel + c.fwd * (half * 0.58f) + c.left * (0.86f * sgn) + c.up * 0.36f;
                quad(w, 0.17f, RGBA(255, 110 + (int)(90 * h), 30, a));
            }
        }
    }
    if (r.sc.state) {
        bool flash = ((int)(r.time * 6)) & 1;
        V3 roof = r.sc.pos + r.sc.up * scRoof - cam.eye;
        quad(roof + r.sc.left * 0.45f, 0.28f, flash ? RGBA(255, 170, 20, 240) : RGBA(255, 120, 0, 90));
        quad(roof - r.sc.left * 0.45f, 0.28f, flash ? RGBA(255, 120, 0, 90) : RGBA(255, 170, 20, 240));
    }
    // night (and rain): every car's headlights and tail lights glow (from Endurance Motor Racing)
    if (night > 0.05f || r.rain > 0.3f) {
        float k = fmaxf(night, r.rain * 0.6f);
        for (const Car& c : r.cars) {
            if (!ownLights && c.player) continue;       // from the seat we don't see our own lamps
            V3 rel = c.pos - cam.eye;
            if (dot(rel, rel) > 400.0f * 400.0f) continue;
            float half = c.def->lengthM * 0.5f;
            bool gt = c.def->era == ERA_GT3;
            for (int sgn = -1; sgn <= 1; sgn += 2) {
                V3 front = rel + c.fwd * (half - (gt ? 0.25f : 0.55f)) + c.left * ((gt ? 0.66f : 0.80f) * sgn) + c.up * (gt ? 0.62f : 0.62f);
                V3 rear = rel - c.fwd * (half - 0.08f) + c.left * ((gt ? 0.70f : 0.92f) * sgn) + c.up * (gt ? 0.85f : 0.55f);
                bool facing = dot(c.fwd, rel) < 0;     // we are in front of the car
                quad(front, facing ? 0.45f : 0.22f, RGBA(255, 245, 210, (int)(230 * k)));
                quad(rear, 0.2f, RGBA(255, 20, 20, (int)(200 * k)));
            }
        }
    }
    // the rain / safety light in the middle of the tail, lit in the modes the rules call for (rearLightMode)
    for (const Car& c : r.cars) {
        if (!ownLights && c.player) continue;           // from the seat we don't see our own light
        int mode = rearLightMode(r, c);
        if (mode == RL_OFF) continue;
        V3 rel = c.pos - cam.eye;
        float d2 = dot(rel, rel);
        if (d2 > 300.0f * 300.0f) continue;
        float back = dot(rel, c.fwd) / sqrtf(fmaxf(d2, 0.01f));   // 1: straight behind the car
        if (back < -0.2f) continue;                     // it shines backwards only
        if (!rearLightLit(mode, r.time + c.number * 0.173f)) continue;
        const V3& at = REAR_LIGHT[c.def->era % ERA_COUNT];
        V3 p = rel + c.fwd * at.x + c.left * at.y + c.up * at.z;
        float glow = (0.10f + 0.12f * fmaxf(night, r.rain)) * (0.55f + 0.45f * clampf(back, 0, 1));
        quad(p, glow, RGBA(255, 28, 18, (int)(235 * clampf(back + 0.2f, 0, 1))));
    }
    if (!o) return;
    gfx::flushCache(v, o * (int)sizeof(WorldVertex));
    gfx::bindTexture(&puff);
    gfx::setBlend(true); gfx::setDepthWrite(false);
    gfx::drawWorld(v, o, PRIM_TRIANGLES, M4::identity());
    gfx::setDepthWrite(true); gfx::setBlend(false);
}

// ------------------------------------------------------------------ sky, night, rain, lightning
u32 Renderer::skyColour(const Race& r) const {
    float n = r.sunLevel(), w = r.rain;          // the sky follows the sun; the floodlit circuit does not
    float cr = r.track.desert ? 150 : 120, cg = r.track.desert ? 185 : 170, cb = r.track.desert ? 225 : 230;
    // dusk tint
    float h = r.clockHour();
    float dusk = (h > 18.5f && h < 21) ? 1 - fabsf(h - 19.8f) / 1.3f : ((h > 5.5f && h < 7.8f) ? 1 - fabsf(h - 6.6f) / 1.1f : 0);
    dusk = clampf(dusk, 0, 1);
    cr += dusk * 90; cg += dusk * 10; cb -= dusk * 60;
    cr = cr * (1 - w * 0.45f) + 130 * w * 0.45f; cg = cg * (1 - w * 0.45f) + 135 * w * 0.45f; cb = cb * (1 - w * 0.45f) + 140 * w * 0.45f;
    float k = 1 - n * 0.9f;
    float lf = r.lightning;
    return RGBA((int)clampf(cr * k + lf * 200, 0, 255), (int)clampf(cg * k + lf * 200, 0, 255), (int)clampf(cb * k + 12 * n + lf * 200, 0, 255));
}

// ---- the F1 rear light. Position: the tail of each era's rear crash structure (tools/blender: the
// RainLight lens). Modes, by the rules of the time:
//   rain     every era: on in the wet (inters / wets fitted, or real rain): flashing (none on the 1980 cars)
//   harvest  hybrid eras (2016, 2025): flashes fast while the MGU-K recovers energy under braking
//   limiter  2016, 2025: flashes slowly while the pit lane speed limiter is on
const V3 Renderer::REAR_LIGHT[ERA_COUNT] = {V3(-2.48f, 0, 0.52f), V3(-2.32f, 0, 0.45f)};   // the rain light, middle of the tail

int Renderer::rearLightMode(const Race& r, const Car& c) const {
    // WEC: the rain light flashes at 4 Hz in the wet, and the safety lights in the FCY and slow zones
    if (r.slowAt(c.s) && c.pit == PIT_NONE) return RL_RAIN;
    if (c.tyre == TY_INTER || c.tyre == TY_WET || r.rain > 0.35f) return RL_RAIN;
    return RL_OFF;
}

bool Renderer::rearLightLit(int mode, float t) {
    switch (mode) {
        case RL_RAIN_STEADY: return true;
        case RL_RAIN: return fmodf(t * 4.0f, 1.0f) < 0.5f;          // 4 flashes a second
        case RL_HARVEST: return fmodf(t * 8.0f, 1.0f) < 0.45f;      // rapid
        case RL_LIMITER: return fmodf(t * 2.0f, 1.0f) < 0.5f;       // slow
        default: return false;
    }
}

// with real light the cabin is dark in its own light (the moon's); the overlay is for the baked look
float Renderer::cabinDark(const Race& r) const { return gfx::realLight() ? 0 : r.nightLevel() * 0.65f; }

float Renderer::lampsOn(const Race& r) { return clampf((r.nightLevel() - 0.05f) / 0.45f, 0, 1); }

void Renderer::setLamps(const Race& r, const Camera& cam, gfx::Lighting& L) const {
    L.lamps = 0;
    float on = lampsOn(r);
    if (on <= 0 || r.cars.empty() || lampsOff) return;
    // our car first, then the nearest others whose lamps could reach what is in view
    std::pair<float, int> cand[64]; int nc = 0;
    for (int i = 0; i < (int)r.cars.size() && nc < 64; i++) {
        const Car& c = r.cars[i];
        if (c.pit == PIT_STOP || c.rel.retired) continue;      // (stopped in the box or out: lamps off)
        V3 rel = c.pos - cam.eye;
        float d2 = dot(rel, rel);
        if (!c.player) {
            if (d2 > 160.0f * 160.0f) continue;
            if (dot(rel + c.fwd * 40.0f, cam.fwd) < 0) continue;   // its beam is all behind the camera
        } else d2 = -1;                                          // (always ours)
        cand[nc++] = {d2, i};
    }
    int n = std::min(nc, (int)gfx::Lighting::LAMPS);
    std::partial_sort(cand, cand + n, cand + nc);
    int pick[gfx::Lighting::LAMPS];
    for (int j = 0; j < n; j++) pick[j] = cand[j].second;
    for (int j = 0; j < n; j++) {
        const Car& c = r.cars[pick[j]];
        float half = c.def->lengthM * 0.5f;
        V3 p = c.pos - cam.eye + c.fwd * (half - 0.25f) + c.up * 0.62f;
        V3 d = norm(c.fwd - c.up * 0.035f);                       // aimed a little down at the road
        L.lampPos[j][0] = p.x; L.lampPos[j][1] = p.y; L.lampPos[j][2] = p.z;
        L.lampDir[j][0] = d.x; L.lampDir[j][1] = d.y; L.lampDir[j][2] = d.z;
        L.lampK[j] = 2.3f * on * (c.player ? 1.0f : 0.8f);
    }
    L.lamps = n;
}

void Renderer::drawNight(const Race& r, float darkLater) {
    float n = r.nightLevel();
    // with real light the night is in the light itself (sceneLight, the headlights): only the rain's gloom
    // goes over; elsewhere the old overlay, darker than it was so the headlights are needed
    float dark = gfx::realLight() ? r.rain * 0.12f : n * 0.84f + r.rain * 0.18f;
    // if more darkness goes over the whole screen later (the cockpit's), only add what is missing
    if (darkLater > 0) dark = 1 - (1 - clampf(dark, 0, 0.98f)) / (1 - clampf(darkLater, 0, 0.95f));
    if (dark < 0.02f) return;
    gfx::setDepthTest(false); gfx::setBlend(true);
    gfx::drawFill2D(0, 0, SCREEN_W, SCREEN_H, RGBA(4, 6, 16, (int)(dark * 255)));
    gfx::setDepthTest(true); gfx::setBlend(false);
}

// one car's headlights on the road ahead: a fan of light fading out to ~45 m (Vita: brighter, with a
// soft pool where the lamps meet the road)
void Renderer::drawBeamFor(const Car& c, const Camera& cam, float k, bool pool) {
    WorldVertex* v = (WorldVertex*)gfx::frameAlloc(18 * sizeof(WorldVertex));
    if (!v) return;
    float half = c.def->lengthM * 0.5f;
    V3 base = c.pos - cam.eye + c.up * 0.08f;
    u32 near_ = RGBA(255, 240, 200, (int)(95 * k)), far_ = RGBA(255, 240, 200, 0);
    V3 a = base + c.fwd * half + c.left * 0.8f, b = base + c.fwd * half - c.left * 0.8f;
    V3 cc = base + c.fwd * (half + 45) - c.left * 7.0f, d = base + c.fwd * (half + 45) + c.left * 7.0f;
    V3 m1 = base + c.fwd * (half + 14) - c.left * 3.0f, m2 = base + c.fwd * (half + 14) + c.left * 3.0f;
    u32 mid = RGBA(255, 240, 200, (int)(70 * k));
    WorldVertex A{0, 0, near_, a.x, a.y, a.z}, B{0, 0, near_, b.x, b.y, b.z}, M1{0, 0, mid, m1.x, m1.y, m1.z}, M2{0, 0, mid, m2.x, m2.y, m2.z};
    WorldVertex C{0, 0, far_, cc.x, cc.y, cc.z}, D{0, 0, far_, d.x, d.y, d.z};
    v[0] = A; v[1] = B; v[2] = M1; v[3] = A; v[4] = M1; v[5] = M2;
    v[6] = M2; v[7] = M1; v[8] = C; v[9] = M2; v[10] = C; v[11] = D;
    gfx::flushCache(v, 12 * sizeof(WorldVertex));
    gfx::bindTexture(nullptr);
    gfx::setBlend(true); gfx::setDepthWrite(false);
    clip::drawWorld(v, 12, M4::identity());
    if (pool) {
        // the bright patch 6-22 m ahead (the soft round puff texture, flat on the road)
        V3 pc = base + c.fwd * (half + 13);
        V3 ax = c.fwd * 10.0f, ay = c.left * 5.5f;
        u32 pcol = RGBA(255, 238, 205, (int)(62 * k));
        V3 p0 = pc - ax - ay, p1 = pc + ax - ay, p2 = pc + ax + ay, p3 = pc - ax + ay;
        WorldVertex P0{0, 1, pcol, p0.x, p0.y, p0.z}, P1{1, 1, pcol, p1.x, p1.y, p1.z}, P2{1, 0, pcol, p2.x, p2.y, p2.z}, P3{0, 0, pcol, p3.x, p3.y, p3.z};
        v[12] = P0; v[13] = P1; v[14] = P2; v[15] = P0; v[16] = P2; v[17] = P3;
        gfx::flushCache(v + 12, 6 * sizeof(WorldVertex));
        gfx::bindTexture(&puff);
        clip::drawWorld(v + 12, 6, M4::identity());
    }
    gfx::setDepthWrite(true); gfx::setBlend(false);
}

// at night the garages' lights spill out of the open doors: a warm pool on each garage floor and on the
// pit lane in front of it (the soft puff texture, flat on the ground, drawn after the darkness like the
// beam). Cheap: 12 vertices a garage, only near the pit lane, PC and Vita alike
// at night the pit lane's lights: each garage's spill out of its open door (a warm pool on the garage floor
// and over the pit box), the teams' pit wall stands (a pool on the stand, the screens glowing) and the
// floodlights on the pit wall (the lamp head and a cool pool on the lane under it). The soft puff texture,
// flat on the ground, drawn after the darkness like the beam. Cheap: a few quads each, only near the pit
// lane, PC and Vita alike
void Renderer::drawPitGlow(const Race& r, const Camera& cam) {
    float on = lampsOn(r);
    if (on <= 0 || pitVerts.empty() || pitGlowOff) return;
    const Track& t = r.track;
    V3 mid = t.world(r.pitIn + PIT_BOX0 + GARAGES * 8.0f, r.boxD);
    if (len(mid - cam.eye) > 500) return;
    int nl = (int)pitLightRel.size();
    int cap = GARAGES * 18 + nl * 12;
    WorldVertex* v = (WorldVertex*)gfx::frameAlloc(cap * sizeof(WorldVertex));
    if (!v) return;
    float garage = r.boxD + 3.6f, wallD = t.pts[0].hw + 2.3f;      // (buildPit's lines)
    int o = 0;
    auto quad = [&](V3 p0, V3 p1, V3 p2, V3 p3, u32 col) {
        WorldVertex P0{0, 1, col, p0.x, p0.y, p0.z}, P1{1, 1, col, p1.x, p1.y, p1.z}, P2{1, 0, col, p2.x, p2.y, p2.z}, P3{0, 0, col, p3.x, p3.y, p3.z};
        v[o++] = P0; v[o++] = P1; v[o++] = P2; v[o++] = P0; v[o++] = P2; v[o++] = P3;
    };
    auto W = [&](float rel, float d, float z) { return t.world(r.pitIn + rel, d, z) - cam.eye; };
    auto pool = [&](float rel, float d, float z, float alongHalf, float acrossHalf, u32 col) {
        quad(W(rel - alongHalf, d - acrossHalf, z), W(rel + alongHalf, d - acrossHalf, z), W(rel + alongHalf, d + acrossHalf, z), W(rel - alongHalf, d + acrossHalf, z), col);
    };
    auto warm = [&](float a) { return RGBA(255, 236, 196, (int)(a * on)); };
    for (int team = 0; team < GARAGES; team++) {
        float rel = PIT_BOX0 + team * 16.0f;
        pool(rel, garage + 6.0f, 0.08f, 8.5f, 7.0f, warm(85));          // the garage floor, under its lights
        pool(rel, garage - 3.0f, 0.12f, 9.0f, 5.5f, warm(62));          // spilling out over the pit box
        pool(rel, wallD + 1.4f, 0.56f, 5.5f, 1.9f, warm(95));           // the pit wall stand, under its canopy
    }
    // the floodlights: a cool white pool on the lane, and the lamp head itself (a glow facing the camera)
    V3 right = norm(cross(cam.fwd, V3(0, 0, 1))), up = cross(right, cam.fwd);
    for (float a : pitLightRel) {
        pool(a, r.laneD + 0.5f, 0.11f, 9.0f, 6.0f, RGBA(225, 235, 255, (int)(70 * on)));
        V3 h = W(a, wallD + PIT_LIGHT_ARM, PIT_LIGHT_H - 0.3f);
        float sz = 1.1f;
        quad(h - right * sz - up * sz, h + right * sz - up * sz, h + right * sz + up * sz, h - right * sz + up * sz, RGBA(240, 245, 255, (int)(235 * on)));
    }
    gfx::flushCache(v, o * (int)sizeof(WorldVertex));
    gfx::bindTexture(&puff);
    gfx::setBlend(true); gfx::setDepthWrite(false);
    clip::drawWorld(v, o, M4::identity());
    // the stands' screens, lit (plain quads just in front of them, the teams' engineers' side)
    int ns = 0;
    WorldVertex* sv = (WorldVertex*)gfx::frameAlloc(GARAGES * 6 * 6 * sizeof(WorldVertex));
    if (sv) {
        u32 scr = RGBA(120, 190, 255, (int)(150 * on));
        for (int team = 0; team < GARAGES; team++) {
            float a = PIT_BOX0 + team * 16.0f - 7.5f, b = a + 15.0f, sa = a + 3.5f, sb = b - 3.5f, d = wallD + 0.25f + 0.32f;
            for (float m = sa + 0.6f; m + 1.1f < sb && ns + 6 <= GARAGES * 36; m += 1.4f) {
                V3 p0 = W(m + 0.05f, d, 1.45f), p1 = W(m + 1.05f, d, 1.45f), p2 = W(m + 1.05f, d, 2.0f), p3 = W(m + 0.05f, d, 2.0f);
                WorldVertex P0{0, 0, scr, p0.x, p0.y, p0.z}, P1{0, 0, scr, p1.x, p1.y, p1.z}, P2{0, 0, scr, p2.x, p2.y, p2.z}, P3{0, 0, scr, p3.x, p3.y, p3.z};
                sv[ns++] = P0; sv[ns++] = P1; sv[ns++] = P2; sv[ns++] = P0; sv[ns++] = P2; sv[ns++] = P3;
            }
        }
        if (ns) {
            gfx::flushCache(sv, ns * (int)sizeof(WorldVertex));
            gfx::bindTexture(nullptr);
            clip::drawWorld(sv, ns, M4::identity());
        }
    }
    gfx::setDepthWrite(true); gfx::setBlend(false);
}

void Renderer::drawBeam(const Race& r, const Camera& cam) {
    drawPitGlow(r, cam);                       // (the garages' lights: with real light too, they're not lamps)
    // headlights on the road (drawn after the darkness, so they light it up). With real light the lamps
    // light the road themselves (setLamps): no painted beam
    if (gfx::realLight() || lampsOff) return;
    float n = r.nightLevel();
    if (n < 0.1f) return;
    bool vita = input::hasTouch();
    drawBeamFor(r.player(), cam, vita ? n * 1.15f : n, vita);
    if (!vita) return;
    for (const Car& c : r.cars) {
        if (c.player) continue;
        V3 rel = c.pos - cam.eye;
        if (dot(rel, rel) > 70.0f * 70.0f || dot(rel + c.fwd * 20.0f, cam.fwd) < 0) continue;
        drawBeamFor(c, cam, n * 0.75f, true);
    }
}

// rain streaks over the view. In the cockpit this is drawn before the cabin, so the rain is only seen
// outside the car (through the glass); the drops on the windscreen are drawWindscreen's.
void Renderer::drawRain(const Race& r, bool cockpit) {
    gfx::SafeOff fullScreen;        // (the rain falls over the whole picture, safe area or not)
    gfx::setDepthTest(false); gfx::setBlend(true);
    rainDrops = 0;
    if (r.rain > 0.05f && !sheltered) {
        static gfx::Sprite2D drops[260];
        int n = (int)(r.rain * (perf.effects ? 240 : (perf.potato ? 50 : 90)));
        float tt = r.time;
        u32 col = RGBA(190, 200, 220, cockpit ? 85 : 100);
        for (int i = 0; i < n; i++) {
            // each streak falls down the screen at its own speed, wrapping
            uint32_t h = (uint32_t)i * 2654435761u;
            float x = (float)(h % SCREEN_W) + sinf(tt * 0.7f + i) * 3;
            float speed = 520 + (h >> 20) % 300;
            float y = fmodf((float)((h >> 8) % SCREEN_H) + tt * speed, (float)SCREEN_H + 20) - 20;
            drops[i] = gfx::Sprite2D{x, y, 1, 9.0f + (h >> 26) % 7, 0, 0, 0, 0, col};
        }
        gfx::bindTexture(nullptr);
        gfx::drawSprites2D(drops, n);
        rainDrops = n;
    }
    gfx::setBlend(false); gfx::setDepthTest(true);
}

void Renderer::drawWeather(const Race& r, bool cockpit) {
    if (!cockpit) drawRain(r, false);          // (in the car it was drawn before the cabin)
    drawSunGlare(r);                           // (EMR HD) the sun in the lens
    // the lightning flash lights everything, the cabin too
    gfx::setDepthTest(false); gfx::setBlend(true);
    if (r.lightning > 0.02f) gfx::drawFill2D(0, 0, SCREEN_W, SCREEN_H, RGBA(235, 240, 255, (int)(r.lightning * 170)));
    gfx::setBlend(false); gfx::setDepthTest(true);
}

// ------------------------------------------------------------------ TV cameras (highlights / team view)
// does any trackside object (tree, grandstand, sign...) stand between a and b?
bool Renderer::sightBlocked(const Track& t, const V3& a, const V3& b) const {
    V3 ab = b - a;
    float L = len(ab);
    if (L < 1) return false;
    for (const PropCell& cell : t.propCells) {
        // skip cells far from the line of sight
        V3 ac = cell.centre - a;
        float k = clampf(dot(ac, ab) / (L * L), 0, 1);
        V3 q = a + ab * k - cell.centre;
        if (q.x * q.x + q.y * q.y > (cell.radius + 15) * (cell.radius + 15)) continue;
        for (int pi = cell.first; pi < cell.first + cell.count; pi++) {
            const PropInst& p = t.props[pi];
            const Model& md = prop[p.model];
            if (!md.lodCount || p.model == PROP_BRIDGE || p.model == PROP_GANTRY) continue;   // the TV camera sees under a footbridge or the gantry
            float rad = fmaxf(md.scale[0], md.scale[1]) * p.scale * 0.8f;
            float top = p.p.z + md.scale[2] * 2 * p.scale;
            // closest approach of the line to the prop's upright axis (in the ground plane)
            V3 ap = p.p - a;
            float kk = clampf((ap.x * ab.x + ap.y * ab.y) / fmaxf(ab.x * ab.x + ab.y * ab.y, 1e-3f), 0, 1);
            float dx = a.x + ab.x * kk - p.p.x, dy = a.y + ab.y * kk - p.p.y;
            if (dx * dx + dy * dy > rad * rad) continue;
            float z = a.z + ab.z * kk;
            if (z < top && z > p.p.z - 1) return true;
        }
    }
    return false;
}

Camera Renderer::tvCamera(const Race& r, int focus, float dt) {
    const Car& c = r.cars[focus];
    const Track& tr = r.track;
    Camera cam;
    cam.up = V3(0, 0, 1);
    float rel = tr.wrap(tvS - c.s);
    if (rel > tr.length * 0.5f) rel -= tr.length;
    V3 target = c.pos + V3(0, 0, 0.8f) + c.fwd * (c.v * 0.12f);
    // the view to the car is checked a few times a second; if trees or stands are in the way, cut
    tvCheck -= dt;
    if (tvInit && tvCheck <= 0) {
        tvCheck = 0.2f;
        tvBlocked = sightBlocked(tr, tvPos, target) ? tvBlocked + 1 : 0;
    }
    // a new trackside camera once the car has gone 70 m past, is far away, or can't be seen
    if (!tvInit || rel < -70 || rel > 400 || focus != tvFocus || tvBlocked >= 3) {
        // try spots along the stretch ahead of the car; take the first with a clear view of the
        // road the car is about to drive (several points along it), else the least blocked one
        float bestScore = 1e9f; V3 best; float bestS = 0;
        for (int k = 0; k < 12; k++) {
            int cut = tvCut + k;
            float s = tr.wrap(c.s + 120 + (cut % 4) * 25);
            int i = tr.index(s);
            float side = (cut & 1) ? 1.0f : -1.0f;
            float run = side > 0 ? tr.pts[i].outL : tr.pts[i].outR;
            // inside the barrier on the run-off (like a TV tower), or just behind it
            float d = tr.pts[i].hw + (k < 6 ? fminf(run * 0.55f, 9.0f) + 1.5f : fminf(run, 14.0f) + 3.0f);
            float h = 4.0f + ((cut / 2) % 3) * 2.5f + (k >= 6 ? 3.0f : 0);
            V3 pos = tr.world(s, side * d, h);
            float score = 0;
            for (int j = 0; j < 4; j++) {
                float ss = tr.wrap(s - 90 + j * 40);
                V3 at = tr.world(ss, r.line[tr.index(ss)], 0.9f);
                if (sightBlocked(tr, pos, at)) score += j == 1 || j == 2 ? 2 : 1;
            }
            if (score < bestScore) { bestScore = score; best = pos; bestS = s; }
            if (score == 0) break;
        }
        tvPos = best; tvS = bestS;
        tvInit = true; tvFocus = focus; tvCut++; tvBlocked = 0; tvCheck = 0.4f;
    }
    cam.eye = tvPos;
    cam.fwd = norm(target - tvPos);
    float d = len(target - tvPos);
    cam.fov = clampf(1500.0f / fmaxf(d, 10.0f), 9, 55);     // zoom in on the car like a TV camera
    camPos = cam.eye;
    return cam;
}

// ------------------------------------------------------------------ HUD: race control, car status
// the strip a race-control message may use: between the car panel on the left and (the Vita) the
// gaps panel on the right, so it never runs over them
void Renderer::msgBand(const Race& r, float& L, float& R) const {
    L = 6; R = SCREEN_W - 6;
    if (!hudLight && !r.set.timeTrial) { if (cfg.hudOn(HUD_STATUS)) L = 92; if (cfg.hudOn(HUD_GAPS)) R = SCREEN_W - 134; }
}

// a race-control message on one line: the usual size if it fits, a little smaller if that's enough,
// else cut short with "..." -- never a second line. Returns the width drawn.
float Renderer::fitMessage(const char* text, char* out, int n, float& scale, float maxW) const {
    snprintf(out, n, "%s", text);
    for (scale = 0.8f; scale > MSG_MIN_SCALE + 1e-4f && font.width(out, scale) > maxW; scale -= 0.02f) {}
    if (scale < MSG_MIN_SCALE) scale = MSG_MIN_SCALE;
    int len = (int)strlen(out);
    while (len > 0 && font.width(out, scale) > maxW) {
        len--;
        while (len > 0 && out[len - 1] == ' ') len--;
        snprintf(out + len, n - len, "...");
    }
    return (float)font.width(out, scale);
}

void Renderer::drawRaceInfo(const Race& r) {
    const Car& c = r.cars[hudCarIdx(r)];
    gfx::setDepthTest(false); gfx::setBlend(true);
    char b[64];
    u32 white = RGBA(255, 255, 255), dim = RGBA(190, 200, 215), panel = RGBA(0, 0, 0, 120);
    // flags
    const char* flag = nullptr; u32 fcol = 0, ftxt = RGBA(20, 20, 20);
    if (r.formation) { flag = "FORMATION LAP"; fcol = RGBA(255, 215, 40); }
    else if (r.sc.state == 1) { flag = "SAFETY CAR"; fcol = RGBA(255, 215, 40); }
    else if (r.sc.state == 2) { flag = "SC IN THIS LAP"; fcol = RGBA(255, 215, 40); }
    else if (r.fcyWarn > 0) { snprintf(b, sizeof b, "FCY IN %d", (int)r.fcyWarn + 1); flag = b; fcol = RGBA(255, 215, 40); }
    else if (r.fcy > 0 || r.zoneAt(c.s)) {
        bool over = c.v > r.slowV + 1.4f;
        snprintf(b, sizeof b, "%s 80%s", r.fcy > 0 ? "FCY" : "SLOW ZONE", c.slowLim ? "  LIMITER ON" : "  - SLOW DOWN");
        flag = b; fcol = over && ((int)(r.time * 4) & 1) ? RGBA(255, 70, 40) : RGBA(255, 215, 40);
    } else if (!r.zones.empty() && r.zoneAt(c.s + fmaxf(150.0f, c.v * 5))) { flag = "SLOW ZONE AHEAD"; fcol = RGBA(255, 215, 40); }
    else if (r.session == SES_RACE && r.time - r.greenTime < 4 && r.greenTime > 0 && r.countdown <= 0) { flag = "GREEN FLAG"; fcol = RGBA(40, 200, 70); ftxt = white; }
    else if (c.blue > 0 && ((int)(r.time * 2.5f) & 1)) { flag = "BLUE FLAG"; fcol = RGBA(30, 90, 255); ftxt = white; }
    if (flag && !(r.countdown > 0 && r.set.startType != START_LEMANS) && hudBegin(r, HUD_FLAGS)) {
        float w = font.width(flag, 1.0f) + 20;
        gfx::drawFill2D(SCREEN_W / 2 - w / 2, 50, w, 20, fcol);
        font.drawCentre(SCREEN_W / 2, 51, flag, ftxt, 1.0f);
        hudEnd();
    }
    // race control: one message at a time, always on one line (the rest wait their turn in r.msgs)
    if (!r.msgs.empty() && hudBegin(r, HUD_MESSAGES)) {
        const RaceMsg& m = r.msgs[0];
        float a = clampf(m.time, 0, 1);
        float L, R; msgBand(r, L, R);
        char line[sizeof m.text + 4]; float sc;
        float w = fitMessage(m.text, line, sizeof line, sc, R - L - 14) + 14;
        float cx = (L + R) * 0.5f;
        gfx::drawFill2D(cx - w / 2, 74, w, 15, RGBA(0, 0, 0, (int)(150 * a)));
        font.drawCentre(cx, 74 + (0.8f - sc) * 6, line, (m.color & 0xFFFFFFu) | ((u32)(255 * a) << 24), sc);
        hudEnd();
    }
    if (c.startDelay > 0 && r.countdown <= 0) font.drawCentre(SCREEN_W / 2, 150, "RUNNING TO THE CAR...", RGBA(255, 220, 60), 1.1f);
    // (practice and qualifying get the same panels as the race: tyres, fuel, damage, the penalty and
    // pit lines; only the time trial keeps its own clean screen)
    if (r.set.timeTrial) { gfx::setBlend(false); gfx::setDepthTest(true); return; }
    // car status panel (left): tyres, fuel, damage (hidden: the notices below it move up to its place)
    float x = 6, y = 52;
    if (hudLight || !cfg.hudOn(HUD_STATUS)) y = -44;
    if (!hudLight && hudBegin(r, HUD_STATUS)) {
    gfx::drawFill2D(x, y, 80, 92, panel);
    static const u32 TYC[TY_COUNT] = {RGBA(235, 40, 40), RGBA(250, 210, 30), RGBA(240, 240, 240), RGBA(40, 200, 60), RGBA(40, 120, 255)};
    gfx::drawFill2D(x + 5, y + 5, 8, 8, TYC[c.tyre]);
    font.draw(x + 17, y + 2, TYRE_NAME[c.tyre], white, 0.7f);
    gfx::drawFill2D(x + 5, y + 17, 70, 4, RGBA(50, 50, 55));
    float life = 1 - c.wear;
    gfx::drawFill2D(x + 5, y + 17, 70 * life, 4, life > 0.4f ? RGBA(80, 220, 90) : (life > 0.15f ? RGBA(250, 200, 40) : RGBA(250, 60, 40)));
    font.draw(x + 5, y + 23, "FUEL", dim, 0.6f);
    gfx::drawFill2D(x + 30, y + 27, 45, 4, RGBA(50, 50, 55));
    gfx::drawFill2D(x + 30, y + 27, 45 * c.fuel, 4, c.fuel > 0.15f ? RGBA(80, 180, 255) : RGBA(250, 60, 40));
    drawDamage(c, x + 40, y + 38, r.time);
    // tyre temperatures beside the car diagram: blue cold, green in the window, red too hot
    for (int k = 0; k < 4; k++) {
        float T = c.tyreT[k];
        u32 tc = T < 65 ? RGBA(70, 130, 255) : (T < 80 ? RGBA(90, 200, 230) : (T <= 105 ? RGBA(80, 220, 90) : (T < 115 ? RGBA(250, 190, 40) : RGBA(250, 60, 40))));
        float tx = x + ((k & 1) ? 56 : 12), ty = y + (k < 2 ? 42 : 68);
        gfx::drawFill2D(tx, ty, 12, 14, tc);
        if (input::hasTouch()) {     // the Vita's sharper screen: the number too
            snprintf(b, sizeof b, "%d", (int)(T + 0.5f));
            font.drawCentre(tx + 6, ty + 2, b, RGBA(10, 10, 10), 0.42f);
        }
    }
    hudEnd();
    }
    if (!hudLight && hudBegin(r, HUD_GAPS)) { drawRelative(r); hudEnd(); }
    // (managing: the team view panel has the rival on it already)
    if (hudRival && !hudLight && !hudManage && hudBegin(r, HUD_RIVAL)) { drawRivalLine(r); hudEnd(); }
    // penalties / pit requests
    float py = y + 96;
    const bool notes = hudBegin(r, HUD_NOTICES);
    if (notes) {
    if (c.penalty > 0) { snprintf(b, sizeof b, "+%.0fs PEN", c.penalty); font.draw(x, py, b, RGBA(255, 120, 60), 0.75f); py += 13; }
    if (c.driveThrough) { snprintf(b, sizeof b, "DRIVE-THRU %d", c.dtLaps); font.draw(x, py, b, RGBA(255, 90, 60), 0.75f); py += 13; }
    if (c.su.map != MAP_NORMAL) { snprintf(b, sizeof b, "MAP %s", c.su.map == MAP_ATTACK ? "ATTACK" : "SC"); font.draw(x, py, b, c.su.map == MAP_ATTACK ? RGBA(255, 120, 60) : RGBA(255, 215, 40), 0.7f); py += 13; }
    if (c.limitWarn > 0) { snprintf(b, sizeof b, "LIMITS %d/5", c.limitWarn); font.draw(x, py, b, RGBA(255, 255, 255), 0.7f); py += 13; }
    { float f = c.drv[c.driver].fatigue;
      if (f > 0.5f) { snprintf(b, sizeof b, "TIRED %d%%", (int)(f * 100)); font.draw(x, py, b, f > 0.7f ? RGBA(255, 90, 60) : RGBA(255, 200, 60), 0.7f); py += 13; } }
    if (c.wantPit) { font.draw(x, py, ((int)(r.time * 3) & 1) ? "BOX THIS LAP" : "", RGBA(255, 220, 60), 0.75f); py += 13; }
    hudEnd();
    }
    if (c.pit == PIT_IN || c.pit == PIT_OUT) font.drawCentre(SCREEN_W / 2, SCREEN_H - 50, "PIT LIMITER 60", RGBA(255, 220, 60), 0.9f);
    if (r.timeAccel > 1) { snprintf(b, sizeof b, "x%d", (int)r.timeAccel); font.drawRight(SCREEN_W - 12, 56, b, RGBA(120, 200, 255), 1.0f); }
    gfx::setBlend(false); gfx::setDepthTest(true);
}

// ------------------------------------------------------------------ the spotter
// A bar at the left or right edge while a car is alongside; a bar at the bottom for the nearest car
// close behind (wider and redder the closer it is, shifted to the side it's on). A faster class -- a
// Hypercar coming up on a GT3 -- shows blue, like the marshals' blue flag. A few quads, no textures.
void Renderer::drawProximity(const Race& r, bool aboveTelemetry) {
    Proximity p = r.proximity();
    if (!p.left && !p.right && p.behindGap < 0) return;
    gfx::setDepthTest(false); gfx::setBlend(true); gfx::bindTexture(nullptr);
    const u32 AMBER = RGBA(255, 170, 30, 230), BLUE = RGBA(40, 120, 255, 235);
    bool flash = ((int)(r.time * 6) & 1) != 0;
    auto side = [&](float x, bool faster) {
        u32 col = faster ? (flash ? BLUE : RGBA(120, 180, 255, 235)) : AMBER;
        gfx::drawFill2D(x, 92, 9, 104, col);                        // the bar at the edge
        gfx::drawFill2D(x < SCREEN_W / 2 ? x + 9 : x - 4, 116, 4, 56, (col & 0xFFFFFFu) | 0x80000000u);   // a softer inner edge
    };
    if (p.left) side(0, p.leftFaster);
    if (p.right) side(SCREEN_W - 9, p.rightFaster);
    // (the custom HUD moves and sizes the bar behind; the side bars stay at the screen's edges)
    if (p.behindGap >= 0 && hudBegin(r, HUD_SPOTTER)) {
        float k = 1 - clampf(p.behindGap / PROX_BEHIND, 0, 1);      // 0 at 15 m .. 1 touching
        u32 col = p.behindFaster ? BLUE : RGBA(255, (int)(210 - 170 * k), 30, (int)(150 + 100 * k));
        float w = 28 + 44 * k, cx = SCREEN_W / 2 - clampf(p.behindD, -3.5f, 3.5f) * 10;
        float y = aboveTelemetry ? SCREEN_H - 70 : SCREEN_H - 12;
        gfx::drawFill2D(cx - w / 2, y, w, 6, col);
        gfx::drawFill2D(cx - w / 2 + 7, y - 4, w - 14, 3, (col & 0xFFFFFFu) | 0x90000000u);   // a step: an arc pointing back
        hudEnd();
    }
    gfx::setBlend(false); gfx::setDepthTest(true);
}

// ------------------------------------------------------------------ the telemetry HUD
// Bottom middle, between the map and the speed box: pedals, revs, the four tyres (temperature, the
// set's wear), fuel (and how many laps it lasts), the hybrid battery (Hypercars), grip and damage.
void Renderer::drawTelemetry(const Race& r) {
    const Car& c = r.player();
    gfx::setDepthTest(false); gfx::setBlend(true); gfx::bindTexture(nullptr);
    char b[48];
    const u32 white = RGBA(235, 240, 248), dim = RGBA(160, 172, 190), track = RGBA(50, 52, 60, 220);
    const float x = 92, y = SCREEN_H - 60, w = SCREEN_W - 92 - 118, h = 54;
    gfx::drawFill2D(x, y, w, h, RGBA(0, 0, 0, 140));
    // pedals: throttle and brake, filling upwards
    auto vbar = [&](float bx, float v, u32 col, const char* label) {
        gfx::drawFill2D(bx, y + 6, 8, 36, track);
        float f = clampf(v, 0, 1) * 36;
        gfx::drawFill2D(bx, y + 42 - f, 8, f, col);
        font.drawCentre(bx + 4, y + 43, label, dim, 0.5f);
    };
    vbar(x + 6, c.throttle, RGBA(80, 220, 100), "T");
    vbar(x + 18, c.brake, RGBA(250, 70, 50), "B");
    // steering: a marker that slides left and right
    gfx::drawFill2D(x + 30, y + 6, 54, 4, track);
    gfx::drawFill2D(x + 30 + 27 + clampf(c.steer, -1, 1) * 25 - 2, y + 4, 4, 8, white);
    // revs (shift point in red)
    float rpmF = clampf((c.rpm - c.def->idleRpm) / (c.def->maxRpm - c.def->idleRpm), 0, 1);
    gfx::drawFill2D(x + 30, y + 16, 54, 5, track);
    gfx::drawFill2D(x + 30, y + 16, 54 * rpmF, 5, rpmF > 0.92f ? RGBA(255, 60, 40) : RGBA(80, 200, 255));
    snprintf(b, sizeof b, "%d RPM", (int)c.rpm);
    font.draw(x + 30, y + 22, b, dim, 0.5f);
    // grip: how much the tyres slide
    snprintf(b, sizeof b, "SLIP %d%%", (int)(clampf(c.slip, 0, 1) * 100));
    font.draw(x + 30, y + 32, b, c.slip > 0.5f ? RGBA(255, 160, 60) : dim, 0.5f);
    float dm = c.damage();
    if (dm > 0.01f) { snprintf(b, sizeof b, "DMG %d%%", (int)(dm * 100)); font.draw(x + 30, y + 41, b, RGBA(255, 110, 70), 0.5f); }
    // the tyres: front left, front right / rear left, rear right, coloured by temperature
    float tx = x + 92;
    for (int k = 0; k < 4; k++) {
        float T = c.tyreT[k];
        u32 tc = T < 65 ? RGBA(70, 130, 255) : (T < 80 ? RGBA(90, 200, 230) : (T <= 105 ? RGBA(80, 220, 90) : (T < 115 ? RGBA(250, 190, 40) : RGBA(250, 60, 40))));
        float cx = tx + (k & 1) * 30, cy = y + 6 + (k >> 1) * 18;
        gfx::drawFill2D(cx, cy, 27, 15, RGBA(20, 22, 28, 230));
        gfx::drawFill2D(cx, cy, 3, 15, tc);
        snprintf(b, sizeof b, "%d", (int)(T + 0.5f));
        font.drawCentre(cx + 15, cy + 1, b, tc, 0.62f);
    }
    snprintf(b, sizeof b, "%s %d%%", TYRE_NAME[c.tyre], (int)((1 - c.wear) * 100 + 0.5f));
    font.draw(tx, y + 42, b, dim, 0.5f);
    // fuel and the hybrid battery
    float fx = x + 160;
    float perLap = r.lapFuel(c);
    snprintf(b, sizeof b, "FUEL %d%%", (int)(c.fuel * 100 + 0.5f));
    font.draw(fx, y + 4, b, white, 0.6f);
    if (perLap > 1e-5f) { snprintf(b, sizeof b, "%.1f LAPS", c.fuel / perLap); font.draw(fx, y + 15, b, c.fuel / perLap < 2 ? RGBA(255, 110, 70) : dim, 0.55f); }
    if (c.def->cls == CLASS_HYPER) {
        snprintf(b, sizeof b, "ERS %d%%", (int)(c.ers * 100 + 0.5f));
        font.draw(fx, y + 28, b, c.boosting ? RGBA(255, 240, 120) : RGBA(80, 210, 255), 0.6f);
        gfx::drawFill2D(fx, y + 40, w - (fx - x) - 6, 4, track);
        gfx::drawFill2D(fx, y + 40, (w - (fx - x) - 6) * clampf(c.ers, 0, 1), 4, c.boosting ? RGBA(255, 240, 120) : RGBA(80, 210, 255));
    }
    gfx::setBlend(false); gfx::setDepthTest(true);
}

// ------------------------------------------------------------------ manual pit stop prompts
void Renderer::drawQte(const Race& r) {
    const PitQte& q = r.qte;
    const Car& c = r.player();
    if (!q.on || c.pit != PIT_STOP) return;
    gfx::setDepthTest(false); gfx::setBlend(true);
    static const char* LABEL[8] = {"REFUEL", "AIR JACKS", "FRONT LEFT", "FRONT RIGHT", "REAR LEFT", "REAR RIGHT", "REPAIRS", "RELEASE"};
    int st = q.idx < q.n ? q.seq[q.idx] : QS_DROP;
    float x0 = SCREEN_W / 2 - 130, y0 = 156;
    gfx::drawFill2D(x0, y0, 256, 80, RGBA(0, 0, 0, 170));
    char b[48];
    snprintf(b, sizeof b, "STOP  %.1f s", c.pitTotal);
    font.drawRight(x0 + 250, y0 + 3, b, RGBA(255, 220, 60), 0.8f);
    font.draw(x0 + 8, y0 + 3, LABEL[st], RGBA(255, 255, 255), 0.9f);
    // jobs: done / now / to come
    for (int i = 0; i < q.n; i++) {
        u32 col = i < q.idx ? RGBA(80, 220, 100) : (i == q.idx ? RGBA(255, 220, 60) : RGBA(70, 70, 80));
        gfx::drawFill2D(x0 + 8 + i * 14, y0 + 22, 11, 4, col);
    }
    float bx = x0 + 56, by = y0 + 40, bw = 190, bh = 14;
    if (q.waiting) {
        // the button to press
        static const u32 BC[4] = {RGBA(120, 165, 255), RGBA(255, 80, 80), RGBA(255, 130, 200), RGBA(80, 220, 160)};
        static const char* BG[4] = {"X", "O", "[]", "/\\"};
        gfx::drawFill2D(x0 + 10, y0 + 32, 34, 30, RGBA(30, 30, 38, 240));
        font.drawCentre(x0 + 27, y0 + 33, BG[q.button], BC[q.button], 1.4f);
        // bar: green zone, perfect band, marker
        gfx::drawFill2D(bx, by, bw, bh, RGBA(60, 60, 70, 230));
        gfx::drawFill2D(bx + bw * q.z0, by, bw * (q.z1 - q.z0), bh, RGBA(40, 170, 70, 255));
        gfx::drawFill2D(bx + bw * q.p0, by, bw * (q.p1 - q.p0), bh, RGBA(120, 255, 140, 255));
        gfx::drawFill2D(bx + bw * clampf(q.pos, 0, 1) - 1.5f, by - 4, 3, bh + 8, RGBA(255, 255, 255));
    } else {
        // the job under way
        float k = q.workTotal > 0 ? clampf(1 - q.work / q.workTotal, 0, 1) : 1;
        gfx::drawFill2D(bx, by, bw, bh, RGBA(60, 60, 70, 230));
        gfx::drawFill2D(bx, by, bw * k, bh, RGBA(80, 180, 255));
        font.draw(x0 + 10, y0 + 38, st == QS_REPAIR ? "CREW" : "WORK", RGBA(190, 200, 215), 0.7f);
    }
    if (q.flash > 0 && q.lastShown >= 0) {
        static const char* R[3] = {"FUMBLE!", "GOOD", "PERFECT!"};
        static const u32 RC[3] = {RGBA(255, 90, 60), RGBA(255, 220, 60), RGBA(80, 255, 120)};
        font.drawCentre(SCREEN_W / 2, y0 - 22, R[q.lastShown], RC[q.lastShown], 1.3f);
    }
    font.drawCentre(SCREEN_W / 2, y0 + 64, q.waiting ? "Press the button once, in the green" : "", RGBA(190, 200, 215), 0.66f);
    if (input::hasTouch()) {
        // PS Vita: four touch pads along the bottom answer the prompt like the face buttons
        static const u32 BC[4] = {RGBA(120, 165, 255), RGBA(255, 80, 80), RGBA(255, 130, 200), RGBA(80, 220, 160)};
        static const char* BG[4] = {"X", "O", "[]", "/\\"};
        for (int b = 0; b < 4; b++) {
            float x = SCREEN_W / 2 - 130 + b * 65;
            bool lit = q.waiting && q.button == b;
            gfx::drawFill2D(x, 240, 60, 30, lit ? RGBA(60, 60, 75, 235) : RGBA(25, 25, 32, 200));
            gfx::drawFill2D(x, 240, 60, 2, BC[b]);
            font.drawCentre(x + 30, 245, BG[b], BC[b], 1.2f);
        }
    }
    gfx::setBlend(false); gfx::setDepthTest(true);
}

// damage diagram (top view): nose, sides, wing, suspension, engine
// PS Vita HUD: the cars just ahead and behind (gap in seconds, class colour), stint time and
// how many laps the fuel lasts. Right side, under the timing panel.
// the career's rival, one line: RIVAL #95 P5 and the gap to our car (race: + they're behind, - ahead;
// practice and qualifying: their best lap against ours). Orange, the rival's colour everywhere
void Renderer::drawRivalLine(const Race& r) {
    const Car& c = r.cars[hudCarIdx(r)];
    const Car* rv = nullptr;
    for (const Car& o : r.cars) if (!o.mgr.team && !o.player && o.number == hudRival) rv = &o;
    if (!rv) return;
    rivalLines++;
    const u32 RIV = RGBA(255, 150, 60);
    HudBox bx = hudBox(r, HUD_RIVAL);
    float x = bx.x, y = bx.y, w = bx.w;
    gfx::drawFill2D(x, y, w, bx.h, RGBA(0, 0, 0, 120));
    gfx::drawFill2D(x, y, 3, bx.h, RIV);
    char b[40], g[24];
    if (rv->rel.retired) { snprintf(b, sizeof b, "RIVAL #%d", rv->number); font.draw(x + 6, y + 1, b, RIV, 0.62f); font.drawRight(x + w - 5, y + 1, "OUT", RGBA(120, 230, 120), 0.62f); return; }
    snprintf(b, sizeof b, "RIVAL #%d  P%d", rv->number, r.classPosition(*rv));
    font.draw(x + 6, y + 1, b, RIV, 0.62f);
    if (r.session == SES_RACE) r.gapText(*rv, c, g, sizeof g);
    else if (rv->bestLap > 0 && c.bestLap > 0) snprintf(g, sizeof g, "%s%.3f", rv->bestLap >= c.bestLap ? "+" : "-", fabsf(rv->bestLap - c.bestLap));
    else snprintf(g, sizeof g, "%s", rv->bestLap > 0 ? "--" : "NO TIME");
    // ahead of us: white; behind: green (good news)
    bool behind = g[0] == '+';
    font.drawRight(x + w - 5, y + 1, g, behind ? RGBA(120, 230, 120) : RGBA(255, 255, 255), 0.66f);
}

void Renderer::drawRelative(const Race& r) {
    const Car& c = r.player();
    const Car* ahead = nullptr; const Car* behind = nullptr;
    for (const Car& o : r.cars) {
        if (o.position == c.position - 1) ahead = &o;
        if (o.position == c.position + 1) behind = &o;
    }
    float x = SCREEN_W - 128, y = 72, w = 122;
    gfx::drawFill2D(x, y, w, 58, RGBA(0, 0, 0, 120));
    char b[48];
    auto line = [&](const Car* o, float ly, bool front) {
        if (!o) { font.draw(x + 5, ly, front ? "LEADING" : "LAST", RGBA(190, 200, 215), 0.62f); return; }
        float dist = front ? o->total - c.total : c.total - o->total;
        float lapLen = r.track.length;
        u32 cc = o->def->cls == CLASS_HYPER ? RGBA(255, 90, 80) : RGBA(255, 170, 50);
        gfx::drawFill2D(x + 5, ly + 3, 4, 8, cc);
        if (dist > lapLen) snprintf(b, sizeof b, "%s%d LAP", front ? "+" : "-", (int)(dist / lapLen));
        else snprintf(b, sizeof b, "%s%.1f", front ? "+" : "-", dist / fmaxf(c.v, 25.0f));
        font.draw(x + 12, ly, b, front ? RGBA(255, 255, 255) : RGBA(190, 200, 215), 0.66f);
        snprintf(b, sizeof b, "#%d %s", o->number, o->def->make);
        font.drawRight(x + w - 5, ly, b, RGBA(190, 200, 215), 0.62f);
    };
    if (r.session != SES_RACE) {
        // practice / qualifying: the order is by best lap, so the gaps are lap times, not distance
        auto lapLine = [&](const Car* o, float ly, bool front) {
            if (!o) { font.draw(x + 5, ly, front ? "FASTEST" : "LAST", RGBA(190, 200, 215), 0.62f); return; }
            u32 cc = o->def->cls == CLASS_HYPER ? RGBA(255, 90, 80) : RGBA(255, 170, 50);
            gfx::drawFill2D(x + 5, ly + 3, 4, 8, cc);
            if (o->bestLap > 0 && c.bestLap > 0) snprintf(b, sizeof b, "%s%.3f", front ? "-" : "+", fabsf(c.bestLap - o->bestLap));
            else snprintf(b, sizeof b, "%s", o->bestLap > 0 ? "--" : "NO TIME");
            font.draw(x + 12, ly, b, front ? RGBA(255, 255, 255) : RGBA(190, 200, 215), 0.66f);
            snprintf(b, sizeof b, "#%d %s", o->number, o->def->make);
            font.drawRight(x + w - 5, ly, b, RGBA(190, 200, 215), 0.62f);
        };
        lapLine(ahead, y + 2, true);
        lapLine(behind, y + 15, false);
    } else {
    line(ahead, y + 2, true);
    line(behind, y + 15, false);
    }
    // stint and fuel
    float st = c.stint;
    float lf = r.lapFuel(c);
    float laps = lf > 0 ? c.fuel / lf : 0;
    font.draw(x + 5, y + 30, "STINT", RGBA(140, 190, 255), 0.6f);
    snprintf(b, sizeof b, "%d:%02d", (int)st / 3600, ((int)st / 60) % 60);
    font.drawRight(x + w - 5, y + 30, b, RGBA(255, 255, 255), 0.62f);
    font.draw(x + 5, y + 42, "FUEL", RGBA(140, 190, 255), 0.6f);
    snprintf(b, sizeof b, "%.1f laps", laps);
    font.drawRight(x + w - 5, y + 42, b, laps < 1.5f ? RGBA(255, 90, 60) : RGBA(255, 255, 255), 0.62f);
}

void Renderer::drawDamage(const Car& c, float cx, float cy, float time) {
    auto dc = [&](float d, bool gone) -> u32 {
        if (gone) return ((int)(time * 4) & 1) ? RGBA(90, 90, 90) : RGBA(30, 30, 30);
        if (d < 0.05f) return RGBA(60, 190, 80, 200);
        if (d < 0.4f) return RGBA(240, 210, 40, 230);
        return RGBA(240, 60, 40, 240);
    };
    gfx::drawFill2D(cx - 7, cy, 14, 8, dc(c.dmg[DM_NOSE], c.noseOff));
    gfx::drawFill2D(cx - 11, cy + 9, 4, 26, dc(c.dmg[DM_LEFT], false));
    gfx::drawFill2D(cx + 7, cy + 9, 4, 26, dc(c.dmg[DM_RIGHT], false));
    gfx::drawFill2D(cx - 6, cy + 13, 12, 12, dc(c.dmg[DM_ENGINE], false));
    gfx::drawFill2D(cx - 12, cy + 37, 24, 5, dc(c.dmg[DM_WING], c.wingOff));
    gfx::drawFill2D(cx - 6, cy + 27, 12, 6, dc(c.dmg[DM_SUSP], false));
}

// the cockpit camera has no HUD: only the damage diagram and the pit-in indicator are overlaid
// (plus the prompts of a manual pit stop)
// marshals wave blue flags at the posts just ahead while a faster car is closing on the player
void Renderer::drawMarshalFlags(const Race& r, const Camera& cam) {
    const Car& me = r.player();
    bool yellow = r.fcy > 0 || !r.zones.empty();
    if (me.blue <= 0 && !yellow) return;
    gfx::setFog(false, 0, 1, 0);
    for (const PropInst& pr : r.track.props) {
        if (pr.model != PROP_MARSHAL) continue;
        V3 rel = pr.p - me.pos;
        float ahead = dot(rel, me.fwd);
        if (ahead < 15 || ahead > 450 || dot(rel, rel) > 470.0f * 470.0f) continue;
        // yellow at the posts in a slow zone / under the FCY, else blue (only when shown to us)
        bool slow = yellow && r.slowAt(me.s + ahead);
        if (!slow && me.blue <= 0) continue;
        u32 flagCol = slow ? RGBA(255, 215, 30) : RGBA(30, 90, 255);
        V3 base = pr.p - cam.eye;
        // the marshal stands at the front of the post, flag on a short pole, waved side to side
        V3 toTrack(-cosf(pr.yaw + 3.14159f), -sinf(pr.yaw + 3.14159f), 0);
        V3 at = base + toTrack * 1.5f + V3(0, 0, 2.2f);   // drawn a little larger than life so it reads on a small screen
        float wave = sinf(r.time * 7.0f + pr.p.x * 0.1f) * 0.6f;
        V3 along = norm(V3(-toTrack.y, toTrack.x, 0) * cosf(wave) + V3(0, 0, 1) * sinf(wave) * 0.5f);
        V3 up = V3(0, 0, 1);
        M4 pole = M4::basis(along, up, cross(along, up), at);
        quad3D(pole, -0.06f, -2.2f, 0.06f, 2.6f, RGBA(220, 220, 220));
        quad3D(pole * M4::translate(V3(0, 1.0f, 0.01f)), 0.06f, 0, 3.0f, 1.6f, flagCol);
        quad3D(pole * M4::translate(V3(0, 1.0f, -0.01f)), 0.06f, 0, 3.0f, 1.6f, flagCol);
    }
}

void Renderer::drawCockpitHud(const Race& r) {
    const Car& c = r.player();
    gfx::setDepthTest(false); gfx::setFog(false, 0, 1, 0); gfx::setBlend(true);
    // (Formula Legends: the timing HUD stays on in the cockpit, with the damage diagram)
    const char* pit = nullptr;
    if (c.pit == PIT_IN || c.pit == PIT_OUT) pit = "PIT LIMITER";
    else if (c.wantPit && ((int)(r.time * 3) & 1)) pit = "PIT IN";
    if (pit) {
        float w = font.width(pit, 0.9f) + 16;
        gfx::drawFill2D(SCREEN_W - w - 6, 6, w, 20, RGBA(0, 0, 0, 150));
        font.draw(SCREEN_W - w + 2, 8, pit, RGBA(255, 220, 60), 0.9f);
    }
    drawQte(r);
    drawLaunch(r);
    gfx::setBlend(false); gfx::setDepthTest(true);
}

// pit stops and the garage: a slow TV shot from the pit lane, beside the car
Camera Renderer::cinematicCamera(const Race& r, const Car& c, float t) {
    Camera cam;
    V3 p, tg, l; float hw;
    r.track.frame(c.s, p, tg, l, hw);
    V3 out = l * -1.0f;                     // from the car towards the fast lane / track
    float sw = sinf(t * 0.22f);
    float dist = 5.2f;
    cam.eye = c.pos + out * dist + tg * (sw * 3.4f + 1.0f) + V3(0, 0, 1.7f + 0.3f * cosf(t * 0.17f));
    if (c.pitPhase <= -2) {
        // looking straight into the garage from the pit lane (the car sits 3 m off the garage's middle)
        float offMid = (c.number % 2) * 6.0f - 3.0f;
        cam.eye = c.pos + out * (fabsf(c.d - r.boxD) + 3.2f) + tg * (-offMid + sw * 1.2f) + V3(0, 0, 1.8f);
    }
    V3 target = c.pos + V3(0, 0, 0.6f);
    cam.fwd = norm(target - cam.eye); cam.up = V3(0, 0, 1);
    cam.fov = 50;
    camPos = cam.eye;
    return cam;
}

// A drying track: the racing line dries first, the tarmac either side stays dark and wet. Drawn as a
// thin dark film over the road off the line (about 1.5 m clear each side of it, a soft edge), a few
// hundred metres round the car -- the road's own texture shows through on the line. No texture: a
// few hundred vertices, alpha-blended (the Vita too; Potato draws a shorter stretch)
// The R&D simulator's gates: an arch across the racing line for each, the next one bright blue, the ones
// further on orange, the ones driven through green and the missed ones red. Only those from just behind to
// 500 m ahead are drawn, each a handful of flat quads facing down the track (a few dozen triangles in all).
void Renderer::drawSimGates(const Race& r, const Camera& cam) {
    if (r.simGates.empty() || r.cars.empty()) return;
    const Track& t = r.track;
    const Car& me = r.player();
    int next = -1;
    for (int i = 0; i < (int)r.simGates.size(); i++) if (r.simGates[i].state == 0) { next = i; break; }
    const int PER = 5 * 6;                 // two posts, the bar, the line on the road, a faint pane: 5 quads
    WorldVertex* v = (WorldVertex*)gfx::frameAlloc((int)r.simGates.size() * PER * sizeof(WorldVertex));
    if (!v) return;
    int o = 0;
    auto quad = [&](const V3& a, const V3& b, const V3& c, const V3& d, u32 col) {
        V3 A = a - cam.eye, B = b - cam.eye, C = c - cam.eye, D = d - cam.eye;
        WorldVertex q[6] = {{0, 0, col, A.x, A.y, A.z}, {0, 0, col, B.x, B.y, B.z}, {0, 0, col, C.x, C.y, C.z},
                            {0, 0, col, A.x, A.y, A.z}, {0, 0, col, C.x, C.y, C.z}, {0, 0, col, D.x, D.y, D.z}};
        for (int k = 0; k < 6; k++) v[o++] = q[k];
    };
    const float HW = Race::SIM_GATE_HW, H = 3.0f, POST = 0.22f, BAR = 0.30f;
    for (int i = 0; i < (int)r.simGates.size(); i++) {
        const Race::SimGate& g = r.simGates[i];
        float ahead = t.wrap(g.s - me.s); if (ahead > t.length * 0.5f) ahead -= t.length;
        if (ahead < -30 || ahead > 500) continue;
        u32 col = g.state == 1 ? RGBA(80, 255, 120, 170) : g.state == 2 ? RGBA(255, 70, 60, 150)
                : i == next ? RGBA(60, 220, 255, 235) : RGBA(255, 160, 40, 200);
        int pi = t.index(g.s);
        const TrackPoint& q = t.pts[pi];
        auto at = [&](float d, float z) { V3 w = q.p + q.n * d; w.z = q.p.z + t.groundAt(g.s, d) + z; return w; };
        float L = g.d + HW, R = g.d - HW;
        quad(at(L + POST, 0), at(L - POST, 0), at(L - POST, H), at(L + POST, H), col);            // the left post
        quad(at(R + POST, 0), at(R - POST, 0), at(R - POST, H), at(R + POST, H), col);            // the right post
        quad(at(L + POST, H - BAR), at(R - POST, H - BAR), at(R - POST, H), at(L + POST, H), col); // the bar
        // the line on the road between the posts, and a faint pane to drive through (the next gate only)
        V3 f = q.t * 0.25f;
        quad(at(L, 0.04f) - f, at(R, 0.04f) - f, at(R, 0.04f) + f, at(L, 0.04f) + f, col);
        if (i == next) quad(at(L, 0), at(R, 0), at(R, H - BAR), at(L, H - BAR), RGBA(60, 220, 255, 38));
    }
    if (!o) return;
    gfx::flushCache(v, o * (int)sizeof(WorldVertex));
    gfx::bindTexture(nullptr);
    gfx::setBlend(true); gfx::setDepthWrite(false);
    gfx::drawWorld(v, o, PRIM_TRIANGLES, M4::identity());
    gfx::setDepthWrite(true); gfx::setBlend(false);
}

float Renderer::dryLineAlpha(const Race& r) { return 0.70f * fminf(1.0f, r.wet * 2.2f) * r.dryLine; }   // (0.42 / 1.6 was hard to see on the Vita screen)

void Renderer::drawDryLine(const Race& r, const Camera& cam) {
    float a = dryLineAlpha(r);
    if (a < 0.02f || r.line.empty() || r.cars.empty()) return;
    const Track& t = r.track;
    float s0 = r.player().s;
    float back = 60, ahead = perf.potato ? 120.0f : 240.0f;
    int nSeg = (int)((back + ahead) / t.step);
    const int PER = 24;                    // per segment: 2 strips x 2 quads x 2 triangles x 3
    WorldVertex* v = (WorldVertex*)gfx::frameAlloc((nSeg + 1) * PER * sizeof(WorldVertex));
    if (!v) return;
    u32 full = RGBA(8, 10, 16, (int)(a * 255)), clear = RGBA(8, 10, 16, 0);     // (a touch blue: standing water)
    int o = 0;
    auto col = [&](float s, float d, V3& out) {
        int i = t.index(s);
        const TrackPoint& q = t.pts[i];
        V3 w = q.p + q.n * d;
        w.z = q.p.z + t.groundAt(s, d) + 0.03f;     // (just above the tarmac: groundAt is the height off the centre line)
        out = w - cam.eye;
    };
    V3 prev[6]; bool have = false;
    for (int k = 0; k <= nSeg; k++) {
        float s = t.wrap(s0 - back + k * t.step);
        int i = t.index(s);
        float hw = t.pts[i].hw, L = r.line[i];
        // across the road, left to right: the left edge, the soft edge, clear of the line ... and the same on the right
        float dL0 = hw, dL1 = fminf(hw, L + 2.7f), dL2 = fminf(hw, L + 1.5f);
        float dR2 = fmaxf(-hw, L - 1.5f), dR1 = fmaxf(-hw, L - 2.7f), dR0 = -hw;
        V3 cur[6];
        col(s, dL0, cur[0]); col(s, dL1, cur[1]); col(s, dL2, cur[2]);
        col(s, dR2, cur[3]); col(s, dR1, cur[4]); col(s, dR0, cur[5]);
        if (have) {
            static const int SEG[4][2] = {{0, 1}, {1, 2}, {3, 4}, {4, 5}};
            for (auto& sg : SEG) {
                int x = sg[0], y = sg[1];
                u32 cx = (x == 2 || x == 3) ? clear : full, cy = (y == 2 || y == 3) ? clear : full;
                WorldVertex a0{0, 0, cx, prev[x].x, prev[x].y, prev[x].z}, a1{0, 0, cy, prev[y].x, prev[y].y, prev[y].z};
                WorldVertex b0{0, 0, cx, cur[x].x, cur[x].y, cur[x].z}, b1{0, 0, cy, cur[y].x, cur[y].y, cur[y].z};
                v[o++] = a0; v[o++] = b0; v[o++] = b1; v[o++] = a0; v[o++] = b1; v[o++] = a1;
            }
        }
        for (int j = 0; j < 6; j++) prev[j] = cur[j];
        have = true;
    }
    if (!o) return;
    gfx::flushCache(v, o * (int)sizeof(WorldVertex));
    gfx::bindTexture(nullptr);
    gfx::setBlend(true); gfx::setDepthWrite(false);
    gfx::drawWorld(v, o, PRIM_TRIANGLES, M4::identity());
    gfx::setDepthWrite(true); gfx::setBlend(false);
}
