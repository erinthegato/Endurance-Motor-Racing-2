#include "career.h"
#include "savebak.h"
#include "settings.h"
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <algorithm>
#include <cstddef>
#include <cstdint>

const char* TEAM_NAMES[] = {"Code 4 Endurance", "Gato Motorsport", "Midnight Racing", "Apex Endurance", "Northlight Racing",
    "Blue Hour Motorsport", "Redline Collective", "Sunrise Racing Team", "Ironclad Endurance", "Velvet Comet Racing",
    "Harbour Lights Racing", "Erin Racing"};
const char* TEAM_SHORT[] = {"Code 4", "Gato", "Midnight", "Apex", "Northlight", "Blue Hour", "Redline", "Sunrise", "Ironclad",
    "Velvet Comet", "Harbour", "Erin"};
const int TEAM_NAME_COUNT = sizeof(TEAM_NAMES) / sizeof(TEAM_NAMES[0]);
const char* SPONSOR_NAMES[] = {"Volta Energy", "Kestrel Watches", "Polaris Tyres", "Bluefin Logistics", "Orbit Telecom",
    "Ember Coffee", "Granite Bank", "Lumen Optics", "Tidal Drinks", "Ridgeway Oil", "Nimbus Cloud", "Atlas Freight",
    "Juniper Gin", "Cobalt Tools", "Saffron Air", "Vector Software"};
const int SPONSOR_NAME_COUNT = sizeof(SPONSOR_NAMES) / sizeof(SPONSOR_NAMES[0]);
const u32 LIVERY_COLOURS[LIVERY_COLOURS_N] = {
    RGBA(240, 120, 20), RGBA(20, 20, 24), RGBA(245, 245, 248), RGBA(210, 20, 30), RGBA(20, 60, 190), RGBA(60, 170, 255),
    RGBA(20, 140, 70), RGBA(150, 230, 40), RGBA(255, 210, 20), RGBA(140, 40, 200), RGBA(255, 80, 160), RGBA(150, 155, 165),
    RGBA(10, 40, 90), RGBA(120, 20, 30), RGBA(30, 200, 190), RGBA(190, 150, 70)};
const char* LIVERY_COLOUR_NAMES[LIVERY_COLOURS_N] = {"Orange", "Black", "White", "Red", "Blue", "Sky blue", "Green", "Lime",
    "Yellow", "Purple", "Pink", "Silver", "Navy", "Maroon", "Teal", "Gold"};
const char* LIVERY_STYLE_NAMES[LIVERY_STYLES] = {"Stripes", "Two-tone", "Slashes", "Bands", "Split", "Arrow"};
const char* UPGRADE_NAMES[UP_COUNT] = {"Engine", "Aero", "Weight", "Pit crew"};

static uint32_t rs = 99;
static float rnd() { rs = rs * 1664525u + 1013904223u; return (rs >> 8) * (1.0f / 16777216.0f); }
static int irnd(int n) { return (int)(rnd() * n) % n; }

int driverRating(const Driver& d) { return (int)(60 + (d.pace - 0.986f) / 0.014f * 39 + 0.5f); }

// Career::cls holds the class: a Hypercar programme costs more to run and pays more
static bool hyper(const Career& c) { return c.cls == ERA_HYPER; }

static Hire makeDriver(const Career& c, float quality) {
    Hire h;
    h.d.first = (uint8_t)irnd(32); h.d.last = (uint8_t)irnd(40);
    float q = std::min(1.0f, std::max(0.0f, quality + (rnd() - 0.5f) * 0.6f));
    h.d.pace = 0.986f + q * 0.014f;
    h.d.stamina = 0.8f + rnd() * 0.45f;
    h.salary = (int)((8 + q * q * 70 + (h.d.stamina - 0.8f) * 25) * (hyper(c) ? 1.6f : 1.0f));
    h.free = false;
    return h;
}

void Career::newMarket() {
    // better drivers want to join a team with a reputation
    float base = std::min(0.75f, 0.25f + reputation * 0.02f);
    for (auto& m : market) m = makeDriver(*this, base + rnd() * 0.3f);
}

void Career::newOffers() {
    float rep = 1 + reputation * 0.05f, k = hyper(*this) ? 1.8f : 1.0f;
    for (int i = 0; i < 3; i++) {
        Sponsor& o = offers[i];
        o.name = irnd(SPONSOR_NAME_COUNT);
        o.title = i == 0;
        o.goal = 1 + irnd(7);                                  // finish this high in class for the bonus
        float hard = 1.0f - (o.goal - 1) / 7.0f;               // tighter targets pay more
        o.perRace = (int)((25 + rnd() * 45 + hard * 35) * k * rep * (o.title ? 1.8f : 1.0f));
        o.bonus = (int)((40 + hard * 140) * k * rep);
        for (auto& s : sponsor) if (s.name == o.name) o.name = (o.name + 3) % SPONSOR_NAME_COUNT;
    }
}

void Career::begin(int nm, int cl, int diff, int mins) {
    *this = Career();
    rs = 12345u + (uint32_t)nm * 977u + (uint32_t)cl * 31u + (uint32_t)rand();
    active = true; name = nm; cls = cl; difficulty = diff; raceMin = mins;
    money = hyper(*this) ? 4000 : 1500;
    season = 1; reputation = 0;
    newRules();                        // the first season's regulation change
    style = 0; colA = 0; colB = 1; colC = 2;
    // a free race number
    for (int tries = 0; tries < 200; tries++) {
        int n = 2 + irnd(97); bool used = false;
        for (int i = 0; i < CAR_PICK; i++) if (CARS[i].numbers[0] == n || CARS[i].numbers[1] == n) used = true;
        if (!used) { number = n; break; }
    }
    // the entry we take over: one of the first cars of our class on a normal grid
    int seen = 0, pick = irnd(4);
    for (int i = 0; i < CAR_PICK; i++)
        if (CARS[i].era == cls && i % TEAMS_PER_ERA >= 5) { if (seen == pick) { skipCar = i; skipNum = CARS[i].numbers[0]; } seen++; }
    // two rookie drivers on cheap deals (seat 1 races the team's second car, seat 2 is the reserve),
    // a first look at the market and the sponsors
    crew[0] = makeDriver(*this, 0.25f); crew[1] = makeDriver(*this, 0.2f);
    newMarket(); newOffers();
    sponsor[0] = offers[0]; sponsor[0].perRace = sponsor[0].perRace * 3 / 4; sponsor[0].title = true;   // a starter deal
    newOffers();
    RaceSettings base;
    base.car = carIndex(); base.difficulty = difficulty; base.opponents = 39;
    if (raceMin > 0) { base.raceMin = 0; base.laps = raceMin; }       // laps
    else { base.raceMin = -raceMin; base.laps = 0; }                   // timed (scaled per round's length) or the real length
    base.manualPits = true; base.weekend = true;
    champ.begin(base);
    lastValid = false;
    startSeasonStats();
}

void Career::apply() const {
    static CarDef stock[ERA_COUNT]; static bool have = false;
    if (!have) { for (int e = 0; e < ERA_COUNT; e++) stock[e] = CARS[careerCarIndex(e)]; have = true; }
    if (!active) return;
    int idx = carIndex();
    CarDef& d = CARS[idx];
    d = stock[cls % ERA_COUNT];
    int n = name % TEAM_NAME_COUNT;
    d.make = TEAM_SHORT[n]; d.team = TEAM_NAMES[n];
    static const char* MODEL[ERA_COUNT] = {"C4-H27", "C4-GT3"};
    d.model = MODEL[cls % ERA_COUNT];
    // two cars, like the WEC teams: yours and your team-mate's (the next free number)
    int n2 = number + 1;
    for (int tries = 0; tries < 99; tries++, n2++) {
        bool used = n2 == number;
        for (int i = 0; i < CAR_PICK; i++) if (CARS[i].numbers[0] == n2 || CARS[i].numbers[1] == n2) used = true;
        if (!used) break;
    }
    d.numbers[0] = number; d.numbers[1] = n2;
    d.colour = LIVERY_COLOURS[colA % LIVERY_COLOURS_N];
    d.powerKW *= 1 + 0.015f * up[UP_ENGINE];
    d.grip *= 1 + 0.008f * up[UP_AERO];
    d.cornerMul = 1 + 0.006f * up[UP_AERO];
    d.massKg -= 7.0f * up[UP_WEIGHT];
}

RaceSettings Career::roundSettings() const {
    RaceSettings s = champ.roundSettings();
    s.career = true;
    s.skipCar = skipCar; s.skipNum = skipNum;
    s.crew[1] = crew[0].d; s.crew[2] = crew[1].d;
    s.pitCrewLevel = up[UP_PIT];
    g_careerRel = relLevel + fac[FAC_TEST];   // the cars' reliability: the R&D levels and the test bench
    // every round is a full race weekend, like a quick race: practice, qualifying (sets the grid), race
    // (older careers were saved with race-only rounds)
    s.weekend = true;
    s.sessionMin = cfg.sessionMin;      // the player's session length (race settings), 30..60 min
    g_careerRival = cur.rivalNum;       // (Race::start sharpens the rival's drivers)
    return s;
}

int Career::runningCost(int round) const {
    float mult = CHAMP_ROUNDS[std::min(round, CHAMP_ROUND_COUNT - 1)].mult;
    return (int)((hyper(*this) ? 300 : 120) * mult);
}

int Career::salaries() const { return crew[0].salary + crew[1].salary; }

// ------------------------------------------------------------------ R&D
// The departments, what a level of each gives, and the three buildings it all happens in
const char* const RD_DEPT_NAMES[RD_DEPTS] = {"Engine", "Aero", "Weight", "Pit crew", "Reliability"};
const char* const RD_DEPT_WHAT[RD_DEPTS] = {"+1.5% power a level", "More grip, faster corners", "-7 kg a level",
                                            "6% faster stops a level", "Fewer mechanical failures"};
const char* const RD_FAC_NAMES[FAC_COUNT] = {"Design office", "Machine shop", "Test bench"};

int Career::rdLevel(int d) const {
    if (d == RD_RELIABLE) return relLevel;
    return d >= 0 && d < UP_COUNT ? up[d] : 0;
}

int Career::rdBaseCost(int d) const {
    static const int COST[UP_MAX] = {120, 200, 320, 480, 700};
    int lv = rdLevel(d);
    if (lv >= UP_MAX) return 0;
    return (int)(COST[lv] * (hyper(*this) ? 2.2f : 1.0f));
}

int Career::rdCost(int d) const {
    int c = rdBaseCost(d);
    if (!c) return 0;
    c = (int)(c * (1.0f - 0.15f * fac[FAC_MACHINE]));            // the machine shop builds it cheaper
    if (d == RD_RELIABLE) c = (int)(c * (1.0f - 0.10f * fac[FAC_TEST]));
    if (ruleDept == d) c = (int)(c * 1.45f);                    // this season's rules
    if (rd[d].resLevel == rdLevel(d)) c = (int)(c * 0.45f);     // researched: the build is much cheaper
    return std::max(1, c);
}

int Career::rdResCost(int d) const {
    int c = rdBaseCost(d);
    if (!c) return 0;
    float k = 1.0f - 0.15f * fac[FAC_MACHINE];
    if (d == RD_RELIABLE) k *= 1.0f - 0.10f * fac[FAC_TEST];
    return std::max(1, (int)(c * 0.2f * k));        // a fifth of the build, but two races
}

int Career::rdRaces(int d) const {
    int lv = rdLevel(d);
    if (lv >= UP_MAX) return 0;
    int r = 2 + lv / 2;                    // the first levels are quicker than the last
    r -= fac[FAC_DESIGN];                  // the design office brings it forward a race a level
    if (ruleDept == d) r++;                // the rules mean more work for one department
    if (rd[d].resLevel == lv) r--;         // researched: fewer wrong turns
    return std::max(1, r);
}

bool Career::rdStart(int d, bool research) {
    if (d < 0 || d >= RD_DEPTS) return false;
    RdProj& p = rd[d];
    int lv = rdLevel(d);
    if (p.active >= 0 || lv >= UP_MAX) return false;    // one project at a time, and no level past the top
    if (research && p.resLevel == lv) return false;     // that level is researched already
    int c = research ? rdResCost(d) : rdCost(d);
    if (money < c) return false;
    money -= c;
    p.active = lv;
    p.research = research ? 1 : 0;
    p.left = research ? RD_RESEARCH_RACES : rdRaces(d);
    if (!research) p.resLevel = -1;                     // the research is spent on the build
    return true;
}

// a project's time is up: the research is read out, or the level goes into the car
void Career::rdFinish(int d) {
    if (d < 0 || d >= RD_DEPTS) return;
    RdProj& p = rd[d];
    if (p.active < 0) return;
    if (p.research) { int lv = p.active; p = RdProj(); p.resLevel = lv; return; }
    if (d == RD_RELIABLE) relLevel++; else up[d]++;
    rdDone = d; rdDoneLv = rdLevel(d);
    p = RdProj();
}

int Career::rdCarryRound(int d, int races) const {
    if (races < 0) { if (d < 0 || d >= RD_DEPTS || rd[d].active < 0) return 0; races = rd[d].left; }
    int left = std::max(0, CHAMP_ROUND_COUNT - champ.round);   // the rounds still to run this season
    return races <= left ? 0 : races - left;
}

// a race has gone by: every project comes on, and the test rigs are free again
void Career::rdAdvance() {
    for (int i = 0; i < RDT_COUNT; i++) testUsed[i] = 0;
    for (int d = 0; d < RD_DEPTS; d++) {
        if (rd[d].active < 0) continue;
        if (--rd[d].left <= 0) rdFinish(d);
    }
}

// the departments a test day on each rig helps, in the order they are tried (RDT_* ids, career.h):
// the bench falls back to the reliability work when no engine project is in the works
static const int RIG_DEPTS[RDT_COUNT][2] = {
    {RD_AERO, -1}, {RD_PIT, -1}, {RD_WEIGHT, -1}, {RD_ENGINE, RD_RELIABLE}};

int Career::rdTestDept(int st) const {
    if (st < 0 || st >= RDT_COUNT) return -1;
    // the simulator runs a whole quali lap, so it helps any project: the one with the most races to go
    if (st == RDT_SIM) {
        int best = -1;
        for (int d = 0; d < RD_DEPTS; d++) if (rd[d].active >= 0 && rd[d].left > 0 && (best < 0 || rd[d].left > rd[best].left)) best = d;
        return best;
    }
    for (int d : RIG_DEPTS[st]) if (d >= 0 && rd[d].active >= 0) return d;
    return -1;
}

bool Career::canTest(int st) const {
    if (st < 0 || st >= RDT_COUNT || testUsed[st]) return false;
    int d = rdTestDept(st);
    return d >= 0 && rd[d].left > 0;
}

bool Career::runTest(int st, float boost) {
    if (!canTest(st)) return false;
    int d = rdTestDept(st);
    testUsed[st] = 1;
    if (--rd[d].left <= 0) { rdFinish(d); return true; }      // a test can be the last day of a project
    // the simulator's gates: that share of the races still to go comes off as well (rounded, so 50 % of
    // one race left finishes it, 15 % of two does nothing)
    boost = clampf(boost, 0, SIM_BOOST_MAX_WET);   // (the caller caps a dry run at SIM_BOOST_MAX)
    int cut = (int)(rd[d].left * boost + 0.5f);
    if (cut > 0 && (rd[d].left -= cut) <= 0) rdFinish(d);
    return true;
}

int Career::facCost(int f) const {
    static const int COST[FAC_MAX] = {250, 500, 900};
    if (f < 0 || f >= FAC_COUNT || fac[f] >= FAC_MAX) return 0;
    return (int)(COST[fac[f]] * (hyper(*this) ? 2.0f : 1.0f));
}

bool Career::buyFacility(int f) {
    int c = facCost(f);
    if (!c || money < c) return false;
    money -= c; fac[f]++;
    return true;
}

void Career::newRules() { ruleDept = irnd(RD_DEPTS); }

bool Career::hire(int m, int seat) {
    if (m < 0 || m > 5 || seat < 0 || seat > 1 || market[m].free) return false;
    // signing-on fee: one race of salary
    if (money < market[m].salary) return false;
    money -= market[m].salary;
    Hire old = crew[seat];
    crew[seat] = market[m];
    market[m] = old;                      // the released driver goes back on the market
    cur.hired++;
    return true;
}

bool Career::sign(int o) {
    if (o < 0 || o > 2 || offers[o].name < 0) return false;
    int slot = offers[o].title ? 0 : 1;
    sponsor[slot] = offers[o];
    offers[o].name = -1;
    cur.signedUp++;
    return true;
}

int Career::classPos() const {
    int idx[48]; int n = champ.standings((CarClass)cls, idx, 48);
    for (int k = 0; k < n; k++) if (champ.e[idx[k]].number == number) return k + 1;
    return 0;
}

void Career::afterRace(const Race& r, const std::vector<int>& qualiOrder) {
    int rd = champ.round;
    const ChampEntry* mine = champ.find(number);
    int polesBefore = mine ? mine->poles : 0;
    champ.award(r, qualiOrder);
    // where we finished in class
    const Car& me = r.player();
    int pos = 1;
    for (auto& c : r.cars) if (c.def->cls == me.def->cls && c.position < me.position) pos++;
    float mult = CHAMP_ROUNDS[std::min(rd, CHAMP_ROUND_COUNT - 1)].mult;
    static const int PRIZE[10] = {250, 180, 140, 110, 90, 70, 55, 40, 30, 20};
    lastPos = pos;
    // the season's numbers: the result, the pole, the rival
    cur.races++;
    if (pos == 1) cur.wins++;
    if (pos <= 3) cur.podiums++;
    if (me.rel.retired) cur.dnfs++;
    mine = champ.find(number);
    if (mine && mine->poles > polesBefore) cur.poles++;
    for (auto& c : r.cars)
        if (!c.player && cur.rivalNum && c.number == cur.rivalNum) {
            int rp = 1;
            for (auto& o : r.cars) if (o.def->cls == c.def->cls && o.position < c.position) rp++;
            if (pos < rp) cur.rivalAhead++; else cur.rivalBehind++;
        }
    inPrize = pos <= 10 ? (int)(PRIZE[pos - 1] * mult * (hyper(*this) ? 2.4f : 1.0f)) : 0;
    inSponsor = 0; inBonus = 0;
    for (auto& s : sponsor) if (s.name >= 0) { inSponsor += s.perRace; if (pos <= s.goal) inBonus += s.bonus; }
    outRunning = runningCost(rd);
    outSalaries = salaries();
    outRepairs = (int)(me.damage() * (hyper(*this) ? 400 : 150));
    money += inPrize + inSponsor + inBonus - outRunning - outSalaries - outRepairs;
    reputation += pos <= 3 ? 2 : (pos <= 6 ? 1 : 0);
    lastValid = true;
    seasonEndBonus = 0;
    newOffers();
    if (rd % 2 == 1) newMarket();
    if (champ.over()) {
        // prize money for the final standings, then a new season
        int cp = classPos();
        static const int SEASON[6] = {1200, 800, 550, 350, 200, 100};
        seasonEndBonus = cp >= 1 && cp <= 6 ? (int)(SEASON[cp - 1] * (hyper(*this) ? 2.0f : 1.0f)) : 0;
        money += seasonEndBonus;
        reputation += cp == 1 ? 6 : (cp <= 3 ? 3 : 1);
        // the rival: ahead of them in the final standings pays a bonus and a little reputation;
        // behind them costs nothing but the bragging rights
        int rp = rivalClassPos();
        cur.rivalPos = rp; cur.rivalBonus = 0; cur.rivalResult = 0;
        if (rp > 0 && cp > 0) {
            cur.rivalResult = cp < rp ? 1 : -1;
            if (cp < rp) { cur.rivalBonus = hyper(*this) ? 600 : 250; money += cur.rivalBonus; reputation += 2; }
        }
    }
    rdAdvance();                       // the R&D department's work comes on with every race
    debtAfterRace();
    if (champ.over()) endSeasonStats(classPos());
}

int g_careerRival = 0;
int g_careerRel = 0;

int Career::rivalClassPos() const {
    if (!cur.rivalNum) return 0;
    int idx[48]; int n = champ.standings((CarClass)cls, idx, 48);
    for (int k = 0; k < n; k++) if (champ.e[idx[k]].number == cur.rivalNum) return k + 1;
    return 0;
}

const char* Career::rivalName() const {
    return cur.rivalCar >= 0 && cur.rivalCar < CAR_COUNT ? CARS[cur.rivalCar].make : "";
}

// the rival: a team in our class of about our pace. After a season, the team that finished just ahead
// of us (or just behind, for the champions); in the first season, picked by our reputation (a new team
// starts against the midfield). Never our own second car, and a different team from last year's.
void Career::pickRival(int lastPos, const int* lastOrder, int lastN) {
    int prevNum = cur.rivalNum;
    // the class's other teams (each by its first car): not ours, not the entry we took over, not last year's
    int candNum[48], candCar[48], n = 0;
    for (int i = 0; i < CAR_PICK && n < 48; i++) {
        const CarDef& d = CARS[i];
        if (d.era != cls || d.career || i == skipCar || i == carIndex()) continue;
        int num = d.numbers[0];
        if (num == number || num == prevNum) continue;
        candNum[n] = num; candCar[n] = i; n++;
    }
    cur.rivalNum = 0; cur.rivalCar = -1;
    if (!n) return;
    auto take = [&](int num) { for (int k = 0; k < n; k++) if (candNum[k] == num) { cur.rivalNum = num; cur.rivalCar = candCar[k]; return true; } return false; };
    if (lastOrder && lastN > 0 && lastPos > 0) {
        // last year's standings (car numbers, in order): the team just ahead of us, else just behind
        for (int d : {-1, 1, -2, 2, -3, 3}) {
            int k = lastPos - 1 + d;
            if (k >= 0 && k < lastN && take(lastOrder[k])) return;
        }
    }
    // no standings yet: the grid order of the class stands in for pace; more reputation, a rival further up
    float frontness = std::min(1.0f, reputation / 30.0f);
    int target = (int)((0.55f - 0.45f * frontness) * (n - 1) + 0.5f) + irnd(3) - 1;
    target = std::max(0, std::min(n - 1, target));
    cur.rivalNum = candNum[target]; cur.rivalCar = candCar[target];
}

void Career::startSeasonStats() {
    SeasonStat fresh;
    fresh.season = season; fresh.cls = cls; fresh.moneyStart = money;
    fresh.rivalNum = cur.rivalNum;            // (so pickRival skips the last one)
    cur = fresh;
    pickRival();
}

void Career::endSeasonStats(int cp) {
    if (cur.done) return;
    cur.classPos = cp; cur.moneyEnd = money; cur.done = 1;
    if (histN < CAREER_HIST) hist[histN++] = cur;
    else { for (int i = 1; i < CAREER_HIST; i++) hist[i - 1] = hist[i]; hist[CAREER_HIST - 1] = cur; }
    life.seasons++; life.races += cur.races; life.wins += cur.wins; life.poles += cur.poles; life.podiums += cur.podiums;
    life.dnfs += cur.dnfs; life.hired += cur.hired; life.signedUp += cur.signedUp;
    if (cp == 1) life.titles++;
    if (cur.rivalResult > 0) life.rivalsBeaten++;
    if (cur.rivalResult < 0) life.rivalsLost++;
    if (cp > 0 && (life.bestPos == 0 || cp < life.bestPos)) life.bestPos = cp;
}

CareerLife Career::lifetime() const {
    CareerLife t = life;
    if (!cur.done) {
        t.races += cur.races; t.wins += cur.wins; t.poles += cur.poles; t.podiums += cur.podiums; t.dnfs += cur.dnfs;
        t.hired += cur.hired; t.signedUp += cur.signedUp;
    }
    return t;
}

float g_debtLeaveP = DEBT_LEAVE_P;      // (tests can force the odds)
float g_debtPullScale = 1.0f;

void Career::debtAfterRace() {
    debt.lost = 0; debt.goneSponsor[0] = debt.goneSponsor[1] = -1;
    if (money >= 0) { debt.races = 0; debt.warned = 0; return; }
    debt.races++;
    if (debt.races >= 2) {
        // unpaid: the team-mates may walk (the best paid first); a cheap rookie takes the seat
        int order[2] = {0, 1};
        if (crew[1].salary > crew[0].salary) { order[0] = 1; order[1] = 0; }
        for (int k = 0; k < 2; k++) {
            int s = order[k];
            if (rnd() < g_debtLeaveP) {
                debt.gone[s] = crew[s].d; debt.lost |= 1 << s;
                Hire rookie = makeDriver(*this, 0.1f);
                int cap = (int)(12 * (hyper(*this) ? 1.6f : 1.0f));
                if (rookie.salary > cap) rookie.salary = cap;
                crew[s] = rookie;
            }
        }
        // sponsors pull out, more likely the deeper the hole: 20% just under zero, 60% at the floor
        float depth = std::min(1.0f, (float)money / (float)debtFloor());
        float p = (0.2f + 0.4f * depth) * g_debtPullScale;
        for (int k = 0; k < 2; k++)
            if (sponsor[k].name >= 0 && rnd() < p) { debt.goneSponsor[k] = sponsor[k].name; debt.lost |= 4 << k; sponsor[k] = Sponsor(); }
    }
    if (debt.races >= DEBT_RACES_MAX) { debt.bankrupt = 1; debt.why = 1; }
    else if (money < debtFloor()) { debt.bankrupt = 1; debt.why = 2; }
}

void Career::newSeason() {
    // last season's final class order (car numbers), for picking the next rival
    int idx[48], order[48]; int n = champ.standings((CarClass)cls, idx, 48);
    for (int k = 0; k < n; k++) order[k] = champ.e[idx[k]].number;
    int lastPos = classPos();
    if (!cur.done && champ.over()) endSeasonStats(lastPos);
    season++;
    newRules();                        // a new season, new regulations
    RaceSettings base = champ.base;
    champ.begin(base);
    for (auto& s : sponsor) s = Sponsor();          // contracts run for one season
    newOffers(); newMarket();
    lastValid = false;
    int prevRival = cur.rivalNum;
    SeasonStat fresh; fresh.season = season; fresh.cls = cls; fresh.moneyStart = money; fresh.rivalNum = prevRival;
    cur = fresh;
    pickRival(lastPos, order, n);
}

bool Career::save(const char* path) const {
    savebak::keep(path);                       // (the last good save, in case this one is cut short)
    FILE* f = fopen(path, "wb");
    if (!f) return false;
    bool ok = fwrite(this, sizeof *this, 1, f) == 1;
    fclose(f);
    return ok;
}

// the save, or (refused) its backup
// (only a damaged save -- there, but cut short or not a career at all -- falls back: a whole one the game
// turns down on purpose, a finished career, stays turned down)
bool Career::load(const char* path) {
    if (loadFile(path)) return true;
    FILE* f = fopen(path, "rb");
    if (!f) return false;
    fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    int head[2] = {0, 0}; bool readHead = fread(head, 4, 2, f) == 2;   // (magic, version)
    fclose(f);
    bool damaged = !readHead || head[0] != 0x52414343 || head[1] < 1 || head[1] > CAREER_VERSION
                || n < (long)offsetof(Career, debt) || n > (long)sizeof(Career)
                || (head[1] == CAREER_VERSION && n != (long)sizeof(Career));
    if (!damaged || !loadFile(savebak::name(path))) return false;
    savebak::noteRestored("career");
    return true;
}

bool Career::loadFile(const char* path) {
    FILE* f = fopen(path, "rb");
    if (!f) return false;
    fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    Career c;
    bool ok = n > 0 && n <= (long)sizeof c && fread(&c, 1, (size_t)n, f) == (size_t)n && c.magic == 0x52414343 && c.active;
    fclose(f);
    // older versions are this layout cut short: version 1 stops before the debt fields, version 2 before
    // the rival and history, version 3 before the R&D department (its fields keep the defaults they were
    // built with). Whatever their padding wrote over the newer fields is reset, and the season being run
    // gets what can be read back (the standings' wins and poles), a rival and a regulation change.
    bool old = false, v3 = false;
    if (ok && c.version == 1 && n >= (long)offsetof(Career, debt)) { c.debt = CareerDebt(); old = true; }
    else if (ok && c.version == 2 && n >= (long)offsetof(Career, cur)) old = true;
    else if (ok && c.version == 3 && n >= (long)offsetof(Career, cur)) v3 = true;
    else if (!(ok && c.version == CAREER_VERSION && n == (long)sizeof c)) return false;
    if (old) {
        c.cur = SeasonStat(); c.histN = 0; c.life = CareerLife();
        for (auto& h : c.hist) h = SeasonStat();
        c.cur.season = c.season; c.cur.cls = c.cls; c.cur.moneyStart = c.money; c.cur.races = c.champ.round;
        if (const ChampEntry* e = c.champ.find(c.number)) { c.cur.wins = e->wins; c.cur.poles = e->poles; }
        c.pickRival();
    }
    if (old || v3) {
        c.version = CAREER_VERSION;
        if (c.ruleDept < 0 || c.ruleDept >= RD_DEPTS) c.ruleDept = irnd(RD_DEPTS);
    }
    *this = c;
    return true;
}
