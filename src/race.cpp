#include "setupeng.h"
#include "race.h"
#include "career.h"
#include "settings.h"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <cstdlib>

static const float G = 9.81f;
static const float WHEELBASE = 2.9f;
static const float CAR_LEN = 4.8f, CAR_W = 1.95f;
static const float GEAR7[8] = {0, 0.36f, 0.49f, 0.60f, 0.70f, 0.79f, 0.89f, 1.0f};
static const float GEAR6[8] = {0, 0.40f, 0.53f, 0.65f, 0.77f, 0.88f, 1.0f, 1.0f};
// Hypercars: seven-speed sequential gearboxes; LMGT3s: six speeds
static int topGear(const Car& c) { return c.def->era == ERA_GT3 ? 6 : 7; }
#define GEAR (c.def->era == ERA_GT3 ? GEAR6 : GEAR7)

const ClassPhys& Race::phys(int era) {
    // tuned so the AI on Hard laps close to real WEC pole times (tests: physlap at Le Mans, Spa, Fuji)
    //                                  top   mu     dfV   brake  cdA    cap   fuel  ers   drs    refuel vsc
    static ClassPhys E[ERA_COUNT] = {{340, 1.170f, 60, 2.00f, 1.00f, 2.4f, 68,  60,  false, true,  true},    // Hypercar (LMH / LMDh)
                                     {300, 1.060f, 78, 1.75f, 1.21f, 1.8f, 75,  0,   false, true,  true}};   // LMGT3
    // The AI on Normal, alone, dry (emr_test physlap), against the 2025 poles (in brackets), after
    // Formula Legends' own per-circuit spread (its AI is 3-9 % off the real F1 poles, circuit by circuit):
    //   Hypercar  Qatar 1:45.9 (1:38.4)  Imola 1:32.6 (1:28.9)  Le Mans 3:36.3 (3:23.2)  Fuji 1:29.8 (1:28.9)  Bahrain 1:48.3 (1:46.8)
    //   LMGT3     Qatar 2:01.5 (~1:54)   Imola 1:45.7 (1:42.9)  Le Mans 4:09.6 (3:52.8)  Fuji 1:43.2 (1:40.0)  Bahrain 2:02.1 (2:01.7)
    // WEC: refuelling at every stop, a full-course yellow / slow zones before the safety car, no DRS.
    // Hybrids (Hypercars only): the BoP caps the total power, so the battery's boost is small (+60 kW);
    // the LMH's front motor only drives above 190 km/h (the BoP speed), the LMDh's rear one anywhere.
#ifndef PLATFORM_VITA
    // tests: FL_PHYS="era mu dfV cdA cap" overrides one era's numbers (lap-time tuning)
    static bool once = false;
    if (!once) {
        once = true;
        if (const char* o = getenv("FL_PHYS")) {
            int e; float mu, df, cd, cap;
            if (sscanf(o, "%d %f %f %f %f", &e, &mu, &df, &cd, &cap) == 5 && e >= 0 && e < ERA_COUNT) { E[e].muBase = mu; E[e].downforceV = df; E[e].cdA = cd; E[e].aeroCap = cap; }
        }
    }
#endif
    return E[era < 0 ? 0 : era % ERA_COUNT];
}

// how each era's car behaves at and past the limit (the player's car; the AI drives on the line)
//   1980: the wing car: huge grip in fast corners while the skirts seal, little in slow ones; stiff,
//         heavy unassisted steering, and it lets go suddenly when it does
//   2010: lots of grip right up to the edge, a quick turn-in; it bites back, but less than 1998
//   2016: hybrid torque, stable and forgiving, a touch of understeer
//   2025: the heaviest: slower to turn in and to stop, planted in fast corners, understeer in slow ones
struct EraFeel { float stepOut, stepRate, feed, settle, spin, kick, turnIn, slowGrip; };
static const EraFeel FEEL[ERA_COUNT] = {
    //  stepOut stepRate feed  settle spin   kick  turnIn slowGrip
    {   0.40f,  1.00f,  0.45f, 4.2f,  0.62f, 0.90f, 10.0f, 0.97f },   // Hypercar: planted at speed, some understeer when slow
    {   0.38f,  0.90f,  0.55f, 3.8f,  0.60f, 0.80f,  9.0f, 1.00f }};  // LMGT3: heavier, more mechanical grip, slides more readily

// the chassis and tyres (all cars, the AI too; Race::physics):
//   transfer  how much braking / accelerating moves grip between the axles
//   circleB/T how much braking / full traction takes from the cornering grip (the tyres share one grip)
//   rotate    how much a loaded nose (trail braking, lifting) turns the car in (the player's car)
//   power     how readily the throttle slides the rear out of a corner (the player's car)
//   shift     drive cut on an upshift (1980: a manual box; later: seamless)
//   dirty     front downforce lost right behind another car
struct HandEra { float transfer, circleB, circleT, rotate, power, shift, dirty; };
static const HandEra HAND[ERA_COUNT] = {
    //  transfer circleB circleT rotate power  shift  dirty
    {   0.11f,  0.64f,  0.48f,  1.4f,  1.1f,  0.03f, 0.22f },   // Hypercar: hybrid torque, much downforce
    {   0.15f,  0.62f,  0.50f,  1.7f,  1.2f,  0.04f, 0.10f }};  // LMGT3: weight moves more, ABS and traction control

// the chassis settings (Chassis): ride height (low / medium / high) and the differential (open / medium / locked)
static const float RIDE_DF[3] = {1.02f, 1.0f, 0.97f}, RIDE_DRAG[3] = {1.01f, 1.0f, 0.99f};
static const float RIDE_PLANK[3] = {-0.045f, -0.06f, -0.075f};    // the body's travel (m) before the plank meets the road
static const float DIFF_TRACTION[3] = {0.95f, 1.0f, 1.04f}, DIFF_ENTRY[3] = {1.3f, 1.0f, 0.7f}, DIFF_POWER[3] = {0.75f, 1.0f, 1.3f};
// tyre pressure: grip falls off away from the best hot pressure (+-0.06 bar is fine)
static float pressGrip(float p) { return fmaxf(0.9f, 1 - 0.4f * fmaxf(0, fabsf(p - PRESS_BEST) - 0.06f)); }

// tyre grip from temperature (as in tyreGrip): full between 80 and 105 deg C
static inline float sqf(float x) { return x * x; }

// standing water (0..1) and the speed past which a car's tyres start to aquaplane (puddles in places)
float Race::standingWater() const { return clampf((wet - 0.55f) / 0.45f, 0, 1) * clampf((rain - 0.4f) / 0.4f, 0.3f, 1); }
float Race::aquaSpeed(const Car& c, int i) const {
    float vA = c.tyre == TY_WET ? 72 : (c.tyre == TY_INTER ? 58 : 40);       // m/s (~260 / 210 / 145 km/h)
    if (((unsigned)i * 2654435761u >> 28) < 3) vA *= 0.8f;
    return vA;
}
static float tempGrip(float T) { return T < 80 ? 1 - fminf(0.08f, (80 - T) * 0.0025f) : (T > 105 ? 1 - fminf(0.06f, (T - 105) * 0.003f) : 1.0f); }

static uint32_t seed = 7;
static float frand() { seed = seed * 1664525u + 1013904223u; return (seed >> 8) * (1.0f / 16777216.0f); }

static float topSpeed(const CarDef* d) {
    const ClassPhys& p = Race::phys(d->era);
    // power = drag * v  ->  v = cbrt(P / (0.5 rho CdA))
    float P = d->powerKW * 1000 * (1 + d->topGain);
    return cbrtf(P / (0.5f * 1.2f * p.cdA * d->aero));
}

bool Race::start(const RaceSettings& s0, Session ses, const std::vector<int>* gridOrder) {
    RaceSettings s = s0;
    if (s.laps >= 999 && s.track >= 0 && s.track < TRACK_COUNT) s.laps = TRACKS[s.track].gpLaps;   // the full Grand Prix distance
    if (s.timeTrial) { s.opponents = 0; s.weather = ttRain ? WX_WET : WX_DRY; s.weekend = false; ses = SES_PRACTICE; }
    set = s;
    session = ses;
    chequered = false;
    sessionLength = s.sessionMin * 60.0f;   // (a time trial too: a session of its own length)
    if (ses != SES_QUALI) hyperpole = false;
    if (hyperpole) sessionLength = HYPERPOLE_MIN * 60.0f;   // the shootout: ten minutes, one or two runs each
    ghost.clear(); ghostRec.clear(); ghostLap = 0; lapInvalid = false; newRecord = false; ttDeltaOn = false;
    if (!track.load(&TRACKS[s.track])) return false;
    era = CARS[s.car].era;
    real = cfg.real;
    hand.clear();
#ifndef PLATFORM_VITA
    if (getenv("FL_GRIP")) gripScale = (float)atof(getenv("FL_GRIP"));   // tests
#endif
    plan();
    setupPit();
    setupDrs();
    setupErs();
    cars.clear(); msgs.clear(); debris.clear(); parts.clear(); sfxEvents.clear(); markFirst.clear();
    sc = SafetyCar(); scCooldown = 60; fcy = 0; fcyWarn = 0; zones.clear(); rs = RadioState();
    rubber = clampf(s.rubber, 0, 1); rubberMsg = (int)(rubber * 4); radioPending = -1; formation = false; timeAccel = 1;
    seed = 1234 + s.track * 77 + s.car * 13;
    const CarDef* me = &CARS[s.car];
    // the field: the player's team-mate first, then alternate the other cars in both classes
    std::vector<std::pair<const CarDef*, int>> entries;
    entries.push_back({me, me->numbers[0]});
    std::vector<std::pair<const CarDef*, int>> pool;
    if (me->numbers[1]) pool.push_back({me, me->numbers[1]});   // (the career team runs one car)
    era = me->era;
    for (int k = 0; k < 2; k++)
        for (int i = 0; i < CAR_PICK; i++)
            if (&CARS[i] != me && !(i == s.skipCar && (s.career || CARS[i].numbers[k] == s.skipNum))) pool.push_back({&CARS[i], CARS[i].numbers[k]});
    std::vector<std::pair<const CarDef*, int>> hy, gt;
    for (auto& e : pool) (e.first->cls == CLASS_HYPER ? hy : gt).push_back(e);
    size_t a = 0, b = 0;
    if (me->cls == CLASS_HYPER && !hy.empty()) { entries.push_back(hy[0]); a = 1; }
    if (me->cls == CLASS_GT3 && !gt.empty()) { entries.push_back(gt[0]); b = 1; }
    while ((int)entries.size() < s.opponents + 1 && (a < hy.size() || b < gt.size())) {
        if (a < hy.size()) entries.push_back(hy[a++]);
        if ((int)entries.size() < s.opponents + 1 && b < gt.size()) entries.push_back(gt[b++]);
    }
    if (s.opponents <= 0) entries.resize(1);        // time trial: the player alone
    // grid: hypercars ahead of GTs, shuffled inside each class, player placed by the setting
    std::vector<int> order;
    for (int cls = 0; cls < 2; cls++) {
        std::vector<int> grp;
        for (int i = 0; i < (int)entries.size(); i++) if ((int)entries[i].first->cls == cls) grp.push_back(i);
        for (int i = (int)grp.size() - 1; i > 0; i--) { int j = (int)(frand() * (i + 1)) % (i + 1); std::swap(grp[i], grp[j]); }
        if ((int)me->cls == cls) {
            grp.erase(std::find(grp.begin(), grp.end(), 0));
            int at = s.startPos == 0 ? 0 : (s.startPos == 1 ? (int)grp.size() / 2 : (int)grp.size());
            grp.insert(grp.begin() + at, 0);
        }
        order.insert(order.end(), grp.begin(), grp.end());
    }
    if (gridOrder && !gridOrder->empty()) {
        std::vector<int> o2;
        for (int num : *gridOrder)
            for (int i = 0; i < (int)entries.size(); i++) if (entries[i].second == num) o2.push_back(i);
        if (o2.size() == entries.size()) order = o2;
    }
    seed = seed * 31 + (uint32_t)ses * 7919u + (uint32_t)(sys::timeSec() * 1000);   // drivers' form differs per session
    // corner/straight speed as a share of the limit, and the most throttle the AI uses
    static const float SKILL[DIFF_COUNT] = {0.82f, 0.88f, 0.97f, 0.74f, 0.62f};   // (Easy, Normal stepped down so Hard, near the limit, is clearly faster than Normal)
    static const float POWER[DIFF_COUNT] = {1.0f, 1.0f, 1.0f, 0.85f, 0.6f};
    int dl = s.difficulty < 0 || s.difficulty >= DIFF_COUNT ? DIFF_NORMAL : s.difficulty;
    for (int k = 0; k < (int)order.size(); k++) {
        Car c;
        c.def = entries[order[k]].first;
        c.number = entries[order[k]].second;
        c.player = order[k] == 0;
        c.skill = SKILL[dl] * (0.985f + frand() * 0.03f);
        if (s.career && !c.player && g_careerRival && c.number == g_careerRival) c.skill = fminf(c.skill * RIVAL_SKILL, fmaxf(c.skill, 0.998f));   // (career: the season's rival; never past the limit)
        c.throttleCap = POWER[dl];
        c.lineBias = (frand() - 0.5f) * 0.6f;
        c.gear = 1; c.rpm = c.def->idleRpm;
        crewDrivers(c);
        if (c.player && s.career) { c.drv[1] = s.crew[1]; c.drv[2] = s.crew[2]; c.drv[1].fatigue = c.drv[2].fatigue = 0; c.drv[1].hours = c.drv[2].hours = 0; }
        // career: the team's second car is driven by your first hired driver
        if (!c.player && s.career && c.def == me) { c.drv[0] = s.crew[1]; c.drv[0].fatigue = 0; c.driver = 0; }
        c.mgr.team = c.def == me && s.opponents > 0;     // our team's cars (the manager's)
        if (c.player) playerIdx = k;
        cars.push_back(c);
    }
    // race clock: a timed race stands for the event's real length (e.g. 6 h in 30 min = 12x)
    const TrackDef& td = TRACKS[s.track];
    float hours = s.eventHours > 0 ? s.eventHours : td.hours;
    if (set.raceMin >= RACE_FULL) set.raceMin = (int)(hours * 60 + 0.5f);     // the full length, in real time
    s.raceMin = set.raceMin;
    timeScale = (ses == SES_RACE && s.raceMin > 0) ? hours * 60.0f / s.raceMin : 1.0f;
    {
        float estLap = track.length / 52.0f;
        consumeScale = fmaxf(1.0f, fminf(timeScale, 3900.0f / (5.0f * estLap)));
        // the shootout has room for two runs (out, push, in) even at Le Mans, where the real one is 30 min
        if (hyperpole) sessionLength = fmaxf(HYPERPOLE_MIN * 60.0f, ceilf(estLap * 6.0f / 300.0f) * 300.0f);
    }
    startHour = ses == SES_RACE ? td.startHour : (ses == SES_PRACTICE ? 10.5f : 14.0f);
    // weather
    rain = 0; wet = 0; dryLine = 0; storm = false; lightning = 0; nextStrike = 15; thunderPending = -1;
    if (s.weather == WX_WET) { rain = rainTarget = 0.6f; wet = 0.8f; }
    else if (s.weather == WX_STORM) { rain = rainTarget = 0.75f; wet = 0.9f; storm = true; }
    else if (s.weather == WX_SIMULATED) { rainTarget = frand() < 0.3f ? 0.2f + frand() * 0.7f : 0; rain = rainTarget * 0.5f; wet = rain; }
    rainTimer = 120 + frand() * 300;
    rollNextRain();
    {
        // WEC: a tank lasts a stint of ~45-55 min (the energy allowance per stint): ~180 km for a
        // Hypercar, ~170 km for an LMGT3; Michelin's mediums are good for two stints, softs for one,
        // hards for nearly three; inters and wets about a stint and a half
        tankKm = 180; tankKmGT = 170;
        static const float LIFE[TY_COUNT] = {200, 360, 480, 270, 270};
        for (int t = 0; t < TY_COUNT; t++) tyreKm[t] = fmaxf(LIFE[t], track.length / 1000.0f * 1.2f);
    }
    int startTyre = bestTyreFor(wet);
    for (auto& c : cars) { c.tyre = startTyre; c.fuel = 1; }
    {
        Car& me = cars[playerIdx];
        me.su = s.setup; me.ch = playerChassis;
        if (startTyre == TY_MEDIUM && me.su.tyre <= TY_HARD) me.tyre = me.su.tyre;      // dry: the compound chosen in the garage
        if (me.su.tyre >= TY_INTER && ses != SES_RACE) me.tyre = me.su.tyre;          // practice / qualifying: inters or wets by choice
        me.fuel = clampf(me.su.fuel / 100.0f, 0.1f, 1.0f);
    }
    time = 0; over = false;
    setupStart();
    for (auto& c : cars) pose(c);
    rank();
    return true;
}

// at the flag: last in class, out of the points (WEC: the top ten score), or just a poor day
int Race::finishCall(const Car& c) {
    int pos = classPosition(c), n = classCount((int)c.def->cls);
    if (n > 3 && pos == n) return RADIO_RES_LAST;
    if (n > 10 && pos > 10) return RADIO_RES_POINTS;
    if (!badResult(c)) return RADIO_FINISH;
    static const int BAD[3] = {RADIO_RES_AWFUL, RADIO_RES_TOUGH, RADIO_RES_NOTWANTED};
    return BAD[(c.number + (int)time) % 3];
}

void Race::end() {
    track.free();
    std::vector<Car>().swap(cars); std::vector<Debris>().swap(debris); std::vector<Particle>().swap(parts);
    std::vector<float>().swap(line); std::vector<float>().swap(vmax[0]); std::vector<float>().swap(vmax[1]); drsZones.clear();
    std::vector<float>().swap(markFirst); msgs.clear();
}

void Race::plan() {
    int n = track.n;
    line.assign(n, 0);
    std::vector<float> raw(n);
    for (int i = 0; i < n; i++) {
        float now = 0, ahead = 0;
        for (int k = -2; k <= 2; k++) now += track.pts[(i + k + n) % n].curv;
        for (int k = 3; k < 18; k++) ahead += track.pts[(i + k) % n].curv;
        now /= 5; ahead /= 15;
        float r = clampf((now * 1.0f - ahead * 0.8f) * 260.0f, -1, 1);
        raw[i] = r * (track.pts[i].hw - 1.6f);
    }
    for (int pass = 0; pass < 3; pass++) {
        std::vector<float> t = raw;
        for (int i = 0; i < n; i++) { float s = 0; for (int k = -4; k <= 4; k++) s += t[(i + k + n) % n]; raw[i] = s / 9; }
    }
    line = raw;
    for (int cls = 0; cls < 2; cls++) {
        const ClassPhys& p = phys(cls);              // each class its own speed plan
        float vtop = p.topKmh / 3.6f;
        std::vector<float> v(n);
        for (int i = 0; i < n; i++) {
            float k = 0; for (int j = -3; j <= 3; j++) k += track.pts[(i + j + n) % n].curv;
            k = fabsf(k / 7) / 1.3f;
            float mu = p.muBase * gripScale * surfaceGrip() * G, aero = mu / (p.downforceV * p.downforceV);
            float vc = k > aero + 1e-6f ? sqrtf(mu / (k - aero)) : 999.0f;
            // past the downforce cap the grip stops growing with speed
            float vcap = p.downforceV * sqrtf(p.aeroCap - 1);
            if (vc > vcap && k > 1e-6f) vc = fmaxf(vcap, sqrtf(mu * p.aeroCap / k));
            v[i] = fminf(vc, vtop);
        }
        for (int pass = 0; pass < 2; pass++)
            for (int i = n - 1; i >= 0; i--) {
                int j = (i + 1) % n;
                float vv = v[j];
                float dec = p.brakeG * G * fminf(1 + (vv / p.downforceV) * (vv / p.downforceV), 2.6f) * 0.82f;
                dec += G * track.pts[i].grade;
                float lim = sqrtf(vv * vv + 2 * fmaxf(dec, 3.0f) * track.step);
                if (v[i] > lim) v[i] = lim;
            }
        vmax[cls] = v;
    }
}

// the surface under the car: the road (with the grade), the verge sloping up or down to the barrier,
// the kerbs (raised 4 cm, ramping up over their first 35 cm). fwd / left follow the surface.
void Race::surfaceFrame(const Car& c, V3& pos, V3& fwd, V3& left) const {
    V3 p, t, l; float hw;
    track.frame(c.s, p, t, l, hw);
    float th = atan2f(t.y, t.x) + c.yaw;
    float grade = track.gradeAt(c.s);
    float cp = 1.0f / sqrtf(1 + grade * grade), sp = grade * cp;
    fwd = V3(cosf(th) * cp, sinf(th) * cp, sp);
    left = V3(-sinf(th), cosf(th), 0);
    float k = 0, gz = inPitLane(c) ? 0 : track.groundAt(c.s, c.d, &k);
    if (gz != 0 || k != 0) {
        V3 g = l * (c.d >= 0 ? k : -k);                // uphill direction across the verge, metres up per metre
        fwd = norm(fwd + V3(0, 0, fwd.x * g.x + fwd.y * g.y));
        left = norm(left + V3(0, 0, left.x * g.x + left.y * g.y));
    }
    pos = p + l * c.d + V3(0, 0, gz);
    float ad = fabsf(c.d);
    if (ad > hw && ad < hw + 1.3f && track.pts[track.index(c.s)].kerb && !inPitLane(c)) pos.z += 0.04f * clampf((ad - hw) / 0.35f, 0, 1);
}

void Race::pose(Car& c) const {
    V3 p, f, l;
    surfaceFrame(c, p, f, l);
    V3 u = cross(f, l);
    c.body.gPos = p + V3(0, 0, c.lift); c.body.gUp = u;
    // the body on its springs: pitched and rolled against the road, and above it in the air
    const CarBody& b = c.body;
    if (b.pitch != 0 || b.roll != 0) {
        float cp = cosf(b.pitch), sp = sinf(b.pitch);
        V3 f2 = f * cp + u * sp, u2 = u * cp - f * sp;
        float cr = cosf(b.roll), sr = sinf(b.roll);
        V3 l2 = l * cr + u2 * sr;
        f = norm(f2); l = norm(l2); u = cross(f, l);
    }
    c.fwd = f; c.left = l; c.up = u;
    c.pos = p + V3(0, 0, c.lift + fmaxf(b.hOff, -0.03f));      // (pressed down by downforce: a few cm at most)
}

// The car's body on its suspension. It is not glued to the road: the springs push it along the
// surface, but over a crest (or off a kerb) it keeps its upward speed and flies until weight and
// downforce bring it down; in the air it holds its pitch while the road falls away beneath it, and
// the tyres carry less (or none) of the load, so there is less grip (none in the air). Dips press it
// down and give a little more. Braking dips the nose, accelerating squats, corners roll it outwards.
void Race::bodyUpdate(Car& c, float dt, float gEff, float accLong, float accLat) {
    CarBody& b = c.body;
    V3 sp, sf, sl;
    surfaceFrame(c, sp, sf, sl);
    float zs = sp.z, ps = asinf(clampf(sf.z, -1, 1)), rs = asinf(clampf(sl.z, -1, 1));
    if (!b.init || fabsf(zs - b.zPrev) > 1.5f || c.lift > 0 || dt <= 0) {
        // first step, or the car was put somewhere new (pits, a restart, the intro): sit on the road
        b = CarBody(); b.init = true; b.zPrev = zs; b.psPrev = ps; b.rsPrev = rs;
        // already moving with the road: a car put down at speed on a slope (FLYING LAP) climbs or falls
        // with it. Starting it at vz 0 on a downhill made the road drop away from it and it flew
        b.vz = c.v * cosf(c.yaw - c.drift) * track.gradeAt(c.s);
        return;
    }
    const float W = 2 * 3.14159f * 3.2f, K = W * W, C = 2 * 0.75f * W, E0 = G / K;   // ~3 Hz ride, well damped
    const float WP = 2 * 3.14159f * 2.6f;
    int n = (int)ceilf(dt / (1.0f / 60) - 0.01f); if (n < 1) n = 1; if (n > 4) n = 4;
    float h = dt / n;
    float zsDot = (zs - b.zPrev) / dt, psDot = (ps - b.psPrev) / dt, rsDot = (rs - b.rsPrev) / dt;
    float F = 0;
    const float plank = RIDE_PLANK[c.ch.ride < 0 || c.ch.ride > 2 ? 1 : c.ch.ride];
    bool bottomed = false;
    for (int i = 0; i < n; i++) {
        float z0 = b.zPrev + zsDot * h * i, z1 = z0 + zsDot * h;
        float e = b.hOff, er = b.vz - zsDot;
        F = 0;
        if (e < E0) F = fmaxf(0, K * (E0 - e) - C * er);            // the tyres push, they never pull
        if (e < plank) { F += 4 * K * (plank - e); bottomed = true; }   // bump stops / the plank
        b.vz += (F - gEff) * h;
        float zw = z0 + e + b.vz * h;
        b.hOff = zw - z1;
        if (b.hOff < -0.10f) { b.hOff = -0.10f; if (b.vz < zsDot) b.vz = zsDot; }
        bool inAir = F <= 0 && b.hOff > E0;
        if (inAir) {
            // the body holds its angle while the road changes under it; the nose drops a touch
            b.pitch -= psDot * h + 0.04f * h; b.roll -= rsDot * h;
        } else {
            float tp = clampf(accLong * 0.0006f, -0.03f, 0.012f), tr = clampf(accLat * 0.0005f, -0.03f, 0.03f);
            b.pitchV += (WP * WP * (tp - b.pitch) - 2 * 0.8f * WP * b.pitchV) * h; b.pitch += b.pitchV * h;
            b.rollV += (WP * WP * (tr - b.roll) - 2 * 0.8f * WP * b.rollV) * h; b.roll += b.rollV * h;
        }
        b.air = inAir ? b.air + h : 0;
    }
    b.pitch = clampf(b.pitch, -0.35f, 0.35f); b.roll = clampf(b.roll, -0.35f, 0.35f);
    float ratio = clampf(F / fmaxf(gEff, 1.0f), 0, 1.6f);
    b.load += (ratio - b.load) * (1 - expf(-dt / 0.10f));     // the tyres take ~0.1 s to answer
    b.zPrev = zs; b.psPrev = ps; b.rsPrev = rs;
    if (bottomed && c.v > 25) { Handling& H = handOf(c); if (H.bottom <= 0) bottomEvents++; H.bottom = 0.15f; }
}

// A barrier hit (sg: +1 the left-hand barrier, -1 the right). The car keeps its speed along the
// wall less the scrub of the impact, and bounces off a little, instead of being turned to run parallel
// to it; the nose is knocked away from the wall. Returns the speed into the wall (m/s), 0 if moving away.
float Race::wallHit(Car& c, float sg) {
    float travel = c.yaw - c.drift;
    float along = c.v * cosf(travel), into = c.v * sinf(travel) * sg;
    if (into <= 0) return 0;
    { float& j = handOf(c).jolt; j = fmaxf(j, into); }                // (the vibration)
    float out = -0.22f * into;                                         // a little bounce
    float scrub = 0.45f * 1.22f * into;                                // friction against the barrier
    along = along > 0 ? fmaxf(0, along - scrub) : fminf(0, along + scrub);
    float nt = atan2f(out * sg, along);
    c.v = sqrtf(along * along + out * out);
    if (c.v < 0.5f) { c.v = 0; nt = 0; }
    // the hit turns the nose away from the wall: a glancing blow is a twitch, a big one can spin it
    // (steering help Strong, spinsOn off: a hit only twitches the nose, the car never spins)
    float kick = c.human && !c.spinning ? -sg * clampf(into * 0.018f, 0, spinsOn || !c.player ? 0.7f : 0.2f) : 0;
    c.drift = wrapPi(c.drift * 0.4f + kick);
    c.yaw = wrapPi(nt + c.drift);
    if (c.human && fabsf(c.drift) > 0.62f && c.v > 12 && (spinsOn || !c.player)) c.spinning = true;
    return into;
}

void Race::physics(Car& c, float dt) {
    const ClassPhys& p = phys(c.def->era);
    float mass = c.def->massKg + c.fuel * p.fuelKg;
    static const float MAP_POWER[MAP_COUNT] = {0.72f, 1.0f, 1.04f}, MAP_FUEL[MAP_COUNT] = {0.6f, 1.0f, 1.25f};
    int map = c.su.map;
    if (!c.player && sc.state) map = MAP_SC;        // the AI saves fuel behind the safety car
    float wingD = (c.su.wing - 3) * 0.06f, wingDrag = 1 + (c.su.wing - 3) * 0.045f;
    float P = c.def->powerKW * 1000 * (1 - 0.45f * c.dmg[DM_ENGINE]) * MAP_POWER[map];
    if (c.fuel <= 0) P *= 0.08f;                         // out of fuel: crawling on the last drops
    Handling& H = handOf(c);
    const HandEra& HE = HAND[c.def->era % ERA_COUNT];
#ifndef PLATFORM_VITA
    static int hoff = getenv("FL_HOFF") ? atoi(getenv("FL_HOFF")) : 0;   // tests: switch parts off (1 grip circle, 2 axle balance, 4 traction, 8 AI brake limit)
#else
    const int hoff = 0;
#endif
    // a 1980 turbo: the boost builds a moment after the throttle goes down (lag), then arrives all at once
    bool turboLag = false;                       // (modern turbos: no lag to speak of)
    if (turboLag) { H.boost += (c.throttle - H.boost) * fminf(1.0f, dt / (c.throttle > H.boost ? 0.7f : 0.15f)); P *= 0.5f + 0.5f * H.boost * H.boost; }
    // mechanical problems: a dead turbo, an overheating engine, a throttle that cuts out
    P *= c.rel.powerK;
    if (c.rel.engT > 115) P *= fmaxf(0.7f, 1 - (c.rel.engT - 115) * 0.015f);
    if (c.rel.cut > 0) c.throttle = fminf(c.throttle, 0.05f);
    // hybrid (2014 on): braking charges the battery, deploying spends it: +120 kW (MGU-K) for up to
    // ~16 s a lap. It deploys by itself on parts of the track, set by the engine map:
    //   Safety-car map: never (charge only, and a trickle more while lifting)
    //   Normal: corner exits;  Attack: exits and all the straights
    // The DRS button adds a burst (with the flap, or on its own outside a DRS zone).
    // Normal also harvests a little at full throttle at the end of long straights (as real cars do).
    c.boosting = false; c.ersState = 0;
    c.ersBurst = fmaxf(0, c.ersBurst - dt);
    if (p.ersKW > 0 && c.pit == PIT_NONE && !hybridOff) {
        if (c.brake > 0.1f && c.v > 8) { c.ers = fminf(1.0f, c.ers + c.brake * fminf(c.v / 50.0f, 1.0f) * 0.10f * dt); c.ersState = 2; }
        else if (map == MAP_SC && c.throttle < 0.5f && c.v > 15) { c.ers = fminf(1.0f, c.ers + 0.02f * dt); c.ersState = 2; }
        int sec = ersSecAt(c.s);
        bool flat = c.throttle > 0.9f && c.brake < 0.05f && c.v > 14 && !sc.state && !formation && !slowAt(c.s);
        bool want = flat && map != MAP_SC && (sec == 1 || (map == MAP_ATTACK && sec == 2));
        if (flat && c.ersBurst > 0) want = true;
        if (c.def->type == TYPE_LMH && c.v < 190 / 3.6f) want = false;   // the LMH's front motor: only above the BoP speed
        if (want && c.ers > 0.01f && c.fuel > 0) {
            c.boosting = true; c.ersState = 1;
            c.ers = fmaxf(0.0f, c.ers - 0.062f * dt);
            P += p.ersKW * 1000.0f * (1 - 0.45f * c.dmg[DM_ENGINE]);
        } else if (flat && map == MAP_NORMAL && sec == 2 && c.v > 0.93f * topSpeed(c.def)) {
            c.ers = fminf(1.0f, c.ers + 0.03f * dt); c.ersState = 2;          // "super clipping"
            P *= 0.96f;
        }
    }
    int i = track.index(c.s);
    const TrackPoint& tp = track.pts[i];
    float hw = tp.hw;
    float ad = fabsf(c.d);
    bool pitLane = inPitLane(c);
    bool onKerb = tp.kerb && ad > hw && ad < hw + 1.3f;
    bool off = !pitLane && ad > hw + (tp.kerb ? 1.3f : 0.3f);
    bool leftSide = c.d > 0;
    bool gravel = off && (leftSide ? tp.gravelL : tp.gravelR);
    c.offTrack = off;

    // damage: aero parts cost downforce, body panels add drag, suspension costs grip
    float aeroLoss = 0.35f * c.dmg[DM_NOSE] + 0.3f * c.dmg[DM_WING] + (c.noseOff ? 0.15f : 0) + (c.wingOff ? 0.25f : 0);
    // 1980 wing cars: the sliding skirts seal the underbody; a kerb or a crest breaks the seal for a moment
    if (false) {                                  // (Formula Legends' 1980 wing-car skirts)
        bool kerbNow = tp.kerb && ad > hw + 0.5f && ad < hw + 1.3f && c.v > 25;     // right up on the kerb
        if (kerbNow || (c.body.init && c.body.load < 0.6f && c.v > 30)) H.skirt = 0.25f;
        else H.skirt = fmaxf(0, H.skirt - dt);
    }
    float aeroExtra = (H.skirt > 0 && !(hoff & 16) ? 0.30f : 0) + H.dirty * HE.dirty;   // downforce lost (skirts, turbulent air)
    int ride = c.ch.ride < 0 || c.ch.ride > 2 ? 1 : c.ch.ride, diff = c.ch.diff < 0 || c.ch.diff > 2 ? 1 : c.ch.diff;
    float aeroK = fminf(1 + (c.v / p.downforceV) * (c.v / p.downforceV) * (1 - aeroLoss) * (1 - aeroExtra) * (1 + wingD) * (c.drs ? 0.9f : 1.0f) * RIDE_DF[ride],
                        p.aeroCap * (1 + wingD) * RIDE_DF[ride]);
    // suspension: soft rides kerbs and a wet track better, stiff is sharper on smooth dry tarmac
    static const float KERB[3] = {0.96f, 0.90f, 0.84f}, DRY[3] = {0.985f, 1.0f, 1.012f}, WETK[3] = {1.03f, 1.0f, 0.97f};
    float suspK = DRY[c.su.susp] + (WETK[c.su.susp] - DRY[c.su.susp]) * wet;
    // (LMGT3s ride kerbs better than the stiff, low prototypes: half the grip loss)
    float kerbK = c.def->era == ERA_GT3 ? 1 - (1 - KERB[c.su.susp]) * 0.5f : KERB[c.su.susp];
    float gripMul = (off ? (gravel ? 0.42f : 0.55f) : (onKerb ? kerbK : 1.0f)) * c.def->grip * tyreGrip(c) * (1 - 0.25f * c.dmg[DM_SUSP]) * suspK;
    if (!off) gripMul *= rubberGrip(c);
    // sausage kerbs (chicanes): the inside wheels ride up the hump -- the car is thrown up and twitches,
    // and the tyres barely grip for a moment. Flat kerbs are just the kerb's own (kerbK) loss.
    {
        bool sausSide = c.d > 0 ? tp.sausageL : tp.sausageR;
        bool onSaus = sausSide && !pitLane && ad > hw + 0.35f && ad < hw + 1.3f + 0.35f + 0.95f;
        if (onSaus && H.sausage <= 0 && c.v > 15) {
            H.sausage = 0.45f; sausageHits++;
            if (c.body.init) c.body.vz += 0.35f + 0.012f * c.v;                 // up off the hump
            if (c.human && spinsOn) {                                            // the nose kicked away from the hump
                float sg = c.d > 0 ? 1.0f : -1.0f;
                float kick = -sg * clampf(c.v * 0.0012f, 0, 0.06f) * (steerHelp == 1 ? 0.5f : 1.0f);
                c.drift = wrapPi(c.drift + kick); c.yaw = wrapPi(c.yaw + kick);
            }
            if (real.on(real.ground) && session == SES_RACE && realFor(c) && c.v > 30) addDamage(c, DM_SUSP, 0.004f * c.v / 50.0f);
        }
        H.sausage = fmaxf(0, H.sausage - dt);
        if (H.sausage > 0) gripMul *= 0.75f;
    }
    // bottoming out: the plank on the road for a moment (low ride height, bumps, compressions)
    H.bottom = fmaxf(0, H.bottom - dt);
    if (H.bottom > 0) gripMul *= 0.88f;
    // (and the plank drags on the road: see below)
    // tyre pressures: each axle's hot pressure against the best (the car's balance shifts with it)
    float pkF = pressGrip(0.5f * (tyrePressure(c, 0) + tyrePressure(c, 1))), pkR = pressGrip(0.5f * (tyrePressure(c, 2) + tyrePressure(c, 3)));
    gripMul *= 0.5f * (pkF + pkR);
    if (c.rel.flat >= 0) gripMul *= 0.55f;               // running on a flat tyre
    // standing water: past a speed the tyre rides up on the water (wets clear far more than slicks)
    {
        float water = standingWater();
        float vA = aquaSpeed(c, i);
        float want = water * clampf((c.v - vA) / 20.0f, 0, 1);
        H.aqua += (want - H.aqua) * fminf(1.0f, dt * 5);
        gripMul *= 1 - 0.5f * H.aqua;
    }
    if (c.wear < 0.001f) H.flatSpot = 0;                  // new tyres
    gripMul *= 1 - 0.04f * H.flatSpot;
    // the tyres' share of the load (CarBody): light over a crest, none in the air, a little more in a dip
    // (tyres grip less than in proportion to load, so ~load^0.7)
    float loadK = c.body.init ? powf(clampf(c.body.load, 0, 1.4f), 0.7f) : 1.0f;
    // ground-effect / heavy cars: less grip in slow corners (fades out by ~180 km/h)
    float slowK = 1 - (1 - FEEL[c.def->era % ERA_COUNT].slowGrip) * clampf((50.0f - c.v) / 25.0f, 0, 1);
    float latMax0 = p.muBase * gripScale * surfaceGrip() * G * aeroK * gripMul * loadK * slowK;
    // the tyres share their grip: braking or full traction leaves less for cornering (last frame's use)
    float latMax = (hoff & 1) ? latMax0 : latMax0 * sqrtf(fmaxf(0.1f, 1 - sqf(HE.circleB * fminf(H.uB, 1.0f))) * fmaxf(0.1f, 1 - sqf(HE.circleT * fminf(H.uT, 1.0f))));
    // weight transfer: braking loads the nose (it bites), accelerating the tail (it pushes)
    H.wt += (clampf(-H.accPrev / (G * 1.8f), -1, 1) - H.wt) * fminf(1.0f, dt / 0.12f);
    float gAvg = tempGrip(c.tyreTemp());
    float frontK = (1 + HE.transfer * H.wt) * tempGrip((c.tyreT[0] + c.tyreT[1]) * 0.5f) / gAvg * (1 - 0.5f * H.dirty * HE.dirty);
    float rearK = (1 - HE.transfer * H.wt) * tempGrip((c.tyreT[2] + c.tyreT[3]) * 0.5f) / gAvg;
    {   // the axles' own pressures and wear: worn fronts push, worn rears slide
        float pkA = 0.5f * (pkF + pkR);
        float wF = 0.5f * (c.tyreWear[0] + c.tyreWear[1]), wR = 0.5f * (c.tyreWear[2] + c.tyreWear[3]);
        frontK *= pkF / pkA * (1 - 0.12f * (wF - c.wear));
        rearK *= pkR / pkA * (1 - 0.12f * (wR - c.wear));
    }
    if (c.player) playerLatMax = latMax;

    // ---- longitudinal
    static const float RATIO[3] = {0.95f, 1.0f, 1.05f};
    float vt = topSpeed(c.def) * (c.wingOff ? 1.02f : 1.0f);
    float gearTop = vt * 1.03f * GEAR[c.gear] * RATIO[c.su.gearing];
    c.rpm = fmaxf(c.def->idleRpm, c.def->maxRpm * c.v / fmaxf(gearTop, 1));
    float rpmFrac = c.rpm / c.def->maxRpm;
    // a downshift too early over-revs the engine and locks the rear wheels for a moment
    if (c.human && c.gear < H.lastGear && rpmFrac > 1.04f) {
        H.rearLock = 0.45f;
    }
    H.rearLock = fmaxf(0, H.rearLock - dt);
    // the torque curve: the turbos (most Hypercars, many LMGT3s) pull flat from low revs; the naturally
    // aspirated V8s and the V12 build to their peak
    bool turboEng = c.def->engine && strstr(c.def->engine, "urbo");
    float powerFrac = rpmFrac > 1.0f ? 0.0f : clampf(turboEng ? 0.72f + 0.38f * rpmFrac : 0.50f + 0.62f * rpmFrac, 0, 1);
    float force = c.throttle * P * powerFrac / fmaxf(c.v, 6.0f);
    float traction = 1.25f * mass * G * aeroK * gripMul * loadK * ((hoff & 4) ? 1.0f : clampf(rearK, 0.8f, 1.2f) * sqrtf(fmaxf(0.2f, 1 - sqf(0.6f * fminf(H.latUse, 1.0f)))));
    traction *= DIFF_TRACTION[diff];
    // the LMH's front motor drives the front wheels above 190 km/h (the regulations): four-wheel drive
    // while it deploys, so more drive out of fast corners and far less of it slides the rear
    bool frontDrive = c.def->type == TYPE_LMH && c.boosting && c.v >= 190 / 3.6f;
    if (frontDrive) traction *= 1.35f;
    // gear changes: the 1980 lever box cuts the drive for a moment
    if (c.gear != H.lastGear) { if (c.gear > H.lastGear && !(hoff & 32)) H.cut = HE.shift; H.lastGear = c.gear; }
    if (H.cut > 0) { H.cut -= dt; force = 0; }
    if (c.rel.cut > 0) force = 0;
    // traction control: the LMGT3s' cuts in early and firmly; the Hypercars' is lighter (the drivers lean on
    // the throttle more, and the LMH's front motor helps above 190 km/h)
    float tcK = c.def->era == ERA_GT3 ? 0.92f : 0.97f;
    if (force > traction * tcK) force = traction * tcK;
    H.uT = traction > 0 ? fminf(force / traction, 1.0f) * c.throttle : 0;
    float dragK = (1 + 0.12f * (c.dmg[DM_NOSE] + c.dmg[DM_LEFT] + c.dmg[DM_RIGHT]) - (c.wingOff ? 0.06f : 0)) * wingDrag * RIDE_DRAG[ride] * (c.drs ? 0.84f : 1.0f) * (1 - 0.32f * c.rel.tow);
    float drag = 0.5f * 1.2f * p.cdA * c.def->aero * dragK * c.v * c.v + 0.015f * mass * G;
    float grade = track.gradeAt(c.s);
    float slope = mass * G * grade / sqrtf(1 + grade * grade);
    float acc = (force - drag - slope) / mass;
    // brakes: the pressures set the strength; the best split is about 63 % front
    float bias = c.su.bias();
    // regenerative braking: while the battery takes charge, the Hypercars' motors brake one axle too --
    // the LMDh's on the rear axle (the balance moves back), the LMH's on the front (it moves forward).
    // A full battery: no regen, and the brakes feel as set.
    bool regen = c.def->cls == CLASS_HYPER && p.ersKW > 0 && !hybridOff && c.brake > 0.1f && c.v > 8 && c.ers < 0.99f && c.pit == PIT_NONE;
    if (regen) bias += c.def->type == TYPE_LMH ? 0.025f : -0.035f;
    float brakeK = fminf(1.0f, (c.su.brakeF + c.su.brakeR) / 115.0f) * (1 - 1.4f * fabsf(bias - 0.63f));
    float brakeDec = c.brake * p.brakeG * G * fminf(aeroK, 2.6f) * (off ? 0.6f : 1.0f) * fminf(1.0f, tyreGrip(c) + 0.15f) * brakeK * fminf(loadK, 1.1f);
    {   // brake temperature (Realism): cold discs bite less, past their range they fade; a brake fault halves them
        float bt = c.rel.brakeT, fadeAt = c.def->era == ERA_GT3 ? 850.0f : 950.0f;   // LMGT3: steel discs fade earlier than carbon
        float k2 = bt < 150 ? 0.85f + bt * 0.001f : (bt > fadeAt ? fmaxf(0.55f, 1 - (bt - fadeAt) * 0.0016f) : 1.0f);
        if (c.rel.brakeWeak) k2 *= 0.5f;
        brakeDec *= k2;
    }
    {   // the most the tyres can stop the car (less while cornering); past it the wheels lock
        float avail = p.muBase * gripScale * surfaceGrip() * G * aeroK * gripMul * loadK * 1.32f * sqrtf(fmaxf(0.2f, 1 - sqf(0.7f * fminf(H.latUse, 1.0f))));
        float tol = steerHelp >= 2 ? 1e9f : (steerHelp == 1 ? 1.2f : 1.08f);   // steering help keeps the wheels turning
        H.frontLock = bias >= 0.6f;
        if (c.def->era == ERA_GT3 && c.v > 4 && brakeDec > avail * 0.97f) {
            // the LMGT3s' ABS: the wheels never lock; it holds the brakes just short of the limit
            brakeDec = avail * 0.97f;
            H.lock = fmaxf(0, H.lock - dt * 8);
        } else if (c.human && c.v > 4 && brakeDec > avail * tol) {   // the Hypercars: no ABS
            H.lock = fminf(1.0f, H.lock + dt * 6);
            brakeDec = avail * 0.86f;                              // a locked tyre slides: it stops worse
            H.flatSpot = fminf(1.0f, H.flatSpot + dt * 0.08f * H.lock);
            if (H.flatSpot > 0.5f && H.flatSpot - dt * 0.08f <= 0.5f) message("Flat-spotted the tyres - vibration", RGBA(255, 150, 60));
        } else {
            H.lock = fmaxf(0, H.lock - dt * 8);
            if (!c.human && !(hoff & 8)) brakeDec = fminf(brakeDec, avail * 1.2f);   // the AI never locks up (it brakes as hard as light help allows)
        }
        H.uB = avail > 0 ? brakeDec / avail * (c.v > 0.1f ? 1 : 0) : 0;
    }
    acc -= c.v > 0.1f ? brakeDec : 0;
    if (off) acc -= (gravel ? 4.0f + 0.05f * c.v : 1.2f + 0.012f * c.v) * (c.v > 1 ? 1 : 0);
    if (H.bottom > 0) acc -= 6.0f;                           // the plank scraping along the road
    // a low car that keeps bottoming wears the plank and knocks the suspension (Realism: ground contact)
    if (H.bottom > 0.14f && real.on(real.ground) && session == SES_RACE && realFor(c)) addDamage(c, DM_SUSP, 0.0015f);
    c.v += acc * dt;
    if (c.v < 0) c.v = 0;
    float accLong = acc;
    H.accPrev = acc;

    // ---- steering / yaw (c.yawRate holds the wanted rate, set by player input or AI)
    if (c.human) c.yawCmd += (c.yawRate - c.yawCmd) * fminf(1.0f, dt * FEEL[c.def->era % ERA_COUNT].turnIn);
    else c.yawCmd = c.yawRate;
    if (c.rel.steerT > 0) c.yawCmd *= 0.25f;            // broken steering rod: the wheel barely turns the car
    float want = c.yawCmd + (c.dmg[DM_SUSP] * 0.04f * c.v / 30.0f) * (c.dmg[DM_LEFT] > c.dmg[DM_RIGHT] ? 1 : -1) * (c.player ? 1 : 0);
    float maxRate = c.v > 1 ? latMax * ((hoff & 2) ? 1.0f : clampf(frontK, 0.75f, 1.25f)) / c.v : 3.0f;
    if (H.lock > 0 && H.frontLock) maxRate *= 1 - 0.65f * H.lock;      // locked fronts don't steer
    H.latUse = maxRate > 0 ? fabsf(c.yawRate) / (latMax / fmaxf(c.v, 1.0f)) : 0;
    c.slip = 0;
    float travel = c.yaw;                       // direction the car moves in (relative to the track)
    {
        float ex = fabsf(want) > maxRate ? fabsf(want) / maxRate - 1 : 0;   // how far past the grip the steering asks
        float sgW = want > 0 ? 1.0f : -1.0f;
        if (c.player) { tele.ex = (loadK < 0.45f) ? 0 : ex; tele.sgn = fabsf(want) > 0.02f ? sgW : 0; }
        if (ex > 0 && loadK < 0.45f) {
            // light or in the air: the wheels can't turn the car, it keeps going the way it was
            want = sgW * maxRate; ex = 0;
        } else if (ex > 0) {
            c.slip = clampf(ex, 0, 1);
            // the tyre's curve: just past the limit it grips a touch more (the peak, at ~10 % over), then less
            // and less as it slides -- overdriving a corner loses grip. (Steering help Strong and the AI:
            // the old forgiving curve, which keeps giving a little more.)
            float drop = !c.human || steerHelp >= 2 ? -1.0f : (steerHelp == 1 ? 0.20f : 0.35f);
            float curve = drop < 0 ? 1 + 0.12f * c.slip : (ex < 0.1f ? 1 + 0.3f * ex : fmaxf(0.80f, 1.03f - drop * (ex - 0.1f)));
            want = sgW * maxRate * curve;
            c.v -= c.slip * 4.0f * dt * (c.v > 5 ? 1 : 0);
        }
        // Steering much harder than the tyres can take makes the rear step out. A small slide can
        // be caught with opposite lock; past ~35 degrees the car spins. The nose turns by the extra
        // drift while the car keeps going where the grip takes it (travel = yaw - drift).
        float rot = 0;
        if (c.player && !spinsOn && c.spinning) c.spinning = false;   // steering help Strong: never in a spin (even one begun before it)
        if (c.human && !c.spinning && spinsOn) {
            const EraFeel& F = FEEL[c.def->era % ERA_COUNT];
            const float STEP_OUT = F.stepOut, SPIN = F.spin;
            if (ex > STEP_OUT && c.v > 15) rot += sgW * fminf((ex - STEP_OUT) * 1.3f * F.stepRate, 1.1f) * dt;
            // F1 06-style handling: the car stays planted unless the throttle is stabbed (0 -> full in a blink)
            // in a slow, loaded corner, which kicks the rear out; opposite lock catches it
            {
                float rateT = (c.throttle - playerThrPrev) / fmaxf(dt, 1e-3f);
                playerStab = rateT > 5.0f ? 1.0f : playerStab * expf(-dt * 2.5f);
                float load = maxRate > 0 ? clampf((fabsf(want) / maxRate - 0.7f) * 3.5f, 0, 1) : 0;
                float slow = clampf((42.0f - c.v) / 22.0f, 0, 1);
                float kick = playerStab * load * slow * clampf((c.throttle - 0.7f) * 3.3f, 0, 1);
                if (kick > 0 && c.v > 8) rot += sgW * kick * 0.5f * F.kick * dt;
            }
            {
                // the chassis: a loaded nose (trail braking, lifting) turns the car in; the throttle out of
                // a corner slides the rear (how readily depends on the era); locked rears snap it round
                float helpK = steerHelp >= 2 ? 0.0f : (steerHelp == 1 ? 0.6f : 1.0f);
                float load2 = maxRate > 0 ? clampf((fabsf(want) / maxRate - 0.5f) * 2.5f, 0, 1) : 0;
                float bal = frontK - rearK;
                if (bal > 0.03f && c.v > 15) rot += sgW * (bal - 0.03f) * load2 * HE.rotate * DIFF_ENTRY[diff] * helpK * dt;
                // brakes set (or pulled by regen) towards the rear: the tail comes round as you trail-brake
                if (c.brake > 0.2f && bias < 0.6f && c.v > 15) rot += sgW * (0.6f - bias) * c.brake * load2 * 2.0f * helpK * dt;
                float pw = clampf((H.uT - 0.8f) * 5, 0, 1) * load2 * clampf(c.throttle * 1.25f - 0.25f, 0, 1) * DIFF_POWER[diff] * (frontDrive ? 0.5f : 1.0f);
                if (pw > 0 && c.v > 6) rot += sgW * pw * HE.power * 0.35f / clampf(rearK, 0.8f, 1.2f) * helpK * dt;
                if ((H.rearLock > 0 || (H.lock > 0.3f && !H.frontLock)) && c.v > 10) rot += sgW * 0.7f * helpK * dt;
            }
            float sd = c.drift > 0 ? 1.0f : -1.0f, ad = fabsf(c.drift);
            bool counter = fabsf(c.yawRate) > 0.02f && (c.yawRate > 0 ? 1.0f : -1.0f) != sd;
            if (ad > 0.12f && !counter) rot += sd * ad * (0.9f + c.throttle * 1.6f) * F.feed * dt;   // a big slide feeds itself (more on the throttle)
            float settle = counter ? F.settle : (ad < 0.12f ? 6.0f : 0.8f);
            rot -= c.drift * (1 - expf(-dt * settle));
            if (ad > SPIN && c.v > 12) {
                c.spinning = true;
                message("Spin!", RGBA(255, 120, 60));
            }
        } else if (c.spinning) {
            // round it goes, scrubbing speed, until the car has almost stopped
            float sd = c.drift > 0 ? 1.0f : -1.0f;
            // ... until it is going backwards, then it slides on to a stop
            if (fabsf(c.drift) < 2.9f) rot += sd * fminf(clampf(c.v * 0.09f, 1.2f, 4.5f) * dt, 2.9f - fabsf(c.drift));
            c.v = fmaxf(0, c.v - (7.5f + 0.06f * c.v) * dt);
            c.throttle = 0;
            if (c.v < 4) { c.spinning = false; c.drift = 0; }      // stopped: drive on from where the nose points
        } else {
            rot -= c.drift * (1 - expf(-dt * 6));
        }
        c.drift = wrapPi(c.drift + rot);
        c.yaw += rot;
        if (c.player) tele.rot = dt > 0 ? rot / dt : 0;
        if (fabsf(c.drift) > 0.15f) {
            c.slip = fmaxf(c.slip, clampf(fabsf(c.drift) * 1.5f, 0, 1));
            c.v = fmaxf(0, c.v - fabsf(sinf(c.drift)) * 6.0f * dt);   // sideways scrubs speed
        }
        travel = c.yaw - c.drift;
    }
    if (c.brake > 0.5f && c.v > 30 && fabsf(c.yaw) > 0.05f) c.slip = fmaxf(c.slip, 0.3f);
    if (H.lock > 0.2f || H.rearLock > 0) c.slip = fmaxf(c.slip, 0.8f);    // tyre smoke and squeal
    if (H.rearLock > 0) c.v = fmaxf(0, c.v - 2.5f * dt);
    if (c.player) {
        tele.lock = H.lock; tele.frontLock = H.frontLock; tele.rearLock = H.rearLock;
        tele.rpmFrac = rpmFrac; tele.topGear = c.def->era == ERA_GT3 ? 6 : 7;
        tele.kerb = onKerb; tele.off = off; tele.load = c.body.init ? c.body.load : 1.0f; tele.vTop = vt;
    }

    // ---- move along the track
    float k = track.curvAt(c.s);
    float denom = fmaxf(1 - c.d * k, 0.5f);
    float ds = c.v * cosf(travel) / denom * dt;
    float dd = c.v * sinf(travel) * dt;
    c.yaw += (want - k * ds / fmaxf(dt, 1e-4f)) * dt;
    c.yaw = wrapPi(c.yaw);
    c.s = track.wrap(c.s + ds);
    c.total += ds;
    c.d += dd;
    c.wheelSpin += c.v * dt / 0.34f;

    if (!real.on(real.tyres)) { for (float& t : c.tyreT) t = 90; }
    else
    // ---- tyre temperatures: speed, cornering, braking (fronts) and wheelspin (rears) heat them; a wet
    // track cools slicks. They settle over ~25 s. Grip is best between 80 and 105 deg C (tyreGrip).
    {
        // the air and the tarmac (Race::trackTemp): hot afternoons warm the tyres, cool nights take longer
        float mix = 0.35f * trackNow + 0.65f * airNow;
        float ambient = 24 + 0.5f * (mix - 24) - 8 * wet;
        float lat = fabsf(c.yawRate * c.v);                       // sideways load, m/s^2
        float side = clampf(c.yawRate * c.v / 18.0f, -1, 1);       // turning left loads the right-hand tyres
        float base = ambient + 52 * powf(fminf(c.v, 90.0f) / 70.0f, 0.8f) + 22 * fminf(lat / 15.0f, 1.5f);
        bool slick = c.tyre <= TY_HARD;
        float cool = slick ? 28 * wet : 6 * fmaxf(0, wet - 0.6f) - 10 * fmaxf(0, 0.4f - wet);   // wets overheat on a dry track
        float comp = c.tyre == TY_SOFT ? 5 : (c.tyre == TY_HARD ? -5 : 0);
        for (int k = 0; k < 4; k++) {
            bool front = k < 2, leftSide = (k & 1) == 0;
            float tgt = base + comp - cool + (front ? 18 * c.brake * fminf(c.v / 50.0f, 1) : 12 * c.throttle + 45 * c.slip)
                      + (leftSide ? -8 : 8) * side
                      + (PRESS_COLD0 + 2 * PRESS_STEP - (PRESS_COLD0 + PRESS_STEP * c.ch.press)) * 80;   // soft tyres flex and run hotter
            if (c.pit == PIT_STOP || c.v < 1) tgt = fminf(tgt, c.tyreT[k]);   // standing: they only cool
            c.tyreT[k] += (tgt - c.tyreT[k]) * fminf(1.0f, dt / 25.0f);
        }
    }

    // ---- tyres and fuel (scaled with the race clock)
    if (ds > 0 && session == SES_RACE) {
        float life = tyreKm[c.tyre] * 1000;
        bool slick = c.tyre <= TY_HARD;
        float abuse = 1 + c.slip * 1.5f + (slick ? 0 : fmaxf(0, 0.5f - wet) * (c.tyre == TY_WET ? 4 : 2)) + c.dmg[DM_SUSP];
        abuse *= 1 + fmaxf(0, trackNow - 32) * 0.015f;          // hot tarmac eats tyres
        if (real.on(real.tyres)) {
            // each tyre its own share: the outside ones in corners, the fronts under braking, the rears
            // under power and sliding; wrong pressures wear them faster. wear is their average.
            float sum = 0; for (float w : c.tyreWear) sum += w;
            float off2 = c.wear - sum * 0.25f;                          // (set elsewhere: a new set, an old save)
            if (fabsf(off2) > 0.002f) for (float& w : c.tyreWear) w = clampf(w + off2, 0, 1);
            float side = clampf(c.yawRate * c.v / 18.0f, -1, 1);
            float wk[4], tot = 0;
            for (int k = 0; k < 4; k++) {
                bool front = k < 2, right = (k & 1) != 0;
                wk[k] = (1 + 0.5f * (right ? side : -side)) + (front ? 0.6f * c.brake : 0.4f * c.throttle * H.uT + 0.8f * c.slip);
                tot += wk[k];
            }
            float base = ds / life * consumeScale * abuse * (c.rel.flat >= 0 ? 3.0f : 1.0f);
            float mean = 0;
            for (int k = 0; k < 4; k++) {
                float pk = 1 + 3 * fmaxf(0, fabsf(tyrePressure(c, k) - PRESS_BEST) - 0.06f);
                c.tyreWear[k] = fminf(1, c.tyreWear[k] + base * wk[k] * 4 / tot * pk);
                mean += c.tyreWear[k] * 0.25f;
            }
            c.wear = mean;
        }
        // the tank is sized to the race (Race::start); a little more on the Attack map
        if (real.on(real.fuel)) c.fuel = fmaxf(0, c.fuel - ds / (tankKmOf(c) * 1000) * consumeScale * (0.6f + 0.4f * c.throttle) * MAP_FUEL[map] / 0.95f);
        c.stint += dt * consumeScale;          // driving time: same clock as fuel and tyres (a tank ~65 min)
        c.sinceStop += dt * consumeScale;      // (and since the last stop: the pit wall's stint timer)
    }

    // ---- ground contact (Realism): hammering the kerbs and the gravel knocks the floor and suspension
    if (real.on(real.ground) && session == SES_RACE && realFor(c) && c.v > 35) {
        float hitK = (onKerb ? (c.su.susp == 2 ? 0.0022f : 0.0012f) : 0) + (gravel ? 0.006f : 0);
        if (hitK > 0 && frand() < dt * 6) addDamage(c, DM_SUSP, hitK * (c.v / 60.0f) * 1.0f);
    }

    // ---- barriers, pit wall
    float run = c.d > 0 ? tp.outL : tp.outR;
    float wall = hw + run - 1.1f;
    float rel = pitRel(c.s);
    bool wallZone = pitRel(pitWallFrom) <= rel && rel <= pitRel(pitWallTo);
    if (c.d > 0 && pitLane) wall = boxD + 3.0f;
    if (c.d > 0 && wallZone) {
        // pit wall between the track and the pit lane
        float pw = hw + 2.3f;
        if (!pitLane && c.d > pw - 1.0f) { c.d = pw - 1.0f; float hit = wallHit(c, 1.0f); if (hit > 0) addDamage(c, DM_LEFT, 0.05f + hit * 0.01f); }
        if (pitLane && c.d < pw + 1.0f && c.pit != PIT_NONE) c.d = pw + 1.0f;
        wall = boxD + 3.0f;
    }
    if (fabsf(c.d) > wall) {
        float sg = c.d > 0 ? 1.0f : -1.0f;
        c.d = sg * wall;
        float hit = wallHit(c, sg);
        if (hit > 4) addDamage(c, sg > 0 ? DM_LEFT : DM_RIGHT, hit * 0.012f);
        if (hit > 12) { addDamage(c, DM_SUSP, hit * 0.006f); addDamage(c, frand() < 0.5f ? DM_NOSE : DM_WING, hit * 0.008f); }
    }
    if (fabsf(c.yaw) > 1.4f && !c.player) c.yaw *= 0.98f;

    // ---- the body on its springs (and off the ground over crests)
    bodyUpdate(c, dt, G * aeroK, accLong, c.yawRate * c.v);

    // ---- gears
    int gTop = c.rel.gearMax > 0 ? c.rel.gearMax : topGear(c);
    if (c.gear > gTop) c.gear = gTop;                     // gearbox fault: the top gears are gone
    if (!c.player || !set.manualGears) {
        if (rpmFrac > 0.965f && c.gear < gTop) c.gear++;
        else if (c.gear > 1 && c.rpm < c.def->maxRpm * 0.6f && !c.slowLim) {
            float lower = c.def->maxRpm * c.v / (vt * 1.03f * GEAR[c.gear - 1] * RATIO[c.su.gearing]);
            if (lower < c.def->maxRpm * 0.93f) c.gear--;
        }
    }
}

void Race::drive(Car& c, float dt) {
    int cls = (int)c.def->cls;
    float la = 9 + 0.38f * c.v;
    float sAhead = track.wrap(c.s + la);
    int ia = track.index(sAhead);
    int i = track.index(c.s);
    float hw = track.pts[i].hw;
    float target = line[ia] + c.lineBias + c.avoid;
    target = clampf(target, -(hw - 1.1f), hw - 1.1f);
    int ib = track.index(c.s + c.v * 0.25f + 4);
    float vt = fminf(vmax[cls][ib], vmax[cls][i]) * c.skill * c.drv[c.driver].pace * c.def->cornerMul;
    // a tired driver's slip: off the line and off the pace for a moment
    if (c.mistake > 0) { target = clampf(target + c.mistakeSide * 2.5f, -(hw - 0.6f), hw - 0.6f); vt *= 0.86f; }
    // wet track / worn tyres / damage: the AI eases off as much as the grip has gone
    vt *= sqrtf(fmaxf(0.3f, tyreGrip(c))) * (1 - 0.05f * wet);   // (and brakes earlier in the wet)
    // sliding wide: lift and let the front bite again
    if (c.slip > 0.2f) vt = fminf(vt, c.v * (1 - 0.12f * c.slip));
    if (c.offTrack) vt = fminf(vt, 30);
    if (standingWater() > 0.05f) vt = fminf(vt, aquaSpeed(c, ib) + 6 * (1 - standingWater()));   // easing off through the standing water
    if (c.fuel <= 0) vt = fminf(vt, 12);
    // FCY / slow zone: 80 km/h (a touch under), braking for a zone that starts ahead
    if (fcy > 0 || !zones.empty()) {
        if (slowAt(c.s)) vt = fminf(vt, slowV - 0.6f);
        else {
            float need = (c.v * c.v - slowV * slowV) / (2 * 5.5f) + 40;
            for (float k = 20; k < need; k += 15)
                if (slowAt(c.s + k)) { vt = fminf(vt, sqrtf(slowV * slowV + 2 * 5.5f * fmaxf(0, k - 40))); break; }
        }
    }

    // pit lane / formation / safety car override the racing speed and line
    bool pitting = pitDrive(c, dt);
    if (pitting) {
        float laneT = c.pit == PIT_STOP ? boxD : laneD;
        float relS = pitRel(c.s), relBox = pitRel(boxS(c));
        bool stopping = c.pit == PIT_IN && c.pitPhase != -1;     // (-1: drive-through, no stop)
        if (stopping && relBox - relS < 30) laneT = boxD;
        // out of the pits: stay in the lane until the pit wall has ended, then blend onto the track
        if (c.pit == PIT_OUT && relS > pitRel(pitWallTo) + 3) laneT = hw * 0.5f;
        target = laneT;
        vt = c.pit == PIT_STOP ? 0 : 16.1f;   // 60 km/h pit limit (WEC; a touch under)
        if (stopping) {
            float toBox = relBox - relS;
            vt = fminf(vt, sqrtf(fmaxf(0, 2 * 6.0f * (toBox - 1))));
        }
        // the entry: brake to the 60 km/h limit before the lane starts (speeding is checked from 60 m in)
        if (relS < 0) vt = fminf(vt, sqrtf(16.1f * 16.1f + 2 * 5.0f * fmaxf(0, -relS - 10)));
        else if (relS > pitRel(pitOut)) vt = fminf(vt, 26);
    } else if (c.wantPit) {
        // heading for the pits: brake so as to be at 60 km/h where the speed is checked
        float to = -pitRel(c.s);
        if (to > 0 && to < 500) vt = fminf(vt, sqrtf(16.1f * 16.1f + 2 * 6.0f * (to + 50)));
    }
    float block = 1e9f;
    if (formation || sc.state) {
        // single file behind the car ahead (or the pace / safety car)
        float aheadTotal = 1e9f, aheadV = 0;
        for (auto& o : cars) {
            if (&o == &c || o.pit != PIT_NONE) continue;
            float gap = o.total - c.total;
            if (gap > 0 && gap < aheadTotal - c.total) { aheadTotal = o.total; aheadV = o.v; }
        }
        float limit = formation ? 26.0f : 34.0f;
        if (sc.state && sc.total > c.total && sc.total < aheadTotal) { aheadTotal = sc.total; aheadV = sc.v; }
        float gap = aheadTotal - c.total;
        float want = formation ? 14.0f : 22.0f;
        if (gap < 400) limit = clampf(aheadV + (gap - want) * 0.4f, 0, limit + 15);
        if (!pitting) vt = fminf(vt, limit);
        if (formation) target = (c.position % 2 ? 1.0f : -1.0f) * hw * 0.42f;
    } else if (!pitting) {
        // being lapped / the other class coming through: move over to the side chosen in blueFlags,
        // gently, and lift a touch when the faster car is right there
        if (c.blue > 0 && c.yieldSide != 0) {
            float want = c.yieldSide * (hw - 2.0f);
            target = target + (want - target) * 0.85f;
            if (c.blueGap < 35) vt *= 0.975f;
        }
        for (auto& o : cars) {
            if (&o == &c || o.pit != PIT_NONE) continue;
            float gap = lapGap(c.s, o.s);
            // a slower-class or lapped car is seen from further away, so the pass is planned early
            bool lapping = o.blue > 0 && o.blueBy == (int)(&c - &cars[0]);
            if (gap < 0 || gap > (lapping ? 70.0f : 28.0f)) continue;
            if (fabsf(o.d - (c.d + c.avoid * 0.3f)) > (lapping ? 3.2f : 2.4f)) continue;
            if (o.v > c.v + 1) continue;
            float room = c.d > o.d ? (hw - 1.2f) - o.d : o.d + (hw - 1.2f);
            float side = c.d > o.d ? 1.0f : -1.0f;
            if (lapping && o.yieldSide != 0) side = -o.yieldSide;        // go the other way to the one it moves to
            else if (room < 2.6f) side = -side;
            c.avoid = clampf(c.avoid + side * 3.0f * dt, -2.8f, 2.8f);
            if (gap < 9) block = fminf(block, o.v + 0.5f);
            // closing fast on a car still in the way (a GT through a corner): ease off in time, not at the last moment
            float closing = c.v - o.v;
            if (closing > 3 && fabsf(o.d - c.d) < 2.3f && gap < 9 + closing * 1.4f) block = fminf(block, o.v + 0.5f + (gap - 6) * 0.35f);
        }
    }
    c.avoid *= expf(-0.35f * dt);
    vt = fminf(vt, block);
    if (c.startDelay > 0) vt = 0;

    if (c.v < vt - 1.0f) { c.throttle = 1; c.brake = 0; }
    else if (c.v > vt + 0.8f) { c.throttle = 0; c.brake = clampf((c.v - vt) / 5.0f, 0.25f, 1); }
    else { c.throttle = vt < 1 ? 0 : 0.55f; c.brake = vt < 1 ? 1 : 0; }
    // the tyres share their grip: ease off the brakes as the car turns in, feed the throttle in on the way out
    {
        const Handling& H = handOf(c);
        if (c.brake > 0 && H.latUse > 0.55f) c.brake *= clampf(1.0f - (H.latUse - 0.55f) * 1.3f, 0.35f, 1.0f);
        if (c.throttle > 0.6f && H.latUse > 0.85f) c.throttle = fmaxf(0.6f, 1 - (H.latUse - 0.85f) * 2.5f);
    }
    if (!c.player) c.throttle = fminf(c.throttle, c.throttleCap);
    if (countdown > 0) { c.throttle = 0; c.brake = 1; }

    float wantYaw = atan2f(target - c.d, la);
    float err = wrapPi(wantYaw - c.yaw);
    c.yawRate = track.curvAt(c.s + la * 0.5f) * c.v + err * (c.v / la) * 2.2f + err * 0.6f;
    c.steer = clampf(-c.yawRate * WHEELBASE / fmaxf(c.v, 5) * 3.0f, -1, 1);
}

void Race::collide(float dt) {
    for (size_t a = 0; a < cars.size(); a++)
        for (size_t b = a + 1; b < cars.size(); b++) {
            Car &A = cars[a], &B = cars[b];
            if ((A.pit == PIT_STOP) || (B.pit == PIT_STOP) || inPitLane(A) != inPitLane(B)) continue;
            float ds = lapGap(A.s, B.s);          // by position on the lap: lapped cars and practice traffic collide too
            if (fabsf(ds) > CAR_LEN) continue;
            float dd = B.d - A.d;
            if (fabsf(dd) > CAR_W) continue;
            float along = CAR_LEN - fabsf(ds), side = CAR_W - fabsf(dd);
            if (side < along * 0.5f) {
                float push = side * 0.5f + 0.01f, sg = dd > 0 ? 1.0f : -1.0f;
                B.d += sg * push; A.d -= sg * push;
                A.yaw *= 0.9f; B.yaw *= 0.9f;
                float rub = fabsf(sinf(A.yaw) * A.v - sinf(B.yaw) * B.v) + 1;
                if (rub > 3) { addDamage(A, sg > 0 ? DM_LEFT : DM_RIGHT, rub * 0.05f * dt); addDamage(B, sg > 0 ? DM_RIGHT : DM_LEFT, rub * 0.05f * dt); }
                if (rub > 3) { float& ja = handOf(A).jolt; ja = fmaxf(ja, rub * 0.5f); float& jb = handOf(B).jolt; jb = fmaxf(jb, rub * 0.5f); }   // (the vibration)
            } else {
                Car& rear = ds > 0 ? A : B; Car& front = ds > 0 ? B : A;
                float back = along + 0.02f;
                float closing = rear.v - front.v;
                if (closing > 0.5f) { float& jr = handOf(rear).jolt; jr = fmaxf(jr, closing); float& jf = handOf(front).jolt; jf = fmaxf(jf, closing); }   // (the vibration)
                rear.s = track.wrap(rear.s - back); rear.total -= back;
                if (closing > 0) {
                    if (closing > 4) { addDamage(rear, DM_NOSE, closing * 0.018f); addDamage(front, DM_WING, closing * 0.015f);
                        if (getenv("EMR_DBG2")) fprintf(stderr, "hit %s#%d -> %s#%d closing %.1f blue %.0f/%.0f yield %.0f/%.0f d %.1f/%.1f curv %.4f\n", rear.def->cls ? "GT" : "HY", rear.number, front.def->cls ? "GT" : "HY", front.number, closing, rear.blue, front.blue, rear.yieldSide, front.yieldSide, rear.d, front.d, track.curvAt(rear.s)); }
                    // contact penalty (race control): hitting a car from behind hard enough
                    if (session == SES_RACE && time > 60 && closing > 11 && !sc.state) {
                        rear.contactWarn++; if (getenv("EMR_DBG")) fprintf(stderr, "contact #%d -> #%d closing %.1f t %.0f d %.1f/%.1f pit %d/%d\n", rear.number, front.number, closing, time, rear.d, front.d, rear.pit, front.pit);
                        if (rear.contactWarn >= 2) { rear.penalty += 5; rear.contactWarn = 0; if (rear.player) message("Penalty: +5 s for causing a collision", RGBA(255, 120, 60), RADIO_PENALTY); }
                        else if (rear.player) message("Warning: avoidable contact", RGBA(255, 200, 60), RADIO_CONTACT);
                    }
                    float m = (rear.v + front.v) * 0.5f; rear.v = m - 0.6f; front.v = m + 0.3f;
                }
            }
        }
}

void Race::rank() {
    std::vector<int> idx(cars.size());
    for (size_t i = 0; i < idx.size(); i++) idx[i] = (int)i;
    std::sort(idx.begin(), idx.end(), [&](int a, int b) {
        const Car &A = cars[a], &B = cars[b];
        if (session != SES_RACE) {
            if ((A.bestLap > 0) != (B.bestLap > 0)) return A.bestLap > 0;
            if (A.bestLap > 0) return A.bestLap < B.bestLap;
            return A.total > B.total;
        }
        if (A.rel.retired != B.rel.retired) return B.rel.retired;   // retired cars at the back (DNF)
        if (A.rel.retired) return A.total > B.total;
        if (A.finished != B.finished) return A.finished;
        if (A.finished) {
            if (A.lap != B.lap) return A.lap > B.lap;
            return A.finishTime + A.penalty < B.finishTime + B.penalty;   // time penalties count at the flag
        }
        return A.total > B.total;
    });
    for (size_t k = 0; k < idx.size(); k++) cars[idx[k]].position = (int)k + 1;
}

std::vector<int> Race::qualifyingOrder() const {
    std::vector<const Car*> v;
    for (auto& c : cars) v.push_back(&c);
    std::stable_sort(v.begin(), v.end(), [](const Car* a, const Car* b) {
        if (a->def->cls != b->def->cls) return a->def->cls < b->def->cls;
        if ((a->bestLap > 0) != (b->bestLap > 0)) return a->bestLap > 0;
        return a->bestLap < b->bestLap;
    });
    std::vector<int> out;
    for (auto* c : v) out.push_back(c->number);
    return out;
}

bool Race::inHyperpole(const Car& c) const {
    for (int n : hpField) if (n == c.number) return true;
    return false;
}

void Race::hyperpoleField(std::vector<int>& field, std::vector<float>& best, int perClass) const {
    field.clear(); best.clear();
    int count[2] = {0, 0};
    for (int num : qualifyingOrder())
        for (const Car& c : cars) if (c.number == num) {
            int k = c.def->cls == CLASS_GT3 ? 1 : 0;
            if (c.bestLap > 0 && count[k] < perClass) { field.push_back(num); best.push_back(c.bestLap); count[k]++; }
        }
}

std::vector<int> Race::hyperpoleGrid(const std::vector<int>& qualiGrid) const {
    // each class: its Hyperpole cars first, by their shootout lap (no lap: after those with one, in
    // qualifying order), then the rest of the class in qualifying order
    std::vector<int> out;
    for (int cls = 0; cls < 2; cls++) {
        std::vector<const Car*> in, rest;
        for (int num : qualiGrid)
            for (const Car& c : cars) if (c.number == num && (c.def->cls == CLASS_GT3 ? 1 : 0) == cls) (inHyperpole(c) ? in : rest).push_back(&c);
        std::stable_sort(in.begin(), in.end(), [](const Car* a, const Car* b) {
            if ((a->bestLap > 0) != (b->bestLap > 0)) return a->bestLap > 0;
            return a->bestLap > 0 && a->bestLap < b->bestLap;
        });
        for (auto* c : in) out.push_back(c->number);
        for (auto* c : rest) out.push_back(c->number);
    }
    // anything not in the race (a number the grid knew but the field lost): kept at the back
    for (int num : qualiGrid) if (std::find(out.begin(), out.end(), num) == out.end()) out.push_back(num);
    return out;
}

void Race::endSession() {
    if (session == SES_RACE) return;
    if (hyperpole) {
        // skipped (or the flag fell first): a shootout car with no lap yet gets one near its
        // qualifying pace -- most go a little quicker on the fresh tyres and the rubbered track.
        // The player's car only if the AI was driving it; a driver who didn't go out is placed last
        for (Car& c : cars) {
            if (c.bestLap > 0 || !inHyperpole(c) || (c.player && !autoPlayer)) continue;
            for (size_t i = 0; i < hpField.size() && i < hpQualiBest.size(); i++)
                if (hpField[i] == c.number) c.bestLap = hpQualiBest[i] * (0.993f + frand() * 0.011f);
        }
    }
    for (auto& c : cars) if (!c.finished) { c.finished = true; c.finishTime = time; }
    over = true;
}

void Race::update(float dt, float steer, float throttle, float brake, int shift, bool aiPlayer) {
    sfxEvents.clear();
    airNow = airTemp(); trackNow = trackTemp();
    if (handGo > 0) handGo = fmaxf(0, handGo - dt);
    if (handover >= 0) {
        // leaving the garage: the AI has the car for 10 s, and on to the pit exit if it is still in the lane
        if (aiPlayer || over) handover = -1;
        else {
            handover = fmaxf(0, handover - dt);
            if (handover <= 0 && player().pit == PIT_NONE) { handover = -1; handBlend = 0.4f; handGo = 1.2f; }
        }
    }
    autoPlayer = aiPlayer || handover >= 0;
    bool clutch = drsPress || shift > 0;          // the launch clutch (standing starts)
    if (launch.state == LS_REV || launch.state == LS_WAIT) { if (drsPress) drsPress = false; if (launch.state == LS_WAIT) shift = 0; }
    if (countdown > 0) {
        countdown -= launchCountdown(dt, throttle, clutch);
        for (auto& c : cars) { c.v = 0; c.rpm = c.def->idleRpm + (c.def->maxRpm - c.def->idleRpm) * 0.35f * (c.player ? throttle : 0.5f + 0.2f * sinf(countdown * 9 + c.number)); pose(c); }
        if (launch.state == LS_REV) player().rpm = player().def->idleRpm + (player().def->maxRpm - player().def->idleRpm) * launch.rev;
        if (countdown <= 0) {
            message("LIGHTS OUT - GO!", RGBA(60, 255, 90), RADIO_GO);
            if (session == SES_RACE) greenTime = time;    // standing starts: the race clock starts at lights out
        }
        return;
    }
    time += dt;
    weather(dt);
    raceControl(dt);
    bool leaderDone = false;
    for (auto& c : cars) if (c.finished) leaderDone = true;
    if (session != SES_RACE && time >= sessionLength) { chequered = true; leaderDone = true; }
    if (session == SES_RACE && set.raceMin > 0 && !formation && time - greenTime >= set.raceMin * 60.0f && !chequered) { chequered = true; message("Chequered flag: the leader's next lap is the last", RGBA(255, 255, 255), RADIO_LASTLAP); }
    blueFlags(dt);
    updateDrs(dt);
    slipstream(dt);
    // the doors (the Blender cars): open while a driver change is still to happen in a pit stop, shut after
    for (auto& c : cars) {
        float target = (c.pit == PIT_STOP && c.plan.swapDriver && c.driver != c.plan.nextDriver && c.pitPhase >= 0) ? 1.0f : 0.0f;
        float step = dt / 0.9f;
        if (c.doorHold >= 0) { target = c.doorHold; step = dt / 0.55f; }    // [walk] getting in / out in the garage
        c.door = c.door < target ? fminf(target, c.door + step) : fmaxf(target, c.door - step);
    }
    for (auto& c : cars) {
        if (c.hold) { c.v = 0; continue; }
        if (c.rel.retired) { retiredDrive(c, dt); continue; }
        if (c.startDelay > 0) { c.startDelay -= dt; if (c.startDelay <= 0 && c.player) message("In the car - go!", RGBA(60, 255, 90)); }
        bool human = c.player && !autoPlayer && !c.finished && c.pit == PIT_NONE && !c.plan.aiDrives;
        // the player's car is taken into the pit lane automatically once the entry is reached
        if (human && c.wantPit && pitRel(c.s) >= -5 && pitRel(c.s) < 40) human = false;
        c.human = human && c.startDelay <= 0;
        if (human && c.startDelay <= 0) {
            if (c.player && handBlend > 0) {
                // the handover: the AI's last inputs fade into the player's over 0.4 s (no steering jerk)
                float k = 1 - handBlend / 0.4f;
                steer = c.steer + (steer - c.steer) * k;
                throttle = c.throttle + (throttle - c.throttle) * k;
                brake = c.brake + (brake - c.brake) * k;
                handBlend = fmaxf(0, handBlend - dt);
            }
            c.throttle = throttle; c.brake = brake;
            if (c.player && launch.state != LS_OFF) launchBefore(c, dt, clutch);
            // the lock falls away with speed (less twitchy at high speed), and the car takes ~0.1 s to
            // answer the wheel, so a flick of the stick doesn't jerk the nose round
            float lock = steerLock(c.v);
            float delta = -steer * lock;
            c.steer = steer;
            float wantRate = c.v * tanf(delta) / WHEELBASE;
            c.yawRate += (wantRate - c.yawRate) * (1 - expf(-dt / 0.10f));
            // steering help: never ask for (much) more turn than the tyres can hold, so a twitch of the
            // stick doesn't step the rear out. Strong keeps it on the grip. Light lets 18 % past it through
            // and then only softens the rest (45 % of it gets through): an ordinary mistake is caught,
            // but really overdriving a corner can still step the rear out and spin it
            if (steerHelp > 0 && c.v > 8 && playerLatMax > 0) {
                float grip = playerLatMax / c.v;
                if (steerHelp >= 2) c.yawRate = clampf(c.yawRate, -grip, grip);
                else {
                    float cap = grip * 1.18f, a = fabsf(c.yawRate);
                    if (a > cap) c.yawRate = (c.yawRate > 0 ? 1.0f : -1.0f) * (cap + (a - cap) * 0.45f);
                }
            }
            if (shift > 0 && c.gear < (c.rel.gearMax > 0 ? c.rel.gearMax : topGear(c))) c.gear++;
            if (shift < 0 && c.gear > 1) c.gear--;
        } else {
            if (c.player && c.startDelay > 0) { c.throttle = 0; c.brake = 1; }
            else drive(c, dt);
            if (c.finished && c.pit == PIT_NONE) { c.throttle = 0.2f; c.yawRate *= 0.5f; c.brake = c.v > 30 ? 0.3f : 0; }
        }
        driverUpdate(c, dt);
        if (c.pit == PIT_STOP) { pitStop(c, dt); continue; }
        int lapsBefore = (int)floorf(c.total / track.length);
        physics(c, dt);
        if (c.player && launch.state == LS_RUN) launchAfter(c, dt);
        if (c.player) playerThrPrev = c.throttle;
        // the FCY / slow zone limiter: once down to 80 km/h in the zone, the car holds it
        if (c.player) {
            if (c.pit != PIT_NONE || !slowAt(c.s)) c.slowLim = false;
            else {
                if (c.v <= slowV + 0.3f) c.slowLim = true;
                if (c.slowLim && c.v > slowV) c.v = slowV;
                // cruising at 80: the highest gear that keeps the engine above ~35 % revs
                if (c.slowLim && !set.manualGears) {
                    float frac = c.rpm / c.def->maxRpm * GEAR[c.gear];
                    int gBest = 1;
                    for (int gg = topGear(c); gg >= 1; gg--) if (frac / GEAR[gg] >= 0.35f) { gBest = gg; break; }
                    c.gear = gBest;
                }
            }
        }
        penaltyCheck(c, dt);
        reliability(c, dt);
        int lapsAfter = (int)floorf(c.total / track.length);
        if (set.timeTrial && c.player && !c.outLap && c.total > 0) {
            float lt = time - c.lapStart;
            if (lapsAfter == lapsBefore) {
                while (ghostRec.size() < 9000 && ghostRec.size() * GHOST_DT <= lt) ghostRec.push_back({c.s, c.d, c.yaw});
                if ((c.offTrack || c.spinning) && !lapInvalid) { lapInvalid = true; message("Lap invalid: off the track", RGBA(255, 120, 60)); }
            }
            // live gap to the record: when was the ghost where we are now?
            ttDeltaOn = false;
            if (ghostLap > 0 && ghost.size() > 2 && lt > 1) {
                float p = track.wrap(c.s);
                int lo = 0, hi = (int)ghost.size() - 1;
                while (lo < hi) { int m = (lo + hi) / 2; if (track.wrap(ghost[m].s) < p && !(m > 10 && track.wrap(ghost[m].s) < 50)) lo = m + 1; else hi = m; }
                if (lo > 0 && lo < (int)ghost.size()) {
                    float s0 = track.wrap(ghost[lo - 1].s), s1 = track.wrap(ghost[lo].s);
                    float k = s1 > s0 ? clampf((p - s0) / (s1 - s0), 0, 1) : 0;
                    ttDelta = lt - (lo - 1 + k) * GHOST_DT;
                    ttDeltaOn = true;
                }
            }
        }
        if (c.total > 0) {                         // timing points for the live gaps
            int m = (int)(c.total / MARK_M);
            if (m > c.lastMark) {
                c.lastMark = m; c.markTime = time;
                if (m >= (int)markFirst.size()) markFirst.resize(m + 1, -1.0f);
                if (markFirst[m] < 0) markFirst[m] = time;
            }
        }
        if (lapsAfter > lapsBefore && lapsAfter >= 1) {
            if (session == SES_RACE) c.tyreLaps++;
            float lt = time - c.lapStart;
            bool pb = false;
            bool ttLap = set.timeTrial && c.player;
            if (c.outLap) c.outLap = false;           // came out of the garage this lap: no time
            else if (ttLap && lapInvalid) {
                c.lastLap = lt;                       // shown, but it doesn't count
                message("Invalid lap - not counted", RGBA(255, 120, 60));
            } else {
                c.lastLap = lt;
                pb = c.bestLap <= 0 || lt < c.bestLap;
                if (pb) c.bestLap = lt;
            }
            if (ttLap) {
                if (pb && !lapInvalid && lt > 10 && (ghostLap <= 0 || lt < ghostLap)) {
                    bool first = ghostLap <= 0;
                    ghost.swap(ghostRec); ghostLap = lt; newRecord = true;
                    char m[48], t[16]; int ms = (int)(lt * 1000 + 0.5f);
                    snprintf(t, sizeof t, "%d:%02d.%03d", ms / 60000, (ms / 1000) % 60, ms % 1000);
                    snprintf(m, sizeof m, first ? "First record: %s" : "NEW RECORD: %s", t);
                    message(m, RGBA(200, 140, 255), RADIO_BESTLAP);
                }
                // a fresh start for every lap: full fuel, new tyres, no damage, no warnings
                ghostRec.clear(); lapInvalid = false;
                c.fuel = c.su.fuel / 100.0f; c.wear = 0; c.tyreLaps = 0; c.coldTyres();
                for (float& x : c.dmg) x = 0;
                c.wingOff = c.noseOff = false;
                c.limitWarn = 0; c.penalty = 0; c.driveThrough = false;
            }
            c.lapStart = time;
            c.lap = lapsAfter;
            if (!c.player && session != SES_RACE) practiceRunLap(c);
            if (c.driveThrough && --c.dtLaps <= 0 && c.pit == PIT_NONE) {
                c.driveThrough = false; c.penalty += 30;
                if (c.player) message("Drive-through not served: +30 s", RGBA(255, 90, 60), RADIO_PENALTY);
            }
            if (c.player && pb && c.lap > 1) radioPending = RADIO_BESTLAP;
            bool done = session == SES_RACE ? (set.raceMin > 0 ? chequered : (c.lap >= set.laps || leaderDone)) : chequered;
            if (session == SES_RACE && set.raceMin > 0 && !leaderDone && c.position != 1) done = false;
            if (!c.finished && done) {
                c.finished = true; c.finishTime = time;
                if (session == SES_RACE) leaderDone = true;
                if (c.player) radioPending = session == SES_RACE && !set.timeTrial ? finishCall(c) : RADIO_FINISH;
            }
            if (c.player && session == SES_RACE && set.raceMin <= 0 && c.lap == set.laps - 1 && set.laps > 1) radioPending = RADIO_LASTLAP;
            strategy(c);
        } else if (lapsAfter == 0 && lapsBefore < 0) {
            c.lapStart = time;
        }
    }
    // the session ends while the player sits in the garage
    if (session != SES_RACE && chequered && inGarage() && !player().finished) { player().finished = true; player().finishTime = time; }
    collide(dt);
    particles(dt);
    for (auto& c : cars) pose(c);
    rank();
    Car& me = player();
    if (session == SES_RACE) {
        if (me.finished && time - me.finishTime > 8 && me.pit == PIT_NONE) over = true;
        if (me.rel.retired && time - me.rel.retireT > 9) over = true;    // out of the race: on to the results (after the engineer's word)
    }
    else if (me.finished) {
        bool all = true;
        for (auto& c : cars) if (!c.finished && c.pit == PIT_NONE) all = false;
        if ((all && time - me.finishTime > 3) || time > sessionLength + 90) over = true;
    }
    if (session != SES_RACE) setupeng::sample(*this, dt);   // the setup engineer's telemetry (practice / qualifying)
}

// ------------------------------------------------------------------ time trial ghost
bool Race::ghostAt(float t, GhostPt& out) const {
    if (ghost.size() < 2 || t < 0) return false;
    float f = t / GHOST_DT;
    int i = (int)f;
    if (i >= (int)ghost.size() - 1) return false;
    float k = f - i;
    const GhostPt& a = ghost[i]; const GhostPt& b = ghost[i + 1];
    float ds = b.s - a.s;
    if (ds > track.length * 0.5f) ds -= track.length; else if (ds < -track.length * 0.5f) ds += track.length;
    out.s = track.wrap(a.s + ds * k);
    out.d = a.d + (b.d - a.d) * k;
    out.yaw = a.yaw + (b.yaw - a.yaw) * k;
    return true;
}

// ghost file: 'EGH1', lap time, number of points, then the points
bool Race::saveGhost(const char* path) const {
    if (ghostLap <= 0 || ghost.empty()) return false;
    FILE* f = fopen(path, "wb");
    if (!f) return false;
    u32 magic = 0x31484745, n = (u32)ghost.size();
    bool ok = fwrite(&magic, 4, 1, f) == 1 && fwrite(&ghostLap, 4, 1, f) == 1 && fwrite(&n, 4, 1, f) == 1 &&
              fwrite(ghost.data(), sizeof(GhostPt), n, f) == n;
    fclose(f);
    return ok;
}

bool Race::loadGhost(const char* path) {
    FILE* f = fopen(path, "rb");
    if (!f) return false;
    u32 magic = 0, n = 0; float lap = 0;
    bool ok = fread(&magic, 4, 1, f) == 1 && magic == 0x31484745 && fread(&lap, 4, 1, f) == 1 && fread(&n, 4, 1, f) == 1 && n > 1 && n < 20000;
    if (ok) {
        ghost.resize(n);
        ok = fread(ghost.data(), sizeof(GhostPt), n, f) == n;
    }
    fclose(f);
    if (!ok) { ghost.clear(); return false; }
    ghostLap = lap;
    return true;
}

// ------------------------------------------------------------------ DRS
// Zones on the circuit's longest straights: the flap may open from 100 m after the straight
// starts to 140 m before it ends; the detection point is 150 m before the zone. In the race a car
// gets DRS for a zone when it crosses that zone's detection point within a second of the car ahead
// (from lap 3, dry track, no safety car). In practice and qualifying it is free in the zones.
void Race::setupDrs() {
    drsZones.clear();
    if (!ep().drs) return;
    int n = track.n;
    std::vector<int> straight(n);
    for (int i = 0; i < n; i++) {
        float k = 0; for (int j = -4; j <= 4; j++) k += fabsf(track.pts[(i + j + n) % n].curv);
        straight[i] = k / 9 < 1.0f / 700.0f;
    }
    // runs of straight road (wrapping round the line)
    int start = 0; while (start < n && straight[start]) start++;
    if (start >= n) return;
    struct Run { float from, len; };
    std::vector<Run> runs;
    for (int i = 0, k = start; i < n; ) {
        int a = (k + i) % n;
        if (!straight[a]) { i++; continue; }
        int len = 0; while (i + len < n && straight[(k + i + len) % n]) len++;
        runs.push_back({a * track.step, len * track.step});
        i += len;
    }
    std::sort(runs.begin(), runs.end(), [](const Run& a, const Run& b) { return a.len > b.len; });
    int want = 2;
    for (auto& r : runs) {
        if ((int)drsZones.size() >= want || r.len < 450) break;
        DrsZone z;
        z.from = track.wrap(r.from + 100); z.to = track.wrap(r.from + r.len - 140); z.detect = track.wrap(z.from - 150);
        drsZones.push_back(z);
    }
}

// Where the battery deploys by itself: straights (curvature under 1/700 m, as for the DRS
// zones), and corner exits: the last 60 m of each corner and the first 220 m of the road after it.
void Race::setupErs() {
    ersSec.clear();
    if (phys(ERA_HYPER).ersKW <= 0) return;        // (the Hypercars' hybrids, whichever class the player races)
    int n = track.n;
    ersSec.assign(n, 0);
    std::vector<unsigned char> straight(n);
    for (int i = 0; i < n; i++) {
        float k = 0; for (int j = -4; j <= 4; j++) k += fabsf(track.pts[(i + j + n) % n].curv);
        straight[i] = k / 9 < 1.0f / 700.0f;
    }
    // corner exits: only after real corners (tighter than ~250 m radius), not kinks
    int back = (int)(50 / track.step), fwd = (int)(150 / track.step);
    for (int i = 0; i < n; i++) ersSec[i] = straight[i] ? 2 : 0;
    for (int i = 0; i < n; i++) {
        if (straight[i] || !straight[(i + 1) % n]) continue;        // i: the last point of a corner
        float kMax = 0;
        for (int j = 0; j < n && !straight[(i - j + n) % n]; j++) kMax = fmaxf(kMax, fabsf(track.pts[(i - j + n) % n].curv));
        if (kMax < 1.0f / 250.0f) continue;
        for (int j = -back; j <= fwd; j++) ersSec[(i + j + n) % n] = 1;
    }
}

int Race::drsZoneAt(float s) const {
    for (int k = 0; k < (int)drsZones.size(); k++) {
        float a = drsZones[k].from, len = track.wrap(drsZones[k].to - a);
        if (track.wrap(s - a) < len) return k;
    }
    return -1;
}

void Race::updateDrs(float dt) {
    // the boost button (Formula Legends' DRS button): an ERS burst, Hypercars only, to attack or defend
    if (drsPress && phys(player().def->era).ersKW > 0 && !hybridOff) {
        Car& me = player();
        bool flap = drsOn && drsZoneAt(me.s) >= 0 && drsZoneAt(me.s) == me.drsZone;
        if (!flap && !autoPlayer && me.pit == PIT_NONE && me.ers > 0.05f) me.ersBurst = 3.0f;
    }
    if (drsZones.empty()) { for (auto& c : cars) { c.drs = false; c.drsFlap = fmaxf(0, c.drsFlap - dt * 4); } drsPress = false; return; }
    int leadLap = 0; for (auto& c : cars) leadLap = c.lap > leadLap ? c.lap : leadLap;
    bool wasOn = drsOn;
    drsOn = ep().drs && wet < 0.25f && rain < 0.2f && !sc.state && fcy <= 0 && !formation && countdown <= 0 &&
            (session != SES_RACE || leadLap >= 2);
    if (session == SES_RACE && drsOn && !wasOn) message("DRS enabled", RGBA(80, 230, 140));
    if (session == SES_RACE && !drsOn && wasOn) message("DRS disabled", RGBA(255, 200, 60));
    for (auto& c : cars) {
        int z = drsZoneAt(c.s);
        // detection: crossing a zone's detection point
        for (int k = 0; k < (int)drsZones.size(); k++) {
            float d = track.wrap(c.s - drsZones[k].detect);
            if (d < c.v * dt + 0.5f && c.pit == PIT_NONE) {
                bool ok = session != SES_RACE;
                if (!ok) {
                    // the car ahead on the road (a lapped car counts too, as in the rules)
                    float best = 1e9f;
                    for (auto& o : cars) {
                        if (&o == &c || o.pit != PIT_NONE) continue;
                        float g = lapGap(c.s, o.s);
                        if (g > 0 && g < best) best = g;
                    }
                    ok = best < fmaxf(c.v, 20.0f) * 1.0f;
                }
                c.drsZone = ok ? k : -1;
            }
        }
        bool can = drsOn && z >= 0 && z == c.drsZone && c.brake < 0.2f && c.pit == PIT_NONE && !c.wingOff && c.v > 22;
        // the player opens it with the DRS button (the AI opens it as soon as it may); the
        // brakes close it, and a new press opens it again while still in the zone
        bool byButton = c.player && !autoPlayer;
        if (byButton) {
            if (drsPress && can) c.drsReq = true;
            if (!can || c.brake >= 0.2f) c.drsReq = false;
        }
        bool open = can && (!byButton || c.drsReq);
        if (z < 0 && c.drs) c.drsZone = -1;          // used up: the next zone needs a new detection
        if (open && !c.drs) c.ersBurst = fmaxf(c.ersBurst, 4.0f);   // opening the flap also deploys the battery
        if (c.player && open && !c.drs) message("DRS", RGBA(80, 230, 140));
        c.drs = open;
        c.drsFlap = clampf(c.drsFlap + (open ? dt * 5 : -dt * 7), 0, 1);
    }
    drsPress = false;
}

const char* diffName(int d) {
    static const char* N[DIFF_COUNT] = {"Easy", "Normal", "Hard", "Very easy", "Ludicrously easy"};
    return d >= 0 && d < DIFF_COUNT ? N[d] : N[DIFF_NORMAL];
}
int diffStep(int d, int dir) {
    static const int ORDER[DIFF_COUNT] = {DIFF_LUDICROUS, DIFF_VERYEASY, DIFF_EASY, DIFF_NORMAL, DIFF_HARD};
    int k = 3;
    for (int i = 0; i < DIFF_COUNT; i++) if (ORDER[i] == d) k = i;
    return ORDER[((k + (dir < 0 ? -1 : 1)) % DIFF_COUNT + DIFF_COUNT) % DIFF_COUNT];
}

void Race::aiInputs(float dt, float skill, float& steer, float& thr, float& brk) {
    Car tmp = player();
    tmp.skill = skill; tmp.lineBias = 0; tmp.avoid = 0; tmp.mistake = 0;
    drive(tmp, dt);
    float delta = tmp.v > 1 ? atanf(tmp.yawRate * WHEELBASE / tmp.v) : 0;
    steer = clampf(-delta / steerLock(tmp.v), -1, 1);
    thr = tmp.throttle; brk = tmp.brake;
}
