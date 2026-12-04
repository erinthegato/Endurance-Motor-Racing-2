// Screens and flow: title -> track -> car -> race settings -> race -> results -> podium,
// plus the championship hub, the team screen at pit stops, save slots and the highlights reel.
#pragma once
#include <string>
#include "trophies.h"
#include "render.h"
#include "nav.h"
#include "sound.h"
#include "champ.h"
#include "career.h"
#include "settings.h"
#include "walk.h"
#include "setupeng.h"

struct Panel;

// title menu: item ids (0 quick race .. 5 credits, 6 time trial) in the order they are shown
enum { CR_HELP = 100, CR_PADSTEER, CR_TILT, CR_TILTDIR, CR_RESET, CR_BACK };   // Controls page rows (0..ACT_COUNT-1: buttons)
// settings categories
enum { OC_SOUND = 0, OC_DISPLAY, OC_CAMERA, OC_CONTROLS, OC_REALISM, OC_RESET, OC_BACK, OPT_CATS };
static const char* const OPT_CAT_NAME[OPT_CATS] = {"Sound", "Display and performance", "Camera and cockpit", "Controls", "Car realism", "Reset to defaults", "Back"};
//   // Controls page rows (0..ACT_COUNT-1: buttons)
// the main menu (after the era is picked at headquarters): ids 8 showroom, 9 back to headquarters
static const int TITLE_N = 13;
static const int TITLE_ORDER[TITLE_N] = {0, 6, 12, 1, 2, 8, 3, 7, 10, 11, 4, 5, 9};   // 7: trophies, 10: records, 11: photos, 12: pit practice
// pause menu: item ids in the order shown (7 replay, 8 photo mode)
static const int PAUSE_N = 10;
static const int PAUSE_ORDER[PAUSE_N] = {0, 1, 2, 9, 7, 8, 3, 4, 5, 6};   // 9: customise HUD
const char* eraSave(const char* kind, int era);   // "career_2016.sav": one save per era

enum Screen { SCR_TITLE, SCR_TRACK, SCR_CAR, SCR_SETTINGS, SCR_HELP, SCR_RACE, SCR_PAUSE, SCR_RESULTS,
              SCR_TEAM, SCR_PODIUM, SCR_CHAMP, SCR_LOAD, SCR_REEL, SCR_OPTIONS, SCR_CONTROLS, SCR_GARAGE, SCR_INTRO,
              SCR_CAREER, SCR_CAREER_NEW, SCR_LIVERY, SCR_TROPHIES, SCR_REPLAY, SCR_PHOTO, SCR_REALISM,
              SCR_HQ, SCR_SHOWROOM,
              SCR_WALK,       // [walk] on foot in the garage and the pits (walk.cpp)
              SCR_LOADING,    // the loading slideshow while a session is built over several frames (loading.cpp)
              SCR_RECORDS,    // lap records and leaderboards (records.cpp)
              SCR_MUSIC,      // Settings > Sound > Music: each song on or off
              SCR_INTERVIEW,  // career: the reporter after the race (interview.cpp)
              SCR_RND,        // [walk] the R&D headquarters on foot: the tunnel, the simulator, the shop, the bench (walk.cpp)
              SCR_UNUSED,     // (was the garage level under the lobby: gone; kept so the later screens keep their numbers)
              SCR_PHOTOS,     // the photo album: photo mode's saved pictures, one at a time (main menu > PHOTOS)
              SCR_SIMRES };   // the R&D simulator's quali run: the gates, the lap, what it did for research (walk.cpp)
// the settings screens: the categories, Controls, Car realism and the Music picker (one family, one check)
inline bool isOptionsScreen(Screen s) { return s == SCR_OPTIONS || s == SCR_CONTROLS || s == SCR_REALISM || s == SCR_MUSIC; }

struct Game {
    Screen screen = SCR_TITLE;
    Renderer R;
    Race race;
    RaceSettings set;
    Champ champ;
    bool champMode = false;
    // career mode
    Career career;
    bool careerMode = false;
    bool ttMode = false;          // time trial (its own mode on the title menu)
    bool sessionClamp = true;     // practice / qualifying / time trial kept to 30..60 min (tests switch it off for short sessions)
    setupeng::Ui engUi;           // the setup engineer in the garage (practice / qualifying): her conversation
    float weekendRubber = 0.1f;   // the track rubber carried from practice to qualifying to the race
    void ghostPath(char* out, int n) const;
    int careerPage = 0;           // team screen page: 0 main, 1 sponsors, 2 drivers, 3 R&D, 4 facilities, 5 standings, 6 history, 7 delete, 8 the season review
    int reviewTab = 0;
    int rivalShownT = 0, rivalPanelT = 0;   // (tests) the rival was on the pit wall timing screen / the TV team panel          // (tests) the pit wall timing screen had the career rival on it last frame            // (page 8) 0 the season: standings and the rival, 1 R&D
    // the R&D season review (page 8): each department's level when the season began, kept beside the career
    // save in rdseason_<class>.txt (not in the save: its layout must not change)
    void rdSeasonMark();                            // now: the season starts (a new career, a new season)
    bool rdSeasonStart(int lv[RD_DEPTS]) const;     // the levels it began with (false: not known, an older career)
    int careerDelStep = 0;        // deleting the career: 1 the first question, 2 "are you sure"
    int recTrack = 0, recSes = 0, recCls = 0; Screen recFrom = SCR_TITLE;   // the records screen: what it shows, where O goes
    void checkLapRecord();        // records: the player's new best laps into the table
    float recSeen = 0;            // the player's best lap already looked at this session
    void checkRival(float dt);    // career: the engineer's word on the season's rival
    int rivalLastDiff = 999; float rivalMsgT = 0; bool rivalOutSaid = false;
    static const int CAREER_ROWS = 9;   // the team screen's menu: next race .. save and quit
    int newName = 0, newCls = ERA_HYPER, newDiff = 1, newMin = 5;   // newCls: the class; newMin: laps per race (> 0), or -minutes for a 6 h round, -RACE_FULL the real length
    void careerLivery();          // push the career car's livery to the renderer
    // performance: with "Show FPS" on (or in the benchmark) a line every 2 s goes to perf.log
    // benchmark: if bench.txt is in the game folder, the game plays a fixed set of scenes and quits
    bool bench = false, benchDone = false; int benchStep = -1; float benchT = 0;
    // the debug log's own window (Settings > Debug log: a line every 10 s)
    double dlUpd = 0, dlDraw = 0; float dlT = 0, dlWorst = 0; int dlN = 0; int dlScreen = -1;
    void debugLogFrame(float dt, double updMs, double drawMs);
    double perfUpd = 0, perfDraw = 0, perfGpu = 0, perfWait = 0; float perfWorst = 0, perfT = 0; int perfN = 0, memPeak = 0, scenePeak = 0;   // (scenePeak: the benchmark scene's own high-water mark)
    int menuCarShown = -1;              // the one car the menu garage holds (-1 none)
    int menuCarWant = -1; float menuWantT = 0;   // the car asked for (loading over a few frames), since when
    void menuNeighbours(int car, int& above, int& below) const;   // (car select, showroom) the teams either side; -1 elsewhere
    void perfFrame(float dt, double updMs, double drawMs);
    // automatic quality: in a race, if the frame rate stays low the detail steps down (effects, scenery,
    // then draw distance); when there is plenty of spare time again it steps back up, slowly
    int autoLevel = 0;            // 0 = the player's settings ... 4 = everything lowered
    bool autoAllowed = true;      // off in the PC tests (fixed time steps)
    float aqT = 0, aqBusy = 0, aqCalm = 0; int aqFrames = 0, aqBusyRuns = 0;   // aqBusyRuns: 2.5 s windows in a row with the work near the frame budget
    void autoQualityStep(float dt);
    void benchUpdate(float dt);
    bool raceLoaded = false;
    int cam = CAM_CHASE;
    // replay: every car's place 10 times a second for the last minute (a ring of REP_N frames)
    struct RepCar { float s, d, yaw, lift, steer, spin, v; bool nose, wing; float hOff, pitch, roll; };
    static const int REP_N = 600;
    std::vector<RepCar> rep; int repCars = 0, repHead = 0, repCount = 0; float repNext = 0;
    float repT = 0; bool repPlay = true; int repCam = 0, repFocus = 0, repLivePlayer = 0;
    float repCutT = 0, repTagT = 0; int repShot = 0;   // Director camera: time to the next cut, lower-third timer, current shot
    std::vector<Car> repLive;                 // the race as it was when the replay started (put back after)
    // photo mode: the race stands still, a free camera circles a car
    float phYaw = 2.4f, phPitch = 0.25f, phDist = 7, phFov = 50; bool phHelp = true; Screen phFrom = SCR_PAUSE;
    // photo mode's pictures: phShot says the next frame is a photograph (the game reads the screen back
    // after that frame, left clean, and only then works out its name -- a few milliseconds); phFlash is the
    // white shutter that fades over the pictures after it; phSaved / phSavedT are the "saved as" line
    bool phShot = false, phFlash = false;
    float phFlashT = 0;
    char phSaved[64] = ""; float phSavedT = 0;
    // the camera the replay / photo mode wants (drawRaceView uses it on those screens)
    Camera viewCam; int viewMode = CAM_CHASE;
    void replayRecord();
    void replayStart();
    void replayApply();       // put the cars where they were at repT
    void replayEnd();
    void updateReplay(float dt, const Pad& p);
    void updatePhoto(float dt, const Pad& p);
    void drawReplayHud();
    void drawPhotoHud();
    bool photoSave();             // photo mode: "photo_001.png" and after, in the game's folder (false: full disk)
    int photoCount();             // the pictures already in the folder, to number the next one
    // the photo album (SCR_PHOTOS): the saved pictures' numbers, the one shown, and it as a texture
    // (8-bit palette, as every texture here: 6 x 7 x 6 colours with a fine dither)
    std::vector<int> pvList; int pvIdx = 0, pvShown = -1; Screen pvFrom = SCR_TITLE;
    std::vector<u8> pvPix; u32 pvPal[256] = {}; Texture pvTex; bool pvOk = false; int pvW = 0, pvH = 0;
    // the R&D simulator's quali run (walk.cpp): a timed lap of the next round's circuit, alone, with gates
    // across the racing line; each gate driven through makes the longest project 5 % quicker (50 % at most)
    bool simRun = false;                 // a run is on (a time trial underneath: ttMode)
    bool simBack = false;                // the hall is laid out again with you at the simulator
    RaceSettings simSavedSet; bool simSavedCareer = false;
    float simT0 = 0;                     // the car's total distance where the timed lap starts
    int simHit = 0, simDept = -1, simLevel = 0, simLeftBefore = 0, simLeftAfter = 0;
    float simLap = 0, simBoost = 0; bool simLapBad = false, simDone = false, simFinished = false;
    int simTrack = 0; float simPrevBest = 0; bool simNewBest = false;   // the best simulator lap at this circuit (simbest.txt)
    bool simWet = false;                 // the run is in the rain: more a gate, a higher cap (career.h)
    bool simNight = false;               // ... or at night, on the headlights (between the dry and the rain)
    int simMode() const { return simWet ? 1 : (simNight ? 2 : 0); }   // (0 dry, 1 rain, 2 night: its own best)
    bool simAsk = false;                 // at the simulator: X dry, SQUARE rain, O not now
    float simGateBoost() const { return simWet ? SIM_GATE_BOOST_WET : (simNight ? SIM_GATE_BOOST_NIGHT : SIM_GATE_BOOST); }
    float simBoostMax() const { return simWet ? SIM_BOOST_MAX_WET : (simNight ? SIM_BOOST_MAX_NIGHT : SIM_BOOST_MAX); }
    float simBestAt(int track, int* gates = nullptr, int mode = 0);   // (mode: 0 dry, 1 rain, 2 night -- each its own best)
    void simKeepBest(int track, float lap, int gates, int mode = 0);
    static const int SIM_GATES = 12;
    void startSimRun(int mode = 0);         // 0 dry, 1 rain, 2 night
    void simBegin();                     // loaded: onto the timed lap, the gates put out
    void simUpdate();                    // every frame on the run: the gates passed or missed, the lap's end
    void simEnd(bool done);              // done: the lap was driven (the result goes to R&D); else called off
    void drawSimHud();
    void drawSimResult();
    // pit stop practice (game.cpp, main menu > PIT PRACTICE): the car in its box on the circuit of the last
    // race set up, alone; a stop (a splash of fuel, the jack, four wheels, the drop) with the manual stop's
    // button prompts, timed; again and again, the best kept in pitbest.txt
    bool pitPractice = false, ppShowing = false;
    RaceSettings ppSaved;
    int ppCount = 0, ppPerfect = 0, ppGood = 0, ppMiss = 0;
    float ppLast = 0, ppBest = 0, ppAllBest = 0; bool ppNewBest = false;
    void startPitPractice();
    void ppSetup();                       // loaded: no countdown, the car into its box
    void ppNext();                        // the next stop
    void ppUpdate(const Pad& p);          // a stop done: the card; X again, O out
    void ppQuit();
    void drawPitPractice();
    static const int PHOTO_CAP = 200;     // pictures the album holds (photo mode says so when it is full)
    bool pvAskDelete = false;
    std::vector<int> photoNumbers();
    void photosDelete();
    void photosOpen(Screen from);
    bool photosShow(int idx);
    void updatePhotos(const Pad& p, int dx, bool back);
    void drawPhotos();
    int sel = 0;                  // highlighted row on the current screen
    int era = ERA_HYPER;          // the class being picked on the circuit / team screens
    float t = 0;                  // time on this screen
    float idle = 0;               // time without a button press (title -> highlights reel)
    float thrBtn = 0, brkBtn = 0;   // the throttle / brake buttons: squeezed on over a moment, not on/off
    int padDir = 0; float padHeld = 0; bool padLast = false;
    float padSlowBoost() const;    // Smooth d-pad steering: how much quicker it winds on in slow corners   // the d-pad steering: which way, held how long
    float steer = 0;
    Pad prev;
    nav::Repeat navRep;                  // menu steps from the d-pad or the left stick (nav.h)
    int navDx = 0, navDy = 0;            // this frame's steps (-1 / 0 / +1), for every screen
    float tiltBase = 0; bool tiltCal = false;          // PS Vita tilt steering: the console's angle when driving began
    int tapRow(const Pad& p, float x0, float x1, float y0, float step, int n) const;   // a new tap on a list row, or -1
    bool tapIn(const Pad& p, float x0, float y0, float x1, float y1) const {
        return p.touches > 0 && prev.touches == 0 && p.tx[0] >= x0 && p.tx[0] < x1 && p.ty[0] >= y0 && p.ty[0] < y1;
    }
    bool aiDrivesPlayer = false;  // used by the PC test build
    double trafficStuck = 0;      // tests
    bool wallView = true;         // (old) managing: the pit wall or the TV pictures -- now mgrCam
    // team manager (EMR's manager mode): the race settings' role, the camera (0 the pit wall stand at our
    // box, 1 TV, 2 the dashcam), which of our two cars is selected (L / R) and the order row (up / down)
    bool mgrMode = false;
    int mgrCam = 0, mgrSel = 0, mgrRow = 0;
    // the pit wall's screens: the d-pad's left / right moves the focus (0 timing, 1 and 2 our cars), L / R
    // switch the focused screen's tab (timing: TIMING / MAP; a car: ORDERS / DRIVERS)
    int mgrFocus = 1, mgrTab[3] = {0, 0, 0};
    void updateManager(const Pad& p);
    // Customise HUD (pause menu; hud.cpp): the race view with the HUD's frames over it, a toolbar. A finger
    // drags an element, two pinch it; the toolbar (or the buttons) picks, shows / hides, sizes, resets
    bool hudEdit = false; int hudSel = HUD_POSITION;
    int hudDrag = -1;                    // the element a finger is dragging (-1 none, -2 the finger is used up)
    float hudGrabX = 0, hudGrabY = 0; int hudGrabDx = 0, hudGrabDy = 0;
    bool hudPinch = false; float hudPinchD0 = 1, hudPinchCx = 0, hudPinchCy = 0; int hudPinchPct0 = 100;
    float hudMoveAcc[2] = {0, 0};
    // career: the reporter after the race (interview.cpp)
    struct Interview {
        int outcome = 0, pos = 0; bool rain = false, longRace = false; char track[48] = "";
        int q[3] = {0, 0, 0}, step = 0, phase = 0, row = 0, pick[2] = {1, 1}, react = 0, rep = 0, tones[3] = {0, 0, 0};
        bool asked2 = false; float t = 0; char said[160] = "";
    } iv;
    void interviewBegin();
    void updateInterview(float dt, const Pad& p, int dx, int dy, bool ok);
    void drawInterview();
    bool hudFromMenu = false;            // opened from Settings > Camera & HUD (no race: a preview backdrop)
    void hudSnap(int id);                // on the 8-unit grid (cfg.hudGrid)
    void hudEditBegin();
    void updateHudEdit(float dt, const Pad& p);
    void drawHudEdit();
    float hudBarY() const;               // the toolbar's top (it keeps clear of the selected element)
    void hudClamp(int id);               // keep an element on the screen
    void drawDashOverlay(int idx);
    float accum = 0;
    int saveSlot = 0;
    char note[64] = "";           // short confirmation shown on the team / load screens
    float noteT = 0;
    bool resetAsk = false;        // Settings > Reset to defaults: "are you sure?" up
    bool hudSlotsOpen = false; int hudSlotSel = 1;   // Customise HUD > LAYOUTS: the picker (0 Default, 1.. the named ones)
    char captionText[96] = ""; float captionT = 0;   // Settings > Sound > Captions: the voice line being said (caption())
    void caption(const char* words);
    void principal(const char* clip);   // the team principal's own lines (hq_welcome...), with their captions
    void drawCaption();
    char restoreMsg[64] = "";     // a save that would not load came back from its backup (savebak.h): said on any screen
    float restoreT = 0;
    // settings menu
    Screen optionsFrom = SCR_TITLE;   // where the settings were opened from (title, pause, headquarters)
    int rebinding = -1; bool rebindArmed = false;
    float fps = 60, lastDt = 1.0f / 60;
    // in-car menus: race settings on the tablet, car setup on the diagnostics computer to the right
    bool setupPage = false; float look = 0; int setupSel = 0;
    // the setup computer's rows (the first five are sealed in parc ferme)
    enum SetupRow { SR_WING = 0, SR_SPRINGS, SR_RIDE, SR_DIFF, SR_GEARING, SR_BRAKEF, SR_BRAKER, SR_PRESS, SR_MAP, SR_TYRE, SR_FUEL,
                    SR_DRIVE, SR_FLYING, SR_TIME, SR_SKIP, SR_ASK, SR_ROWS };
    bool timingOverall = false;      // garage TIMING tab: the whole field in one order (Square) instead of by class
    int setupTab = 0;                // the diagnostics computer at the track: 0 SETUP, 1 WEATHER, 2 TIMING (L / R)
    float podiumScr[3][2] = {{240, 120}, {150, 140}, {330, 150}};   // the winners' heads on screen (champagne)
    // garage camera
    V3 menuEye, menuTarget; float menuFov = 46; bool menuCamInit = false;
    // highlights reel
    int reelFocus = 0; float reelSwitch = 0; int reelCount = 0;
    // podium
    struct Bit { float x, y, vx, vy, life; u32 col; int kind; };
    std::vector<Bit> bits;
    // previews for the track menu (loaded lazily)
    Track preview; int previewIdx = -1;

    bool init();
    void shutdown();
    void frame(float dt, const Pad& pad);
    void step(float dt, const Pad& pad) { update(dt, pad); prev = pad; }   // update without drawing
    double lastUpdMs = 0, lastDrawMs = 0;        // the last frame's CPU time: update, draw (the perf test)
    void startRace();
    void startSession(Session ses);
    // loading a session (loading.cpp): in steps over several frames behind a slideshow (asyncLoad), or all
    // at once (the tests); the same code either way
    bool asyncLoad = true;
    struct LoadState {
        bool active = false; int step = 0; Session ses = SES_PRACTICE; double t0 = 0; float prog = 0, shown = 0;
        RaceSettings s; std::vector<int> grid, cars; int carNext = 0; int slide = 0; float slideT = 0;
    } ld;
    Session sessionPrep(Session ses, RaceSettings& s, std::vector<int>& grid);
    void sessionFinish(Session ses);
    void afterLoadBegin();
    void afterLoadEnd();
    void loadStep();
    void drawLoading();
    void startReel();
    bool loadSlot(int slot);
    std::vector<int> qualiGrid;   // car numbers in qualifying order
    bool hpNext = false;          // the next qualifying session is the Hyperpole shootout
    std::vector<int> hpField; std::vector<float> hpBest;   // its cars and their qualifying laps
    // the intro (intro.cpp): music position, the beat grid, the shot and era block on screen
    float introPos = 0, introBeat0 = 9.887f, introPeriod = 0.48234f, introLength = 70.0f;
    int introScript = 0; float introLastPos = 0;
    int introShot = -1, introBlock = -1, introPendingBlock = -1, introCardFrames = 0;
    float introShotT0 = 0, introCamS = 0; int introFocus = 0, introFocus2 = 1; bool introCrashDone = false;
    // EMR HD: the boot intro is the prerendered CODE 4 Studios card and the engine card (DATA/intro/*.tex,
    // tools/gen_intro_cards.py) faded in and out to the sting (DATA/music/sting.emu, made with ElevenLabs)
    bool logoIntro = false;
    TexFile logoCard[2];
    void introBegin(int script = 0);     // 0: the boot intro, 1: the attract movie (title screen left alone)
    void introEnd();
    void introUpdate(float dt, bool skip);
    void introLoadBlock(int block);
    void introPlace(Car& c, float s, float d, float v);
    void introStage(int shot);
    void introDirect(int shot, float st);
    Camera introCamera(float st);
    float introBarTime(int bar) const;

    int controlRows(int* ids) const;
    int optCat = -1;                     // settings: the open category (-1: the list of categories)
    int optRows(int* ids) const;         // the rows of the open category (ids as in screenOptions)
    bool mechPage = false;               // Car realism: the mechanical problems page
    void screenRealism(Panel& P);
    void updateRealism(int dx, int dy, bool ok, bool back);     // the rows the Controls page shows (CR_* ids), in order
    void chooseEra(int e);
    void hqVoice();                      // the team principal at headquarters (DATA/sfx/hq_*.raw)
    std::string hqTheme;                 // the headquarters theme playing ("" none)
    int hqSel = 0; bool hqChosen = false;   // (headquarters: the era looked at, picked yet)
    bool hqSpoke = false;                // headquarters: the principal's welcome said this visit
    int hqVoiceClass = -1;               // ...and the class he last spoke of
    int hubArrive = 0;                   // the garage: 0 where you always started, 1 in at the corridor door
    void enterGarage(int e);             // the corridor's end: into that class's garage (walk.cpp)
    // [walk] on foot (walk.cpp): the main menu garage, the headquarters and the pits are walked round
    Walker walker;
    bool walkMenus = true;       // the main menu and headquarters on foot (the PC tests turn it off for the old flow)
    bool walkList = false;       // the main menu's list shown at its monitor (the old menu), O back to walking
    bool walkGarage = false;     // the pit walk started from the practice / qualifying garage (not a race stop)
    // the garage's desks: the one being used (a WST_* id, -1 walking), the camera's blend to its monitor
    int walkDoor = 0; float walkDoorT = 0;   // [walk] getting in (1) / out (2) of the car in the garage, its clock
    int walkFocus = -1; float walkFocusK = 0; int sessionTab = 1;   // sessionTab: the session desk's WEATHER (1) / TIMING (2)
    // the pit plans (walk.cpp): up to four, made at the engineer's place during practice / qualifying and
    // called in the race from the PIT RADIO (below); the engineer reads the plan out and the stop runs it
    // with no team screen
    static const int PLANS = 4;
    PitPlan pitPlans[PLANS]; bool pitPlanSet[PLANS] = {}; int pitPlansEra = -1;
    int pitPlanSel = -1;         // the plan called in this race (-1 none: the team screen at the stop)
    bool pitPlanArm = false;     // called behind the pace car: the box call goes in at the green
    int planEdit = 0, planRow = 0; bool planDone = false;   // the plan editor: which plan, which row, finished
    void mgrRadio(const Car& c, int row);          // (manager mode) an order read out on the radio and written
    std::vector<std::string> radioQ;               // engineer clips waiting their turn ("16_plan_1" ...)
    void pitPlansLoad(int e);
    void pitPlansSave() const;
    void callPitPlan(int c);                       // the radio's "Plan n": armed, read back, box this lap
    void cancelPitPlan();                          // the radio's "Cancel plan"
    void pitPlanApply();                           // at the box: the chosen plan, the car released
    void radioTick();
    // The PIT RADIO (game.cpp): one menu for calling a pit plan and asking the engineer, while driving.
    //   Vita: TAP the rear touch pad to open it (a resting hand never does: a tap is a quick touch that
    //   hardly moves, with no second finger landing with it), SWIPE up / down on the rear pad to pick, TAP
    //   again to choose; O closes it, and it closes by itself after 6 s untouched. The sticks / d-pad
    //   keep driving.
    //   RIGHT STICK (Vita / pad): push LEFT to open it (open: LEFT closes it), UP / DOWN to pick a row,
    //   RIGHT to choose. One step per push: past half travel it fires, and it fires again only once the
    //   stick is back near the centre (drift never fires anything); up / down held repeats.
    //   Buttons: hold the pit button (SELECT; the PC's Tab or a controller's Back, as before) a moment,
    //   up / down while holding, let go to choose. A quick press of it is still "box this lap".
    // The rows: Plan 1-4 and Cancel plan (the race only), then Gaps, Fuel, Weather, Tyres, Plan status.
    // He answers in words on the screen and in his voice where he has the clip (missing: just the words)
    enum AskItem { ASK_GAPS = 0, ASK_FUEL, ASK_WEATHER, ASK_TYRES, ASK_PLAN, ASK_COUNT };
    enum RadioRow { PR_PLAN1 = 0, PR_PLAN2, PR_PLAN3, PR_PLAN4, PR_CANCEL, PR_GAPS, PR_FUEL, PR_WEATHER, PR_TYRES, PR_STATUS, PR_COUNT };
    bool radioOpen = false, radioByButton = false;  // open; opened by holding the pit button (up / down pick)
    int radioSel = 0;                               // the highlighted row (a RadioRow)
    float radioIdle = 0;                            // seconds since the menu was last touched (closes at 6)
    float askHold = 0; bool askPitHeld = false;     // the pit button: held how long, held last frame
    // the rear pad's fingers being followed (by id): when each landed and where, how far it has slid
    struct BackFinger { int id = -1; float t0 = 0, x0 = 0, y0 = 0, x = 0, y = 0, stepY = 0; bool forMenu = false, crowded = false; };
    BackFinger backF[4]; int backFN = 0; float backClock = 0;
    static constexpr float TAP_TIME = 0.25f;        // a tap: down and up within this (longer: resting, ignored)
    static constexpr float TAP_MOVE = 0.05f;        // ...moving less than this (of the pad's width / height)
    static constexpr float SWIPE_STEP = 0.15f;      // one row per this much finger travel up / down the pad
    static constexpr float RADIO_IDLE = 6.0f;
    int pitRadioRows(int* rows) const;              // the rows shown now, in order; returns how many
    void pitRadioOpen(bool byButton);
    void pitRadioMove(int d);                       // -1 up, +1 down (among the rows shown)
    void pitRadioPick();                            // the highlighted row: call the plan / ask; closes
    void pitRadioTouch(const Pad& p, float dt, bool allowed);   // the rear pad
    void pitRadioStick(const Pad& p, float dt, bool allowed);   // the right stick
    bool rsArmed = true; int rsDir = 0; float rsRepeat = 0;     // the right stick: back at centre, its held push, repeat clock
    static constexpr float RS_FIRE = 0.5f, RS_REARM = 0.15f;    // fires past this much travel, re-arms inside this
    static constexpr float RS_DELAY = 0.40f, RS_RATE = 0.13f;   // up / down held: first repeat, then every
    void askAnswer(int item, char* text, int n, std::vector<std::string>& clips) const;
    void askEngineer(int item);
    void drawPitRadio();
    void walkPitBegin(bool climbOut);    // [walk] on foot in our garage (public for the tests)
    int walkSightBlocked() const;        // (tests) sight lines to our garage's monitors through furniture
    void leaveRace();                    // back to the menus: the race and its cars go (public for the tests)
#if PLATFORM_VITA
    bool introLite = true;               // the attract movie: six cars, reduced detail (the tests can turn it on)
#else
    bool introLite = false;
#endif
    int introWarmBlock = -1;             // the attract movie's circuit whose textures are already on the GPU
    // a circuit loading behind a title card, a slice a frame (introLoadStart / introLoadStep)
    int introLoading = -1, introLoadPhase = 0, introCarNext = 0; std::vector<int> introCars;
    bool careerFromRnd = false;    // [walk] the R&D page was opened from the office desk (O goes back on foot; the tests read it)
    char hqClip[24] = "";          // [walk] (tests) the last headquarters voice clip asked for
    // [walk] the headquarters computer: its settings screen is open (X opens the real Settings)
    bool hqMenu = false; int hqMenuSel = 0;   // (the team computer: 0..ERA_COUNT-1 a class, ERA_COUNT Settings)
#ifdef PLATFORM_DESKTOP
    static constexpr double INTRO_SLICE_MS = 8;
#else
    static constexpr double INTRO_SLICE_MS = 12;    // (the Vita: a 60 fps card frame keeps a few ms of its own)
#endif
    void introLoadStart(int b);
    bool introLoadStep(double maxMs);
    int framesRescued = 0;        // frames a draw path left open and Game::frame ended for it (the tests want none)
private:
    void update(float dt, const Pad& pad);
    void updateRace(float dt, const Pad& p);
    void updateHaptics(float dt);   // the controller's vibration while driving (haptics.cpp... game.cpp)
    int hapGear = 0; float hapShift = 0, hapShiftK = 0, hapKnock = 0, hapPhase = 0;
    void afterLoad();
    void finishRace();
    void draw();
    void drawRaceView();
    void drawTeam();
    void drawPodium();
    void drawManage(bool wall);
    int rivalNum() const { return careerMode && career.active ? career.cur.rivalNum : 0; }   // the career rival's race number (0: none)
    const Car* rivalCar() const;                  // ...its car in this race (nullptr: none / not here)
    // managing from the pit wall: a stand on the pit wall at our box, with the timing screens
    Camera pitWallCamera() const;
    void drawPitWall(const Camera& cam);
    void drawMenus(float dt);
    // team headquarters: the room (and, from the console, the real settings screens over it) (menu.cpp)
    void drawHQ(float dt);
    // the showroom: the era's cars in the garage, the camera walking round them (menu.cpp)
    int showroomCar = 0; float showYaw = 0.6f, showDist = 5.2f; bool showSpin = true;
    void drawShowroomInfo();
    void drawOptionsFlat();
    void drawFps();
    void screenTitle(Panel& P);
    void screenTrack(Panel& P);
    void screenCar(Panel& P, Panel& info);
    void screenChamp(Panel& P);
    void screenCareer(Panel& P);
    void screenCareerNew(Panel& P);
    void screenLivery(Panel& list, Panel& info);
    void updateCareer(int dx, int dy, bool ok, bool back, bool square);
    void screenLoad(Panel& P);
    void screenHelp(Panel& P);
    void screenTrophies(Panel& P);
    void screenRecords(Panel& P);
    // trophies: what happened in this race (see checkRaceTrophies)
    int gridPos = 0; bool sawNight = false; bool qteWasOn = false;
    void checkRaceTrophies();
    void finishFrame() { trophies.draw(R); drawSimHud(); drawPitPractice(); drawCaption(); drawRestore(); gfx::endFrame(); }
    void drawRestore();   // overlays shown on every screen, then present
    void screenOptions(Panel& P);
    void screenControls(Panel& P);
    void screenMusic(Panel& P);
    int musicSel = 0, musicTop = 0;
    void updateMusic(const Pad& p, int dy, bool ok, bool back);
    void updateOptions(const Pad& p, int dx, int dy, bool ok, bool back);
    void screenForecast(Panel& P);   // the WEATHER tab of the diagnostics computer (at the track)
    void screenTiming(Panel& P);     // the LIVE TIMING tab: the map with the cars, the timing by class
    int updateSetup(int dx, int dy, bool ok, bool back, bool trackGarage);    // 0 stay, 1 leave / drive out, 2 flying lap, 3 skip the session
    bool parcFerme() const;
    Camera inCarCamera(const Car& c, float look) const;
    void drawInCarPanels(const Car& c, const Camera& cam, const M4& carRel, bool trackGarage);
    void screenSetupTablet(Panel& P);
    void screenSetupComputer(Panel& P, bool trackGarage);
    void drawGarageView();
    void nowPlayingBar();
    void drawIntro();
    // [walk] (walk.cpp)
    void walkHubLayout();
    int updateWalkHub(float dt, const Pad& p);        // -1 nothing, else the title item to open (O does nothing on foot)
    void walkMenuCamera(V3& eye, V3& fwd, float& fov) const;
    void drawWalkHub(const V3& eye, const V3& fwd);
    void walkHQLayout();
    void updateWalkHQ(float dt, const Pad& p);
    void drawWalkHQ(const V3& eye, const V3& fwd);
    void hqSay(const char* clip, const char* subtitle = nullptr);   // a headquarters voice line (DATA/sfx/hq_<clip>.raw)
    // [walk] the R&D headquarters (walk.cpp): the bays, each with its test rig
    int rndCarShown = -1;          // the car model the tunnel is holding
    int rndStation = -1;           // the WST_RND_* station whose test is running
    float rndT = 0;                // seconds into it
    void walkRndLayout();
    void updateWalkRnd(float dt, const Pad& p);
    void drawWalkRnd();
    int rndRunTest(int station);   // start a rig's test day: the department it helped (-1: nothing)

    void walkPitLayout();
    void updateWalkPit(float dt, const Pad& p, bool onFoot = true);
    Camera walkPitCamera() const;
    V3 walkPitWorld(float x, float y, float z) const;
    void drawWalkPit();
    void updatePlans(int dx, int dy, bool ok, bool back);
    void drawPlans();
    // a desk monitor in our garage (menu.cpp): 0 car setup, 1 session (weather / timing), 2 pit plans title
    void drawGarageDesk(int which, const V3& pos, const V3& facing, const V3& eye, bool live);
    void askSetupEngineer();       // the setup engineer at his laptop (hook for src/setupeng.h)
    void driveOut();               // in at the driver's door and out of the garage

    void drawMenuBack(const char* title);
    void raceAudio();
    void raceEvents();
    void trackSpeakers();
    bool pressed(const Pad& p, bool Pad::*b) const { return p.*b && !(prev.*b); }
};
