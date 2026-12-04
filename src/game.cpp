#include "trophies.h"
#include "records.h"
#include "setups.h"
#include "game.h"
#include "dlog.h"
#include "savebak.h"
#include "clip.h"
#include "png.h"
#include <cstdio>
#include <vector>
#include <string>
#include <cstring>
#include <cstdlib>
#include <algorithm>

static const char* CAMS[CAM_COUNT] = {"Chase", "Far chase", "Cockpit"};
// race length: > 0 laps, < 0 minutes
// race length: laps (999 = the full Grand Prix distance), negative = timed race in minutes
static const int LENGTHS[] = {1, 2, 3, 5, 8, 10, 15, 20, 30, 999, -10, -20, -30, -45, -60, -90, -120, -180, -360, -RACE_FULL};   // laps (999: the real distance), -minutes: timed, standing for the real 6 / 8 / 24 h
static const int LENGTH_N = sizeof(LENGTHS) / sizeof(LENGTHS[0]);
static const float EVENTH[] = {0, 1, 2, 4, 6, 8, 10, 12, 24};
static const int OPP[] = {9, 19, 29, 39};     // the full 2027 WEC grid is 40 cars (20 Hypercars, 20 LMGT3s)
static const int ACCEL[] = {1, 2, 4, 8, 16};

static u32 WHITE = RGBA(255, 255, 255), DIM = RGBA(175, 185, 200), ACC = RGBA(255, 150, 40), GOLD = RGBA(255, 215, 70);
#define bindPressed(p, a) (held(p, a) && !held(prev, a))

static void slotPath(char* out, int slot, const char* ext) { snprintf(out, 32, "save%d.%s", slot + 1, ext); }

// one championship and one career per era (the era picked at headquarters): champ_2016.sav, career_1980.sav...
const char* eraSave(const char* kind, int e) {
    static char b[4][32]; static int k = 0; k = (k + 1) & 3;
    snprintf(b[k], sizeof b[k], "%s_%s.sav", kind, ERA_SHORT[(e % ERA_COUNT + ERA_COUNT) % ERA_COUNT]);
    return b[k];
}

// saves from before the eras were kept apart (champ.sav, career.sav) move to their era's file
static void migrateSaves() {
    auto exists = [](const char* p) { FILE* f = fopen(p, "rb"); if (f) fclose(f); return f != nullptr; };
    if (exists("career.sav")) {
        Career c;
        if (c.load("career.sav") && !exists(eraSave("career", c.cls)) && c.save(eraSave("career", c.cls))) remove("career.sav");
    }
    if (exists("champ.sav")) {
        Champ c;
        if (c.load("champ.sav") && !exists(eraSave("champ", c.era())) && c.save(eraSave("champ", c.era()))) remove("champ.sav");
    }
}

bool Game::init() {
    bool ok = R.loadCommon();
    { FILE* f = fopen("bench.txt", "r"); if (f) { fclose(f); bench = true; remove("perf.log"); } }
    sound::init();
    cfg.load(); cfg.apply();
    set.sessionMin = cfg.sessionMin;
    trophies.load();
    records::load();
    setups.load();
    migrateSaves();
    set.car = 1; set.track = 1;
    // the intro: Code 4 Studios, then the eras' highlight reel, cut to its music (intro.cpp)
    if (!bench) introBegin();
    return ok;
}

void Game::shutdown() {
    input::rumble(0, 0);
    sound::shutdown();
    if (raceLoaded) race.end();
}

void Game::startRace() { startSession(set.weekend ? SES_PRACTICE : SES_RACE); }

void Game::afterLoad() {
    // the cars the menus loaded go; the field loads its 256 px liveries, your car the 512 px one
    afterLoadBegin();
    for (auto& c : race.cars) R.loadCar((int)(c.def - CARS));
    afterLoadEnd();
    R.prepareScene(race);                 // (the pictures up to the GPU now, not on the first frames)
}

void Game::afterLoadBegin() {
    R.freeCars();
    R.hdAll = false; R.hdCar = (int)(race.player().def - CARS);
}

void Game::afterLoadEnd() {
    for (auto& c : race.cars) sound::setVoice(1, c.def, c.def->idleRpm, 0, 0, false);
    R.buildPit(race);
    sound::silence();
    R.camInit = false; R.tvInit = false;
    t = 0; accum = 0; steer = 0;
}

// time trial ghost / record file for this circuit and car, next to the game
// (the R&D simulator's run keeps its own ghost -- the best simulator lap at that circuit -- so the time
// trial's record and its ghost are left alone)
void Game::ghostPath(char* out, int n) const { snprintf(out, n, "%s_%s_%s.gst", simRun ? (simWet ? "simwet" : (simNight ? "simnight" : "sim")) : "tt", TRACKS[set.track].id, CARS[set.car].id); }

void Game::startSession(Session ses) {
    if (asyncLoad) {
        // in steps behind the loading slideshow (loading.cpp)
        ld = LoadState(); ld.active = true; ld.ses = ses; ld.t0 = sys::timeSec();
        ld.slide = (int)((unsigned long long)(ld.t0 * 3) % 7);
        screen = SCR_LOADING;
        return;
    }
    RaceSettings s; std::vector<int> grid;
    ses = sessionPrep(ses, s, grid);
    R.freeCars(); menuCarShown = -1;              // the menu's car goes before the circuit and the field load
    raceLoaded = race.start(s, ses, grid.empty() ? nullptr : &grid);
    if (!raceLoaded) { screen = SCR_TRACK; return; }
    afterLoad();
    sessionFinish(ses);
}

// the settings for the session (and the end of the last one); returns the session (a time trial: practice)
Session Game::sessionPrep(Session ses, RaceSettings& s, std::vector<int>& grid) {
    if (raceLoaded) race.end();
    raceLoaded = false;
    pitPlanSel = -1; pitPlanArm = false; radioQ.clear();      // [walk] no pit plan called yet in this session
    recSeen = 0;                                               // (records: no lap of this session looked at yet)
    rivalLastDiff = 999; rivalMsgT = 0; rivalOutSaid = false;   // (career: nothing said about the rival yet)
    if (ses == SES_PRACTICE) hpNext = false;                  // a new weekend
    race.hyperpole = hpNext && ses == SES_QUALI && !ttMode;   // (start() keeps these three)
    race.ttRain = ttMode && simRun && simWet;                 // the simulator's rain run: the one wet time trial
    race.hpField = hpField; race.hpQualiBest = hpBest;
    if (!ttMode && (ses == SES_PRACTICE || (ses == SES_RACE && !set.weekend))) setups.get(set.track, CARS[set.car].era, set.setup, race.playerChassis);   // a new weekend: the remembered setup
    grid.clear();
    if (ses == SES_RACE && set.weekend && !ttMode) grid = qualiGrid;
    s = set;
    s.timeTrial = ttMode;
    if (sessionClamp) s.sessionMin = std::max(SESSION_MIN_MIN, std::min(SESSION_MIN_MAX, s.sessionMin));   // every mode: 30 min .. 1 h
    // track rubber: green for practice, carried on through the weekend; a race without a weekend
    // starts part rubbered (support races ran before), a time trial on a well-used track
    if (ttMode) s.rubber = 0.6f;
    else if (ses == SES_PRACTICE) s.rubber = 0.1f;
    else s.rubber = set.weekend ? weekendRubber : 0.35f;
    if (ttMode) { s.career = false; ses = SES_PRACTICE; }
    return ses;
}

// the session is loaded: the ghost, the manager, into the garage or onto the grid
void Game::sessionFinish(Session ses) {
    {   // (Settings > Debug log) what this session is, and how it will be lit
        static const char* SES[] = {"practice", "qualifying", "race"};
        dlog::note("session %s at %s (%s), car %s, %d cars, weather %d, clock %02d:%02d, night %.2f, rain %.2f",
                   (int)ses >= 0 && (int)ses < 3 ? SES[(int)ses] : "?", TRACKS[set.track].id, TRACKS[set.track].name, CARS[set.car].id,
                   (int)race.cars.size(), (int)race.set.weather, (int)race.clockHour(), (int)(race.clockHour() * 60) % 60, race.nightLevel(), race.rain);
        dlog::note("settings: headlights %s (real light %s), cars shown %d, preset %d, vsync %s, fps cap %s, draw distance %d, auto quality %s, high detail %s",
                   cfg.lamps ? "on" : "off", gfx::realLight() ? "yes" : "no", cfg.carsShown, cfg.preset, cfg.vsync ? "on" : "off", cfg.fps ? "30" : "60",
                   cfg.distance, cfg.autoQuality ? "on" : "off", gfx::highDetail() ? "yes" : "no");
    }
    if (ttMode) {
        char gp[64]; ghostPath(gp, sizeof gp);
        // a ghost from before the records table: its lap goes in as the time trial record
        if (race.loadGhost(gp) && race.ghostLap > 0 && !simRun && !records::best(TRACKS[set.track].id, CARS[set.car].id, REC_TT)) {
            const Car& me = race.player(); char dn[24]; Race::driverName(me, me.driver, dn, sizeof dn, true);
            records::submit(TRACKS[set.track].id, CARS[set.car].id, CARS[set.car].cls, REC_TT, false, race.ghostLap, dn);
        }
    }
    // team manager: the race starts with our drivers in both cars, seen from the pit wall
    if (mgrMode && ses == SES_RACE && !ttMode && !aiDrivesPlayer) { race.startManager(); mgrCam = 0; mgrSel = 0; mgrRow = 0; }
    screen = SCR_RACE;
    if (simRun) { simBegin(); return; }         // the R&D simulator's run: straight onto the timed lap, no garage
    if (pitPractice) { ppSetup(); return; }     // pit stop practice: the car into its box
    if (ses != SES_RACE && !aiDrivesPlayer) {
        // practice and qualifying start in the garage, at the diagnostics computer
        race.toGarage();
        screen = SCR_GARAGE; setupPage = true; look = 1; setupSel = SR_DRIVE;
        if (walkMenus) walkPitBegin(false);      // [walk] the session starts on foot in the garage
    }
}

void Game::leaveRace() {
    sound::setRoom(0);
    menuCamInit = false;
    // a simulator run left any other way (quit from the pause menu): called off, the game's own settings back
    if (simRun && !simFinished) { simRun = false; ttMode = false; set = simSavedSet; careerMode = simSavedCareer; race.simGates.clear(); }
    if (pitPractice) { pitPractice = false; ppShowing = false; set = ppSaved; }   // (pit practice left from the pause menu)
    sound::silence(); sound::stopEffects();
    sound::loop(0, nullptr, 0); sound::loop(1, nullptr, 0);
    sound::freeEffects();         // radio calls, thunder, rain, pit sounds: loaded again when needed
    if (raceLoaded) race.end();
    raceLoaded = false;
    R.freeCars(); menuCarShown = -1;
    R.hdAll = true;               // menus and the showroom: the 512 px liveries
}

void Game::startReel() {
    // an AI race on a random circuit, shown through trackside TV cameras
    RaceSettings s;
    reelCount++;
    s.track = (int)((sys::timeSec() * 7 + reelCount * 3)) % TRACK_COUNT;
    s.car = (int)(sys::timeSec() * 13 + reelCount) % CAR_PICK;
    s.laps = 3; s.opponents = 19; s.difficulty = 2; s.startPos = 1;
    s.startType = START_EVENT;
    s.weather = reelCount % 3 == 2 ? WX_WET : WX_DRY;
    if (raceLoaded) leaveRace();
    raceLoaded = race.start(s, SES_RACE);
    if (!raceLoaded) { screen = SCR_TITLE; return; }
    afterLoad();
    reelFocus = 0; reelSwitch = 0;
    screen = SCR_REEL;
}

bool Game::loadSlot(int slot) {
    char p[32];
    slotPath(p, slot, "sav");
    if (raceLoaded) leaveRace();
    if (!race.load(p)) return false;
    raceLoaded = true;
    set = race.set;
    slotPath(p, slot, "chp");
    champMode = champ.load(p);
    careerMode = race.set.career && career.load(eraSave("career", CARS[race.set.car % CAR_COUNT].era));
    if (careerMode) { champMode = false; career.apply(); careerLivery(); }
    afterLoad();
    screen = SCR_RACE;
    return true;
}

void Game::frame(float dt, const Pad& pad) {
    fps += (1.0f / fmaxf(dt, 0.001f) - fps) * 0.1f;
    if (dt > 0.1f) dt = 0.1f;
    lastDt = dt;
    if (bench) benchUpdate(dt);
    double tu0 = sys::timeSec();
    update(dt, pad);
    trophies.update(dt);
    double tu1 = sys::timeSec();
    // texture streaming: while a scene plays, a picture first seen mid-frame past this many texels goes
    // up in full at the start of a later frame (an 8 x 8 stand-in meanwhile) instead of stalling this
    // one; menus and loading screens upload at once (their pictures are wanted sharp straight away)
#ifdef PLATFORM_DESKTOP
    const long UPLOAD_BUDGET = 0;              // (the PC: no limit, as before)
#else
    const long UPLOAD_BUDGET = 512 * 512;      // (the Vita: one 512 x 512 picture's conversion a frame)
#endif
    bool streaming = screen == SCR_RACE || screen == SCR_WALK || screen == SCR_RND || screen == SCR_INTRO || screen == SCR_REPLAY;
    static const bool noBudget = getenv("EMR_NOBUDGET") != nullptr;   // (tests: to compare)
    gfx::setUploadBudget(streaming && !noBudget ? UPLOAD_BUDGET : 0);
    // music: menus, results, podium (its own tune), the highlights reel, and on track -- practice,
    // qualifying and the race -- through the circuit's PA speakers (Trackside music: Off / its level)
    bool pausedOpt = isOptionsScreen(screen) && optionsFrom == SCR_PAUSE;
    bool racing = raceLoaded && race.session == SES_RACE && (screen == SCR_RACE || screen == SCR_PAUSE || screen == SCR_TEAM || pausedOpt);
    if (screen == SCR_GARAGE) racing = false;
    bool onTrack = raceLoaded && (screen == SCR_RACE || screen == SCR_GARAGE || screen == SCR_REPLAY);
    if (screen == SCR_LOADING) {
        // loading: quiet -- no music, engines, effects, radio or crowd/rain loops until the session is in
        // (the frames come slowly while the circuit and the cars load, and a sound left going would stutter);
        // the music comes back with a fresh song once the session is on screen (musicEnable below, next frame)
        sound::musicCut(); sound::silence(); sound::stopEffects(); sound::loop(0, nullptr, 0); sound::loop(1, nullptr, 0);
    } else if (screen != SCR_PODIUM && screen != SCR_INTRO)
        sound::musicEnable(onTrack ? cfg.trackMusic > 0 : (!racing && screen != SCR_PAUSE && !pausedOpt));
    bool trackside = onTrack && cfg.trackMusic > 0;
    sound::musicDirect(!trackside && screen != SCR_REEL);
    if (trackside) trackSpeakers();
    else sound::paddockSpeakers();
    // skipping time (garage clock x4 / x16): the music comes in fully, plain mono
    sound::musicFull(raceLoaded && trackside && race.timeAccel > 1.01f ? 1.0f : 0.0f);
    sound::musicEra(set.car >= 0 && set.car < CAR_COUNT ? CARS[set.car].era % ERA_COUNT : -1);   // the era's own songs join the menu music
    bool menu = (!raceLoaded || screen == SCR_RESULTS || screen == SCR_PODIUM) && screen != SCR_INTRO;
    (void)menu;
    // (the songs play through in order: there's no skipping)
    // the headquarters has one theme of its own (hq_theme.emu, on a loop), and it plays on as you walk
    // round the lobby and on into the R&D headquarters;
    // everywhere else the era's songs. Switched off in Settings > Sound > Music, the songs take over there too
    {
        const char* want = "";
        // (each looked for once, not every frame: a file system call is slow on the Vita)
        auto have = [](const char* path, int& h) { if (h < 0) { FILE* t = fopen(path, "rb"); h = t ? 1 : 0; if (t) fclose(t); } return h > 0; };
        static int haveHq = -1, haveTitle = -1;
        if (screen == SCR_HQ || screen == SCR_RND) {
            if (have("DATA/music/hq_theme.emu", haveHq) && sound::musicOnFile("hq_theme.emu")) want = "hq_theme.emu";
        }
        // the title screen has its own theme (title_theme.emu, on a loop); it plays on into the settings opened from there
        if (!raceLoaded && (screen == SCR_TITLE || (screen == SCR_SETTINGS && optionsFrom == SCR_TITLE))) {
            if (have("DATA/music/title_theme.emu", haveTitle) && sound::musicOnFile("title_theme.emu")) want = "title_theme.emu";
        }
        if (hqTheme != want) {
            hqTheme = want;
            if (screen != SCR_INTRO) sound::musicFile(want[0] ? want : nullptr, false);   // (the intro / attract reel has its own)
        }
    }
    sound::update();
    prev = pad;
    R.carsDrawn = 0;
    draw();
    if (gfx::frameOpen()) {
        // a draw path that began a frame and didn't end it: end it here (on the Vita an unended frame is never
        // shown -- the garage level's did that: a frozen picture and the loop running flat out), and say where
        static int told = 0;
        framesRescued++;
        if (told < 5) { told++; sys::log("frame: screen %d left its frame open (ended for it)\n", (int)screen); }
        finishFrame();
    }
    double tu2 = sys::timeSec();
    lastUpdMs = (tu1 - tu0) * 1000; lastDrawMs = (tu2 - tu1) * 1000;
    perfFrame(dt, lastUpdMs, lastDrawMs);
    autoQualityStep(dt);
    // photo mode's picture: the frame just drawn is the one SELECT asked for, and it is read back now, while
    // the screen still holds it (the next frame clears it)
    if (phShot) {
        phShot = false;
        bool full = photoNumbers().size() >= (size_t)PHOTO_CAP;
        bool ok = !full && photoSave();
        phSavedT = ok ? 2.0f : 3.0f;
        if (full) snprintf(phSaved, sizeof phSaved, "The album is full (%d): delete some in PHOTOS", PHOTO_CAP);
        else snprintf(phSaved, sizeof phSaved, ok ? "Picture saved to the photos folder" : "No room on the memory card");
        phFlash = true; phFlashT = 0.35f;
    }
    if (phFlash) { phFlashT -= dt; if (phFlashT <= 0) phFlash = false; }
}

// Captions (Settings > Sound): the words of a voice line, at the bottom of whatever screen is up, for about
// as long as they take to say. Only for lines whose words are not on the screen already (the race-control
// message showing, the headquarters' subtitles, the setup engineer's own lines)
void Game::caption(const char* words) {
    if (!cfg.captions || !words || !words[0]) return;
    snprintf(captionText, sizeof captionText, "%s", words);
    captionT = 2.0f + 0.06f * (float)strlen(captionText);
}

// the team principal's lines that have no subtitle of their own: played, and captioned with the words the
// takes were made from (tools/radio/make_hq_voice.py LINES; the font has no long dash, so a short one)
void Game::principal(const char* clip) {
    static const struct { const char* clip; const char* words; } L[] = {
        {"hq_welcome", "Welcome back. Everything's ready."},
        {"hq_hyper", "Hypercar. Our fastest programme - hybrid power, and a whole season in front of you."},
        {"hq_gt3", "GT3. Production-based, and the closest racing on the grid."},
        {"hq_chosen", "Right. Let's give the crew something to work with."}};
    sound::voice(clip);
    for (const auto& l : L) if (!strcmp(l.clip, clip)) caption(l.words);
}

void Game::drawCaption() {
    if (captionT <= 0 || !captionText[0] || !cfg.captions) return;
    gfx::setDepthTest(false); gfx::setBlend(true); gfx::bindTexture(nullptr);
    // (between the track map and the speed panel: a long line is set smaller rather than run under them)
    float sc = 0.66f;
    while (sc > 0.48f && R.font.width(captionText, sc) > SCREEN_W - 214) sc -= 0.02f;
    float w = (float)R.font.width(captionText, sc) + 14, y = SCREEN_H - 44;
    int a = (int)(clampf(captionT * 3, 0, 1) * 215);
    gfx::drawFill2D(SCREEN_W / 2 - w / 2, y, w, 15, RGBA(0, 0, 0, a));
    R.font.drawCentre(SCREEN_W / 2, y + 2, captionText, RGBA(255, 255, 255, a + 40 > 255 ? 255 : a + 40), sc);
    gfx::setBlend(false); gfx::setDepthTest(true);
}

// the line saying a save came back from its backup (restoreMsg, set in update)
void Game::drawRestore() {
    if (restoreT <= 0 || !restoreMsg[0]) return;
    gfx::setDepthTest(false); gfx::setBlend(true);
    gfx::drawFill2D(0, 0, SCREEN_W, 18, RGBA(0, 0, 0, 210));
    R.font.drawCentre(SCREEN_W / 2, 3, restoreMsg, GOLD, 0.7f);
    gfx::setBlend(false); gfx::setDepthTest(true);
}

void Game::autoQualityStep(float dt) {
    bool racing = raceLoaded && (screen == SCR_RACE || screen == SCR_GARAGE);
    if (!cfg.autoQuality || !autoAllowed || !racing) { aqT = 0; aqFrames = 0; aqBusy = 0; return; }
    aqT += dt; aqFrames++;
    aqBusy += fmaxf(0, dt - gfx::lastWaitSec());          // time spent working, not waiting for the screen
    if (aqT < 2.5f) return;
    float target = cfg.fps ? 30.0f : 60.0f, budget = 1.0f / target;
    float fpsAvg = aqFrames / aqT, busy = aqBusy / aqFrames;
    // what a level actually changes for these settings (levels that change nothing are skipped)
    auto look = [&](int lv) {
        int d = cfg.distance + (lv > 2 ? lv - 2 : 0); if (d > 2) d = 2;
        return d * 4 + ((cfg.scenery && lv < 2) ? 2 : 0) + ((cfg.effects3d && lv < 1) ? 1 : 0);
    };
    // step down when frames drop, or before they do: the work alone fills nearly the whole frame
    // (a vsynced frame that misses its refresh by a fraction waits for the next one)
    bool tight = busy > budget * 0.93f && aqBusyRuns >= 1;
    aqBusyRuns = busy > budget * 0.93f ? aqBusyRuns + 1 : 0;
    if ((fpsAvg < target * 0.9f || tight) && autoLevel < 4) {
        int lv = autoLevel;
        while (lv < 4 && look(lv + 1) == look(autoLevel)) lv++;
        if (lv < 4) lv++;
        if (look(lv) != look(autoLevel)) {
            autoLevel = lv; cfg.apply(autoLevel);
            race.message("Detail lowered automatically to keep it smooth", RGBA(150, 160, 180));
        }
        aqCalm = 0;
    } else if (autoLevel > 0 && fpsAvg >= target * 0.97f && busy < budget * 0.6f) {
        aqCalm += aqT;
        if (aqCalm > 10) {                                   // plenty of spare time for 10 s: one step back up
            int lv = autoLevel - 1;
            while (lv > 0 && look(lv) == look(autoLevel)) lv--;
            autoLevel = lv; cfg.apply(autoLevel); aqCalm = 0;
        }
    } else aqCalm = 0;
    aqT = 0; aqFrames = 0; aqBusy = 0;
}

// ------------------------------------------------------------------ performance log and benchmark
static const char* screenName(int s) {
    static const char* N[] = {"title", "track", "car", "settings", "credits", "race", "pause", "results", "team", "podium",
        "champ", "load", "reel", "options", "controls", "garage", "intro", "career", "career-new", "livery"};
    return s >= 0 && s < (int)(sizeof N / sizeof N[0]) ? N[s] : "?";
}

// Settings > Debug log: every 10 s the frame rate (average and worst frame), the time updating and drawing,
// the heap, where we are, the night and the headlights, how many cars are drawn; and each change of screen
void Game::debugLogFrame(float dt, double updMs, double drawMs) {
    if (!dlog::on()) { dlN = 0; dlT = 0; return; }
    if ((int)screen != dlScreen) {
        dlog::note("screen %s (%d)%s%s", screenName(screen), (int)screen, raceLoaded ? "  track " : "", raceLoaded ? TRACKS[race.set.track].id : "");
        dlScreen = (int)screen;
    }
    dlUpd += updMs; dlDraw += drawMs; dlN++; dlT += dt;
    if (dt > dlWorst) dlWorst = dt;
    if (dlT < 10.0f || dlN <= 0) return;
    char where[96] = "-";
    if (raceLoaded) snprintf(where, sizeof where, "%s %02d:%02d night %.2f rain %.2f cam %d", TRACKS[race.set.track].id,
                             (int)race.clockHour(), (int)(race.clockHour() * 60) % 60, race.nightLevel(), race.rain, cam);
    if (framesRescued) dlog::note("frames left open by a screen so far: %d (ended for it)", framesRescued);
    dlog::note("fps %.1f (worst frame %.1f ms)  update %.2f ms  draw %.2f ms  heap %d KB  vram %d KB  %s  light %s, lamps %s  cars %d/%d drawn (setting %d)  auto %d",
               dlN / dlT, dlWorst * 1000, dlUpd / dlN, dlDraw / dlN, sys::memUsedKB(), gfx::vramUsedKB(), where,
               gfx::realLight() ? "real" : "classic", cfg.lamps ? "on" : "off", R.viewCars, raceLoaded ? (int)race.cars.size() : 0,
               cfg.carsShown, autoLevel);
    dlUpd = dlDraw = 0; dlN = 0; dlT = 0; dlWorst = 0;
}

void Game::perfFrame(float dt, double updMs, double drawMs) {
    debugLogFrame(dt, updMs, drawMs);
    int mem = sys::memUsedKB();
    if (mem > scenePeak) scenePeak = mem;
    if (mem > memPeak) {
        // the heap's high-water mark, in the log each time it climbs another 2 MB (the Vita's heap is fixed:
        // running out aborts with std::bad_alloc)
        static int logged = 0;
        if (mem > logged + 2048) { logged = mem; sys::log("mem: heap high water %d KB (screen %d, cars loaded %d)\n", mem, (int)screen, R.carsLoadedCount()); }
        memPeak = mem;
    }
    if (!cfg.showFps && !bench) return;
    perfUpd += updMs; perfDraw += drawMs; perfN++; perfT += dt;
    perfGpu += gfx::lastGpuWaitSec() * 1000; perfWait += gfx::lastWaitSec() * 1000;
    if (dt > perfWorst) perfWorst = dt;
    if (perfT < 2.0f) return;
    FILE* f = fopen("perf.log", "a");
    if (f) {
        const char* where = raceLoaded && (screen == SCR_RACE || screen == SCR_GARAGE) ? TRACKS[race.set.track].id : "-";
        const char* cams[4] = {"chase", "far", "cockpit", "tv"};
        bool manage = raceLoaded && race.player().plan.aiDrives;
        // frame time split: update (CPU), draw (CPU, includes waiting for the GPU), GPU wait, vsync wait
        fprintf(f, "%-10s %-9s %-8s fps %5.1f  frame %5.2f ms  worst %5.1f ms  update %5.2f  draw %5.2f  gpu-wait %5.2f  vsync-wait %5.2f ms  heap %5d KB (peak %5d)  vram %4d KB  cars %2d  rain %.2f  auto %d\n",
                bench && benchStep >= 0 ? "bench" : "play", screenName(screen), where[0] != '-' ? where : "-",
                perfN / perfT, perfT * 1000 / perfN, perfWorst * 1000, perfUpd / perfN, perfDraw / perfN, perfGpu / perfN, perfWait / perfN,
                mem, memPeak, gfx::vramUsedKB(), raceLoaded ? (int)race.cars.size() : 0, raceLoaded ? race.rain : 0.0f, autoLevel);
        (void)cams; (void)manage;
        fclose(f);
    }
    perfUpd = perfDraw = perfGpu = perfWait = 0; perfN = 0; perfT = 0; perfWorst = 0;
}

// the benchmark: the same scenes every time, the AI driving our car, then quit
void Game::benchUpdate(float dt) {
    struct Scene { const char* what; float secs; };
    static const Scene S[] = {
        {"menus", 10}, {"spa chase", 40}, {"spa cockpit", 25}, {"le mans night", 35},
        {"fuji storm", 35}, {"imola pitwall", 25}, {"full grid", 40}, {"livery", 8}, {"end", 0}};
    const int N = sizeof S / sizeof S[0];
    benchT += dt; idle = 0;
    if (benchStep >= 0 && benchT < S[benchStep].secs) return;
    // the memory check (bench.txt in the game's folder): each scene's own heap peak, and at the end the
    // whole run's against the heap the Vita has (80 MB: running out aborts the game) -- "full grid" is the
    // heaviest real case, all 40 cars at Le Mans
    int lim = sys::memLimitKB();
    if (benchStep >= 0) {
        FILE* f = fopen("perf.log", "a");
        if (f) {
            if (lim > 0) fprintf(f, "---- end of %s  heap peak %.1f MB of %.0f MB (%.1f MB spare)\n", S[benchStep].what, scenePeak / 1024.0, lim / 1024.0, (lim - scenePeak) / 1024.0);
            else fprintf(f, "---- end of %s  heap peak %.1f MB\n", S[benchStep].what, scenePeak / 1024.0);
            fclose(f);
        }
    }
    benchStep++; benchT = 0; scenePeak = sys::memUsedKB();
    if (benchStep >= N - 1) {
        FILE* f = fopen("perf.log", "a");
        if (f) {
            if (lim > 0) fprintf(f, "==== benchmark done, heap peak %d KB of %d KB (%d KB spare)%s\n", memPeak, lim, lim - memPeak, lim - memPeak < 8 * 1024 ? "  ** LOW **" : "");
            else fprintf(f, "==== benchmark done, heap peak %d KB\n", memPeak);
            fclose(f);
        }
        cfg.apply(); autoAllowed = true;
        if (raceLoaded) leaveRace();
        benchDone = true;
        sys::quit();
        return;
    }
    if (benchStep == 0) {
        // run flat out: no waiting for the screen, fixed detail, so the frame times show the real headroom
        autoAllowed = false; autoLevel = 0; cfg.apply(0);
        gfx::setSync(false, 1);
        FILE* f = fopen("perf.log", "a"); if (f) { fprintf(f, "==== benchmark: vsync off, detail preset %d, distance %d, scenery %d, effects %d\n", cfg.preset, cfg.distance, (int)cfg.scenery, (int)cfg.effects3d); fclose(f); }
    }
    { FILE* f = fopen("perf.log", "a"); if (f) { fprintf(f, "---- %s\n", S[benchStep].what); fclose(f); } }
    const char* w = S[benchStep].what;
    auto track = [](const char* id) { for (int i = 0; i < TRACK_COUNT; i++) if (!strcmp(TRACKS[i].id, id)) return i; return 0; };
    if (!strcmp(w, "menus")) { screen = SCR_TITLE; sel = 0; return; }
    if (!strcmp(w, "livery")) {
        if (raceLoaded) leaveRace();
        if (!career.active) { career.begin(0, ERA_HYPER, 1, 5); }
        career.apply(); careerLivery(); careerMode = true;
        screen = SCR_LIVERY; sel = 0; t = 0;
        return;
    }
    if (!strcmp(w, "spa cockpit")) { cam = CAM_COCKPIT; R.camInit = false; return; }   // same race, inside the car
    if (raceLoaded) leaveRace();
    RaceSettings s; s.car = 1; s.opponents = 11; s.raceMin = 30; s.weekend = false; s.difficulty = 1;
    if (!strcmp(w, "spa chase")) { s.track = track("spa"); s.weather = WX_DRY; }
    if (!strcmp(w, "le mans night")) { s.track = track("lemans"); s.weather = WX_DRY; s.startType = START_ROLLING; s.eventHours = 24; }
    if (!strcmp(w, "fuji storm")) { s.track = track("fuji"); s.weather = WX_STORM; s.car = 12; }
    if (!strcmp(w, "imola pitwall")) { s.track = track("imola"); s.weather = WX_DRY; }
    // the heaviest real case: the whole 40-car WEC grid (both classes) at Le Mans, rolling start
    if (!strcmp(w, "full grid")) { s.track = track("lemans"); s.weather = WX_DRY; s.opponents = 39; s.startType = START_ROLLING; s.eventHours = 24; }
    set = s; champMode = false; careerMode = false;
    aiDrivesPlayer = strcmp(w, "imola pitwall") != 0;
    cam = CAM_CHASE;
    { bool a = asyncLoad; asyncLoad = false; startRace(); asyncLoad = a; }   // (the benchmark: at once, its scenes go on from here)
    if (!strcmp(w, "le mans night")) race.startHour = 22.5f;                      // the sun is down
    if (!strcmp(w, "imola pitwall")) { race.player().plan.aiDrives = true; wallView = true; }   // a team-mate drives, we watch from the pit wall
    if (!aiDrivesPlayer) {}
}

void Game::raceAudio() {
    if (!raceLoaded) { sound::setRoom(0); return; }
    const Car& me = race.player();
    {   // the room the engines are heard in: the garage's concrete (on foot inside it, sat in the car in it, or
        // the car stopped in the box with the garage open behind it), the pit lane between the garages and the
        // wall a little, the open circuit none
        bool onFootIn = screen == SCR_WALK && walker.floorKind == FLOOR_HARD;
        bool carIn = screen != SCR_WALK && (race.inGarage() || (me.pit == PIT_STOP && cam != CAM_TV && !(me.plan.aiDrives && !aiDrivesPlayer)));
        float room = onFootIn || carIn ? 0.42f : (screen == SCR_WALK || me.pit != PIT_NONE ? 0.14f : 0.0f);   // (on foot: where you stand)
        sound::setRoom(room);
    }
    bool quiet = screen == SCR_PAUSE || screen == SCR_TEAM || screen == SCR_REEL;
    bool manage = me.plan.aiDrives && !aiDrivesPlayer;
    float vol = 0.45f + 0.45f * me.throttle;
    if (race.countdown > 0) vol = 0.5f;
    if (manage) vol *= 0.4f;
    if (!me.engineOn) vol = 0;
    sound::setVoice(0, me.def, me.rpm, quiet ? 0 : vol, 0, false, race.countdown > 0 ? 1.0f : me.throttle);
    // the nearest opponents (3 on the Vita, 8 on the PC)
    const int NV = sound::OPPONENT_VOICES;
    int best[8]; float bd[8];
    for (int k = 0; k < NV; k++) { best[k] = -1; bd[k] = 1e9f; }
    for (int i = 0; i < (int)race.cars.size(); i++) {
        if (i == race.playerIdx) continue;
        float d = len(race.cars[i].pos - me.pos);
        for (int k = 0; k < NV; k++) if (d < bd[k]) {
            for (int m = NV - 1; m > k; m--) { bd[m] = bd[m - 1]; best[m] = best[m - 1]; }
            bd[k] = d; best[k] = i; break;
        }
    }
    for (int k = 0; k < NV; k++) {
        if (best[k] < 0 || quiet) { sound::setVoice(k + 1, nullptr, 0, 0, 0, false); continue; }
        const Car& o = race.cars[best[k]];
        V3 rel = o.pos - me.pos;
        float pan = dot(norm(rel), me.left * -1.0f) * 0.8f;
#ifdef PLATFORM_DESKTOP
        // the PC: a pack of eight, a little quieter each so they add up; Doppler from the two cars'
        // speeds along the line between them (343 m/s); the treble fades with distance (air, ~250 m)
        float v = o.engineOn ? 0.48f / (1 + bd[k] / 10.0f) : 0;
        V3 u = norm(rel);
        float closingMe = dot(me.fwd * me.v, u), closingO = dot(o.fwd * o.v, u * -1.0f);
        float doppler = (343.0f + closingMe) / fmaxf(343.0f - closingO, 150.0f);
        sound::setVoice(k + 1, o.def, o.rpm, v, pan, bd[k] > 50, o.throttle, doppler, clampf(bd[k] / 250.0f, 0, 0.85f));
#else
        float v = o.engineOn ? 0.55f / (1 + bd[k] / 10.0f) : 0;
        sound::setVoice(k + 1, o.def, o.rpm, v, pan, bd[k] > 50, o.throttle);
#endif
    }
    // LMGT3: the straight-cut gearbox's whine on every shift -- ours, and the GT3s close by
    {
        static int prevGear[64]; static float lastT = 1e9f; static size_t lastN = 0;
        int n = (int)race.cars.size() < 64 ? (int)race.cars.size() : 64;
        if (race.time < lastT || race.cars.size() != lastN) for (int i = 0; i < n; i++) prevGear[i] = race.cars[i].gear;
        lastT = race.time; lastN = race.cars.size();
        for (int i = 0; i < n; i++) {
            const Car& o = race.cars[i];
            int g = o.gear; bool shifted = g != prevGear[i] && g >= 1 && prevGear[i] >= 1;
            prevGear[i] = g;
            if (!shifted || o.def->cls != CLASS_GT3 || !o.engineOn || o.pit != PIT_NONE || quiet || race.timeAccel > 1.01f) continue;
            // subtle: just under the engine (which plays at 0.45-0.9), heard more than noticed
            if (i == race.playerIdx) { sound::play("gt_shift", manage ? 0.06f : 0.15f, 0); continue; }
            float d = len(o.pos - me.pos);
            if (d > 40) continue;
            float pan = dot(norm(o.pos - me.pos), me.left * -1.0f) * 0.8f;
            sound::play("gt_shift", 0.12f / (1 + d / 8.0f), pan);
        }
    }
    // rain on the car (quieter inside the cockpit)
    // (managing: you are on the pit wall or watching TV, not sat in the car)
    const bool earInCar = cam == CAM_COCKPIT && !(race.player().plan.aiDrives && !aiDrivesPlayer);
    float rv = race.rain * (earInCar ? 0.4f : 0.65f);
    sound::loop(0, rv > 0.02f && screen != SCR_PAUSE ? "weather_rain" : nullptr, rv);
    // the crowd in the grandstands and bleachers: louder the nearer the stand (muffled in the cockpit)
    {
        static const Track* stTrack = nullptr; static std::vector<V3> stands;
        if (stTrack != &race.track) {
            stTrack = &race.track; stands.clear();
            for (const PropInst& p : race.track.props) if (p.model == PROP_GRANDSTAND || p.model == PROP_BLEACHER) stands.push_back(p.p);
        }
        float dmin = 1e9f;
        for (const V3& s : stands) { float d = len(s - me.pos); if (d < dmin) dmin = d; }
        float cv = dmin < 260 ? 0.42f / (1 + dmin / 30.0f) * (1 - dmin / 260.0f) : 0;
        if (earInCar) cv *= 0.6f;
        sound::loop(1, cv > 0.01f && screen != SCR_PAUSE ? "crowd_stands" : nullptr, cv);
    }
}

// pit sounds, thunder and the engineer's radio

// what each engineer call is about, for the captions of calls that come with no message on the screen
// (descriptions in brackets, like a film's subtitles: the recorded takes' exact words are not kept)
static const char* radioWhat(int r) {
    static const char* W[RADIO_COUNT] = {"best lap", "box this lap", "box, copy", "contact", "damage", "drive-through penalty",
        "the chequered flag", "formation lap", "fuel", "give the place back", "go, go, go", "green flag", "last lap",
        "Le Mans", "track limits", "overtake", "penalty", "safety car", "safety car in this lap", "tyres",
        "engine problem", "gearbox problem", "turbo problem", "suspension damage", "puncture", "loose wheel", "a leak",
        "throttle problem", "brake problem", "steering problem", "overheating",
        "a bad result", "a tough race", "retired", "in the points", "not the result we wanted", "last in class",
        "our sister car is out", "the class leader is out", "a Hypercar is in the wall", "a GT3 has stopped",
        "the car ahead is out", "the car ahead has an engine failure", "a big accident", "another car is out",
        "rain is coming", "wets for the rain", "the track is drying", "rain on the radar", "the radar is dry",
        "tyres up to temperature", "tyres still cold", "tyres overheating",
        "full-course yellow", "slow zone", "a Hypercar behind", "blue flags, the leaders", "night is falling",
        "sunrise", "the driver is tired", "the driving-time limit", "one hour to go", "ten minutes to go",
        "your rival is ahead", "your rival is behind", "your rival passed us", "we passed your rival",
        "your rival is out", "personal best", "class lap record"};
    return r >= 0 && r < RADIO_COUNT ? W[r] : "radio";
}

void Game::raceEvents() {
    for (int e : race.sfxEvents) if (e >= 0 && e < SFX_COUNT) {
        float v = e >= SFX_THUNDER_CLOSE ? 1.0f : 0.8f;
        sound::play(SFX_FILE[e], v, e >= SFX_THUNDER_CLOSE ? ((rand() % 100) - 50) / 100.0f : 0.3f);
    }
    race.sfxEvents.clear();
    // other teams' stops near us: the air jacks, the wheel guns, the drop and the crew's shout as the
    // car goes (our own stop's sounds come from the race, above; the shout is ours too)
    {
        static float lastT = 1e9f;
        static int prevPit[64], prevPh[64]; static float prevTm[64];
        int n = (int)race.cars.size() < 64 ? (int)race.cars.size() : 64;
        if (race.time < lastT) for (int i = 0; i < 64; i++) { prevPit[i] = -1; prevPh[i] = -99; prevTm[i] = 0; }
        lastT = race.time;
        const Car& me = race.player();
        for (int i = 0; i < n; i++) {
            const Car& c = race.cars[i];
            V3 rel = c.pos - me.pos;
            float d = len(rel);
            float vol = 0.85f / (1 + d / 8.0f), pan = d > 0.5f ? dot(rel * (1.0f / d), me.left * -1.0f) * 0.8f : 0;
            if (race.session == SES_RACE && d < 60 && prevPit[i] == PIT_STOP && c.pit == PIT_OUT && prevPh[i] >= 0)
                sound::play("pit_crew_go", c.player ? 0.7f : vol, c.player ? 0 : pan);
            if (!c.player && d < 45 && c.pit == PIT_STOP && prevPit[i] == PIT_STOP) {
                if (c.pitPhase == 1 && prevPh[i] != 1) sound::play("pit_airjack_up", vol, pan);
                if (c.pitPhase == 3 && prevPh[i] != 3) sound::play("pit_jack_drop", vol, pan);
                if (c.pitPhase == 1 && prevPh[i] == 1) {
                    float sw = c.def->era == ERA_GT3 ? 7.6f : 7.0f;   // (as Race::pitStop)
                    for (float g : {0.25f, 0.45f}) if (prevTm[i] < g * sw && c.pitTimer >= g * sw) sound::play("pit_wheelgun", vol, pan);
                }
            }
            prevPit[i] = c.pit; prevPh[i] = c.pitPhase; prevTm[i] = c.pitTimer;
        }
    }
    // out of the race: once the engineer has said what broke, his word on the day
    {
        static bool dnfCalled = false; static float lastT = 1e9f;
        if (race.time < lastT) dnfCalled = false;              // a new race
        lastT = race.time;
        const Car& me = race.player();
        if (race.session == SES_RACE && me.rel.retired && !dnfCalled && race.time - me.rel.retireT > 1.0f && (!sound::radioBusy() || race.time - me.rel.retireT > 4.5f)) {
            dnfCalled = true;
            if (race.radioPending < 0) race.radioPending = RADIO_RES_DNF;
        }
    }
    if (race.radioPending >= 0 && race.radioPending < RADIO_COUNT) {
        if (screen != SCR_REEL && !aiDrivesPlayer) {
            // the same engineer in every era; the radio itself sounds of its time
            static const char* ERA_RADIO[ERA_COUNT] = {"16", "16"};     // (one engineer for both classes: the 2016 voice and its radio beeps)
            const char* era = ERA_RADIO[race.player().def->era % ERA_COUNT];
            // a bad result: the swearing take when it's on; a line with two takes: either one; a clip
            // that isn't there: the clean take, then (at the flag) the plain finish line
            int r = race.radioPending;
            const char* f = RADIO_FILE[r];
            char tries[4][48]; int n = 0;
            if (radioSwears(r) && cfg.swearing) snprintf(tries[n++], 48, "%s_%s_swear", era, f);
            if (rand() & 1) snprintf(tries[n++], 48, "%s_%s_b", era, f);
            snprintf(tries[n++], 48, "%s_%s", era, f);
            if (radioSwears(r) && r != RADIO_RES_DNF) snprintf(tries[n++], 48, "%s_%s", era, RADIO_FILE[RADIO_FINISH]);
            bool said = false;
            for (int k = 0; k < n && !said; k++) said = sound::radio(tries[k]);
            // captions: the message that called it, unless that is on the screen already (the HUD's race-control messages);
            // a call with no message is described, not quoted (the takes' exact words aren't kept)
            if (said) {
                bool fromMsg = race.radioTextFor == r && race.radioText[0];
                if (fromMsg && !cfg.hudOn(HUD_MESSAGES)) caption(race.radioText);
                else if (!fromMsg) { char d[64]; snprintf(d, sizeof d, "[Engineer: %s]", radioWhat(r)); caption(d); }
            }
        }
        race.radioPending = -1; race.radioTextFor = -1;
    }
}

// on track (practice, qualifying, the race, replays): the soundtrack comes from the nearest of the
// circuit's PA speakers -- the four nearest summed, each with its own level, side, delay and dullness
// (the sound mixer's PA taps), so passing one is a smooth swell, never a switch
void Game::trackSpeakers() {
    const Car& me = race.player();
    bool inside = cam == CAM_COCKPIT && screen != SCR_REPLAY && !(me.plan.aiDrives && !aiDrivesPlayer);   // managing: not in the car
    V3 ear = inside ? me.pos + V3(0, 0, 1) : R.camPos;
    // left / right as the listener faces: the car in the cockpit, the camera otherwise
    V3 right = me.left * -1.0f;
    if (!inside) { V3 f = R.camFwd; f.z = 0; if (len(f) > 0.1f) { f = norm(f); right = V3(f.y, -f.x, 0); } }
    float level = cfg.trackMusic / 7.0f;          // (7, the default: the levels as they were tuned)
    const auto& sp = race.track.speakers;
    int best[4] = {-1, -1, -1, -1}; float bd[4] = {1e9f, 1e9f, 1e9f, 1e9f};
    for (int i = 0; i < (int)sp.size(); i++) {
        float d = len(sp[i] - ear);
        for (int k = 0; k < 4; k++) if (d < bd[k]) {
            for (int m = 3; m > k; m--) { bd[m] = bd[m - 1]; best[m] = best[m - 1]; }
            bd[k] = d; best[k] = i; break;
        }
    }
    for (int k = 0; k < 4; k++) {
        if (best[k] < 0) { sound::setSpeaker(k, 0, 0, 0.01f, 0); continue; }
        float d = bd[k];
        // inverse distance, fading out between 150 and 250 m; in the cockpit: the helmet and the engine
        float gain = 1.3f / (1 + d / 22.0f) * (inside ? 0.55f : 1.0f) * level;
        gain *= clampf(1 - (d - 150) / 100.0f, 0, 1);
        float pan = dot(norm(sp[best[k]] - ear), right);
        float dull = clampf(d / 300.0f, 0, 1) * 0.8f + (inside ? 0.35f : 0);
        sound::setSpeaker(k, gain, pan, d / 343.0f, dull);
    }
}

// ------------------------------------------------------------------ the controller's vibration
// While the player drives (not paused, not the manager, not a replay): the big motor for what the chassis
// feels -- kerbs (a beat with the stripes), grass and gravel, the plank on the road, a sausage kerb, a
// knock from a car or the wall, a flat-spotted tyre; the small motor for what buzzes -- locked wheels,
// wheelspin, the rev limiter, the kerbs' and the grass's fine shake. A gear change is a short thump.
// Settings > Camera and cockpit > Vibration scales it all (Off stops it). Everywhere else: still.
void Game::updateHaptics(float dt) {
    static const float SCALE[4] = {0, 0.5f, 0.8f, 1.0f};
    const float k = SCALE[cfg.vibration < 0 ? 0 : (cfg.vibration > 3 ? 3 : cfg.vibration)];
    bool driving = k > 0 && raceLoaded && screen == SCR_RACE && !aiDrivesPlayer && race.countdown <= 0;
    if (driving) { const Car& me = race.player(); driving = !me.plan.aiDrives && me.pit != PIT_STOP && !me.rel.retired; }
    if (!driving) { input::rumble(0, 0); hapKnock = 0; hapShift = 0; hapGear = 0; return; }
    const Car& me = race.player();
    Race::Handling& H = race.handOf(me);
    const Race::PlayerTele& T = race.tele;
    float sp = clampf(me.v / 30.0f, 0, 1);              // (most of it fades in by ~110 km/h)
    hapPhase += dt;
    float light = 0, heavy = 0;
    // kerbs: a beat as the stripes pass (one every ~1.5 m), the buzz under it
    if (T.kerb && me.v > 3) {
        bool on = fmodf(me.s, 1.5f) < 0.75f;
        heavy = fmaxf(heavy, (on ? 0.55f : 0.25f) * sp);
        light = fmaxf(light, 0.35f * sp);
    }
    // off the track: grass and gravel rumble
    if (T.off && me.v > 2) {
        heavy = fmaxf(heavy, (0.35f + 0.15f * sinf(hapPhase * 23.0f)) * sp);
        light = fmaxf(light, 0.30f * sp);
    }
    if (H.sausage > 0) heavy = fmaxf(heavy, 1.0f);                                  // a sausage kerb: a hard bang
    if (H.bottom > 0) { heavy = fmaxf(heavy, 0.6f); light = fmaxf(light, 0.5f); }  // the plank on the road
    if (H.flatSpot > 0.3f && me.v > 5) heavy = fmaxf(heavy, fminf(H.flatSpot, 1.0f) * 0.3f * sp);   // a flat spot: a steady judder
    if (T.lock > 0.15f) { light = fmaxf(light, 0.3f + 0.5f * fminf(T.lock, 1.0f)); heavy = fmaxf(heavy, 0.15f * fminf(T.lock, 1.0f)); }   // locked wheels
    if (me.slip > 0.5f && me.v > 3 && !T.off) light = fmaxf(light, 0.3f * me.slip);  // wheelspin, a slide
    if (T.rpmFrac > 0.97f) light = fmaxf(light, fmodf(hapPhase * 15.0f, 1.0f) < 0.5f ? 0.4f : 0.1f);   // the rev limiter
    // a knock (a car, the wall): a thump by how hard, fading over a quarter second
    if (H.jolt > 0) { hapKnock = fmaxf(hapKnock, clampf(H.jolt / 12.0f, 0.25f, 1.0f)); H.jolt = 0; }
    if (hapKnock > 0) { heavy = fmaxf(heavy, hapKnock); light = fmaxf(light, hapKnock * 0.6f); hapKnock = fmaxf(0, hapKnock - dt * 4); }
    // a gear change: a short thump (a downshift a little harder)
    if (hapGear && me.gear != hapGear && me.gear > 0) { hapShift = me.gear < hapGear ? 0.09f : 0.07f; hapShiftK = me.gear < hapGear ? 0.6f : 0.45f; }
    hapGear = me.gear;
    if (hapShift > 0) { heavy = fmaxf(heavy, hapShiftK); hapShift -= dt; }
    input::rumble(fminf(light, 1.0f) * k, fminf(heavy, 1.0f) * k);
}

// ------------------------------------------------------------------ the race itself
// Smooth button steering winds on 2.5x quicker in slow corners (about Quick's pace): a hairpin needs a
// lot of lock in a short time, and the gentle high-speed rate left the car running wide. Full boost up to
// 60 km/h, easing back to the normal Smooth rate by 110 km/h (a smooth curve, no step). Extra smooth gets
// a 3x boost there (its own rates are gentler still); Quick needs none. The return to the centre and the
// speed-limited lock are unchanged.
float Game::padSlowBoost() const {
    if (cfg.padSteer == 0 || !raceLoaded) return 1.0f;
    float kmh = race.player().v * 3.6f;
    float x = clampf((kmh - 60.0f) / 50.0f, 0, 1);
    float slow = 1 - x * x * (3 - 2 * x);         // 1 at 60 km/h and below, 0 at 110 and above
    return 1 + (cfg.padSteer == 2 ? 2.0f : 1.5f) * slow;   // (Extra smooth x3, Smooth x2.5)
}

void Game::updateRace(float dt, const Pad& p) {
    Car& me = race.player();
    bool manage = me.plan.aiDrives && !aiDrivesPlayer;
    radioTick();      // [walk] the engineer reading out a called pit plan, clip by clip
    // the race camera: look to apex and the cockpit rumble (Settings); the right stick is the pit radio's (pitRadioStick)
    R.lookApex = cfg.lookApex; R.rumble = cfg.rumble;
    if (pressed(p, &Pad::start) || tapIn(p, SCREEN_W - 130, 0, SCREEN_W, 50)) { radioOpen = false; screen = SCR_PAUSE; sel = 0; raceAudio(); return; }
    if (manage && race.session == SES_RACE) updateManager(p);
    {   // tap the track map (where the custom HUD has it)
        HudBox mb = cfg.hudOn(HUD_MAP) ? R.hudScreenBox(race, HUD_MAP) : HudBox{0, SCREEN_H - 90, 92, 90};
        if (tapIn(p, mb.x, mb.y, mb.x + mb.w, mb.y + mb.h) && !race.qte.on && !manage) race.cycleMap();
    }
    if (manage) {
        // managing: the team's driver races; Triangle changes the speed of time
        if (pressed(p, &Pad::triangle)) {
            int k = 0; for (int i = 0; i < 5; i++) if (ACCEL[i] == (int)race.timeAccel) k = i;
            race.timeAccel = (float)ACCEL[(k + 1) % 5];
        }
        if (pressed(p, &Pad::select)) mgrCam = (mgrCam + 1) % 3;   // the pit wall -> TV -> the dashcam
        if (pressed(p, &Pad::circle)) { screen = SCR_PAUSE; sel = 0; raceAudio(); return; }   // O: back (the pause menu)
    } else {
        race.timeAccel = 1;
        if (race.qte.on) {
            // manual pit stop: the face buttons answer the prompts
            if (pressed(p, &Pad::cross)) race.qtePress(QB_CROSS);
            if (pressed(p, &Pad::circle)) race.qtePress(QB_CIRCLE);
            if (pressed(p, &Pad::square)) race.qtePress(QB_SQUARE);
            if (pressed(p, &Pad::triangle)) race.qtePress(QB_TRIANGLE);
            // touch: the four button pads under the prompt (see Renderer::drawQte)
            for (int b = 0; b < 4; b++)
                if (input::hasTouch() && tapIn(p, SCREEN_W / 2 - 130 + b * 65, 240, SCREEN_W / 2 - 130 + b * 65 + 60, 272)) race.qtePress(b);
        } else if (bindPressed(p, ACT_CAMERA)) cam = (cam + 1) % CAM_COUNT;
    }
    // the PIT RADIO (see game.h): the pit button -- a quick press asks to box (on letting go); held a
    // moment, the radio opens (up / down pick while it's held, letting go chooses) -- and the rear touch
    // pad / the PC mouse (pitRadioTouch), and the right stick (pitRadioStick). Up and down don't change the engine map or the DRS while the
    // button holds it open; opened from the rear pad, the d-pad and sticks drive as ever
    {
        bool allowed = !manage && !race.qte.on;
        bool pitHeld = held(p, ACT_PIT) && allowed;
        if (pitHeld) {
            askHold += dt;
            if (!radioOpen && askHold >= 0.35f) pitRadioOpen(true);
            if (radioOpen && radioByButton) {
                if (pressed(p, &Pad::up)) pitRadioMove(-1);
                if (pressed(p, &Pad::down)) pitRadioMove(1);
            }
        } else if (askPitHeld) {
            if (radioOpen && radioByButton) pitRadioPick();
            else if (askHold < 0.35f && me.pit == PIT_NONE && !me.finished && !manage) {      // a quick press: box this lap (again: stay out)
                me.wantPit = !me.wantPit;
                race.message(me.wantPit ? (race.session == SES_RACE ? "Box this lap - copy" : "Come in - to the garage") : "Stay out", RGBA(255, 220, 60), me.wantPit ? RADIO_BOX_ACK : -1);
            }
        }
        if (!pitHeld) askHold = 0;
        askPitHeld = pitHeld;
        pitRadioTouch(p, dt, allowed);
        pitRadioStick(p, dt, allowed);
        if (radioOpen) {
            radioIdle += dt;
            bool close = !allowed || pressed(p, &Pad::circle) || (radioIdle >= RADIO_IDLE && !(radioByButton && pitHeld));
            if (close) radioOpen = false;
        }
    }
    bool buttonRadio = radioOpen && radioByButton;
    if (bindPressed(p, ACT_MAP) && !manage && !race.qte.on && !buttonRadio) race.cycleMap();
    if (bindPressed(p, ACT_DRS) && !manage && !race.qte.on && !buttonRadio) race.drsPress = true;
    // (the pit request -- box this lap, press again to cancel -- is a quick press of the pit button, above)
    // steering: analogue stick, or the d-pad with a little smoothing
    float target = 0;
    bool digital = false;
    if (!p.right && !p.left) padDir = 0;
    // the stick: a small dead zone, full lock just before the edge (small sticks rarely reach it),
    // and a curve so small moves turn gently
    const float DZ = 0.12f, FULL = 0.90f;
    if (fabsf(p.stickX) > DZ) {
        static const float EXPO[3] = {1.0f, 1.6f, 2.2f};
        float m = clampf((fabsf(p.stickX) - DZ) / (FULL - DZ), 0, 1);
        target = (p.stickX > 0 ? 1.0f : -1.0f) * powf(m, 2.0f);       // (less twitchy: a softer centre)
        (void)EXPO;
    }
    else if (p.right || p.left) {
        // the d-pad: holding it winds the wheel on gradually (a tap is a small correction), and at
        // speed it stops near the grip limit instead of slamming on full lock - gentle with no help
        int dir = (p.right ? 1 : 0) - (p.left ? 1 : 0);
        if (dir != padDir) { padDir = dir; padHeld = 0; }
        padHeld += dt;
        float reach = 1.0f;
        if (raceLoaded) {
            const Car& me = race.player();
            float lat = race.playerLatMax > 0 ? race.playerLatMax : 30.0f;
            reach = fmaxf(race.steerFor(me.v, lat * (cfg.help() == 0 ? 1.12f : 1.0f)), 0.12f);
        }
        // Button steering setting: how much lock a tap gives, and how fast holding it winds on
        // (quick: all of it after 0.4 s; smooth: after 0.9 s; extra smooth: after 1.0 s)
        static const float START[3] = {0.35f, 0.18f, 0.17f}, WIND[3] = {1.6f, 0.9f, 0.86f};
        float wind = clampf(START[cfg.padSteer] + padHeld * WIND[cfg.padSteer] * padSlowBoost(), 0, 1);
        target = dir * reach * wind;
        digital = true;
    }
    else if (cfg.tilt && p.hasTilt) {
        // tilt steering: turn the console like a wheel; the angle when driving began is straight ahead
        if (!tiltCal) { tiltBase = p.tilt; tiltCal = true; }
        static const float RANGE[4] = {1, 0.62f, 0.44f, 0.30f};       // radians for full lock
        float a = (p.tilt - tiltBase) * (cfg.tiltInvert ? -1.0f : 1.0f);
        a = fabsf(a) < 0.03f ? 0 : a - (a > 0 ? 0.03f : -0.03f);
        target = clampf(a / RANGE[cfg.tilt], -1, 1);
    }
    // how fast the wheel follows the input: quick at low speed, calmer as the speed builds (an F1 car
    // at 300 km/h needs only a touch of lock), always quicker back to the centre
    float vk = raceLoaded ? clampf(race.player().v / 85.0f, 0, 1) : 0;
    float rate = (fabsf(target) > fabsf(steer) && target * steer >= 0) ? 4.2f - 2.0f * vk : 6.5f - 2.0f * vk;
    if (digital && fabsf(target) > fabsf(steer) && target * steer >= 0) {     // the d-pad winds on more slowly
        static const float ON[3] = {3.0f, 2.1f, 2.05f}, ONV[3] = {1.6f, 1.1f, 1.07f};
        rate = (ON[cfg.padSteer] - ONV[cfg.padSteer] * vk) * padSlowBoost();
    } else if ((digital || (padLast && target == 0)) && cfg.padSteer) {
        // letting go of (or swapping) the d-pad: the wheel unwinds gently instead of snapping straight
        static const float OFF[3] = {6.5f, 1.8f, 1.8f};
        rate = OFF[cfg.padSteer] - 0.6f * vk;
    }
    if (digital) padLast = true; else if (target != 0 || fabsf(steer) < 0.01f) padLast = false;
    steer += clampf(target - steer, -rate * dt, rate * dt);
    // R accelerates and L brakes as well as the bound buttons (only while driving)
    // The buttons are on/off, a driver's foot isn't: a held throttle button opens it fully in 0.25 s
    // (like a firm squeeze -- an instant 0 -> 100 % is what kicks the rear out of a slow corner, and a
    // button can't do anything else), and the brake button reaches full pressure in 0.12 s. Letting go
    // is quicker: 0.08 s off the throttle, 0.1 s off the brake. The stick and triggers are unchanged.
    {
        bool tb = held(p, ACT_ACCEL) || p.r, bb = held(p, ACT_BRAKE) || p.l;
        thrBtn = tb ? fminf(1.0f, thrBtn + dt * 4.0f) : fmaxf(0.0f, thrBtn - dt * 12.5f);
        brkBtn = bb ? fminf(1.0f, brkBtn + dt * 8.5f) : fmaxf(0.0f, brkBtn - dt * 10.0f);
    }
    float thr = fmaxf(thrBtn, p.stickY < -0.4f ? -p.stickY : 0);
    float brk = fmaxf(brkBtn, p.stickY > 0.4f ? p.stickY : 0);
    // PC controller triggers (Moonlight on the Vita: map L2 / R2 to the rear touch pad): analogue brake / throttle
    thr = fmaxf(thr, p.trigR); brk = fmaxf(brk, p.trigL);
    int shift = (bindPressed(p, ACT_GEAR_UP) ? 1 : 0) - (bindPressed(p, ACT_GEAR_DOWN) ? 1 : 0);
    race.steerHelp = cfg.help();
    // managing: the buttons give the team's orders, never the car's controls (whatever they are bound to)
    if (manage) { thr = brk = 0; shift = 0; steer = 0; thrBtn = brkBtn = 0; }
    if (race.qte.on) { thr = 0; brk = 0; shift = 0; }
    // time: 60 steps a second; sped up by taking more (and at 4x+ longer) steps per frame
    int accel = (int)race.timeAccel;
    float STEP = accel >= 4 ? 1.0f / 30.0f : 1.0f / 60.0f;
    accum += dt * accel;
    int guard = 0;
    std::vector<int> events;
    while (accum >= STEP && guard++ < 40) {
        race.spinsOn = cfg.help() < 2;            // steering help Strong: no slides or spins at all
        race.update(STEP, steer, thr, brk, shift, aiDrivesPlayer);
        if (race.newRecord) { race.newRecord = false; char gp[64]; ghostPath(gp, sizeof gp); race.saveGhost(gp); if (race.set.timeTrial && !simRun) trophies.award(TR_TT_RECORD); }
        checkLapRecord();
        events.insert(events.end(), race.sfxEvents.begin(), race.sfxEvents.end());
        shift = 0; accum -= STEP;
        if (race.playerAtBox() || race.inGarage() || race.over) { accum = 0; break; }
    }
    race.sfxEvents = events;
    replayRecord();
    checkRival(dt);
    // trophies during the race
    if (race.session == SES_RACE) {
        if (race.time < 2 || gridPos == 0) gridPos = me.position;
        if (race.nightLevel() > 0.25f || TRACKS[race.set.track].floodlit) sawNight = true;

        if (race.qte.on) qteWasOn = true;
        else if (qteWasOn) {
            // a manual stop just ended
            qteWasOn = false;
            if (race.qte.miss == 0 && race.qte.good == 0 && race.qte.perfect > 0) trophies.award(TR_PERFECT_STOP);
            if (me.pitTotal > 0 && me.pitTotal < 4.0f && me.wear < 0.01f) trophies.award(TR_QUICK_STOP);
        }
    }
    raceEvents();
    raceAudio();
    if (race.playerAtBox()) {
        if (aiDrivesPlayer) race.releasePlayer();
        else if (pitPlanSel >= 0) pitPlanApply();      // [walk] a pit plan was called: the stop just runs it
        else { screen = SCR_TEAM; sel = 5; race.timeAccel = 1; sound::silence(); sound::radio("16_box"); }   // (on RELEASE THE CAR)
    }
    if (race.inGarage()) { screen = SCR_GARAGE; setupSel = SR_DRIVE; race.timeAccel = 1; sound::silence(); if (walkMenus) walkPitBegin(true); }   // [walk] climbs out
    if (race.over) finishRace();
}

// records: a new best lap of the player's (not the AI's driving) in the race, qualifying or a time
// trial goes in the table; a personal best or a class record gets a message
void Game::checkLapRecord() {
    if (!raceLoaded || race.cars.empty() || aiDrivesPlayer || simRun) return;   // (the simulator keeps its own best: simbest.txt)
    const Car& me = race.player();
    if (me.bestLap <= 0 || me.bestLap == recSeen || !race.track.def) return;
    recSeen = me.bestLap;
    int ses = race.set.timeTrial ? REC_TT : race.session == SES_QUALI ? REC_QUALI : race.session == SES_RACE ? REC_RACE : -1;
    if (ses < 0) return;                         // (practice laps aren't kept)
    char dn[24]; Race::driverName(me, me.driver, dn, sizeof dn, true);
    if (me.driver == 0) snprintf(dn, sizeof dn, "You");
    int r = records::submit(race.track.def->id, me.def->id, me.def->cls, ses, race.wet > 0.3f, me.bestLap, dn);
    if (r && !race.set.timeTrial) {              // (a time trial already says "NEW RECORD")
        char t[16], m[64]; formatTime(t, me.bestLap);
        snprintf(m, sizeof m, r == 2 ? "Class record: %s" : "Personal best here: %s", t);
        race.message(m, RGBA(200, 140, 255), r == 2 ? RADIO_CLASS_RECORD : RADIO_PB);
    }
}

// career: the engineer keeps you posted on the season's rival -- when the order between you changes
// (at most every 90 s, sooner if one of you passes the other), and if they retire
void Game::checkRival(float dt) {
    rivalMsgT -= dt;
    if (!careerMode || !career.active || !raceLoaded || race.cars.empty() || race.session != SES_RACE || race.set.timeTrial || !career.cur.rivalNum) return;
    // managing: the team's car running higher in the class is the one measured against the rival
    bool mgr = race.managing();
    const Car* mep = &race.player();
    if (mgr) for (int k = 0; k < 2; k++) {
        int ti = race.teamCar(k);
        if (ti >= 0 && !race.cars[ti].rel.retired && (mep->rel.retired || race.cars[ti].position < mep->position)) mep = &race.cars[ti];
    }
    const Car& me = *mep;
    const Car* rv = nullptr;
    for (auto& c : race.cars) if (!c.player && !c.mgr.team && c.number == career.cur.rivalNum) rv = &c;
    if (!rv || me.lap < 1) return;
    char m[80];
    const char* nm = career.rivalName();
    if (rv->rel.retired) {
        if (!rivalOutSaid) { rivalOutSaid = true; snprintf(m, sizeof m, "Your rival %s #%d is out of the race", nm, rv->number); race.message(m, RGBA(120, 230, 120), RADIO_RIVAL_OUT); }
        return;
    }
    int mp = 1, rp = 1;
    for (auto& o : race.cars) if (o.def->cls == me.def->cls) { if (o.position < me.position) mp++; if (o.position < rv->position) rp++; }
    int diff = mp - rp;                       // > 0: the rival is ahead by that many places
    if (diff == rivalLastDiff) return;
    bool flipped = rivalLastDiff != 999 && (rivalLastDiff > 0) != (diff > 0);
    if (rivalMsgT > 0 && !flipped) return;
    rivalLastDiff = diff; rivalMsgT = 90;
    int k = diff > 0 ? diff : -diff;
    const char* pl = k == 1 ? "" : "s";
    if (mgr) {      // (the pit wall: our car by its number)
        if (diff > 0 && flipped) snprintf(m, sizeof m, "Rival %s #%d is past our #%d, %d place%s ahead", nm, rv->number, me.number, k, pl);
        else if (diff > 0) snprintf(m, sizeof m, "Rival %s #%d is %d place%s ahead of our #%d", nm, rv->number, k, pl, me.number);
        else if (flipped) snprintf(m, sizeof m, "Our #%d is past rival %s #%d, %d place%s clear", me.number, nm, rv->number, k, pl);
        else snprintf(m, sizeof m, "Our #%d is %d place%s ahead of rival %s #%d", me.number, k, pl, nm, rv->number);
    }
    else if (diff > 0 && flipped) snprintf(m, sizeof m, "Rival %s #%d is past you, %d place%s ahead", nm, rv->number, k, pl);
    else if (diff > 0) snprintf(m, sizeof m, "Rival %s #%d is %d place%s ahead", nm, rv->number, k, pl);
    else if (flipped) snprintf(m, sizeof m, "You're past rival %s #%d, %d place%s clear", nm, rv->number, k, pl);
    else snprintf(m, sizeof m, "You're %d place%s ahead of rival %s #%d", k, pl, nm, rv->number);
    int rc = diff > 0 ? (flipped ? RADIO_RIVAL_PASSED_US : RADIO_RIVAL_AHEAD) : (flipped ? RADIO_RIVAL_WE_PASSED : RADIO_RIVAL_BEHIND);
    race.message(m, diff > 0 ? RGBA(255, 170, 80) : RGBA(120, 230, 120), rc);
}

void Game::checkRaceTrophies() {
    if (race.session != SES_RACE || race.set.timeTrial || !raceLoaded) return;
    const Car& me = race.player();
    if (me.finished) {
        trophies.award(TR_FIRST_RACE);
        int classPos = race.classPosition(me);
        if (classPos <= 3) trophies.award(TR_PODIUM);
        if (classPos <= 10) trophies.award(TR_CLASS_WIN);      // (the points places)
        if (me.position == 1) trophies.award(TR_OVERALL_WIN);      // (first overall: an LMGT3 never manages it)
        if (gridPos > 0 && gridPos - me.position >= 5) trophies.award(TR_COMEBACK);
        bool long20 = race.set.laps >= 10 || race.set.raceMin >= 20;
        if (long20 && me.penalty <= 0 && !me.driveThrough && me.damage() < 0.1f) trophies.award(TR_CLEAN);
        if (classPos == 1 && race.rain > 0.3f) trophies.award(TR_RAIN_WIN);
        if (sawNight) trophies.award(TR_NIGHT);
        const TrackDef& td = TRACKS[race.set.track];
        if (race.set.raceMin <= 0 && race.set.laps >= td.gpLaps) trophies.award(TR_DOUBLE_STINT);      // the full distance
        bool monaco = !strcmp(td.id, "lemans") && (race.set.raceMin >= 60 || race.set.laps >= 10);   // (Le Mans: a long race there)
        if (monaco) trophies.award(TR_LE_MANS);
        if (monaco && classPos == 1) trophies.award(TR_LE_MANS_WIN);
    }
    gridPos = 0; sawNight = false; qteWasOn = false;
}

void Game::finishRace() {
    checkRaceTrophies();
    screen = SCR_RESULTS; sel = 0; t = 0;
    sound::silence(); sound::stopEffects(); sound::loop(0, nullptr, 0);
    if (race.session == SES_RACE && careerMode && career.active) {
        career.afterRace(race, set.weekend ? qualiGrid : std::vector<int>());
        career.save(eraSave("career", career.cls));
    }
    if (race.session == SES_RACE && champMode && champ.active) {
        champ.award(race, set.weekend ? qualiGrid : std::vector<int>());   // pole point only after a qualifying session
        champ.save(eraSave("champ", champ.era()));
        if (champ.over()) {
            int order[48]; int n = champ.standings(race.player().def->cls, order, 48);
            if (n > 0 && champ.e[order[0]].number == race.player().number) trophies.award(TR_CHAMPION);
        }
    }
}

int Game::tapRow(const Pad& p, float x0, float x1, float y0, float step, int n) const {
    if (!(p.touches > 0 && prev.touches == 0)) return -1;
    if (p.tx[0] < x0 || p.tx[0] >= x1) return -1;
    int r = (int)floorf((p.ty[0] - y0) / step);
    return r >= 0 && r < n ? r : -1;
}

void Game::update(float dt, const Pad& p) {
    updateHaptics(dt);           // (last frame's state: a frame late, nobody feels it)
    t += dt;
    if (screen != SCR_RACE) tiltCal = false;          // re-centre tilt steering whenever driving starts again
    noteT -= dt;
    // a save that came back from its backup (savebak.h): said for a few seconds over whatever screen this is
    {
        char what[24];
        if (savebak::restored(what, sizeof what)) { snprintf(restoreMsg, sizeof restoreMsg, "Your %s was damaged: restored from the backup", what); restoreT = 5; }
        restoreT -= dt;
    }
    if (captionT > 0) captionT -= dt;
    hqVoice();                                        // (the team principal, at headquarters)
    bool any = p.cross || p.circle || p.square || p.triangle || p.start || p.select || p.up || p.down || p.left || p.right || p.l || p.r;
    idle = any ? 0 : idle + dt;
    // menu steps: the d-pad or the left stick, with repeat while held (nav.h)
    navRep.update(p, dt, navDx, navDy);
    int dy = navDy, dx = navDx;
    bool ok = pressed(p, &Pad::cross), back = pressed(p, &Pad::circle);
    switch (screen) {
    case SCR_INTRO:
        introUpdate(dt, any && t > 0.6f && !(prev.cross || prev.circle || prev.start));
        break;
    case SCR_LOADING:
        loadStep();
        break;
    case SCR_TITLE:
        // [walk] the main menu is walked round: each item at its station in the garage (walk.cpp);
        // the old list is the station at the main menu monitor (O from it: back on foot)
        if (walkMenus && !walkList) {
            int id = updateWalkHub(dt, p);
            dy = 0; ok = id >= 0; back = id == -2;
            if (ok) sel = id;
            if (!ok && !back) { if (cfg.attractOn && idle > cfg.attract && !aiDrivesPlayer) { idle = 0; introBegin(1); } break; }
        } else if (walkMenus && back) { walkList = false; break; }
        if (dy) {
            // TIME TRIAL (id 6) is shown second; the other items keep their ids
            int pos = 0; for (int i = 0; i < TITLE_N; i++) if (TITLE_ORDER[i] == sel) pos = i;
            sel = TITLE_ORDER[(pos + dy + TITLE_N) % TITLE_N];
        }
        if (back) {                       // O: back to the headquarters (its team computer picks the class)
            screen = SCR_HQ; walker.scene = -1;
            hqSel = era; t = 0; break;
        }
        if (cfg.attractOn && idle > cfg.attract && !aiDrivesPlayer) { idle = 0; introBegin(1); break; }
        if (ok || (pressed(p, &Pad::start) && !(walkMenus && !walkList))) {
            t = 0;
            ttMode = sel == 6;
            if (sel == 0 || sel == 6) {
                champMode = false; careerMode = false; screen = SCR_TRACK;
                sel = 0; for (int k2 = 0; k2 < ERA_ROUNDS; k2++) if (eraTrack(era, k2) == set.track) sel = k2;
            }
            else if (sel == 1) {
                champMode = true;
                if (champ.load(eraSave("champ", era))) { screen = SCR_CHAMP; sel = 0; }
                else { champ.active = false; screen = SCR_CAR; sel = CARS[set.car].era == era ? set.car : eraFirstCar(era); }
            } else if (sel == 2) {
                champMode = false; careerMode = true; careerPage = 0;
                if (career.load(eraSave("career", era))) { career.apply(); careerLivery(); screen = SCR_CAREER; sel = 0; }
                else { career.active = false; newCls = era; screen = SCR_CAREER_NEW; sel = 0; }
            } else if (sel == 3) { screen = SCR_LOAD; sel = 0; }
            else if (sel == 4) { screen = SCR_OPTIONS; optionsFrom = SCR_TITLE; sel = 0; optCat = -1; }
            else if (sel == 5) screen = SCR_HELP;
            else if (sel == 7) { screen = SCR_TROPHIES; sel = 0; }
            else if (sel == 8) {
                screen = SCR_SHOWROOM;
                showroomCar = CARS[set.car].era == era ? set.car : eraFirstCar(era);
                showYaw = 0.6f; showDist = 5.2f; showSpin = true;
            } else if (sel == 9) { screen = SCR_HQ; hqSel = era; walker.scene = -1; t = 0; }   // the headquarters (its computer picks the class)
            else if (sel == 11) photosOpen(SCR_TITLE);
            else if (sel == 12) startPitPractice();
            else if (sel == 10) { screen = SCR_RECORDS; recFrom = SCR_TITLE; recTrack = set.track; recSes = 0; recCls = era; }
        }
        break;
    case SCR_PHOTOS:
        updatePhotos(p, dx ? dx : (pressed(p, &Pad::r) ? 1 : (pressed(p, &Pad::l) ? -1 : 0)), back || pressed(p, &Pad::start));
        break;
    case SCR_RECORDS: {
        // left / right: the track; up / down: the session; L / R: the class
        if (dx) recTrack = (recTrack + dx + TRACK_COUNT) % TRACK_COUNT;
        if (dy) recSes = (recSes + dy + REC_SESSIONS + 1) % (REC_SESSIONS + 1);   // (+1: the simulator's page)
        if (pressed(p, &Pad::l) || pressed(p, &Pad::r)) recCls = (recCls + 1) % ERA_COUNT;
        if (back || ok) {
            if (recFrom == SCR_RND) { screen = SCR_RND; walker.scene = -1; simBack = true; t = 0; break; }
            if (recFrom == SCR_HQ) { screen = SCR_HQ; t = 0; }
            else { screen = SCR_TITLE; sel = 10; t = 0; }
        }
        break;
    }
    case SCR_HQ:
        if (walkMenus) { updateWalkHQ(dt, p); break; }      // [walk] the lobby on foot (walk.cpp)
        // team headquarters from the menu: the class pick on the computer's monitor
        if (dx) hqSel = (hqSel + dx + ERA_COUNT) % ERA_COUNT;
        if (cfg.attractOn && idle > cfg.attract && !aiDrivesPlayer) { idle = 0; introBegin(1); break; }
        if ((ok || pressed(p, &Pad::start)) && t > 0.3f) { chooseEra(hqSel); principal("hq_chosen"); screen = SCR_TITLE; sel = 0; t = 0; }   // X picks the class
        else if (back && t > 0.3f) { hqSel = era; screen = SCR_TITLE; sel = 0; t = 0; }                           // O: the main menu, class unchanged
        break;
    case SCR_SHOWROOM: {
        // left / right: the era's teams; L / R: the era; the sticks walk the camera round; up / down: closer
        int e = CARS[showroomCar].era, k = showroomCar - eraFirstCar(e);
        if (dx) showroomCar = eraFirstCar(e) + (k + dx + TEAMS_PER_ERA) % TEAMS_PER_ERA;
        int de = (pressed(p, &Pad::r) ? 1 : 0) - (pressed(p, &Pad::l) ? 1 : 0);
        if (de) { e = (e + de + ERA_COUNT) % ERA_COUNT; showroomCar = eraFirstCar(e) + k; }
        float turn = fabsf(p.rstickX) > 0.1f ? p.rstickX : 0;            // the right stick walks the camera round
        if (turn != 0) { showSpin = false; showYaw += turn * dt * 1.6f; }
        else if (showSpin) showYaw += dt * 0.22f;
        if (p.up) showDist = fmaxf(3.4f, showDist - dt * 2.5f);
        if (p.down) showDist = fminf(6.4f, showDist + dt * 2.5f);
        if (pressed(p, &Pad::triangle)) showSpin = !showSpin;
        if (back) { screen = SCR_TITLE; sel = 8; t = 0; }
        break;
    }
    case SCR_REEL:
        reelSwitch -= dt;
        if (reelSwitch <= 0) {
            // follow a different car every 12 s: usually one in a fight for position
            reelSwitch = 12;
            int best = rand() % (int)race.cars.size(); float gap = 1e9f;
            for (int k = 0; k < 6; k++) {
                int i = rand() % (int)race.cars.size();
                for (auto& o : race.cars) {
                    float g = o.total - race.cars[i].total;
                    if (&o != &race.cars[i] && g > 0 && g < gap) { gap = g; best = i; }
                }
            }
            reelFocus = best;
        }
        accum += dt;
        while (accum >= 1.0f / 60) { race.update(1.0f / 60, 0, 0, 0, 0, true); if (race.playerAtBox()) race.releasePlayer(); accum -= 1.0f / 60; }
        race.sfxEvents.clear(); race.radioPending = -1;
        if (any && t > 0.5f) { leaveRace(); screen = SCR_TITLE; sel = 0; t = 0; idle = 0; break; }
        if (race.over || t > 150) { startReel(); t = 0; }
        break;
    case SCR_HELP:
        if (ok || back) { screen = SCR_TITLE; sel = 5; t = 0; }
        break;
    case SCR_REPLAY: updateReplay(dt, p); break;
    case SCR_PHOTO: updatePhoto(dt, p); break;
    case SCR_TROPHIES:
        if (ok || back) { screen = SCR_TITLE; sel = 7; t = 0; }
        break;
    case SCR_LOAD:
        sel = (sel + dy + 4) % 4;
        if (back || (ok && sel == 3)) { screen = SCR_TITLE; sel = 3; t = 0; break; }
        if (ok) {
            if (!loadSlot(sel)) { snprintf(note, sizeof note, "Slot %d is empty", sel + 1); noteT = 2; }
        }
        break;
    case SCR_CHAMP:
        sel = (sel + dy + 3) % 3;
        if (back || (ok && sel == 2)) { screen = SCR_TITLE; sel = 1; t = 0; break; }
        if (ok && sel == 1) { champ.active = false; screen = SCR_CAR; sel = set.car; t = 0; break; }
        if (ok && sel == 0) {
            if (champ.over()) { champ.active = false; screen = SCR_CAR; sel = set.car; t = 0; break; }
            set = champ.roundSettings();
            qualiGrid.clear();
            startRace();
        }
        break;
    case SCR_CAREER: case SCR_CAREER_NEW: case SCR_LIVERY:
        updateCareer(dx, dy, ok, back, pressed(p, &Pad::square));
        break;
    case SCR_TRACK:
        // the ten circuits of the era picked at headquarters
        sel = (sel + dy + ERA_ROUNDS) % ERA_ROUNDS;
        if (ok) {
            set.track = eraTrack(era, sel);
            if (CARS[set.car].era != era) set.car = eraFirstCar(era);
            screen = SCR_CAR; sel = set.car; t = 0;
        }
        if (back) { screen = SCR_TITLE; sel = ttMode ? 6 : 0; t = 0; }
        break;
    case SCR_CAR: {
        // the ten teams of the era picked at headquarters (sel is the CARS index)
        int e = era, k = sel % TEAMS_PER_ERA;
        k = (k + dy + TEAMS_PER_ERA) % TEAMS_PER_ERA;
        sel = eraFirstCar(e) + k; era = e;
        if (dy) t = 0;
        if (ok && ttMode) { set.car = sel; t = 0; startSession(SES_PRACTICE); break; }   // time trial: straight to the garage
        if (ok) {
            set.car = sel; screen = SCR_SETTINGS; sel = 13; t = 0; setupPage = false;
            if (setups.get(set.track, CARS[set.car].era, set.setup, race.playerChassis)) { snprintf(note, sizeof note, "Your %s setup is loaded", TRACKS[set.track].name); noteT = 2.5f; }
        }
        if (back) {
            if (champMode) { screen = SCR_TITLE; sel = 1; }
            else { screen = SCR_TRACK; sel = 0; for (int k2 = 0; k2 < ERA_ROUNDS; k2++) if (eraTrack(era, k2) == set.track) sel = k2; }
            t = 0;
        }
        break;
    }
    case SCR_SETTINGS: {
        if (setupPage) {
            // the diagnostics computer: car setup
            if (updateSetup(dx, dy, ok, back, false)) { setupPage = false; sel = 14; }
            break;
        }
        const int ROWS = 15;
        sel = (sel + dy + ROWS) % ROWS;
        if (ok && sel == 14) { setupPage = true; setupSel = 0; break; }
        auto cyc = [&](int v, int n) { return (v + dx + n) % n; };
        int li = 0, oi = 0, ei = 0;
        for (int i = 0; i < LENGTH_N; i++) if ((set.raceMin > 0 && LENGTHS[i] == -set.raceMin) || (set.raceMin <= 0 && LENGTHS[i] == set.laps)) li = i;
        for (int i = 0; i < 4; i++) if (OPP[i] == set.opponents) oi = i;
        for (int i = 0; i < 9; i++) if (EVENTH[i] == set.eventHours) ei = i;
        if (dx) {
            if (sel == 0) { int v = LENGTHS[cyc(li, LENGTH_N)]; if (v > 0) { set.laps = v; set.raceMin = 0; } else set.raceMin = -v; }
            if (sel == 1) set.car = eraFirstCar(CARS[set.car].era) + cyc(set.car % TEAMS_PER_ERA, TEAMS_PER_ERA);   // team (the era is set at headquarters)
            if (sel == 2) set.opponents = OPP[cyc(oi, 4)];
            if (sel == 3) set.difficulty = diffStep(set.difficulty, dx);
            if (sel == 4) set.startPos = cyc(set.startPos, 3);
            if (sel == 5) set.startType = (set.startType + (dx < 0 ? 3 : 1)) % 4;   // rolling (the norm), standing, the classic Le Mans start
            if (sel == 6) set.weather = cyc(set.weather, 4);
            if (sel == 7) {      // role: driver with manual stops -> driver, auto crew -> team manager
                int role = mgrMode ? 2 : (set.manualPits ? 0 : 1);
                role = (role + dx + 3) % 3;
                mgrMode = role == 2; set.manualPits = role == 0;
            }
            if (sel == 8) set.manualGears = !set.manualGears;
            if (sel == 9) cam = cyc(cam, CAM_COUNT);
            if (sel == 10) {     // race only -> practice + qualifying -> ... + Hyperpole (WEC)
                int w = !set.weekend ? 0 : (cfg.hyperpole ? 2 : 1);
                w = (w + dx + 3) % 3;
                set.weekend = w > 0; if (w > 0) { cfg.hyperpole = w == 2; cfg.save(); }
            }
            if (sel == 11) {     // practice / qualifying / time trial length: 30 (the minimum) to 60 min, remembered
                static const int M[4] = {30, 40, 50, 60}; int mi = 0; for (int i = 0; i < 4; i++) if (M[i] == set.sessionMin) mi = i;
                set.sessionMin = M[cyc(mi, 4)]; cfg.sessionMin = set.sessionMin; cfg.save();
            }
        }
        if (ok && sel == 13) {
            if (champMode && !champ.active) {
                // a new season with these settings (lap races)
                set.raceMin = 0;
                champ.begin(set); champ.save(eraSave("champ", champ.era()));
                screen = SCR_CHAMP; sel = 0; t = 0;
            } else startRace();
        }
        if (ok && sel == 12) { screen = SCR_CAR; sel = set.car; }
        if (back) { screen = SCR_CAR; sel = set.car; t = 0; }
        break;
    }
    case SCR_RACE:
        if (pitPractice && ppShowing) { ppUpdate(p); break; }   // (the stop's card: X again, O out)
        updateRace(dt, p);
        if (pitPractice && screen == SCR_RACE) ppUpdate(p);
        if (simRun && screen == SCR_RACE) simUpdate();
        break;
    case SCR_SIMRES:
        if (ok || back) { screen = SCR_RND; walker.scene = -1; t = 0; }
        else if (pressed(p, &Pad::square)) { screen = SCR_RECORDS; recSes = REC_SESSIONS; recFrom = SCR_RND; t = 0; }   // every circuit's best
        break;
    case SCR_WALK:
        updateWalkPit(dt, p);      // [walk] on foot in the garage and the pits, or at one of its desks (walk.cpp)
        break;
    case SCR_RND:
        updateWalkRnd(dt, p);      // [walk] on foot in the R&D headquarters: the test rigs (walk.cpp)
        break;

    case SCR_GARAGE: {
        // practice / qualifying: the car is in its garage; the session carries on outside
        {
            int accel = (int)race.timeAccel;
            float STEP = accel >= 4 ? 1.0f / 30 : 1.0f / 60;
            accum += dt * accel;
            int guard = 0;
            while (accum >= STEP && guard++ < 40) { race.update(STEP, 0, 0, 0, 0, false); accum -= STEP; }
        }
        race.sfxEvents.clear();
        sound::silence();
        engUi.update(dt);
        // the setup engineer's offer: X applies it, O leaves the car as it is (before O can pause)
        if (setupTab == 0 && engUi.pending()) {
            if (ok) { if (engUi.accept(set.setup)) setups.put(set.track, CARS[set.car].era, set.setup, race.playerChassis); ok = false; }
            else if (back) { engUi.dismiss(); back = false; }
        }
        if (pressed(p, &Pad::start) || back) { screen = SCR_PAUSE; sel = 0; break; }   // START or O: the pause menu
        if (pressed(p, &Pad::r)) setupTab = (setupTab + 1) % 3;                         // SETUP, WEATHER, TIMING
        if (pressed(p, &Pad::l)) setupTab = (setupTab + 2) % 3;
        if (setupTab == 2 && pressed(p, &Pad::square)) timingOverall = !timingOverall;   // by class <-> overall
        int act = setupTab != 0 ? (ok ? 1 : 0) : updateSetup(dx, dy, ok, back, true);   // (weather tab: X drives out)
        if ((act == 1 || act == 2) && !race.mayDrive()) { race.message("Not in the Hyperpole top ten: watch, or skip the session", RGBA(255, 220, 80)); act = 0; }
        if (act == 1) { race.leaveGarage(set.setup); race.timeAccel = 1; screen = SCR_RACE; R.camInit = false; }
        if (act == 2) { race.flyingLap(set.setup); race.timeAccel = 1; screen = SCR_RACE; R.camInit = false; }
        if (act == 3) { race.timeAccel = 1; race.endSession(); }
        if (race.over) finishRace();
        break;
    }
    case SCR_TEAM: {
        // the pit-stop team screen: the race waits while the plan is made
        Car& me = race.player();
        PitPlan& pl = me.plan;
        // touch: tap a row to pick it; tap the picked row's left / right half to change it, or to do it
        int tr = tapRow(p, 12, 254, 48, 22, 7);
        if (tr >= 0) { if (tr != sel) { sel = tr; dy = 0; } else if (tr <= 4) dx = p.tx[0] < 133 ? -1 : 1; else ok = true; }
        sel = (sel + dy + 7) % 7;
        if (dx) {
            if (sel == 0) { int v = pl.tyres ? pl.tyre + 1 : 0; v = (v + dx + TY_COUNT + 1) % (TY_COUNT + 1); pl.tyres = v > 0; if (v) pl.tyre = v - 1; }
            if (sel == 1 && race.ep().refuel) pl.fuel = clampf(pl.fuel + dx * 0.1f, fmaxf(me.fuel, 0.1f), 1.0f);
            if (sel == 2) pl.repair = !pl.repair;
            if (sel == 3) {      // the driver: stay in, or hand over to a team-mate and run the team from the pit wall
                int k = pl.nextDriver;
                for (int tries = 0; tries < DRIVERS_PER_CAR; tries++) {
                    k = (k + dx + DRIVERS_PER_CAR) % DRIVERS_PER_CAR;
                    if (k == me.driver || me.drv[k].hours < MAX_DRIVE_H - 0.05f) break;      // (one past the 14 h limit can't go in)
                }
                pl.nextDriver = k; pl.swapDriver = k != me.driver; pl.aiDrives = k != 0;
            }
            if (sel == 4) saveSlot = (saveSlot + dx + 3) % 3;
        }
        if (ok && sel == 4) {
            char pth[32]; slotPath(pth, saveSlot, "sav");
            bool okSave = race.save(pth);
            if (champMode && champ.active) { slotPath(pth, saveSlot, "chp"); champ.save(pth); }
            snprintf(note, sizeof note, okSave ? "Saved to slot %d" : "Could not save to slot %d", saveSlot + 1); noteT = 2.5f;
        }
        if (ok && sel == 6) { leaveRace(); screen = SCR_TITLE; sel = 0; t = 0; break; }
        if ((ok && sel == 5) || pressed(p, &Pad::start) || back) {        // (O: back to the race with this plan)
            race.releasePlayer();
            if (!pl.aiDrives) race.timeAccel = 1;
            else { mgrCam = 0; mgrSel = 0; mgrFocus = 1; mgrRow = 0; snprintf(note, sizeof note, "On the pit wall: you're managing the team"); noteT = 3.0f; }
            screen = SCR_RACE;
        }
        break;
    }
    case SCR_PAUSE: {
        if (hudEdit) { updateHudEdit(dt, p); break; }     // Customise HUD (hud.cpp)
        // shown in PAUSE_ORDER; sel holds the item id (7 replay, 8 photo mode, 9 customise HUD)
        int pos = 0; for (int i = 0; i < PAUSE_N; i++) if (PAUSE_ORDER[i] == sel) pos = i;
        int tr = tapRow(p, SCREEN_W / 2 - 100, SCREEN_W / 2 + 100, 74, 16, PAUSE_N);
        if (tr >= 0) { if (tr != pos) { pos = tr; dy = 0; } else if (PAUSE_ORDER[tr] == 2) dx = p.tx[0] < SCREEN_W / 2 ? -1 : 1; else ok = true; }
        sel = PAUSE_ORDER[(pos + dy + PAUSE_N) % PAUSE_N];
        if (ok && sel == 9) { hudEditBegin(); break; }
        if (ok && sel == 7) { replayStart(); break; }
        if (ok && sel == 8) { phFrom = SCR_PAUSE; phYaw = 2.4f; phPitch = 0.25f; phDist = 7; phFov = 50; phHelp = true; screen = SCR_PHOTO; break; }
        if (dx && sel == 2) cam = (cam + dx + CAM_COUNT) % CAM_COUNT;
        if (pressed(p, &Pad::start) || back || (ok && sel == 0)) { screen = SCR_RACE; }   // START / O: back to the race
        else if (ok && sel == 1) startSession(race.session);
        else if (ok && sel == 3) { screen = SCR_OPTIONS; optionsFrom = SCR_PAUSE; sel = 0; optCat = -1; }
        else if (ok && sel == 4 && race.session != SES_RACE) { race.toGarage(); screen = SCR_GARAGE; setupPage = true; setupSel = 0; sound::silence(); if (walkMenus) walkPitBegin(true); }   // [walk]
        else if (ok && sel == 5 && race.session != SES_RACE) { race.endSession(); screen = SCR_RESULTS; sel = 0; t = 0; sound::silence(); }
        else if (ok && sel == 6) { screen = SCR_TITLE; sel = 0; t = 0; leaveRace(); }
        break;
    }
    case SCR_MUSIC: updateMusic(p, dy, ok, back); break;
    case SCR_INTERVIEW: updateInterview(dt, p, dx, dy, ok); break;
    case SCR_OPTIONS:
        if (hudEdit) { updateHudEdit(dt, p); break; }     // Customise HUD from Settings (hud.cpp)
        // fall through
    case SCR_CONTROLS:
    case SCR_REALISM:
        updateOptions(p, dx, dy, ok, back);
        break;
    case SCR_RESULTS:
        if (ok || back || pressed(p, &Pad::start)) {
            if (simRun) { simEnd(false); break; }       // the simulator's run ended from the pause menu: called off
            if (ttMode) { leaveRace(); screen = SCR_TITLE; sel = 6; t = 0; break; }
            if (race.session != SES_RACE) weekendRubber = race.rubber;
            if (race.session == SES_PRACTICE) { startSession(SES_QUALI); break; }
            if (race.session == SES_QUALI && race.hyperpole) { qualiGrid = race.hyperpoleGrid(qualiGrid); hpNext = false; startSession(SES_RACE); break; }
            if (race.session == SES_QUALI) {
                qualiGrid = race.qualifyingOrder();
                // WEC: the top ten of each class go on to Hyperpole, which sets the front of the grid
                if (cfg.hyperpole && set.weekend && !ttMode) {
                    race.hyperpoleField(hpField, hpBest);
                    if (!hpField.empty()) { hpNext = true; startSession(SES_QUALI); break; }
                }
                startSession(SES_RACE); break;
            }
            // the podium: the top three of the player's class
            screen = SCR_PODIUM; t = 0; bits.clear();
            sound::musicPodium(true);
            sound::loop(1, "podium_crowd", 0.5f);
        }
        break;
    case SCR_PODIUM: {
        // champagne from the top three, confetti from above
        if (t > 2.5f && t < 9) {
            static bool popped = false;
            if (!popped) { sound::play("podium_champagne", 0.9f, 0); popped = true; }
            if (t > 8.9f) popped = false;
            for (int k = 0; k < 3; k++) for (int j = 0; j < 3; j++) {
                float dir = k == 1 ? 1.0f : (k == 2 ? -1.0f : (j & 1 ? 1.0f : -1.0f));
                Bit b{podiumScr[k][0], podiumScr[k][1], dir * (float)(40 + rand() % 90), -(float)(120 + rand() % 120), 1.6f, RGBA(255, 245, 200, 200), 0};
                bits.push_back(b);
            }
        }
        for (int j = 0; j < 3; j++) {
            static const u32 CC[5] = {RGBA(255, 80, 80), RGBA(255, 220, 60), RGBA(80, 200, 255), RGBA(120, 255, 120), RGBA(255, 140, 220)};
            Bit b{(float)(rand() % SCREEN_W), -6, (float)(rand() % 40 - 20), (float)(30 + rand() % 50), 9, CC[rand() % 5], 1};
            bits.push_back(b);
        }
        for (auto& b : bits) {
            b.life -= dt; b.x += b.vx * dt; b.y += b.vy * dt;
            if (b.kind == 0) b.vy += 260 * dt; else b.vx += sinf(t * 3 + b.y * 0.05f) * 30 * dt;
        }
        bits.erase(std::remove_if(bits.begin(), bits.end(), [](const Bit& b) { return b.life <= 0 || b.y > SCREEN_H + 10; }), bits.end());
        if (bits.size() > 700) bits.erase(bits.begin(), bits.begin() + 100);
        if ((ok || back || pressed(p, &Pad::start)) && t > 1.0f) {
            sound::loop(1, nullptr, 0);
            sound::musicPodium(false);
            qualiGrid.clear();
            bool interview = careerMode && career.active;
            if (interview) interviewBegin();            // (reads the race before it goes)
            leaveRace();
            if (interview) { screen = SCR_INTERVIEW; t = 0; }   // the reporter, then the career screen
            else if (careerMode && career.active) { screen = SCR_CAREER; careerPage = 0; sel = 0; }
            else if (champMode && champ.active) { screen = SCR_CHAMP; sel = 0; }
            else { screen = SCR_TITLE; sel = 0; }
            t = 0;
        }
        break;
    }
    }
}

// ------------------------------------------------------------------ drawing
void Game::drawMenuBack(const char* title) {
    gfx::setDepthTest(false); gfx::setBlend(true);
    gfx::drawFill2D(0, 0, SCREEN_W, 34, RGBA(0, 0, 0, 150));
    gfx::drawFill2D(0, 34, SCREEN_W, 2, ACC);
    R.font.draw(14, 6, title, WHITE, 1.4f);
    R.font.drawRight(SCREEN_W - 12, 12, "ENDURANCE MOTOR RACING 2.0", DIM, 0.75f);
    gfx::drawFill2D(0, SCREEN_H - 20, SCREEN_W, 20, RGBA(0, 0, 0, 150));
}

void Game::drawRaceView() {
    const Car& me = race.player();
    bool manage = (me.plan.aiDrives && !aiDrivesPlayer && screen != SCR_RESULTS) || screen == SCR_REEL;
    gfx::beginFrame(R.skyColour(race));
    Camera c;
    int mode = manage ? CAM_TV : cam;
    bool wall = manage && mgrCam == 0 && screen != SCR_REEL;
    // the manager's dashcam (only when managing): on the dash of the car selected with L / R
    bool dash = manage && mgrCam == 2 && screen == SCR_RACE || (manage && mgrCam == 2 && (screen == SCR_PAUSE || screen == SCR_TEAM));
    int watch = race.playerIdx;
    if (manage && screen != SCR_REEL) { int w = race.teamCar(mgrSel); if (w >= 0) watch = w; }
    // pit stops and the garage moves: the cinematic camera (Settings)
    bool cine = !manage && screen != SCR_REEL && screen != SCR_RESULTS && cfg.pitCam == 0 && me.pit == PIT_STOP && !aiDrivesPlayer;
    if (cine) { mode = CAM_TV + 1; c = R.cinematicCamera(race, me, race.time); }
    else if (wall) c = pitWallCamera();
    else if (dash) c = R.dashCamera(race, watch, 1.0f / 60);
    else if (mode == CAM_TV) c = R.tvCamera(race, screen == SCR_REEL ? reelFocus : watch, 1.0f / 60);
    else {
        // the real frame time (the camera's smoothing is frame-rate independent: 30, 60 or 144 fps alike)
        static double camLast = 0; double now = sys::timeSec();
        float cdt = camLast > 0 ? (float)(now - camLast) : 1.0f / 60; camLast = now;
        if (cdt > 0.1f) cdt = 0.1f;
        c = R.camera(race, mode, screen == SCR_RACE ? cdt : 0, held(prev, ACT_LOOK_BACK) && screen == SCR_RACE && !race.qte.on);
    }
    if (screen == SCR_REPLAY || screen == SCR_PHOTO) { c = viewCam; mode = viewMode; cine = false; wall = false; dash = false; }
    bool cockpit = mode == CAM_COCKPIT;
    if (dash) { R.mirrorsLive = false; R.drawDashcam(race, watch, c); }   // (no stale mirror pictures from the last drive)
    else {
    // (the PC) the side mirrors' pictures first, from the car's cockpit or behind it
    if (mode == CAM_COCKPIT || mode == CAM_CHASE || mode == CAM_FAR) R.drawSideMirrors(race, me, c, cockpit);
    else R.mirrorsLive = false;
    R.drawScene(race, c, cockpit);
    R.drawMarshalFlags(race, c);
    // in the car the cabin's night darkness goes over the whole screen, so the outside gets less here
    R.drawNight(race, cockpit ? R.cabinDark(race) : 0);
    }
    if (!cockpit && !dash) {
        // lights after the darkness, so they glow
        M4 proj = M4::perspective(c.fov, (float)SCREEN_W / SCREEN_H, 0.8f, 1600.0f), view = M4::lookDir(V3(0, 0, 0), c.fwd, c.up);
        gfx::setProjection(proj); gfx::setView(view);
        gfx::setFog(false, 0, 1, 0);
        R.drawBeam(race, c);
        R.drawEffects(race, c);
    }
    if (wall && !cine) drawPitWall(c);
    R.sheltered = race.inGarage();             // sat in the car in the garage: under the roof, no rain
    if (cockpit) {
        // the headlight beam and the cars' lamps, smoke and sparks BEFORE the cabin, while the world's depth
        // is still there: trees, barriers and cars hide them, and the cabin (drawn over, on a cleared depth
        // buffer) covers what is behind the dash. Drawn after the cabin they showed through everything.
        // (With real light, the PC, the lamps light the road themselves and drawBeam draws nothing.)
        M4 proj = M4::perspective(c.fov, (float)SCREEN_W / SCREEN_H, 0.8f, 1600.0f), view = M4::lookDir(V3(0, 0, 0), c.fwd, c.up);
        gfx::setProjection(proj); gfx::setView(view); clip::setMatrices(proj, view);
        gfx::setFog(false, 0, 1, 0);
        gfx::setDepthTest(true);
        R.drawBeam(race, c);
        R.drawEffects(race, c, false);         // (from the seat we don't see our own lamps)
        R.drawRain(race, true);                // behind the cabin: rain only outside the car
        R.drawCockpit(race, c);
    }
    R.drawWeather(race, cockpit);
    R.sheltered = false;
    // PS Vita / PS3: rear-view mirror strip at the top (a second, lighter view of the scene); off while the
    // start lights show, in the pit-stop cinematics, and when automatic quality has had to step in
    if (gfx::highDetail() && cfg.mirror && autoLevel < 2 && !perf.potato && !manage && !cine && !wall && (screen == SCR_RACE || screen == SCR_PAUSE) && race.countdown <= 0 && race.time > 1.5f) {
        // (its place and size: the custom HUD's; the frame is 2 units round the picture)
        HudBox mb = R.hudScreenBox(race, HUD_MIRROR); float ms = cfg.hud[HUD_MIRROR].pct / 100.0f;
        const float MX = floorf(mb.x + 2 * ms), MY = floorf(mb.y + 2 * ms), MW = floorf(144 * ms), MH = floorf(32 * ms);
        if (gfx::beginInset(MX, MY, MW, MH, R.skyColour(race))) {
            Camera m;
            float half = me.def->lengthM * 0.5f;
            m.eye = me.pos + me.up * 1.25f - me.fwd * (half - 0.4f);
            m.fwd = norm(me.fwd * -1.0f - me.up * 0.06f);
            m.up = me.up; m.fov = 17;
            Perf keep = perf;
            perf.distance *= 0.22f; perf.lodBias *= 0.5f; perf.scenery = false; perf.effects = false;
            R.sceneAspect = MW / MH; R.sceneMirrorX = true; R.sceneLite = true;
            R.drawScene(race, m, true);
            R.sceneMirrorX = false; R.sceneLite = false;
            perf = keep;
            // the night (and the gloom of rain) over the mirror too, then the lamps of the cars behind
            float dark = clampf(race.nightLevel() * 0.72f + race.rain * 0.18f, 0, 0.95f);
            if (dark > 0.02f) {
                gfx::setDepthTest(false); gfx::setBlend(true); gfx::bindTexture(nullptr);
                gfx::drawFill2D(MX, MY, MW, MH, RGBA(4, 6, 16, (int)(dark * 255)));
                gfx::setDepthTest(true); gfx::setBlend(false);
                M4 proj = M4::perspective(m.fov, MW / MH, 0.8f, 1600.0f), view = M4::lookDir(V3(0, 0, 0), m.fwd, m.up);
                proj.m[0] = -proj.m[0];
                gfx::setProjection(proj); gfx::setView(view); clip::setMatrices(proj, view);
                gfx::setFog(false, 0, 1, 0);
                R.drawEffects(race, m, false);
            }
            R.sceneAspect = (float)SCREEN_W / SCREEN_H;
            gfx::endInset();
            gfx::setDepthTest(false); gfx::setBlend(true); gfx::setFog(false, 0, 1, 0);
            u32 fr = RGBA(15, 15, 18, 255);
            gfx::drawFill2D(MX - 2, MY - 2, MW + 4, 2, fr); gfx::drawFill2D(MX - 2, MY + MH, MW + 4, 2, fr);
            gfx::drawFill2D(MX - 2, MY, 2, MH, fr); gfx::drawFill2D(MX + MW, MY, 2, MH, fr);
            gfx::setBlend(false); gfx::setDepthTest(true);
        }
    }
}

// ------------------------------------------------------------------ team manager (EMR's manager mode)
// L / R pick one of our two cars, up / down an order on its screen on the pit wall, left / right (or X)
// change it. The orders: pace (the engine map), box this lap, the next stop's tyres, fuel and driver,
// the team's strategy on or off, and DRIVE -- get in while the car is stopped in its box.
void Game::updateManager(const Pad& p) {
    int nCars = race.teamCar(1) >= 0 ? 2 : 1;
    // left / right: the focused screen on the pit wall (the timing screen, then our cars); on TV and the
    // dashcam, which have no screens, our cars only
    int fx = navDx;
    if (fx) {
        int lo = mgrCam == 0 ? 0 : 1, n = nCars + 1 - lo;
        mgrFocus = lo + ((mgrFocus - lo + fx) % n + n) % n;
        if (mgrFocus > 0 && mgrFocus - 1 != mgrSel) { mgrSel = mgrFocus - 1; R.tvInit = false; }
    }
    if (mgrFocus > nCars || (mgrCam != 0 && mgrFocus == 0)) mgrFocus = mgrSel + 1;
    if (mgrSel >= nCars) mgrSel = 0;
    // L / R: the focused screen's tab
    if (pressed(p, &Pad::l) || pressed(p, &Pad::r)) mgrTab[mgrFocus] ^= 1;
    if (mgrFocus == 0 || mgrTab[mgrFocus] != 0) return;          // the orders are on a car's ORDERS tab
    const int ROWS = 7;
    if (navDy < 0) mgrRow = (mgrRow + ROWS - 1) % ROWS;
    if (navDy > 0) mgrRow = (mgrRow + 1) % ROWS;
    // X: the next value (or do it: box, DRIVE), Square: the one before
    int dx = (pressed(p, &Pad::cross) ? 1 : 0) - (pressed(p, &Pad::square) ? 1 : 0);
    bool ok = pressed(p, &Pad::cross);
    int idx = race.teamCar(mgrSel);
    if (idx < 0) return;
    Car& c = race.cars[idx];
    if (!dx && !ok) return;
    int step = dx ? dx : 1;
    auto cyc = [&](int v, int lo, int hi) { int n = hi - lo + 1; return lo + ((v - lo + step) % n + n) % n; };
    MgrOrders& o = c.mgr;
    switch (mgrRow) {
    case 0:      // pace: save / normal / push (the engine map)
        c.su.map = cyc(c.su.map, 0, MAP_COUNT - 1);
        mgrRadio(c, 0);                                 // (the radio and the words: walk.cpp)
        break;
    case 1:      // box this lap
        if (c.pit != PIT_NONE || c.finished) break;
        c.wantPit = !c.wantPit;
        mgrRadio(c, 1);                                 // (the radio and the words: walk.cpp)
        break;
    case 2: o.tyre = cyc(o.tyre, -1, TY_COUNT); if (o.tyre >= 0) o.autoStrat = false; mgrRadio(c, 2); break;     // -1 team, TY_COUNT no change
    case 3: { static const int F[5] = {-1, 25, 50, 75, 100}; int k = 0; for (int i = 0; i < 5; i++) if (F[i] == o.fuel) k = i;
              k = ((k + step) % 5 + 5) % 5; o.fuel = F[k]; if (o.fuel >= 0) o.autoStrat = false; mgrRadio(c, 3); break; }
    case 4: o.driver = cyc(o.driver, -1, DRIVERS_PER_CAR - 1); if (o.driver >= 0) o.autoStrat = false; mgrRadio(c, 4); break;
    case 5: o.autoStrat = !o.autoStrat; if (o.autoStrat) o.tyre = o.fuel = o.driver = -1; mgrRadio(c, 5); break;
    case 6:      // DRIVE: only while the car stands in its box
        if (!ok) break;
        if (race.canTakeOver(idx)) {
            race.takeOver(idx);
            mgrSel = 0; R.hdCar = (int)(race.player().def - CARS); R.camInit = false;
            race.timeAccel = 1; accum = 0;
        } else { snprintf(note, sizeof note, "DRIVE: when the car is stopped in its box"); noteT = 2.0f; }
        break;
    }
}

// the dashcam's broadcast graphics: the car, its driver, speed, gear, revs, throttle and brake
void Game::drawDashOverlay(int idx) {
    const Car& c = race.cars[idx];
    gfx::setDepthTest(false); gfx::setBlend(true);
    char b[64], nm[24];
    u32 cc = c.def->cls == CLASS_HYPER ? RGBA(230, 45, 40) : RGBA(255, 150, 30);
    // top left: ONBOARD, the class, the car and its driver
    gfx::drawFill2D(8, 8, 168, 34, RGBA(0, 0, 0, 170));
    gfx::drawFill2D(8, 8, 4, 34, cc);
    R.font.draw(16, 8, "ONBOARD", RGBA(255, 210, 60), 0.62f);
    R.font.draw(66, 8, c.def->cls == CLASS_HYPER ? "HYPERCAR" : "LMGT3", cc, 0.58f);
    snprintf(b, sizeof b, "#%d %s %s", c.number, c.def->make, c.def->model);
    R.font.draw(16, 19, b, WHITE, 0.72f);
    Race::driverName(c, c.driver, nm, sizeof nm);
    snprintf(b, sizeof b, "P%d %s  OVR %d   %s", race.classPosition(c), c.def->cls == CLASS_HYPER ? "HY" : "GT3", c.position, nm);
    R.font.draw(16, 30, b, DIM, 0.58f);
    // bottom right: speed and gear over a rev bar, throttle and brake
    float x = SCREEN_W - 128, y = SCREEN_H - 60;
    gfx::drawFill2D(x, y, 120, 40, RGBA(0, 0, 0, 170));
    snprintf(b, sizeof b, "%d", (int)(c.v * 3.6f + 0.5f));
    R.font.drawRight(x + 70, y + 2, b, WHITE, 1.5f);
    R.font.draw(x + 73, y + 12, "KM/H", DIM, 0.5f);
    snprintf(b, sizeof b, "%d", c.gear); R.font.drawCentre(x + 104, y + 2, c.gear == 0 ? "N" : b, RGBA(255, 220, 60), 1.5f);
    float rpmF = clampf((c.rpm - c.def->idleRpm) / (c.def->maxRpm - c.def->idleRpm), 0, 1);
    gfx::drawFill2D(x + 6, y + 27, 108, 3, RGBA(50, 54, 64));
    gfx::drawFill2D(x + 6, y + 27, 108 * rpmF, 3, rpmF > 0.92f ? RGBA(255, 60, 40) : RGBA(80, 200, 255));
    gfx::drawFill2D(x + 6, y + 33, 52, 3, RGBA(50, 54, 64)); gfx::drawFill2D(x + 6, y + 33, 52 * clampf(c.throttle, 0, 1), 3, RGBA(70, 220, 90));
    gfx::drawFill2D(x + 62, y + 33, 52, 3, RGBA(50, 54, 64)); gfx::drawFill2D(x + 62, y + 33, 52 * clampf(c.brake, 0, 1), 3, RGBA(240, 60, 50));
    // the race clock and our place, top right
    if (race.raceLeft() >= 0) {
        int sec = (int)(race.raceLeft() * race.timeScale);
        snprintf(b, sizeof b, "%d:%02d:%02d", sec / 3600, (sec / 60) % 60, sec % 60);
        gfx::drawFill2D(SCREEN_W - 84, 8, 76, 16, RGBA(0, 0, 0, 170));
        R.font.drawCentre(SCREEN_W - 46, 8, b, WHITE, 0.8f);
    }
    if (c.pit != PIT_NONE) R.font.drawCentre(SCREEN_W / 2, 50, c.pit == PIT_STOP ? "IN THE BOX" : "PIT LANE", RGBA(255, 220, 60), 1.0f);
    gfx::setBlend(false); gfx::setDepthTest(true);
}

const Car* Game::rivalCar() const {
    int n = rivalNum();
    if (!n || !raceLoaded) return nullptr;
    for (const Car& c : race.cars) if (!c.mgr.team && !c.player && c.number == n) return &c;
    return nullptr;
}

void Game::drawManage(bool wall) {
    // team view: the order, our car's status, controls (on the pit wall the screens show all that)
    gfx::setDepthTest(false); gfx::setBlend(true);
    char b[96];
    if (wall) {
        gfx::drawFill2D(0, SCREEN_H - 18, SCREEN_W, 18, RGBA(0, 0, 0, 150));
        static const char* CAMN[3] = {"PIT WALL", "TV", "DASHCAM"};
        if (mgrCam == 0) snprintf(b, sizeof b, "D-PAD screen / order   X SQUARE change   L R tab   TRIANGLE x%d   SELECT %s   O pause", (int)race.timeAccel, CAMN[1]);
        else snprintf(b, sizeof b, "LEFT RIGHT car   UP DOWN order   X SQUARE change   TRIANGLE x%d   SELECT %s   O pause", (int)race.timeAccel, CAMN[(mgrCam + 1) % 3]);
        R.font.drawCentre(SCREEN_W / 2, SCREEN_H - 17, b, DIM, 0.6f);
        gfx::setBlend(false);
        return;
    }
    const Car* rv = rivalCar();
    const u32 RIV = RGBA(255, 150, 60);
    gfx::drawFill2D(SCREEN_W - 150, 72, 144, rv ? 182 : 170, RGBA(0, 0, 0, 150));
    int wi = race.teamCar(mgrSel); if (wi < 0) wi = race.playerIdx;
    const Car& w = race.cars[wi];
    R.font.draw(SCREEN_W - 144, 74, "TEAM VIEW", ACC, 0.8f);
    snprintf(b, sizeof b, "#%d", w.number); R.font.drawRight(SCREEN_W - 10, 74, b, GOLD, 0.8f);
    std::vector<const Car*> order(race.cars.size());
    for (auto& c : race.cars) order[c.position - 1] = &c;
    int first = w.position - 4; if (first < 0) first = 0;
    if (first > (int)order.size() - 8) first = (int)order.size() - 8;
    if (first < 0) first = 0;
    for (int k = 0; k < 8 && first + k < (int)order.size(); k++) {
        const Car& c = *order[first + k];
        float y = 90 + k * 15;
        if (&c == &w) gfx::drawFill2D(SCREEN_W - 148, y, 140, 14, RGBA(110, 70, 12, 200));
        else if (&c == rv) gfx::drawFill2D(SCREEN_W - 148, y, 140, 14, RGBA(70, 34, 14, 200));
        gfx::drawFill2D(SCREEN_W - 128, y + 2, 3, 10, c.def->cls == CLASS_HYPER ? RGBA(230, 45, 40) : RGBA(255, 150, 30));   // the class colour
        u32 tc = c.mgr.team ? GOLD : (&c == rv ? RIV : WHITE);
        snprintf(b, sizeof b, "%2d", c.position); R.font.draw(SCREEN_W - 146, y, b, tc, 0.68f);
        snprintf(b, sizeof b, "#%-3d %s%s", c.number, c.def->make, c.pit != PIT_NONE ? " PIT" : "");
        R.font.draw(SCREEN_W - 122, y, b, tc, 0.68f);
    }
    { char nm[24]; Race::driverName(w, w.driver, nm, sizeof nm);
      static const char* PACE[MAP_COUNT] = {"SAVE", "NORMAL", "PUSH"};
      snprintf(b, sizeof b, "%s %d%%  %s%s", nm, (int)(w.drv[w.driver].fatigue * 100), PACE[w.su.map], w.wantPit ? "  BOX" : ""); }
    R.font.draw(SCREEN_W - 144, 212, b, DIM, 0.62f);
    {   // the stint timer: the run since the last stop, its laps, and the driver's time against the limit
        int s = (int)w.sinceStop, laps = w.lap - w.stopLap; if (laps < 0) laps = 0;
        snprintf(b, sizeof b, "STINT %d:%02d:%02d %dL", s / 3600, (s / 60) % 60, s % 60, laps);
        R.font.draw(SCREEN_W - 144, 226, b, WHITE, 0.62f);
        snprintf(b, sizeof b, "DRV %d:%02d", (int)w.stint / 3600, ((int)w.stint / 60) % 60);
        R.font.drawRight(SCREEN_W - 10, 226, b, w.stint > (MAX_STINT_H - 0.5f) * 3600 ? RGBA(255, 120, 60) : DIM, 0.62f);
    }
    if (rv) {   // the career's rival against the car on screen: its class place, the gap (+ behind us)
        rivalPanelT = 1;
        snprintf(b, sizeof b, "RIVAL #%d P%d", rv->number, race.classPosition(*rv));
        R.font.draw(SCREEN_W - 144, 240, b, RIV, 0.62f);
        if (rv->rel.retired) snprintf(b, sizeof b, "OUT"); else race.gapText(*rv, w, b, sizeof b);
        R.font.drawRight(SCREEN_W - 10, 240, b, b[0] == '+' || rv->rel.retired ? RGBA(120, 230, 120) : WHITE, 0.62f);
    }
    gfx::drawFill2D(0, SCREEN_H - 18, SCREEN_W, 18, RGBA(0, 0, 0, 150));
    snprintf(b, sizeof b, "LEFT RIGHT car   UP DOWN order   X SQUARE change   TRIANGLE x%d   SELECT %s   O pause", (int)race.timeAccel, mgrCam == 2 ? "PIT WALL" : "DASHCAM");
    R.font.drawCentre(SCREEN_W / 2, SCREEN_H - 17, b, DIM, 0.6f);
    gfx::setBlend(false);
}

void Game::drawTeam() {
    const Car& me = race.player();
    const PitPlan& pl = me.plan;
    gfx::setDepthTest(false); gfx::setBlend(true);
    gfx::drawFill2D(0, 0, SCREEN_W, SCREEN_H, RGBA(0, 0, 0, 110));
    drawMenuBack("PIT STOP - TEAM");
    gfx::drawFill2D(8, 42, 250, 206, RGBA(5, 10, 18, 220));
    char v[7][48];
    char nm[24]; Race::driverName(me, pl.nextDriver, nm, sizeof nm);
    snprintf(v[0], 48, "Tyres:  < %s >", pl.tyres ? TYRE_NAME[pl.tyre] : "No change");
    if (race.ep().refuel) snprintf(v[1], 48, "Fuel to:  < %d%% >", (int)(pl.fuel * 100 + 0.5f));
    else snprintf(v[1], 48, "Fuel:  no refuelling (%d%%)", (int)(me.fuel * 100 + 0.5f));
    snprintf(v[2], 48, "Repairs:  < %s >", pl.repair ? "Yes" : "No");
    { const Driver& d = me.drv[pl.nextDriver];
      snprintf(v[3], 48, "Driver:  < %s%s >", pl.nextDriver == 0 ? "You" : nm, pl.nextDriver == me.driver ? " (stays in)" : "");
      (void)d; }
    snprintf(v[4], 48, "Save race:  < Slot %d >", saveSlot + 1);
    snprintf(v[5], 48, "RELEASE THE CAR");
    snprintf(v[6], 48, "Retire to menu");
    for (int i = 0; i < 7; i++) {
        float y = 50 + i * 22;
        if (i == sel) gfx::drawFill2D(12, y - 2, 242, 19, RGBA(255, 150, 40, 200));
        R.font.draw(20, y, v[i], i == sel ? RGBA(20, 20, 20) : (i == 5 ? GOLD : WHITE), 0.82f);
    }
    // (Formula 1: one driver per car, no stints to manage)
    // what the car needs
    gfx::drawFill2D(266, 42, 206, 206, RGBA(5, 10, 18, 220));
    char b[64];
    float y = 48;
    snprintf(b, sizeof b, "P%d   lap %d   stop %d", me.position, me.lap + 1, me.stops); R.font.draw(274, y, b, WHITE, 0.8f); y += 18;
    snprintf(b, sizeof b, "Tyres: %s, %d%% left", TYRE_NAME[me.tyre], (int)((1 - me.wear) * 100)); R.font.draw(274, y, b, DIM, 0.72f); y += 15;
    snprintf(b, sizeof b, "Fuel: %d%%", (int)(me.fuel * 100)); R.font.draw(274, y, b, DIM, 0.72f); y += 15;
    snprintf(b, sizeof b, "Damage: %d%%%s%s", (int)(me.damage() * 100), me.noseOff ? " no nose" : "", me.wingOff ? " no wing" : ""); R.font.draw(274, y, b, me.damage() > 0.3f ? RGBA(255, 120, 60) : DIM, 0.72f); y += 15;
    snprintf(b, sizeof b, "Lap %d of %d", me.lap + 1, race.set.laps); R.font.draw(274, y, b, DIM, 0.72f); y += 15;
    y += 15;
    const char* wx = race.rain < 0.05f ? (race.wet > 0.2f ? "Dry now, track still wet" : "Dry") : (race.rain < 0.5f ? "Light rain" : (race.storm ? "Thunderstorm" : "Heavy rain"));
    snprintf(b, sizeof b, "Weather: %s", wx); R.font.draw(274, y, b, RGBA(140, 190, 255), 0.72f); y += 15;
    snprintf(b, sizeof b, "Engineer: %s tyres", TYRE_NAME[race.bestTyreFor(race.wet) == TY_MEDIUM ? TY_MEDIUM : race.bestTyreFor(race.wet)]); R.font.draw(274, y, b, RGBA(140, 190, 255), 0.72f); y += 15;
    float left = race.raceLeft();
    if (left >= 0) {
        int s = (int)(left * race.timeScale);
        snprintf(b, sizeof b, "Race left: %d:%02d   (clock %02d:%02d)", s / 3600, (s / 60) % 60, (int)race.clockHour(), (int)(race.clockHour() * 60) % 60);
        R.font.draw(274, y, b, DIM, 0.68f); y += 15;
    }
    if (me.driveThrough) { R.font.draw(274, y, "Drive-through still to serve!", RGBA(255, 90, 60), 0.72f); y += 15; }
    if (race.set.manualPits && !pl.aiDrives) { R.font.draw(274, y, "Manual stop: hit the prompts!", GOLD, 0.68f); y += 15; }
    // the drivers: who's fresh, and what a hand-over means
    for (int k = 0; k < DRIVERS_PER_CAR; k++) {
        char dn[24]; Race::driverName(me, k, dn, sizeof dn);
        snprintf(b, sizeof b, "%s%s  tired %d%%  %.1f h", k == me.driver ? "> " : "  ", k == 0 ? "You" : dn, (int)(me.drv[k].fatigue * 100), me.drv[k].hours);
        R.font.draw(274, y, b, k == pl.nextDriver ? GOLD : DIM, 0.62f); y += 13;
    }
    if (pl.aiDrives) R.font.draw(274, y + 2, "Team-mate in: you go to the pit wall", RGBA(120, 200, 255), 0.62f);
    if (noteT > 0) R.font.drawCentre(SCREEN_W / 2, 230, note, GOLD, 0.8f);
    R.font.drawCentre(SCREEN_W / 2, SCREEN_H - 18, "UP/DOWN choose   LEFT/RIGHT change   X select   O release the car", DIM, 0.75f);
}


void Game::draw() {
    if (screen == SCR_INTRO) { drawIntro(); return; }
    if (screen == SCR_INTERVIEW) { drawInterview(); return; }
    if (screen == SCR_LOADING) { drawLoading(); return; }
    if (screen == SCR_PODIUM) { if (raceLoaded) drawPodium(); else { gfx::beginFrame(0); finishFrame(); } return; }
    if (screen == SCR_PHOTOS) { gfx::beginFrame(RGBA(10, 12, 18)); drawPhotos(); finishFrame(); return; }
    if (screen == SCR_SIMRES) { gfx::beginFrame(RGBA(8, 14, 22)); drawSimResult(); finishFrame(); return; }
    if (screen == SCR_GARAGE) { if (raceLoaded) drawGarageView(); else { gfx::beginFrame(0); finishFrame(); } return; }
    if (screen == SCR_WALK) { if (raceLoaded) drawWalkPit(); else { gfx::beginFrame(0); finishFrame(); } return; }   // [walk]
    if (screen == SCR_OPTIONS && hudEdit) {             // Customise HUD from Settings: over the race when paused
        if (optionsFrom == SCR_PAUSE && raceLoaded) drawRaceView();
        else gfx::beginFrame(0);                        // (the editor paints its own sky and road with no race)
        drawHudEdit(); finishFrame(); return;
    }
    if (screen == SCR_RND) { drawWalkRnd(); return; }   // [walk] the R&D headquarters
    bool pausedOptions = isOptionsScreen(screen) && optionsFrom == SCR_PAUSE && raceLoaded;
    if (pausedOptions) { drawRaceView(); drawOptionsFlat(); finishFrame(); return; }
    if (screen == SCR_RACE || screen == SCR_PAUSE || screen == SCR_RESULTS || screen == SCR_TEAM || screen == SCR_REEL || screen == SCR_REPLAY || screen == SCR_PHOTO) {
        if (!raceLoaded) { gfx::beginFrame(0); finishFrame(); return; }
        drawRaceView();
        if (screen == SCR_REPLAY) drawReplayHud();
        if (screen == SCR_PHOTO) {
            // a picture is taken: this frame is drawn with no help box, no "saved" line and no shutter on it
            bool shot = phShot;
            bool help = phHelp, flash = phFlash; char saved[64]; memcpy(saved, phSaved, sizeof saved); float savedT = phSavedT, flashT = phFlashT;
            if (shot) { phHelp = false; phSavedT = 0; phFlash = false; }
            drawPhotoHud();
            if (shot) { phHelp = help; phSavedT = savedT; phFlash = flash; memcpy(phSaved, saved, sizeof saved); phFlashT = flashT; }
        }
        const Car& me = race.player();
        bool manage = me.plan.aiDrives && !aiDrivesPlayer;
        bool cineNow = cfg.pitCam == 0 && me.pit == PIT_STOP && !aiDrivesPlayer;
        bool wallNow = manage && mgrCam == 0 && !cineNow;
        bool dashNow = manage && mgrCam == 2;
        if (screen == SCR_RACE) {
            if (dashNow) { int w = race.teamCar(mgrSel); drawDashOverlay(w >= 0 ? w : race.playerIdx); }
            else if (!wallNow) { R.hudRival = rivalNum(); R.hudManage = manage; R.hudCar = manage ? race.teamCar(mgrSel) : -1; R.drawHUD(race, manage ? CAM_TV : (cineNow ? CAM_COCKPIT : this->cam)); R.hudManage = false; R.hudCar = -1; }   // the pit wall has its own screens
            if (radioOpen && !manage) drawPitRadio();
            if (manage) drawManage(wallNow || dashNow);
            if (cfg.showFps) drawFps();
        }
        if (screen == SCR_REEL) {
            gfx::setDepthTest(false); gfx::setBlend(true);
            const Car& f = race.cars[reelFocus];
            gfx::drawFill2D(10, SCREEN_H - 44, 230, 34, RGBA(0, 0, 0, 160));
            gfx::drawFill2D(10, SCREEN_H - 44, 4, 34, f.def->colour | 0xFF000000u);
            char b[64]; snprintf(b, sizeof b, "P%d  #%d %s %s", f.position, f.number, f.def->make, f.def->model);
            R.font.draw(20, SCREEN_H - 42, b, WHITE, 0.8f);
            R.font.draw(20, SCREEN_H - 26, f.def->team, DIM, 0.66f);
            R.font.drawRight(SCREEN_W - 12, 10, "HIGHLIGHTS", ACC, 1.0f);
            R.font.drawRight(SCREEN_W - 12, 28, TRACKS[race.set.track].name, DIM, 0.7f);
            if ((int)(t * 1.5f) & 1) R.font.drawCentre(SCREEN_W / 2, 12, "PRESS ANY BUTTON", WHITE, 0.85f);
        }
        if (screen == SCR_TEAM) drawTeam();
        if (screen == SCR_PAUSE && hudEdit) drawHudEdit();
        else if (screen == SCR_PAUSE) {
            gfx::setDepthTest(false); gfx::setBlend(true);
            gfx::drawFill2D(0, 0, SCREEN_W, SCREEN_H, RGBA(0, 0, 0, 120));
            gfx::drawFill2D(SCREEN_W / 2 - 100, 46, 200, 186, RGBA(10, 14, 22, 230));
            R.font.drawCentre(SCREEN_W / 2, 52, "PAUSED", WHITE, 1.3f);
            const char* items[PAUSE_N] = {"Resume", "Restart", "", "Settings", "Back to garage", "End session", "Quit to menu", "Replay (last minute)", "Photo mode", "Customise HUD"};
            char cb[40]; snprintf(cb, sizeof cb, "Camera: < %s >", CAMS[this->cam]);
            items[2] = cb;
            for (int k = 0; k < PAUSE_N; k++) {
                int i = PAUSE_ORDER[k];
                u32 col = i == sel ? ACC : ((i == 4 || i == 5) && race.session == SES_RACE ? DIM : WHITE);
                R.font.drawCentre(SCREEN_W / 2, 76 + k * 16, items[i], col, 0.86f);
            }
            if (noteT > 0) R.font.drawCentre(SCREEN_W / 2, 236, note, GOLD, 0.7f);
            else R.font.drawCentre(SCREEN_W / 2, 236, "X select     O resume", DIM, 0.7f);
        }
        if (screen == SCR_RESULTS) {
            gfx::setDepthTest(false); gfx::setBlend(true);
            gfx::drawFill2D(0, 0, SCREEN_W, SCREEN_H, RGBA(0, 0, 0, 150));
            static const char* TITLES[3] = {"PRACTICE RESULTS", "QUALIFYING RESULTS", "RACE RESULTS"};
            const char* const* titles = TITLES;
            static const char* TT_TITLES[3] = {"TIME TRIAL", "TIME TRIAL", "TIME TRIAL"};
            if (race.set.timeTrial) titles = TT_TITLES;
            drawMenuBack(race.hyperpole ? "HYPERPOLE RESULTS" : titles[race.session]);
            std::vector<const Car*> order(race.cars.size());
            for (auto& c : race.cars) order[c.position - 1] = &c;
            const Car* lead = order[0];
            int rows = (int)order.size() < 10 ? (int)order.size() : 10;
            int myRow = race.player().position - 1;
            int first = myRow >= rows ? myRow - rows + 1 : 0;
            R.font.draw(16, 42, "POS  No   CAR                      TIME / GAP        BEST", DIM, 0.75f);
            for (int k = 0; k < rows; k++) {
                const Car& c = *order[first + k];
                char b[96], tm[24], best[16];
                formatTime(best, c.bestLap);
                if (race.session != SES_RACE) {
                    if (c.bestLap <= 0) strcpy(tm, c.pit == PIT_STOP ? "garage" : "no time");
                    else if (&c == lead) formatTime(tm, c.bestLap);
                    else snprintf(tm, sizeof tm, "+%.3f", c.bestLap - lead->bestLap);
                    if (c.bestLap > 0 && c.pit == PIT_STOP) { size_t l = strlen(tm); snprintf(tm + l, sizeof tm - l, " gar"); }
                } else if (c.rel.retired) snprintf(tm, sizeof tm, "DNF %s", RETIRE_SHORT[c.rel.cause < 0 ? MF_COUNT : c.rel.cause]);
                else if (&c == lead) formatTime(tm, c.finishTime - race.greenTime);
                else if (c.finished && c.lap == lead->lap) { float g = c.finishTime + c.penalty - lead->finishTime - lead->penalty; snprintf(tm, sizeof tm, "+%.3f", g); }
                else snprintf(tm, sizeof tm, "+%d lap%s", lead->lap - c.lap, lead->lap - c.lap == 1 ? "" : "s");
                u32 col = c.player ? GOLD : WHITE;
                float y = 58 + k * 18;
                snprintf(b, sizeof b, "%d", c.position); R.font.draw(18, y, b, col, 0.9f);
                snprintf(b, sizeof b, "#%d", c.number); R.font.draw(52, y, b, col, 0.9f);
                snprintf(b, sizeof b, "%s %s", c.def->make, c.def->model); R.font.draw(94, y, b, col, 0.9f);
                R.font.draw(268, y, tm, col, 0.9f);
                R.font.draw(380, y, best, col, 0.9f);
                if (c.penalty > 0 && race.session == SES_RACE) { snprintf(b, sizeof b, "+%.0fs", c.penalty); R.font.draw(450, y + 2, b, RGBA(255, 120, 60), 0.65f); }
            }
            R.font.drawCentre(SCREEN_W / 2, SCREEN_H - 18, race.set.timeTrial ? "X / O  back to the title" : race.session == SES_PRACTICE ? "X / O  go to qualifying" : (race.session == SES_QUALI ? (race.hyperpole ? "X / O  go to the race (top ten set by Hyperpole)" : (cfg.hyperpole && set.weekend ? "X / O  go to Hyperpole (the top ten of each class)" : "X / O  go to the race (grid set by qualifying)")) : "X / O  podium"), DIM, 0.8f);
        }
        finishFrame();
        return;
    }

    drawMenus(lastDt);
}

void Game::updateOptions(const Pad& p, int dx, int dy, bool ok, bool back) {
    if (screen == SCR_REALISM) { updateRealism(dx, dy, ok, back); return; }
    if (screen == SCR_CONTROLS) {
        if (rebinding >= 0) {
            // wait for the buttons to be let go, then take the next one pressed
            int b = firstHeld(p);
            if (!rebindArmed) { if (b < 0) rebindArmed = true; }
            else if (b >= 0) { cfg.rebind(rebinding, b); cfg.save(); rebinding = -1; }
            return;
        }
        int ids[24]; int n = controlRows(ids);
        sel = (sel + dy + n) % n;
        int id = ids[sel];
        if (ok && id < ACT_COUNT) { rebinding = id; rebindArmed = false; }
        else if (pressed(p, &Pad::square) && id < ACT_COUNT) { clearBind(id); cfg.save(); }
        else if (id == CR_HELP && (ok || dx)) { cfg.steerHelp = (cfg.help() + (dx ? dx : 1) + 3) % 3; cfg.save(); }
        else if (id == CR_PADSTEER && (ok || dx)) { cfg.padSteer = (cfg.padSteer + (dx ? dx : 1) + 3) % 3; cfg.save(); }
        else if (id == CR_TILT && (ok || dx)) { cfg.tilt = (cfg.tilt + (dx ? dx : 1) + 4) % 4; cfg.save(); }
        else if (id == CR_TILTDIR && (ok || dx)) { cfg.tiltInvert = !cfg.tiltInvert; cfg.save(); }
        else if (ok && id == CR_RESET) { cfg.resetBinds(); cfg.save(); }
        else if (back || (ok && id == CR_BACK)) { screen = SCR_OPTIONS; optCat = -1; sel = OC_CONTROLS; }
        return;
    }
    if (optCat < 0) {
        // Reset to defaults asked: X puts every setting back as it came (the HUD layout, which has its own
        // reset, and the music left out of the trackside list are kept), O leaves them
        if (resetAsk) {
            if (ok) {
                Config keep = cfg;
                cfg = Config();
                for (int i = 0; i < HUD_COUNT; i++) cfg.hud[i] = keep.hud[i];
                cfg.hudGrid = keep.hudGrid; cfg.mirror = keep.mirror;   // (the mirror is one of the HUD's elements)
                for (int k = 0; k < Config::HUD_SLOTS; k++) {        // (the named layouts are HUD layouts too)
                    for (int i = 0; i < HUD_COUNT; i++) cfg.hudSlot[k][i] = keep.hudSlot[k][i];
                    cfg.slotMirror[k] = keep.slotMirror[k]; cfg.slotSaved[k] = keep.slotSaved[k];
                }
                cfg.apply(); cfg.save();
                resetAsk = false;
                snprintf(note, sizeof note, "Settings back to their defaults"); noteT = 2.5f;
            } else if (back) resetAsk = false;
            return;
        }
        // the list of categories
        sel = (sel + dy + OPT_CATS) % OPT_CATS;
        if (ok && sel == OC_RESET) { resetAsk = true; return; }
        if (ok && sel == OC_CONTROLS) { screen = SCR_CONTROLS; sel = 0; rebinding = -1; return; }
        if (ok && sel == OC_REALISM) { screen = SCR_REALISM; mechPage = false; sel = 0; return; }
        if (ok && sel < OC_CONTROLS) { optCat = sel; sel = 0; return; }
        if (back || (ok && sel == OC_BACK)) {
            cfg.save(); sel = optionsFrom == SCR_TITLE ? 4 : (optionsFrom == SCR_HQ ? 0 : 3); screen = optionsFrom; t = 0;
            if (optionsFrom == SCR_HQ) { noteT = 0; note[0] = 0; }   // (the console's line has been answered)
        }
        return;
    }
    int ids[24]; int nRows = optRows(ids);
    sel = (sel + dy + nRows) % nRows;
    int id = ids[sel];
    if (back || (ok && id == 16)) { cfg.save(); sel = optCat; optCat = -1; return; }
    if ((dx || ok) && id == 19) { cfg.mirror = !cfg.mirror; cfg.save(); return; }
    if ((dx || ok) && id == 17) { cfg.hideWheel = !cfg.hideWheel; cfg.save(); return; }
    if ((dx || ok) && id == 18) {
        if (!cfg.hideWheel) { cfg.cockpitShow = (cfg.cockpitShow + (dx ? dx : 1) + 4) % 4; cfg.save(); }
        else { snprintf(note, sizeof note, "Show the steering wheel first"); noteT = 1.5f; }
        return;
    }
    if (ok && id == 26) { hudEditBegin(); hudFromMenu = true; return; }
    if (ok && id == 27) { screen = SCR_MUSIC; musicSel = 0; musicTop = 0; return; }
    if (ok && id == 21) { cfg.resetHud(); cfg.save(); snprintf(note, sizeof note, "HUD layout reset"); noteT = 1.5f; return; }
    if ((dx || ok) && id == 22) { cfg.lookApex = !cfg.lookApex; cfg.save(); return; }
    if ((dx || ok) && id == 23) { cfg.rumble = !cfg.rumble; cfg.save(); return; }
    if (dx && id == 38) { cfg.safeArea += dx; if (cfg.safeArea < 80) cfg.safeArea = 80; if (cfg.safeArea > 100) cfg.safeArea = 100; cfg.apply(autoLevel); cfg.save(); return; }
    if ((dx || ok) && id == 39) { int nr = gfx::resolutionCount(); gfx::setResolution((gfx::resolutionWanted() + (dx ? dx : 1) + nr) % nr); return; }
    if ((dx || ok) && id == 37) { cfg.vibration = (cfg.vibration + (dx ? dx : 1) + 4) % 4; cfg.save(); return; }   // Off, Light, Normal, Strong
    if ((dx || ok) && id == 24) { cfg.proximity = !cfg.proximity; cfg.save(); return; }
    if (ok && !dx && id == 30) { cfg.lamps = !cfg.lamps; cfg.apply(autoLevel); cfg.save(); return; }
    if ((dx || ok) && id >= 33 && id <= 36) {     // shadows, side mirrors, ground detail, lit scenery
        bool* b = id == 33 ? &cfg.shadows : id == 34 ? &cfg.sideMirrors : id == 35 ? &cfg.groundDetail : &cfg.litScenery;
        *b = !*b;
        if (cfg.preset == 4 && *b) { snprintf(note, sizeof note, "Potato keeps it off: choose another Optimisation level"); noteT = 2.5f; }
        cfg.apply(autoLevel); cfg.save(); return;
    }
    if (ok && !dx && id == 32) { cfg.debugLog = !cfg.debugLog; dlog::note("debug log %s", cfg.debugLog ? "on" : "off"); cfg.save(); return; }
    if (dx) {
        auto step = [&](int& v, int lo, int hi) { v += dx; if (v < lo) v = lo; if (v > hi) v = hi; };
        bool custom = false;
        switch (id) {
            case 0: step(cfg.master, 0, 10); break;
            case 1: step(cfg.music, 0, 10); break;
            case 2: step(cfg.engine, 0, 10); break;
            case 3: step(cfg.effects, 0, 10); break;
            case 4: step(cfg.radio, 0, 10); break;
            case 29: step(cfg.steps, 0, 10); break;
            case 5: {                                       // Quality, Balanced, Performance, Potato (Custom: by the rows below)
                static const int ORD[4] = {0, 1, 2, 4};
                int k = 0; for (int i = 0; i < 4; i++) if (ORD[i] == cfg.preset) k = i;
                if (cfg.preset == 3) k = dx > 0 ? 3 : 1;   // (from Custom: one step either way)
                cfg.setPreset(ORD[(k + dx + 4) % 4]);
                break;
            }
            case 6: cfg.vsync = !cfg.vsync; break;
            case 7: cfg.fps ^= 1; custom = true; break;
            case 8: cfg.distance = (cfg.distance + dx + 3) % 3; custom = true; break;
            case 9: cfg.scenery = !cfg.scenery; custom = true; break;
            case 10: cfg.effects3d = !cfg.effects3d; custom = true; break;
            case 11: cfg.showFps = !cfg.showFps; break;
            case 30: cfg.lamps = !cfg.lamps; break;            // (apply() below hands it to the renderer)
            case 31: {                                       // All, then the nearest 12 .. 6
                static const int CS[8] = {0, 12, 11, 10, 9, 8, 7, 6};
                int k = 0; for (int i = 0; i < 8; i++) if (CS[i] == cfg.carsShown) k = i;
                cfg.carsShown = CS[(k + dx + 8) % 8];
                break;
            }
            case 32: cfg.debugLog = !cfg.debugLog; dlog::note("debug log %s", cfg.debugLog ? "on" : "off"); break;
            case 12: cfg.autoQuality = !cfg.autoQuality; if (!cfg.autoQuality) autoLevel = 0; break;
            case 14: cfg.pitCam ^= 1; break;
            case 25: step(cfg.trackMusic, 0, 10); break;     // Off, then the PA's level 1..10
            case 20: cfg.swearing = !cfg.swearing; break;
            case 28: cfg.captions = !cfg.captions; break;
            case 13:                                       // Off, then on after 5 .. 30 s
                if (!cfg.attractOn) { if (dx > 0) { cfg.attractOn = true; cfg.attract = 5; } }
                else { cfg.attract += dx * 5; if (cfg.attract < 5) { cfg.attract = 5; cfg.attractOn = false; } if (cfg.attract > 30) cfg.attract = 30; }
                break;
        }
        if (custom) { cfg.preset = 3; autoLevel = 0; }      // the player's own choice: start again from it
        if (id == 5) autoLevel = 0;
        cfg.apply(autoLevel);
        if (id == 4) sound::radio("16_box");          // hear the new level
        if (id == 20) sound::radio(cfg.swearing ? "16_res_tough_swear" : "16_res_tough");   // hear how he talks
        if (id == 3) sound::play("pit_wheelgun", 0.8f, 0);
        if (id == 29 && cfg.steps > 0) sound::play("step_1", 0.28f * cfg.steps / 7.0f, 0);   // hear the new level
    }
}

// Settings > Sound > Music: every song, X switches it on or off, SQUARE plays it now, TRIANGLE all on / off
void Game::updateMusic(const Pad& p, int dy, bool ok, bool back) {
    int n = sound::musicCount();
    if (back || pressed(p, &Pad::start)) {
        cfg.save(); screen = SCR_OPTIONS;
        int ids[24]; int nr = optRows(ids); for (int k = 0; k < nr; k++) if (ids[k] == 27) sel = k;
        return;
    }
    if (n <= 0) return;
    musicSel = (musicSel + dy + n) % n;
    if (ok) sound::musicSetOn(musicSel, !sound::musicOn(musicSel));
    if (pressed(p, &Pad::square) && sound::musicOn(musicSel)) sound::musicPreview(musicSel);
    if (pressed(p, &Pad::triangle)) {
        bool any = false; for (int i = 0; i < n; i++) if (sound::musicOn(i)) any = true;
        for (int i = 0; i < n; i++) sound::musicSetOn(i, !any);
    }
    // touch: tap a song to switch it
    if (p.touches > 0 && prev.touches == 0 && p.ty[0] > 50 && p.ty[0] < 50 + 11 * 16) {
        int k = musicTop + (int)((p.ty[0] - 50) / 16);
        if (k >= 0 && k < n) { musicSel = k; sound::musicSetOn(k, !sound::musicOn(k)); }
    }
    if (musicSel < musicTop) musicTop = musicSel;
    if (musicSel >= musicTop + 11) musicTop = musicSel - 10;
}

int Game::optRows(int* ids) const {
    int n = 0;
    if (optCat == OC_SOUND) { for (int i = 0; i <= 4; i++) ids[n++] = i; ids[n++] = 29; ids[n++] = 27; ids[n++] = 25; ids[n++] = 20; ids[n++] = 28; }
    if (optCat == OC_DISPLAY) {
        for (int i = 5; i <= 12; i++) ids[n++] = i;
        ids[n++] = 30;
        if (gfx::pcGlass()) for (int i = 33; i <= 36; i++) ids[n++] = i;   // shadows, side mirrors, ground, lit scenery (the PC, the PS3)
        ids[n++] = 31;
        if (!input::hasTouch()) ids[n++] = 38;                       // safe area (a TV: the PC, the PS3)
        if (gfx::resolutionCount() > 0) ids[n++] = 39;              // resolution (the PS3)
        ids[n++] = 32;
    }
    if (optCat == OC_CAMERA) { ids[n++] = 13; ids[n++] = 14; ids[n++] = 22; ids[n++] = 23; ids[n++] = 37; ids[n++] = 26; ids[n++] = 21; ids[n++] = 24; ids[n++] = 17; ids[n++] = 18; if (gfx::highDetail()) ids[n++] = 19; }
    ids[n++] = 16;   // Back
    return n;
}

// ------------------------------------------------------------------ the R&D season review's start levels
// rdseason_<class>.txt: "<season> <level of each department>" -- the levels the current season began with
void Game::rdSeasonMark() {
    if (!career.active) return;
    char path[48]; snprintf(path, sizeof path, "rdseason_%d.txt", career.cls);
    FILE* f = fopen(path, "wb");
    if (!f) return;
    fprintf(f, "%d", career.season);
    for (int d = 0; d < RD_DEPTS; d++) fprintf(f, " %d", career.rdLevel(d));
    fprintf(f, "\n");
    fclose(f);
}

bool Game::rdSeasonStart(int lv[RD_DEPTS]) const {
    char path[48]; snprintf(path, sizeof path, "rdseason_%d.txt", career.cls);
    FILE* f = fopen(path, "rb");
    if (!f) return false;
    int season = -1; bool ok = fscanf(f, "%d", &season) == 1 && season == career.season;
    for (int d = 0; ok && d < RD_DEPTS; d++) ok = fscanf(f, " %d", &lv[d]) == 1;
    fclose(f);
    return ok;
}

// ------------------------------------------------------------------ career mode: menus
void Game::careerLivery() {
    R.setLivery(career.carIndex(), career.style, LIVERY_COLOURS[career.colA], LIVERY_COLOURS[career.colB], LIVERY_COLOURS[career.colC]);
}

// the career's race lengths: laps (> 0), -minutes for a 6 h round (scaled for the round), -RACE_FULL the real length
static int nextCareerLen(int cur, int dx) {
    static const int M[] = {3, 5, 10, 20, -20, -45, -90, -180, -RACE_FULL};
    const int NM = sizeof(M) / sizeof(M[0]);
    int mi = 0; for (int i = 0; i < NM; i++) if (M[i] == cur) mi = i;
    return M[(mi + dx + NM) % NM];
}

void Game::updateCareer(int dx, int dy, bool ok, bool back, bool square) {
    auto cyc = [&](int v, int n) { return (v + dx + n) % n; };
    auto saveIt = [&]() { career.save(eraSave("career", career.cls)); };
    if (screen == SCR_CAREER_NEW) {
        newCls = era;                                    // the era picked at headquarters
        sel = (sel + dy + 6) % 6;
        if (sel == 1) sel = dy < 0 ? 0 : 2;              // (the era row is only shown)
        if (dx) {
            if (sel == 0) newName = cyc(newName, TEAM_NAME_COUNT);
            if (sel == 2) newDiff = diffStep(newDiff, dx);
            if (sel == 3) newMin = nextCareerLen(newMin, dx);
        }
        if (back || (ok && sel == 5)) { screen = SCR_TITLE; sel = 2; t = 0; return; }
        if (ok && sel == 4) {
            career.begin(newName, newCls, newDiff, newMin);
            career.apply(); careerLivery(); saveIt(); rdSeasonMark();
            screen = SCR_LIVERY; sel = 0; t = 0;
            snprintf(note, sizeof note, "Your team takes over car #%d of %s", career.skipNum, CARS[career.skipCar].team); noteT = 5;
        }
        return;
    }
    if (screen == SCR_LIVERY) {
        sel = (sel + dy + 6) % 6;
        if (dx) {
            if (sel == 0) career.style = cyc(career.style, LIVERY_STYLES);
            if (sel == 1) career.colA = cyc(career.colA, LIVERY_COLOURS_N);
            if (sel == 2) career.colB = cyc(career.colB, LIVERY_COLOURS_N);
            if (sel == 3) career.colC = cyc(career.colC, LIVERY_COLOURS_N);
            if (sel == 4) {
                // the next free race number
                int n = career.number;
                for (int tries = 0; tries < 99; tries++) {
                    n = (n - 1 + dx + 99) % 99 + 1;
                    bool used = false;
                    for (int i = 0; i < CAR_PICK; i++) if (CARS[i].numbers[0] == n || CARS[i].numbers[1] == n) used = true;
                    if (!used) break;
                }
                career.number = n;
            }
            career.apply(); careerLivery();
        }
        if (back || (ok && sel == 5)) { saveIt(); screen = SCR_CAREER; careerPage = 0; sel = 4; t = 0; }
        return;
    }
    // the team screen
    if (careerPage == 0) {
        // in debt for the first time this spell: the rules are on screen until X (or O)
        if (career.money < 0 && !career.debt.warned && !career.broke()) {
            if (ok || back) { career.debt.warned = 1; saveIt(); }
            return;
        }
        sel = (sel + dy + CAREER_ROWS) % CAREER_ROWS;
        // a folded team: only a new start (X) or leaving
        if (career.broke() && ok && sel != CAREER_ROWS - 1) { savebak::drop(eraSave("career", career.cls)); career.active = false; screen = SCR_CAREER_NEW; sel = 0; return; }
        if (back || (ok && sel == CAREER_ROWS - 1)) { saveIt(); screen = SCR_TITLE; sel = 2; t = 0; return; }
        if (dx && sel == 0) {
            // left / right on the next race: the length of the races from here on (laps, timed or the real length)
            career.raceMin = nextCareerLen(career.raceMin, dx);
            RaceSettings& b = career.champ.base;
            if (career.raceMin > 0) { b.raceMin = 0; b.laps = career.raceMin; } else { b.raceMin = -career.raceMin; b.laps = 0; }
            saveIt();
            return;
        }
        if (!ok) return;
        if (sel == 0) {
            if (career.broke()) { savebak::drop(eraSave("career", career.cls)); career.active = false; screen = SCR_CAREER_NEW; sel = 0; return; }
            if (career.champ.over()) { careerPage = 8; reviewTab = 0; sel = 0; return; }   // first the season review; X there starts the new season
            career.apply();
            set = career.roundSettings();
            qualiGrid.clear();
            startRace();
            return;
        }
        if (sel == 4) { screen = SCR_LIVERY; sel = 0; t = 0; return; }
        if (sel == 7) { careerPage = 7; careerDelStep = 1; sel = 0; return; }     // delete: "No" is where the cursor starts
        careerPage = sel; sel = 0;
        if (careerPage == 3 && career.rdDone >= 0) {          // a level arrived at the last race
            snprintf(note, sizeof note, "%s level %d is ready", RD_DEPT_NAMES[career.rdDone], career.rdDoneLv);
            noteT = 4; career.rdDone = -1;
        }
        return;
    }
    if (careerPage == 8) {
        // the season review (the season, then R&D: LEFT / RIGHT): X the new season, O back to the team
        // screen (the season stays over)
        if (dx) { reviewTab = 1 - reviewTab; return; }
        if (back) { careerPage = 0; sel = 0; return; }
        if (ok) {
            career.newSeason(); saveIt(); rdSeasonMark();
            careerPage = 0; sel = 0;
            snprintf(note, sizeof note, "Season %d: new contracts on offer", career.season); noteT = 3;
        }
        return;
    }
    if (careerPage == 7) {
        // delete the career: two questions, "No" first on both; O or "No" backs out, nothing is touched
        // until "Delete forever" on the second
        sel = (sel + dy + 2) % 2;
        if (back || (ok && sel == 0)) { careerPage = 0; sel = 7; careerDelStep = 0; return; }
        if (ok && sel == 1) {
            if (careerDelStep == 1) { careerDelStep = 2; sel = 0; return; }
            savebak::drop(eraSave("career", career.cls));
            career.active = false; careerDelStep = 0; careerPage = 0;
            screen = SCR_TITLE; sel = 2; t = 0;
            snprintf(note, sizeof note, "Career deleted (your lap records are kept)"); noteT = 3;
        }
        return;
    }
    if (careerPage == 3) {
        // R&D: a project per department, the buildings that back them up (page 4), and the headquarters
        // itself on foot -- the office desk comes back to this screen, so O goes back on foot from here
        const int rows = RD_DEPTS + 3;
        sel = (sel + dy + rows) % rows;
        if (back && careerFromRnd) { careerFromRnd = false; screen = SCR_RND; t = 0; walker.scene = -1; note[0] = 0; noteT = 0; return; }
        if (back || (ok && sel == rows - 1)) { careerPage = 0; sel = 3; return; }
        if (ok && sel == RD_DEPTS) { careerPage = 4; sel = 0; return; }
        if (ok && sel == RD_DEPTS + 1) { careerFromRnd = false; screen = SCR_RND; t = 0; walker.scene = -1; note[0] = 0; noteT = 0; return; }
        if (sel >= RD_DEPTS || (!ok && !square)) return;
        int d = sel, lv = career.rdLevel(d);
        bool research = square && !ok;
        if (career.rdStart(d, research)) {
            career.apply(); saveIt();
            if (research) snprintf(note, sizeof note, "Researching %s level %d: done in %d races", RD_DEPT_NAMES[d], lv + 1, career.rd[d].left);
            else snprintf(note, sizeof note, "%s level %d in the works: %d race%s", RD_DEPT_NAMES[d], lv + 1, career.rd[d].left, career.rd[d].left == 1 ? "" : "s");
        } else if (career.rd[d].active >= 0) snprintf(note, sizeof note, "%s is busy: one project at a time", RD_DEPT_NAMES[d]);
        else if (lv >= UP_MAX) snprintf(note, sizeof note, "%s is at the top level", RD_DEPT_NAMES[d]);
        else if (research && career.rd[d].resLevel == lv) snprintf(note, sizeof note, "%s level %d is researched already", RD_DEPT_NAMES[d], lv + 1);
        else if (career.money < 0) snprintf(note, sizeof note, "In debt: no R&D until the budget is back");
        else snprintf(note, sizeof note, "Not enough money for that project");
        noteT = 2.5f;
        return;
    }
    if (careerPage == 4) {
        const int rows = FAC_COUNT + 1;
        sel = (sel + dy + rows) % rows;
        if (back || (ok && sel == rows - 1)) { careerPage = 3; sel = RD_DEPTS; return; }
        if (ok) {
            if (career.buyFacility(sel)) { saveIt(); snprintf(note, sizeof note, "%s built to level %d", RD_FAC_NAMES[sel], career.fac[sel]); }
            else snprintf(note, sizeof note, career.fac[sel] >= FAC_MAX ? "Fully built already" : career.money < 0 ? "In debt: no building work until the budget is back" : "Not enough money");
            noteT = 2.5f;
        }
        return;
    }
    int rows = careerPage == 1 ? 4 : careerPage == 2 ? 7 : 1;
    sel = (sel + dy + rows) % rows;
    if (back || (ok && sel == rows - 1)) { int pg = careerPage; careerPage = 0; sel = pg; return; }
    if (careerPage == 1 && ok) {
        if (career.sign(sel)) { saveIt(); snprintf(note, sizeof note, "Signed: %s", SPONSOR_NAMES[career.sponsor[career.offers[sel].title ? 0 : 1].name % SPONSOR_NAME_COUNT]); }
        else snprintf(note, sizeof note, "That offer has gone");
        noteT = 2.5f;
    }
    if (careerPage == 2 && (ok || square)) {
        int seat = ok ? 0 : 1;
        if (career.hire(sel, seat)) { saveIt(); snprintf(note, sizeof note, "Hired for seat %d", seat + 2); }
        else snprintf(note, sizeof note, career.money < 0 ? "In debt: no hiring until the budget is back" : "Not enough money for the signing fee");
        noteT = 2.5f;
    }
}

// ------------------------------------------------------------------ replay (last minute) and photo mode
void Game::replayRecord() {
    if (race.cars.empty()) return;
    int n = (int)race.cars.size();
    if (n != repCars || race.time + 1.0f < repNext - 0.1f) {        // a new race (or the field changed): start again
        repCars = n; rep.assign((size_t)REP_N * n, RepCar{}); repHead = 0; repCount = 0; repNext = race.time;
    }
    if (race.time - repNext > 2.0f) repNext = race.time;            // time sped up: don't fill the minute with copies
    while (race.time >= repNext) {
        RepCar* f = &rep[(size_t)repHead * n];
        for (int i = 0; i < n; i++) {
            const Car& c = race.cars[i];
            f[i] = RepCar{c.s, c.d, c.yaw, c.lift, c.steer, c.wheelSpin, c.v, c.noseOff, c.wingOff, c.body.hOff, c.body.pitch, c.body.roll};
        }
        repHead = (repHead + 1) % REP_N; if (repCount < REP_N) repCount++;
        repNext += 0.1f;
    }
}

void Game::replayStart() {
    if (repCount < 30) { snprintf(note, sizeof note, "Nothing to replay yet - drive a little first"); noteT = 2.5f; return; }
    repLive = race.cars; repLivePlayer = race.playerIdx;
    repT = 0; repPlay = true; repFocus = race.playerIdx; repCam = 0; repShot = 0; repCutT = 5; repTagT = 0;
    screen = SCR_REPLAY; R.camInit = false;
    sound::silence();
}

void Game::replayApply() {
    int n = repCars;
    float ft = clampf(repT, 0, (float)(repCount - 1));
    int i0 = (int)ft, i1 = i0 + 1 < repCount ? i0 + 1 : i0;
    float a = ft - i0;
    int oldest = (repHead - repCount + REP_N) % REP_N;
    const RepCar* f0 = &rep[(size_t)((oldest + i0) % REP_N) * n];
    const RepCar* f1 = &rep[(size_t)((oldest + i1) % REP_N) * n];
    float L = race.track.length;
    for (int i = 0; i < n && i < (int)race.cars.size(); i++) {
        Car& c = race.cars[i];
        float ds = f1[i].s - f0[i].s;
        if (ds > L * 0.5f) ds -= L; if (ds < -L * 0.5f) ds += L;   // over the line
        float dy = f1[i].yaw - f0[i].yaw;
        if (dy > 3.14159f) dy -= 6.28318f; if (dy < -3.14159f) dy += 6.28318f;
        c.s = race.track.wrap(f0[i].s + ds * a); c.d = f0[i].d + (f1[i].d - f0[i].d) * a;
        c.yaw = f0[i].yaw + dy * a; c.lift = f0[i].lift + (f1[i].lift - f0[i].lift) * a;
        c.steer = f0[i].steer + (f1[i].steer - f0[i].steer) * a; c.wheelSpin = f0[i].spin + (f1[i].spin - f0[i].spin) * a;
        c.v = f0[i].v + (f1[i].v - f0[i].v) * a;
        c.noseOff = f0[i].nose; c.wingOff = f0[i].wing;
        c.body.hOff = f0[i].hOff + (f1[i].hOff - f0[i].hOff) * a;
        c.body.pitch = f0[i].pitch + (f1[i].pitch - f0[i].pitch) * a; c.body.roll = f0[i].roll + (f1[i].roll - f0[i].roll) * a;
        race.pose(c);
    }
}

void Game::replayEnd() {
    race.cars = repLive; race.playerIdx = repLivePlayer;
    for (Car& c : race.cars) race.pose(c);
    repLive.clear();
    screen = SCR_PAUSE; sel = 7; R.camInit = false;
}

void Game::updateReplay(float dt, const Pad& p) {
    if (pressed(p, &Pad::circle) || pressed(p, &Pad::start)) { replayEnd(); return; }
    if (pressed(p, &Pad::cross)) repPlay = !repPlay;
    if (pressed(p, &Pad::triangle)) { repCam = (repCam + 1) % 5; repTagT = 0; R.camInit = false; }  // Director, TV, chase, far, cockpit
    int n = repCars;
    if (navDx != 0) { repFocus = (repFocus + (navDx > 0 ? 1 : n - 1)) % n; repTagT = 0; repCutT = 0; }
    if (pressed(p, &Pad::square)) { phFrom = SCR_REPLAY; phYaw = 2.4f; phPitch = 0.25f; phDist = 7; phFov = 50; phHelp = true; screen = SCR_PHOTO; return; }
    // touch: tap the left / right of the timeline bar to jump, anywhere else to pause / play
    if (p.touches > 0 && prev.touches == 0) {
        if (p.ty[0] > SCREEN_H - 30) repT = clampf((p.tx[0] - 20) / (SCREEN_W - 40), 0, 1) * (repCount - 1);
        else repPlay = !repPlay;
    }
    float speed = p.r ? 4.0f : (p.l ? -2.0f : (repPlay ? 1.0f : 0.0f));
    repT += dt * 10 * speed;
    if (repT >= repCount - 1) { repT = (float)(repCount - 1); if (!p.l) repPlay = false; }
    if (repT < 0) repT = 0;
    race.playerIdx = repFocus;
    replayApply();
    // Director: a TV producer cutting between the trackside, chase and far cameras every 4-7 s
    static const int SHOTS[3] = {CAM_TV, CAM_CHASE, CAM_FAR};
    if (repCam == 0 && speed != 0) {
        repCutT -= dt * fabsf(speed);
        if (repCutT <= 0) {
            int next = (repShot + 1 + (int)(repT * 7) % 2) % 3;   // never the same shot twice
            repShot = next; repCutT = 4.0f + (int)(repT * 13) % 4; R.camInit = false;
        }
    }
    repTagT += dt;
    static const int MODES[5] = {-1, CAM_TV, CAM_CHASE, CAM_FAR, CAM_COCKPIT};
    viewMode = repCam == 0 ? SHOTS[repShot] : MODES[repCam];
    float cdt = speed != 0 ? 1.0f / 60 : 0;
    viewCam = viewMode == CAM_TV ? R.tvCamera(race, repFocus, cdt) : R.camera(race, viewMode, cdt, false);
}

void Game::updatePhoto(float dt, const Pad& p) {
    if (pressed(p, &Pad::circle) || pressed(p, &Pad::start)) { screen = phFrom; if (phFrom == SCR_PAUSE) sel = 8; R.camInit = false; return; }
    if (phSavedT > 0) phSavedT -= dt;
    // SELECT takes the picture, TRIANGLE opens the album (X shows or hides the help, SQUARE is the lens,
    // L and R move the camera, O and START leave)
    if (pressed(p, &Pad::select)) phShot = true;
    if (pressed(p, &Pad::triangle)) { photosOpen(SCR_PHOTO); return; }
    if (pressed(p, &Pad::cross) || (p.touches > 0 && prev.touches == 0)) phHelp = !phHelp;
    // left stick / D-pad: around and up / down; right stick or L / R: closer / further; SQUARE + up/down: zoom lens
    float sx, sy; nav::move(p, sx, sy);
    if (p.square) phFov = clampf(phFov + sy * 30 * dt, 15, 90);
    else { phYaw += sx * 1.6f * dt; phPitch = clampf(phPitch - sy * 0.9f * dt, -0.05f, 1.35f); }
    float zoom = p.rstickY + (p.l ? 1.0f : 0) - (p.r ? 1.0f : 0);
    phDist = clampf(phDist + zoom * 6 * dt, 2.5f, 40);
    const Car& c = race.cars[race.playerIdx];
    V3 target = c.pos + c.up * 0.7f;
    float h = atan2f(c.fwd.y, c.fwd.x) + phYaw;
    V3 off(cosf(h) * cosf(phPitch), sinf(h) * cosf(phPitch), sinf(phPitch));
    viewCam.eye = target + off * phDist;
    if (viewCam.eye.z < c.pos.z + 0.15f) viewCam.eye.z = c.pos.z + 0.15f;
    viewCam.fwd = norm(target - viewCam.eye);
    viewCam.up = V3(0, 0, 1); viewCam.fov = phFov;
    viewMode = CAM_FAR;
}

void Game::drawReplayHud() {
    gfx::setDepthTest(false); gfx::setBlend(true); gfx::setFog(false, 0, 1, 0);
    gfx::bindTexture(nullptr);
    const Car& f = race.cars[repFocus];
    char b[80];
    // TV-style REPLAY tag, top left: red block with a blinking dot
    gfx::drawFill2D(8, 8, 92, 20, RGBA(200, 24, 30, 235));
    gfx::drawFill2D(8, 27, 92, 1, RGBA(255, 255, 255, 50));
    if (((int)(t * 2) & 1) || !repPlay) gfx::drawFill2D(14, 14, 7, 7, WHITE);
    R.font.draw(26, 8, repPlay ? "REPLAY" : "PAUSED", WHITE, 0.95f);
    static const char* CN[5] = {"DIRECTOR", "TV", "CHASE", "FAR", "COCKPIT"};
    R.font.drawRight(SCREEN_W - 10, 10, CN[repCam], DIM, 0.62f);
    // lower third: slides in for 5 s after a car or camera change (always shown while paused)
    float k3 = !repPlay ? 1.0f : clampf(repTagT * 4, 0, 1) * clampf((5.5f - repTagT) * 4, 0, 1);
    if (k3 > 0) {
        float x = 20 - (1 - k3) * 260, y = SCREEN_H - 76, w = 250;
        u32 cc = (f.def->cls == CLASS_HYPER ? RGBA(220, 40, 40) : RGBA(255, 150, 30));
        u32 a = (u32)(k3 * 225) << 24;
        gfx::drawFill2D(x, y, 34, 30, (cc & 0x00FFFFFFu) | a);
        snprintf(b, sizeof b, "%d", f.number);
        R.font.drawCentre(x + 17, y + 4, b, WHITE, 1.2f);
        gfx::drawFill2D(x + 34, y, w - 34, 30, RGBA(18, 22, 33, (int)(k3 * 225)));
        gfx::drawFill2D(x + 34, y + 29, w - 34, 1, RGBA(255, 255, 255, (int)(k3 * 50)));
        gfx::drawFill2D(x + 34, y, 3, 30, (f.def->colour & 0x00FFFFFFu) | a);
        R.font.draw(x + 42, y + 1, f.def->make, WHITE, 0.9f);
        snprintf(b, sizeof b, "%s  -  %s", f.def->model, f.def->cls == CLASS_HYPER ? "HYPERCAR" : "LMGT3");
        R.font.draw(x + 42, y + 16, b, DIM, 0.6f);
    }
    // timeline
    float k = repCount > 1 ? repT / (repCount - 1) : 0;
    gfx::drawFill2D(20, SCREEN_H - 22, SCREEN_W - 40, 6, RGBA(60, 60, 70, 200));
    gfx::drawFill2D(20, SCREEN_H - 22, (SCREEN_W - 40) * k, 6, RGBA(230, 40, 40));
    snprintf(b, sizeof b, "-%.0f s", (repCount - 1 - repT) / 10.0f);
    R.font.drawRight(SCREEN_W - 20, SCREEN_H - 38, b, DIM, 0.7f);
    R.font.draw(20, SCREEN_H - 38, "X play/pause  R fast  L rewind  < > car  TRIANGLE camera  SQUARE photo  O back", DIM, 0.56f);
    gfx::setBlend(false); gfx::setDepthTest(true);
}

// Photo mode's pictures, one PNG each in the game's folder (uma0:data/EMRHD/photos on the Vita, next to
// settings.cfg on the PC): photo_001.png and on. The folder is looked at once for the numbering, so a full
// card and a missing folder both come back as false rather than a picture that is not there (and pressing
// again tries the next number, in case only one file was in the way).
// the next number: the folder is made if it is not there yet, and the biggest number in it is read off
// list.txt, kept beside the pictures (the Vita has no folder library to list one with). -1 when even the
// folder cannot be made: a full card
int Game::photoCount() {
    if (!gfx::makeFolder("photos")) return -1;
    FILE* f = fopen("photos/list.txt", "rb");
    if (!f) return 0;
    int most = 0, v = 0;
    while (fscanf(f, "%d", &v) == 1) if (v > most && v < 100000) most = v;
    fclose(f);
    return most;
}

// the picture this frame draws, saved with the name that follows the ones already there
bool Game::photoSave() {
    static std::vector<unsigned char> rgb;
    int pw = SCREEN_W, ph = SCREEN_H;
    gfx::photoSize(pw, ph);               // (the PC: full size; the Vita: 480 x 272)
    rgb.resize((size_t)pw * ph * 3);
    if (gfx::readFrame(rgb.data(), pw, ph, 24, 26, 34) != pw * ph) return false;
    int last = photoCount();
    if (last < 0) return false;
    char path[64];
    for (int k = 0; k < 200; k++) {
        int n = last + 1 + k;
        snprintf(path, sizeof path, "photos/photo_%03d.png", n);
        if (FILE* t = fopen(path, "rb")) { fclose(t); continue; }        // (that one is there already)
        if (!png::encode(path, rgb.data(), pw, ph)) return false;   // (the card is full)
        // and it is noted down: the next picture's number comes from this list (photo mode's count)
        if (FILE* l = fopen("photos/list.txt", "ab")) { fprintf(l, "%d\n", n); fclose(l); }
        return true;
    }
    return false;
}

// ------------------------------------------------------------------ pit stop practice
// The manual pit stop (Race::pitStopManual: a prompt per job, a marker running across a bar, X / O / SQUARE
// / TRIANGLE in the green for a good job, in the bright middle for a perfect one) on its own, as often as you
// like: the car sits in its box on the circuit of the last race set up, nobody else out. Each stop is a
// splash of fuel, the jack, the four wheels and the drop, timed from the first prompt to the drop.
void Game::startPitPractice() {
    ppSaved = set;
    RaceSettings s = set;
    if (s.car < 0 || s.car >= CAR_PICK) s.car = 0;
    s.opponents = 0; s.weather = WX_DRY; s.weekend = false; s.laps = 99; s.raceMin = 0;
    s.manualPits = true; s.career = false; s.timeTrial = false; s.startType = START_STANDING;
    set = s;
    pitPractice = true; ppShowing = false; ppCount = 0; ppBest = 0; ppNewBest = false;
    ppAllBest = 0;
    if (FILE* f = fopen("pitbest.txt", "rb")) { if (fscanf(f, "%f", &ppAllBest) != 1) ppAllBest = 0; fclose(f); }
    ttMode = false;
    startSession(SES_RACE);
}

void Game::ppSetup() {
    race.countdown = 0; race.formation = false;
    race.launch = Race::Launch();         // (no standing start to make: the launch helper stays off)
    ppNext();
}

void Game::ppNext() {
    if (!raceLoaded || race.cars.empty()) return;
    Car& c = race.player();
    // into the box, stopped, a stop's worth of work to do
    c.plan = PitPlan(); c.plan.tyres = true; c.plan.repair = false; c.plan.swapDriver = false; c.plan.aiDrives = false;
    c.fuel = 0.85f; c.plan.fuel = 1.0f;
    for (float& d : c.dmg) d = 0;
    c.s = race.boxS(c); c.d = race.boxD; c.v = 0; c.yaw = 0; c.lift = 0;
    c.pit = PIT_STOP; c.pitPhase = 0; c.pitTimer = 0; c.pitTotal = 0;
    race.qte = PitQte();
    race.timeAccel = 1;
    ppShowing = false;
    screen = SCR_RACE;
}

void Game::ppUpdate(const Pad& p) {
    if (!raceLoaded || race.cars.empty()) return;
    Car& c = race.player();
    if (!ppShowing) {
        // the drop: the stop is done (the crew lets the car go)
        if (c.pit == PIT_STOP || race.qte.on) return;
        ppShowing = true; ppCount++;
        ppLast = c.pitTotal;
        race.msgs.clear();                // (the race's own "Stop 1: ..." line: the card says it)
        ppPerfect = race.qte.perfect; ppGood = race.qte.good; ppMiss = race.qte.miss;
        if (ppBest <= 0 || ppLast < ppBest) ppBest = ppLast;
        ppNewBest = ppAllBest <= 0 || ppLast < ppAllBest;
        if (ppNewBest) {
            ppAllBest = ppLast;
            if (FILE* f = fopen("pitbest.txt", "wb")) { fprintf(f, "%.3f\n", ppAllBest); fclose(f); }
        }
        c.v = 0;
        return;
    }
    c.v = 0;                              // (held at the box while the card is up)
    if (pressed(p, &Pad::cross)) { ppNext(); return; }
    if (pressed(p, &Pad::circle) || pressed(p, &Pad::start)) ppQuit();
}

void Game::ppQuit() {
    leaveRace();                          // (puts the game's own settings back)
    screen = SCR_TITLE; sel = 12; t = 0;
}

void Game::drawPitPractice() {
    if (!pitPractice || screen != SCR_RACE || !raceLoaded) return;
    gfx::setDepthTest(false); gfx::setBlend(true); gfx::bindTexture(nullptr);
    char b[96];
    if (!ppShowing) {
        snprintf(b, sizeof b, "PIT PRACTICE   stop %d", ppCount + 1);
        gfx::drawFill2D(SCREEN_W / 2 - 80, 44, 160, 14, RGBA(0, 0, 0, 170));
        R.font.drawCentre(SCREEN_W / 2, 46, b, ACC, 0.62f);
    } else {
        float x = SCREEN_W / 2 - 130, y = 70, w = 260, h = 120;
        gfx::drawFill2D(x, y, w, h, RGBA(10, 14, 22, 235));
        gfx::drawFill2D(x, y, w, 2, ACC);
        snprintf(b, sizeof b, "STOP %d:  %.1f s", ppCount, ppLast);
        R.font.drawCentre(SCREEN_W / 2, y + 10, b, WHITE, 1.1f);
        if (ppNewBest) R.font.drawCentre(SCREEN_W / 2, y + 34, "NEW BEST", GOLD, 0.8f);
        else { snprintf(b, sizeof b, "best %.1f s", ppAllBest); R.font.drawCentre(SCREEN_W / 2, y + 34, b, DIM, 0.75f); }
        snprintf(b, sizeof b, "%d perfect   %d good   %d fumbled", ppPerfect, ppGood, ppMiss);
        R.font.drawCentre(SCREEN_W / 2, y + 56, b, ppMiss ? RGBA(255, 200, 80) : RGBA(80, 255, 130), 0.72f);
        snprintf(b, sizeof b, "this go: %d stop%s, best %.1f s", ppCount, ppCount == 1 ? "" : "s", ppBest);
        R.font.drawCentre(SCREEN_W / 2, y + 76, b, DIM, 0.62f);
        R.font.drawCentre(SCREEN_W / 2, y + 100, "X  another stop      O  back to the menu", WHITE, 0.62f);
    }
    gfx::setBlend(false); gfx::setDepthTest(true);
}

// ------------------------------------------------------------------ the photo album
// The pictures photo mode saved (photos/photo_NNN.png), one at a time, the newest first: LEFT / RIGHT (or
// L / R) the next and the one before, O back. Their numbers come from photos/list.txt, as for saving (the
// Vita cannot list a folder), and only the ones still on the card are shown.
// the pictures' numbers in photos/list.txt, each once, in order (the list is what the album and the cap go by)
std::vector<int> Game::photoNumbers() {
    std::vector<int> v;
    if (FILE* f = fopen("photos/list.txt", "rb")) {
        int n;
        while (fscanf(f, "%d", &n) == 1) if (n > 0 && n < 100000 && std::find(v.begin(), v.end(), n) == v.end()) v.push_back(n);
        fclose(f);
    }
    std::sort(v.begin(), v.end());
    return v;
}

void Game::photosOpen(Screen from) {
    pvFrom = from; pvList.clear(); pvShown = -1; pvOk = false; pvAskDelete = false;
    std::vector<int> have;
    for (int n : photoNumbers()) {
        char path[48]; snprintf(path, sizeof path, "photos/photo_%03d.png", n);
        if (FILE* t = fopen(path, "rb")) { fclose(t); have.push_back(n); }
    }
    pvList = have;
    pvIdx = pvList.empty() ? 0 : (int)pvList.size() - 1;
    screen = SCR_PHOTOS; t = 0;
    if (!pvList.empty()) photosShow(pvIdx);
}

// read picture idx and turn it into the album's texture (512 x 512, the picture in its top-left corner)
bool Game::photosShow(int idx) {
    pvShown = idx; pvOk = false;
    if (idx < 0 || idx >= (int)pvList.size()) return false;
    char path[48]; snprintf(path, sizeof path, "photos/photo_%03d.png", pvList[idx]);
    std::vector<uint8_t> file, rgba; int w = 0, h = 0;
    if (FILE* f = fopen(path, "rb")) {
        fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
        if (n > 0 && n < 8 * 1024 * 1024) { file.resize((size_t)n); if (fread(file.data(), 1, (size_t)n, f) != (size_t)n) file.clear(); }
        fclose(f);
    }
    if (file.empty() || !png::decode(file.data(), file.size(), rgba, w, h) || w < 1 || h < 1) return false;
    std::vector<uint8_t>().swap(file);
    // a big picture (the PC's, at the window's size) shrunk to fit 480 x 272 first: each pixel the average of
    // the ones it covers, the shape kept
    if (w > SCREEN_W || h > SCREEN_H) {
        float k = std::min((float)SCREEN_W / w, (float)SCREEN_H / h);
        int nw = std::max(1, (int)(w * k)), nh = std::max(1, (int)(h * k));
        std::vector<uint8_t> small((size_t)nw * nh * 4);
        for (int y = 0; y < nh; y++) {
            int y0 = y * h / nh, y1 = std::max(y0 + 1, (y + 1) * h / nh);
            for (int x = 0; x < nw; x++) {
                int x0 = x * w / nw, x1 = std::max(x0 + 1, (x + 1) * w / nw);
                unsigned s4[4] = {0, 0, 0, 0}, n = 0;
                for (int yy = y0; yy < y1; yy++)
                    for (int xx = x0; xx < x1; xx++, n++) { const uint8_t* q = &rgba[((size_t)yy * w + xx) * 4]; s4[0] += q[0]; s4[1] += q[1]; s4[2] += q[2]; s4[3] += q[3]; }
                uint8_t* o = &small[((size_t)y * nw + x) * 4];
                for (int c = 0; c < 4; c++) o[c] = (uint8_t)(s4[c] / n);
            }
        }
        rgba.swap(small); w = nw; h = nh;
    }
    // the palette: 6 levels of red, 7 of green, 6 of blue (252 colours); each pixel rounded to it through a
    // 4 x 4 ordered dither, so skies and shadows don't band
    static const int TW = 512, TH = 512;
    for (int i = 0; i < 256; i++) {
        int r = i / 42, g = (i / 6) % 7, b = i % 6;
        pvPal[i] = i < 252 ? RGBA(r * 255 / 5, g * 255 / 6, b * 255 / 5) : RGBA(0, 0, 0);
    }
    static const int BAYER[16] = {0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5};
    pvPix.assign((size_t)TW * TH, 0);
    const int bw = TW / 16;
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            const uint8_t* p = &rgba[((size_t)y * w + x) * 4];
            float d = (BAYER[(y & 3) * 4 + (x & 3)] + 0.5f) / 16.0f - 0.5f;
            auto q = [&](int c, int levels) { int v = (int)(c * (levels - 1) / 255.0f + 0.5f + d); return v < 0 ? 0 : (v > levels - 1 ? levels - 1 : v); };
            int ix = q(p[0], 6) * 42 + q(p[1], 7) * 6 + q(p[2], 6);
            pvPix[((y >> 3) * bw + (x >> 4)) * 128 + (y & 7) * 16 + (x & 15)] = (u8)ix;   // (16 x 8 swizzled blocks)
        }
    // the GPU keeps textures by where they live: the same buffers with a new picture must be sent again
    gfx::flushCache(pvPix.data(), (int)pvPix.size()); gfx::flushCache(pvPal, (int)sizeof pvPal);
    pvW = w; pvH = h;
    pvTex.w = TW; pvTex.h = TH; pvTex.palette = pvPal; pvTex.pixels = pvPix.data();
    pvOk = true;
    return true;
}

// the picture shown, deleted: its file, and its number from the list (so the album and the cap forget it)
void Game::photosDelete() {
    if (pvIdx < 0 || pvIdx >= (int)pvList.size()) return;
    int gone = pvList[pvIdx];
    char path[48]; snprintf(path, sizeof path, "photos/photo_%03d.png", gone);
    remove(path);
    std::vector<int> keep;
    for (int n : photoNumbers()) if (n != gone) keep.push_back(n);
    if (FILE* l = fopen("photos/list.txt", "wb")) { for (int n : keep) fprintf(l, "%d\n", n); fclose(l); }
    pvList.erase(pvList.begin() + pvIdx);
    if (pvIdx >= (int)pvList.size()) pvIdx = (int)pvList.size() - 1;
    if (pvIdx < 0) pvIdx = 0;
    pvOk = false;
    if (!pvList.empty()) photosShow(pvIdx);
}

void Game::updatePhotos(const Pad& p, int dx, bool back) {
    if (pvAskDelete) {                    // "Delete photo N?": X yes, O no
        if (pressed(p, &Pad::cross)) { pvAskDelete = false; photosDelete(); }
        else if (back) pvAskDelete = false;
        return;
    }
    if (!pvList.empty() && pressed(p, &Pad::square)) { pvAskDelete = true; return; }
    if (back) {
        // the album's memory goes back (the texture's GPU copy with it)
        if (!pvPix.empty()) gfx::flushCache(pvPix.data(), (int)pvPix.size());
        std::vector<u8>().swap(pvPix); pvOk = false; pvTex = Texture();
        screen = pvFrom; t = 0;
        if (pvFrom == SCR_TITLE) sel = 11;
        return;
    }
    int n = (int)pvList.size();
    if (n > 1 && dx) { pvIdx = (pvIdx + dx + n) % n; photosShow(pvIdx); }
}

void Game::drawPhotos() {
    gfx::setDepthTest(false); gfx::setBlend(true); gfx::setFog(false, 0, 1, 0);
    gfx::bindTexture(nullptr);
    gfx::drawFill2D(0, 0, SCREEN_W, SCREEN_H, RGBA(10, 12, 18));
    char b[64];
    if (pvList.empty()) {
        R.font.drawCentre(SCREEN_W / 2, 110, "No photos yet", WHITE, 1.0f);
        R.font.drawCentre(SCREEN_W / 2, 132, "In a race: pause > Photo mode, then SELECT saves a picture", DIM, 0.62f);
    } else if (!pvOk) {
        snprintf(b, sizeof b, "Photo %d could not be read", pvList[pvIdx]);
        R.font.drawCentre(SCREEN_W / 2, 120, b, RGBA(255, 150, 120), 0.8f);
    } else {
        // the picture, a little smaller than the screen, with the album's line under it
        // (its shape kept; small enough that the lines under it stay clear of it)
        float sk = std::min((float)SCREEN_W / pvW, (float)SCREEN_H / pvH) * 0.84f;
        float w = pvW * sk, h = pvH * sk, x = (SCREEN_W - w) / 2, y = 6;
        gfx::bindTexture(&pvTex);
        gfx::drawRect2D(x, y, w, h, 0, 0, (float)pvW / pvTex.w, (float)pvH / pvTex.h, RGBA(255, 255, 255));
        gfx::bindTexture(nullptr);
    }
    if (!pvList.empty()) {
        snprintf(b, sizeof b, "PHOTO %d   (%d of %d)", pvList[pvIdx], pvIdx + 1, (int)pvList.size());
        R.font.drawCentre(SCREEN_W / 2, SCREEN_H - 29, b, ACC, 0.7f);
    }
    if (pvAskDelete && !pvList.empty()) {
        gfx::drawFill2D(SCREEN_W / 2 - 110, SCREEN_H / 2 - 24, 220, 44, RGBA(40, 10, 10, 235));
        snprintf(b, sizeof b, "Delete photo %d?", pvList[pvIdx]);
        R.font.drawCentre(SCREEN_W / 2, SCREEN_H / 2 - 18, b, WHITE, 0.85f);
        R.font.drawCentre(SCREEN_W / 2, SCREEN_H / 2 + 2, "X  delete      O  keep it", RGBA(255, 170, 150), 0.62f);
    }
    R.font.drawCentre(SCREEN_W / 2, SCREEN_H - 15, pvList.empty() ? "O  back" : (pvList.size() > 1 ? "LEFT / RIGHT  next     SQUARE  delete     O  back" : "SQUARE  delete     O  back"), DIM, 0.62f);
    gfx::setBlend(false); gfx::setDepthTest(true);
}

void Game::drawPhotoHud() {
    gfx::setDepthTest(false); gfx::setBlend(true); gfx::setFog(false, 0, 1, 0);
    gfx::bindTexture(nullptr);
    if (phHelp) {
        gfx::drawFill2D(SCREEN_W / 2 - 190, SCREEN_H - 62, 380, 54, RGBA(0, 0, 0, 160));   // (wide enough for the tips line)
        R.font.drawCentre(SCREEN_W / 2, SCREEN_H - 60, "PHOTO MODE", ACC, 0.9f);
        R.font.drawCentre(SCREEN_W / 2, SCREEN_H - 44, "Stick / D-pad: move around   R stick or L / R: closer / further   SQUARE + up/down: zoom", DIM, 0.56f);
        R.font.drawCentre(SCREEN_W / 2, SCREEN_H - 32, "X: hide this   SELECT: save a picture"
                                                          "   TRIANGLE: your photos   O: back", WHITE, 0.6f);
        char b[32]; snprintf(b, sizeof b, "lens %.0f", phFov);
        R.font.drawCentre(SCREEN_W / 2, SCREEN_H - 20, b, DIM, 0.55f);
    }
    gfx::setBlend(false); gfx::setDepthTest(true);
    if (phSavedT > 0) {   // "Picture saved"
        gfx::setDepthTest(false); gfx::setBlend(true); gfx::bindTexture(nullptr);
        float k = clampf(phSavedT * 2, 0, 1);
        // (above the help box while it is up, so the two lines never sit on top of each other)
        float y = phHelp ? SCREEN_H - 62 - 26 : SCREEN_H - 40;
        gfx::drawFill2D(SCREEN_W / 2 - 120, y, 240, 22, RGBA(18, 22, 33, (int)(k * 200)));
        R.font.drawCentre(SCREEN_W / 2, y + 4, phSaved, phSaved[0] == 'N' ? RGBA(255, 150, 120) : WHITE, 0.7f);   // ("No room": out of space, in red)
        gfx::setBlend(false); gfx::setDepthTest(true);
    }
    if (phFlash) {   // the shutter: white over the whole picture, fading out over a third of a second
        gfx::setDepthTest(false); gfx::setBlend(true); gfx::bindTexture(nullptr);
        int a = (int)(clampf(phFlashT / 0.35f, 0, 1) * 235);
        gfx::drawFill2D(0, 0, SCREEN_W, SCREEN_H, RGBA(255, 255, 255, a > 0 ? a : 0));
        gfx::setBlend(false); gfx::setDepthTest(true);
    }
}

// the Controls page: the buttons, then the driving options (tilt direction only while tilt is on;
// tilt and the rear pad only on the Vita), then reset and back
int Game::controlRows(int* ids) const {
    int n = 0;
    for (int i = 0; i < ACT_COUNT; i++) ids[n++] = i;
    ids[n++] = CR_HELP;
    ids[n++] = CR_PADSTEER;
    if (input::hasTouch()) {
        ids[n++] = CR_TILT;
        if (cfg.tilt) ids[n++] = CR_TILTDIR;
    }
    ids[n++] = CR_RESET; ids[n++] = CR_BACK;
    return n;
}

void Game::updateRealism(int dx, int dy, bool ok, bool back) {
    Realism& R = cfg.real;
    int n = mechPage ? MF_COUNT + 1 : 12;
    sel = (sel + dy + n) % n;
    bool change = dx || ok;
    if (mechPage) {
        if (back || (ok && sel == MF_COUNT)) { mechPage = false; sel = 10; cfg.save(); return; }
        if (change && sel < MF_COUNT && !R.full) R.mech[sel] = !R.mech[sel];
    } else {
        if (back || (ok && sel == 11)) { cfg.save(); screen = SCR_OPTIONS; optCat = -1; sel = OC_REALISM; return; }
        if (ok && sel == 10) { mechPage = true; sel = 0; return; }
        bool* flags[9] = {&R.full, &R.opponents, &R.tyres, &R.brakes, &R.cooling, &R.slipstream, &R.blowTyre, &R.ground, &R.fuel};
        if (change && sel <= 8 && (sel == 0 || !R.full)) *flags[sel] = !*flags[sel];
        if (sel == 9 && (dx || ok)) { R.damagePct += (dx ? dx : 1) * 25; if (R.damagePct > 200) R.damagePct = ok && !dx ? 0 : 200; if (R.damagePct < 0) R.damagePct = 0; }
    }
    if (change) { cfg.save(); if (raceLoaded) race.real = cfg.real; }
}

// ------------------------------------------------------------------ asking the engineer on the radio

void Game::askAnswer(int item, char* text, int n, std::vector<std::string>& clips) const {
    clips.clear();
    const Car& me = race.player();
    auto clip = [&](const char* c) { clips.push_back(std::string("16_ask_") + c); };
    switch (item) {
    case ASK_GAPS: {
        if (race.session != SES_RACE) {
            // practice / qualifying: the best lap against the class's fastest
            const Car* top = nullptr;
            for (const Car& c : race.cars) if (c.def->cls == me.def->cls && c.bestLap > 0 && (!top || c.bestLap < top->bestLap)) top = &c;
            if (me.bestLap <= 0) { snprintf(text, n, "No time from you yet%s", top ? "" : " - nobody has one"); clip("gap_notime"); }
            else if (top == &me) { snprintf(text, n, "You're fastest in class, %d:%06.3f", (int)(me.bestLap / 60), fmodf(me.bestLap, 60)); clip("gap_fastest"); }
            else { snprintf(text, n, "+%.3f to the fastest in class, #%d", me.bestLap - top->bestLap, top->number); clip("gap_off"); }
            break;
        }
        // the race: the class cars just ahead and just behind on the road, in seconds at our pace
        const Car *ahead = nullptr, *behind = nullptr;
        for (const Car& c : race.cars) {
            if (&c == &me || c.def->cls != me.def->cls || c.finished) continue;
            if (c.total > me.total && (!ahead || c.total < ahead->total)) ahead = &c;
            if (c.total < me.total && (!behind || c.total > behind->total)) behind = &c;
        }
        float vAvg = me.lastLap > 0 ? race.track.length / me.lastLap : 45.0f;
        float ga = ahead ? (ahead->total - me.total) / vAvg : -1, gb = behind ? (me.total - behind->total) / vAvg : -1;
        char a[40], b[40];
        if (ahead) snprintf(a, sizeof a, "%.1f s to #%d", ga, ahead->number); else snprintf(a, sizeof a, "you lead the class");
        if (behind) snprintf(b, sizeof b, "#%d %.1f s behind", behind->number, gb); else snprintf(b, sizeof b, "nobody behind");
        snprintf(text, n, "Gaps: %s, %s", a, b);
        clip(ahead && ga < 1.0f ? "gap_close_ahead" : (behind && gb < 1.0f ? "gap_close_behind" : (ahead ? "gap_hold" : "gap_lead")));
        break;
    }
    case ASK_FUEL: {
        float lf = race.lapFuel(me);
        float laps = lf > 0 ? me.fuel / lf : 99;
        if (!race.real.on(race.real.fuel)) { snprintf(text, n, "Fuel's not being used today"); clip("fuel_ok"); break; }
        snprintf(text, n, "Fuel: %.0f %% - about %.1f laps left", me.fuel * 100, laps);
        clip(laps < 2.2f ? "fuel_box" : (laps < 5 ? "fuel_soon" : "fuel_ok"));
        break;
    }
    case ASK_WEATHER: {
        char now[48], next[48], ty[48];
        race.forecast(now, next, ty);
        snprintf(text, n, "%s. %s", now, next);
        bool rainNext = race.rain < 0.1f && strstr(next, "ain") != nullptr;
        clip(race.rain > 0.15f ? (race.rainTarget < race.rain ? "wx_easing" : "wx_wet") : (rainNext ? "wx_rain_coming" : "wx_dry"));
        break;
    }
    case ASK_TYRES: {
        float T = me.tyreTemp();
        snprintf(text, n, "%s tyres: %.0f %% worn, %.0f C", TYRE_NAME[me.tyre], me.wear * 100, T);
        clip(me.wear > 0.75f ? "tyres_worn" : (T < 70 ? "tyres_cold" : (T > 110 ? "tyres_hot" : "tyres_good")));
        break;
    }
    default: {
        if (pitPlanSel >= 0 && pitPlanSel < PLANS) {
            const PitPlan& q = pitPlans[pitPlanSel];
            snprintf(text, n, "Plan %d at the stop: %s, fuel %.0f %%%s", pitPlanSel + 1, q.tyres ? TYRE_NAME[q.tyre] : "no tyres", q.fuel * 100, q.swapDriver ? ", driver change" : "");
            char b[24]; snprintf(b, sizeof b, "16_plan_%d", pitPlanSel + 1); clips.push_back(b);
        } else {
            snprintf(text, n, "No plan called - pick one on the pit radio");
            clips.push_back("16_plan_empty");
        }
        break;
    }
    }
}

void Game::askEngineer(int item) {
    char b[96]; std::vector<std::string> clips;
    askAnswer(item, b, sizeof b, clips);
    race.message(b, RGBA(140, 200, 255));
    // his voice: each clip as he gets to it (one not recorded yet: skipped, the words are on the screen)
    radioQ.clear();
    for (auto& c : clips) radioQ.push_back(c);
}

// ------------------------------------------------------------------ the pit radio menu
int Game::pitRadioRows(int* rows) const {
    int n = 0;
    // the plans only in a race (they're for the stop); time trial has none
    if (raceLoaded && race.session == SES_RACE && !race.set.timeTrial)
        for (int r = PR_PLAN1; r <= PR_CANCEL; r++) rows[n++] = r;
    for (int r = PR_GAPS; r <= PR_STATUS; r++) {
        if (r == PR_STATUS && !(raceLoaded && race.session == SES_RACE && !race.set.timeTrial)) continue;
        rows[n++] = r;
    }
    return n;
}

void Game::pitRadioOpen(bool byButton) {
    if (raceLoaded) pitPlansLoad(race.era);
    // it always opens at the top (Plan 1; Gaps outside a race) -- or on the plan that's called -- so the
    // swipes to a row are the same every time, without looking
    int rows[PR_COUNT];
    pitRadioRows(rows);
    radioSel = rows[0];
    if (pitPlanSel >= 0 && rows[0] == PR_PLAN1) radioSel = PR_PLAN1 + pitPlanSel;
    radioOpen = true; radioByButton = byButton; radioIdle = 0;
}

void Game::pitRadioMove(int d) {
    int rows[PR_COUNT], n = pitRadioRows(rows), k = 0;
    for (int i = 0; i < n; i++) if (rows[i] == radioSel) k = i;
    k = (k + (d < 0 ? n - 1 : 1)) % n;          // (wraps round)
    radioSel = rows[k]; radioIdle = 0;
}

void Game::pitRadioPick() {
    int row = radioSel;
    radioOpen = false; radioIdle = 0;
    if (row >= PR_PLAN1 && row <= PR_PLAN4) callPitPlan(row - PR_PLAN1);
    else if (row == PR_CANCEL) cancelPitPlan();
    else askEngineer(row == PR_STATUS ? ASK_PLAN : row - PR_GAPS);
}

// The rear touch pad (Vita). The pad is where the hands rest, so only a TAP counts:
// a finger down and up again within TAP_TIME, moving less than TAP_MOVE, with no other finger landing
// at the same moment (two fingers together: a grip shifting, not a tap). A finger that stays down longer
// -- a resting palm or fingertip -- is ignored for as long as it stays, and doesn't stop another finger's
// tap. While the menu is open, a finger that landed after it opened SWIPES: every SWIPE_STEP of travel
// up or down the pad from where it last stepped moves the highlight one row (fingers already resting
// when it opened can't drift it)
void Game::pitRadioTouch(const Pad& p, float dt, bool allowed) {
    backClock += dt;
    bool seen[4] = {false, false, false, false};
    for (int i = 0; i < p.backN && i < 4; i++) {
        int f = -1;
        for (int k = 0; k < backFN; k++) if (backF[k].id == p.backId[i]) f = k;
        if (f < 0 && backFN < 4) {
            // a finger landing: crowded if another one landed within a tap's time of it (both ways)
            f = backFN++;
            BackFinger& n = backF[f];
            n = BackFinger(); n.id = p.backId[i]; n.t0 = backClock; n.x0 = n.x = p.bx[i]; n.y0 = n.y = n.stepY = p.by[i];
            n.forMenu = radioOpen;
            for (int k = 0; k < backFN; k++)
                if (k != f && backClock - backF[k].t0 < TAP_TIME) { backF[k].crowded = true; n.crowded = true; }
        }
        if (f < 0) continue;
        seen[f] = true;
        BackFinger& b = backF[f];
        b.x = p.bx[i]; b.y = p.by[i];
        // swiping (the menu open, a finger put down since): a row per step, up the pad = up the list
        if (radioOpen && b.forMenu && allowed) {
            float d = b.y - b.stepY;
            while (d >= SWIPE_STEP) { pitRadioMove(1); b.stepY += SWIPE_STEP; d -= SWIPE_STEP; }
            while (d <= -SWIPE_STEP) { pitRadioMove(-1); b.stepY -= SWIPE_STEP; d += SWIPE_STEP; }
        }
    }
    // fingers lifted: a tap opens the menu, or (open) chooses the highlighted row
    for (int k = 0; k < backFN; k++) {
        if (seen[k]) continue;
        BackFinger b = backF[k];
        backF[k] = backF[--backFN]; seen[k] = seen[backFN]; k--;
        bool tap = backClock - b.t0 <= TAP_TIME + 1e-4f && fabsf(b.x - b.x0) < TAP_MOVE && fabsf(b.y - b.y0) < TAP_MOVE && !b.crowded;
        if (!tap || !allowed) continue;
        if (!radioOpen) pitRadioOpen(false);
        else if (b.forMenu) pitRadioPick();        // (the tap that opened it can't also choose)
    }
}

// The right stick: LEFT opens the radio (open: closes it), UP / DOWN pick, RIGHT chooses. A push fires
// once it passes RS_FIRE of travel on its main axis, then nothing more until the stick is back inside
// RS_REARM of the centre -- so a drifting stick (or one let go that springs past centre) does nothing.
// Up / down held past RS_FIRE repeat (after RS_DELAY, then every RS_RATE)
void Game::pitRadioStick(const Pad& p, float dt, bool allowed) {
    float x = p.rstickX, y = p.rstickY, ax = fabsf(x), ay = fabsf(y);
    if (!rsArmed) {
        if (ax < RS_REARM && ay < RS_REARM) { rsArmed = true; rsDir = 0; return; }
        // held: up / down repeat while it stays pushed that way
        bool still = (rsDir == 1 && y <= -RS_FIRE) || (rsDir == 2 && y >= RS_FIRE);
        if (still && radioOpen && allowed && (rsRepeat -= dt) <= 0) { pitRadioMove(rsDir == 1 ? -1 : 1); rsRepeat = RS_RATE; }
        return;
    }
    if (ax < RS_FIRE && ay < RS_FIRE) return;
    rsArmed = false; rsRepeat = RS_DELAY;
    rsDir = ax >= ay ? (x < 0 ? 3 : 4) : (y < 0 ? 1 : 2);      // 1 up, 2 down, 3 left, 4 right
    if (!allowed) return;
    if (rsDir == 3) { if (radioOpen) radioOpen = false; else pitRadioOpen(false); }
    else if (!radioOpen) return;
    else if (rsDir == 4) pitRadioPick();
    else pitRadioMove(rsDir == 1 ? -1 : 1);
}

void Game::drawPitRadio() {
    static const char* TY_SHORT[TY_COUNT] = {"Soft", "Med", "Hard", "Inter", "Wet"};
    int rows[PR_COUNT], n = pitRadioRows(rows);
    // (right side, between the lap timer and the speed panel: 16 + 12 a row + 12 high)
    const float RH = 12.0f, w = 176, x = SCREEN_W - w - 8, y = 52, h = 16 + n * RH + 12;   // (ends at y 200: clear of the hybrid bar)
    gfx::setDepthTest(false); gfx::setBlend(true);
    gfx::drawFill2D(x, y, w, h, RGBA(8, 12, 20, 215));
    gfx::drawFill2D(x, y, w, 2, RGBA(80, 180, 255));
    R.font.draw(x + 7, y + 4, "PIT RADIO", RGBA(140, 200, 255), 0.6f);
    bool fuel = raceLoaded && race.ep().refuel;
    for (int i = 0; i < n; i++) {
        int r = rows[i];
        float ry = y + 17 + i * RH;
        char b[64]; u32 col = WHITE;
        if (r <= PR_PLAN4) {
            int c = r - PR_PLAN1;
            const PitPlan& q = pitPlans[c];
            if (!pitPlanSet[c]) { snprintf(b, sizeof b, "Plan %d  (empty)", c + 1); col = DIM; }
            else {
                char f[16] = "";
                if (fuel && q.fuel >= 0.9f) snprintf(f, sizeof f, ", full");
                else if (fuel && q.fuel <= 0) snprintf(f, sizeof f, ", no fuel");
                else if (fuel) snprintf(f, sizeof f, ", %.0f%%", q.fuel * 100);
                snprintf(b, sizeof b, "Plan %d  %s%s%s", c + 1, q.tyres ? TY_SHORT[q.tyre] : "no tyres", f, q.swapDriver ? ", swap" : "");
                if (c == pitPlanSel) col = RGBA(255, 220, 60);      // (the one called)
            }
        } else if (r == PR_CANCEL) { snprintf(b, sizeof b, "Cancel plan"); col = pitPlanSel >= 0 ? RGBA(255, 140, 110) : DIM; }
        else { static const char* N[5] = {"Gaps", "Fuel", "Weather", "Tyres", "Plan status"}; snprintf(b, sizeof b, "%s", N[r - PR_GAPS]); }
        if (i > 0 && r == PR_GAPS) gfx::drawFill2D(x + 6, ry - 1.5f, w - 12, 1, RGBA(60, 70, 90));   // (plans | questions)
        if (r == radioSel) gfx::drawFill2D(x + 3, ry - 1, w - 6, RH, RGBA(80, 180, 255, 225));
        R.font.draw(x + 8, ry, b, r == radioSel ? RGBA(10, 14, 20) : col, 0.56f);
    }
    R.font.draw(x + 7, y + h - 11, radioByButton ? "up / down, let go to choose" : "R stick: up / down, > choose, < close", DIM, 0.44f);
}
