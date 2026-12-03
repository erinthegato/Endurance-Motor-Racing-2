// Player settings (settings menu): sound, performance / vsync, button bindings. Saved to settings.cfg.
#pragma once
#include "platform.h"
#include "realism.h"
#include "hud.h"

// L and R are not bindable: they brake (L) and accelerate (R) while driving (the rear touch pad skips songs in the menus)
enum Button { BTN_NONE = -1, BTN_CROSS = 0, BTN_CIRCLE, BTN_SQUARE, BTN_TRIANGLE, BTN_SELECT, BTN_UP, BTN_DOWN, BTN_COUNT };
enum Action { ACT_ACCEL = 0, ACT_BRAKE, ACT_GEAR_UP, ACT_GEAR_DOWN, ACT_CAMERA, ACT_LOOK_BACK, ACT_PIT, ACT_MAP, ACT_DRS, ACT_COUNT };   // (settings.cfg before v9 had a 10th: the HUD mode)
extern const char* BUTTON_NAME[BTN_COUNT];
extern const char* ACTION_NAME[ACT_COUNT];

// practice / qualifying / time trial sessions: a fixed 30 min minimum, up to an hour
static const int SESSION_MIN_MIN = 30, SESSION_MIN_MAX = 60;

struct Config {
    // sound, 0..10
    int master = 8, music = 7, engine = 8, effects = 8, radio = 9;
    // performance
    int preset = 0;          // 0 quality, 1 balanced, 2 performance, 3 custom, 4 potato (the least memory, the most frames)
    bool vsync = true;
    int fps = 0;             // 0 = 60, 1 = 30 frames a second
    int distance = 0;        // 0 far, 1 medium, 2 near
    bool scenery = true;     // all trackside trees / signs, or only the near ones
    bool effects3d = true;   // full smoke, spray and rain, or reduced
    bool showFps = false;
    bool autoQuality = true; // lower the detail by itself when the frame rate drops (see Game::autoQualityStep)
    int attract = 10;
    bool attractOn = true;
    int trackMusic = 7;      // the soundtrack through the circuit's PA speakers on track (practice, qualifying, race): 0 off, 1..10 its level   // the attract movie when the main menu is left alone (off: never)
    bool spins = true;       // steering far past the grip makes the rear step out and the car spin
    // PS Vita: steer by turning the console (0 off, 1 gentle, 2 normal, 3 strong); reversed if it turns the wrong way
    int tilt = 0; bool tiltInvert = false;
    bool mirror = true;      // PS Vita: rear-view mirror at the top of the screen
    // cockpit: hide the steering wheel (and its screen); hidden, the cockpit always shows the virtual HUD
    bool hideWheel = false;
    // what the cockpit view shows: 0 the car's own instruments only, 1 instruments + the timing boxes and
    // map, 2 instruments + every HUD element (speed and gear too), 3 virtual HUD (the car's screens off)
    int cockpitShow = 1;
    // the custom HUD (pause menu > Customise HUD): each element shown or hidden, moved and resized
    // (the rear-view mirror's on / off is `mirror` above)
    HudElem hud[HUD_COUNT];
    bool hudGrid = true;     // Customise HUD: moves snap to an 8-pixel grid
    bool captions = false;   // Settings > Sound: every voice line's words on the screen (Game::caption)
    bool lamps = true;       // Settings > Display > Headlights: real lights (gfx::setRealLight); off: the old night overlay
#ifdef PLATFORM_DESKTOP
    int carsShown = 12;      // Settings > Display > Cars shown: the nearest this many (0: all); the rest pop in
#elif PLATFORM_PS3
    int carsShown = 12;
#else
    int carsShown = 10;
#endif
    bool debugLog = false;   // Settings > Display > Debug log: log.txt notes the frame rate, the lighting and each session
    // Settings > Display (the PC and the PS3, where the GPU does them; Potato turns them all off):
    bool shadows = true;     // the sun's shadows
    bool sideMirrors = true; // the side mirrors' live pictures
    bool groundDetail = true;// the ground's patches and grain, the road's sheen (wet in the rain)
    bool litScenery = true;  // the PC set's models with normals lit by the sun and the headlights (off: their baked look)
    int safeArea = 100;      // Settings > Display > Safe area: the HUD and the menus at this % of the screen (80..100; the PC, the PS3)
    int vibration = 2;       // Settings > Camera and cockpit > Vibration: 0 off, 1 light, 2 normal, 3 strong (input::rumble)
    int steps = 7;           // Settings > Sound > Footsteps: the footsteps on foot and the stairs' steps, 0..10 (7: as made)
    bool hudOn(int id) const { return id == HUD_MIRROR ? mirror : (hud[id].on < 0 ? hudDefaultOn(id) : hud[id].on != 0); }
    void resetHud() { for (HudElem& e : hud) e = HudElem(); mirror = true; }
    // named HUD layouts (Customise HUD > LAYOUTS): the layout saved into one, put back from it. Not saved yet:
    // Race and Endurance are the default layout, Minimal a lean one (position, speed, map, flags, messages,
    // the spotter and the mirror). Kept in settings.cfg as optional "hudslot" lines
    static const int HUD_SLOTS = 3;
    HudElem hudSlot[HUD_SLOTS][HUD_COUNT];
    int slotMirror[HUD_SLOTS] = {1, 1, 1};
    bool slotSaved[HUD_SLOTS] = {false, false, false};
    void saveSlot(int k) { if (k < 0 || k >= HUD_SLOTS) return; for (int i = 0; i < HUD_COUNT; i++) hudSlot[k][i] = hud[i]; slotMirror[k] = mirror; slotSaved[k] = true; }
    void loadSlot(int k);
    // steering help: 0 off, 1 light, 2 strong (no slides or spins; the default: -1 = not set yet)
    int steerHelp = -1;
    // button (d-pad) steering: 0 quick, 1 smooth, 2 extra smooth (the wheel winds on and back more gently)
    int padSteer = 1;        // (Smooth for new players)
    int help() const;   // PS Vita: holding the rear touch pad looks behind (off: fingers resting on it would)
    bool swearing = false;   // the engineer swears on a bad day (Settings > Sound)
    // race cameras: turn the view toward the coming corner's apex; the cockpit's high-speed rumble
    bool lookApex = true, rumble = true;
    bool proximity = true;     // the HUD's spotter: cars alongside and close behind
    bool hyperpole = true;     // race weekends: the WEC Hyperpole shootout after qualifying (top ten of each class)
    // practice / qualifying / time trial session length, minutes: 30 (the minimum) .. 60, in steps of 10 (race settings)
    int sessionMin = 30;
    int pitCam = 0;          // pit stops and the garage: 0 cinematic camera, 1 your own camera        // seconds idle on the main menu before the highlights start (5..30)
    // BTN_NONE = the action has no button
    Realism real;            // car realism and mechanical problems (settings > Car realism)
    int bind[ACT_COUNT] = {BTN_CROSS, BTN_SQUARE, BTN_NONE, BTN_NONE, BTN_TRIANGLE, BTN_CIRCLE, BTN_SELECT, BTN_UP, BTN_DOWN};

    void load();
    bool loadFile(const char* path);          // (one file: load() tries the backup after it)
    void save() const;
    void apply(int autoLevel = 0) const;   // push the values into sound / renderer / display; autoLevel 1..4 = detail lowered automatically
    void setPreset(int p);
    void resetBinds();
    void rebind(int action, int button);   // a button already in use swaps with the old one
};
extern Config cfg;

bool held(const Pad& p, int button);
inline bool held(const Pad& p, Action a) { return held(p, cfg.bind[a]); }
void clearBind(int action);
const char* buttonName(int b);     // "None" for an unbound action
int firstHeld(const Pad& p);         // -1 if none of the bindable buttons is down
