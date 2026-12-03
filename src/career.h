// Career mode: you run your own endurance team. Your car (a fictional make, CARS[careerCarIndex(cls)])
// takes the place of one entry on the grid. Between races you manage the budget, sign sponsors, hire
// the two team-mates who share the car with you, run the R&D department and paint the livery. Each
// season is the 8-round championship; the career is saved to career.sav after every change.
#pragma once
#include "champ.h"

enum Upgrade { UP_ENGINE = 0, UP_AERO, UP_WEIGHT, UP_PIT, UP_COUNT };
static const int UP_MAX = 5;

// ---- R&D (the F1 My Team way): a new level of the car is a project, not a purchase. A department
// works on one level at a time and it takes races to arrive. Research first (a fifth of the money, two
// races): the build is then 55 % cheaper and a race shorter, so the level lands a race later than
// building straight away, for much less. The
// design office shortens projects, the machine shop makes them cheaper, the test bench makes the
// reliability work cheaper and the cars tougher. Every season the rules change for one department:
// its projects cost more and take longer.
enum { RD_ENGINE = UP_ENGINE, RD_AERO = UP_AERO, RD_WEIGHT = UP_WEIGHT, RD_PIT = UP_PIT, RD_RELIABLE, RD_DEPTS };
enum { FAC_DESIGN = 0, FAC_MACHINE, FAC_TEST, FAC_COUNT };
static const int FAC_MAX = 3;
// the R&D headquarters' test stations (walk.cpp): each runs one test between races and brings the
// department it tests a race forward (the tunnel: aero, the simulator: pit crew, the shop: weight, the
// bench: engine or reliability, whichever is in the works)
enum { RDT_TUNNEL = 0, RDT_SIM, RDT_SHOP, RDT_DYNO, RDT_COUNT };
static const int RD_RESEARCH_RACES = 2;   // a research run: cheap, but the build waits behind it
static const float SIM_GATE_BOOST = 0.05f; // the simulator's quali run: each gate driven through, 5 % faster research
static const float SIM_BOOST_MAX = 0.50f;  // ... and no more than 50 %
static const float SIM_GATE_BOOST_WET = 0.075f; // a run in the rain (harder): 7.5 % a gate
static const float SIM_BOOST_MAX_WET = 0.75f;   // ... and up to 75 %
static const float SIM_GATE_BOOST_NIGHT = 0.065f; // a run at night (on the headlights): 6.5 % a gate
static const float SIM_BOOST_MAX_NIGHT = 0.65f;   // ... and up to 65 %
extern const char* const RD_DEPT_NAMES[RD_DEPTS];   // Engine, Aero, Weight, Pit crew, Reliability
extern const char* const RD_DEPT_WHAT[RD_DEPTS];    // what a level gives, one short line
extern const char* const RD_FAC_NAMES[FAC_COUNT];   // Design office, Machine shop, Test bench

// one department's work: at most one project at a time
struct RdProj {
    int active = -1;     // the level being worked on (-1: nothing)
    int left = 0;        // races until it is finished
    int research = 0;    // 1: this run is the research (no gain, but the build is cheaper)
    int resLevel = -1;   // the level whose research is done
};
static const int LIVERY_STYLES = 6;
static const int LIVERY_COLOURS_N = 16;

extern const char* TEAM_NAMES[];        // full team name
extern const char* TEAM_SHORT[];        // the make shown on the car lists
extern const int TEAM_NAME_COUNT;
extern const char* SPONSOR_NAMES[];
extern const int SPONSOR_NAME_COUNT;
extern const u32 LIVERY_COLOURS[LIVERY_COLOURS_N];
extern const char* LIVERY_COLOUR_NAMES[LIVERY_COLOURS_N];
extern const char* LIVERY_STYLE_NAMES[LIVERY_STYLES];
extern const char* UPGRADE_NAMES[UP_COUNT];

// money is kept in thousands of dollars ($k)
struct Sponsor { int name = -1; int perRace = 0; int bonus = 0; int goal = 0; bool title = false; };   // bonus if we finish <= goal in class
struct Hire { Driver d; int salary = 0; bool free = true; };                                        // salary per race

// in debt: a race of grace to get the money back, then unpaid team-mates and sponsors may walk out,
// and a third race in a row that ends in the red (or debt past the floor) folds the team
static const int CAREER_VERSION = 4;      // 2: the debt fields; 3: the rival and the team history; 4: R&D (older saves load as a prefix)
static const int DEBT_RACES_MAX = 3;
static const float DEBT_LEAVE_P = 0.35f;  // each unpaid team-mate, per race in debt after the first
struct CareerDebt {
    int races = 0;              // races in a row that ended in debt
    int warned = 0;             // the rules have been explained for this spell of debt
    int bankrupt = 0;           // the team folded (the save ends when the player confirms)
    int why = 0;                // 1: three races in debt, 2: past the floor
    int lost = 0;               // the last race: 1/2 team-mate in seat 1/2 left, 4/8 title/partner sponsor pulled out
    Driver gone[2];             // who left (seats 1, 2)
    int goneSponsor[2] = {-1, -1};
};

// one season of the team's history (cur: the season being run; done once it went into hist)
struct SeasonStat {
    int season = 0, cls = 0, classPos = 0, races = 0, wins = 0, poles = 0, podiums = 0, dnfs = 0;
    int moneyStart = 0, moneyEnd = 0, hired = 0, signedUp = 0;
    int rivalCar = -1, rivalNum = 0, rivalAhead = 0, rivalBehind = 0, rivalPos = 0, rivalResult = 0, rivalBonus = 0;
    int done = 0;
};
// lifetime totals (seasons that went into the history)
struct CareerLife {
    int seasons = 0, races = 0, wins = 0, poles = 0, podiums = 0, dnfs = 0, titles = 0, hired = 0, signedUp = 0;
    int rivalsBeaten = 0, rivalsLost = 0, bestPos = 0;
};
static const int CAREER_HIST = 12;       // seasons kept in the history (older ones still count in the totals)
static const float RIVAL_SKILL = 1.012f; // the rival's drivers are a little sharper than the rest
extern int g_careerRival;                // the rival's race number for the next career race (Race::start reads it)
extern int g_careerRel;                  // the career car's reliability levels (Race::mech reads it; 0 outside a career)

struct Career {
    int magic = 0x52414343;     // 'CCAR'
    int version = CAREER_VERSION;
    bool active = false;
    int name = 0, cls = CLASS_GT3, number = 0;
    int money = 0, season = 1, reputation = 0;
    int style = 0, colA = 0, colB = 1, colC = 2;     // livery
    int up[UP_COUNT] = {};
    Hire crew[2];               // your two team-mates (you are the third driver)
    Hire market[6];             // drivers looking for a seat
    Sponsor sponsor[2];         // [0] title sponsor, [1] partner
    Sponsor offers[3];
    int skipCar = -1, skipNum = 0;     // the entry our car replaced
    int difficulty = 1, raceMin = 20;      // raceMin: laps (> 0), -minutes for a 6 h round, -RACE_FULL the real length
    Champ champ;
    // the last race, for the report on the team screen
    int lastPos = 0, inPrize = 0, inSponsor = 0, inBonus = 0, outRunning = 0, outSalaries = 0, outRepairs = 0;
    bool lastValid = false;
    int seasonEndBonus = 0;
    CareerDebt debt;            // (version 2; older saves stop just before it)
    // version 3: the season's rival and the team's history (keep them last: older saves stop before them)
    SeasonStat cur;
    SeasonStat hist[CAREER_HIST]; int histN = 0;
    CareerLife life;
    // version 4: the R&D department (keep these last: older saves stop just before them)
    RdProj rd[RD_DEPTS];
    int fac[FAC_COUNT] = {};
    int relLevel = 0;                  // reliability levels (fewer mechanical failures)
    int ruleDept = -1;                 // this season's regulation change
    int rdDone = -1, rdDoneLv = 0;     // the level finished at the last race (the team screen's note)
    int testUsed[RDT_COUNT] = {};      // the R&D HQ's test rigs used since the last race

    void begin(int name, int cls, int difficulty, int raceMin);
    void apply() const;                      // our car's name, number, colour and upgrades into CARS
    RaceSettings roundSettings() const;
    void afterRace(const Race& r, const std::vector<int>& qualiOrder);
    void newSeason();
    void newOffers();
    void newMarket();
    // ---- R&D
    int rdLevel(int d) const;                // d: an RD_* id (up[] for the four car departments, relLevel for reliability)
    int rdBaseCost(int d) const;             // the level's price before any discount
    int rdCost(int d) const;                 // the build, after research, the facilities and the rules
    int rdResCost(int d) const;              // the research run
    int rdRaces(int d) const;                // how long the build takes, in races
    bool rdStart(int d, bool research);      // start it (false: busy, top level, already researched, no money)
    void rdAdvance();                        // a race has gone by: projects come on
    void rdFinish(int d);                    // the project in `d` is done: its level into the car
    // a project is never lost at the end of a season: it carries on. 0: done this season; else the round of
    // next season it is done after (races: a project of that many races started now, -1: the one in `d`)
    int rdCarryRound(int d, int races = -1) const;
    int rdTestDept(int st) const;            // the department a test station's test helps (-1: nothing in the works)
    bool canTest(int st) const;              // that project is running, and the station is unused since the last race
    bool runTest(int st, float boost = 0);   // a test day: that project a race forward, then (the simulator's
                                             // quali run) `boost` (0..0.5) of the races it still has cut off
    int facCost(int f) const;
    bool buyFacility(int f);
    void newRules();                         // this season's regulation change
    bool hire(int marketIdx, int seat);
    bool sign(int offerIdx);
    int runningCost(int round) const;        // entry, crew, tyres and fuel for one round
    int salaries() const;
    int classPos() const;                    // our place in the class standings
    int carIndex() const { return careerCarIndex(cls); }
    bool broke() const { return debt.bankrupt != 0; }
    int debtFloor() const { return cls == ERA_HYPER ? -8000 : -3000; }     // twice the starting budget
    int racesLeftInDebt() const { return money < 0 ? DEBT_RACES_MAX - debt.races : DEBT_RACES_MAX; }
    void debtAfterRace();                    // the consequences of ending a race in the red
    void pickRival(int lastPos = 0, const int* lastOrder = nullptr, int lastN = 0);   // this season's rival
    void startSeasonStats();                 // cur: a fresh season (money, rival)
    void endSeasonStats(int cp);             // the season into the history and the totals
    CareerLife lifetime() const;             // the totals with the season being run
    int rivalClassPos() const;               // the rival's place in the class standings (0: none)
    const char* rivalName() const;           // its make (the team on the car lists)
    bool save(const char* path) const;
    bool load(const char* path);
    bool loadFile(const char* path);          // (one file: load() tries the backup after it)
};

extern float g_debtLeaveP, g_debtPullScale;    // the walk-out odds (tests force them)

// a driver's rating 60..99 from their pace, for the menus
int driverRating(const Driver& d);
