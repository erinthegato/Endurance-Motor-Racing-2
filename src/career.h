// Career mode: you run your own endurance team. Your car (a fictional make, CARS[careerCarIndex(cls)])
// takes the place of one entry on the grid. Between races you manage the budget, sign sponsors, hire
// the two team-mates who share the car with you, buy upgrades and paint the livery. Each season is the
// 8-round championship; the career is saved to career.sav after every change.
#pragma once
#include "champ.h"

enum Upgrade { UP_ENGINE = 0, UP_AERO, UP_WEIGHT, UP_PIT, UP_COUNT };
static const int UP_MAX = 5;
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
static const int CAREER_VERSION = 3;      // 2: the debt fields; 3: the rival and the team history (older saves load as a prefix)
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

    void begin(int name, int cls, int difficulty, int raceMin);
    void apply() const;                      // our car's name, number, colour and upgrades into CARS
    RaceSettings roundSettings() const;
    void afterRace(const Race& r, const std::vector<int>& qualiOrder);
    void newSeason();
    void newOffers();
    void newMarket();
    int upgradeCost(int k) const;
    bool buyUpgrade(int k);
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
};

extern float g_debtLeaveP, g_debtPullScale;    // the walk-out odds (tests force them)

// a driver's rating 60..99 from their pace, for the menus
int driverRating(const Driver& d);
