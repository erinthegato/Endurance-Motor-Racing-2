// Engine sound: the Unity project's recorded engine loops, pitched with the revs.
#pragma once
#include "platform.h"
#include "data.h"

namespace sound {
void init();
void shutdown();
// voice 0 = the player's car, 1..OPPONENT_VOICES = the nearest opponents (3 on the Vita, 8 on the PC)
#ifdef PLATFORM_DESKTOP
static const int OPPONENT_VOICES = 8;
#else
static const int OPPONENT_VOICES = 3;
#endif
// engines with a "<sound>_off" loop blend it in off the throttle. doppler: pitch factor (a passing car
// higher coming, lower going); dull: 0..1 treble lost to distance (-1: just `muffled`)
void setVoice(int voice, const CarDef* car, float rpm, float volume, float pan, bool muffled, float throttle = 1,
              float doppler = 1, float dull = -1);
void silence();
void setMaster(float v);
// the room the engines are heard in: 0 the open air .. 1 a bare concrete box. The pit garage (sat in the car
// or on foot in it) answers the engines back with a few short reflections; the pit lane a little
void setRoom(float wet);
float roomLevel();             // (tests) the level asked for
void setVolumes(float music, float engine, float sfx, float radio);   // each 0..1
// Menu music: the tracks in DATA/music (listed in playlist.txt) in shuffled order.
void musicEnable(bool on);     // fades in / out; a new random track starts each time it comes back on
void musicCut();               // off at once, no fade (loading); musicEnable(true) brings it back
bool quiet();                  // (tests) no music, engine, effect, radio or loop playing
void update();                 // call once per frame: reads ahead from the memory stick
const char* nowPlaying();      // "Artist - Title" of the current track, or ""
float trackTime();             // seconds since the current track started
// The music plays through PA speakers: up to 4 at once. gain 0..1, pan -1 (left) .. 1 (right),
// delay = distance / speed of sound, dull = 0..1 extra muffling (far away / heard from a cockpit).
void setSpeaker(int i, float gain, float pan, float delaySec, float dull);
void paddockSpeakers();        // the fixed set used in the menus
void speakerState(int i, float* gain, float* pan, float* dull);   // (tests) the level, side and dullness asked of PA speaker i
float musicLevel();
bool musicWanted();             // (tests) the music asked on (fading in or playing)            // current music fade level 0..1 (tests)
// Effects from DATA/sfx: one-shots (pan -1..1), the engineer's radio, and two loops (0 rain, 1 crowd)
void play(const char* name, float vol, float pan);
int playedCount(const char* prefix);   // (the tests) effects asked for so far whose name starts with prefix
bool radio(const char* name);  // e.g. "16_box" plays radio_16_box.raw (a new call cuts the last one off); false: no such clip
bool radioBusy();
bool voice(const char* name);  // a voice in the garage, e.g. "setup_greet" (DATA/sfx/setup_greet.raw): its own channel; false: no such clip
bool voiceBusy();
void loop(int slot, const char* name, float vol);
// Settings > Sound > Music: every song of the playlist, each switched on or off for the whole game
const int MUSIC_HQ = -2;        // (musicClass) the headquarters' own piece: heard there, never in the shuffle
const int MUSIC_TITLE = -3;     // (musicClass) the title screen's own piece (title_theme.emu): heard there, never in the shuffle
int musicCount();
const char* musicName(int i);   // "Artist - Title"
int musicClass(int i);          // ERA_HYPER / ERA_GT3: plays only in that class; -1 both; MUSIC_HQ: headquarters
bool musicOn(int i);
bool musicOnFile(const char* file);   // the song DATA/music/<file>, switched on (true if it isn't in the playlist)
void musicSetOn(int i, bool on);
const char* musicOffList();     // the songs off, file names separated by spaces (settings.cfg)
void musicSetOffList(const char* list);
void musicPreview(int i);       // play this one now
void testNextSong();           // tests only: the next song in the playlist (the game has no skip)
void stopEffects();
int freeEffects();             // unload every cached effect (they load again when next played); returns KB freed
void musicDirect(bool on);     // true: plain stereo (menus); false: through the PA speakers (trackside)
// skipping time (the garage clock at x4 / x16, the race on fast-forward): the music fades in fully,
// as plain mono (no PA speakers, no distance or direction). 0 = off, 1 = full
void musicFull(float target);
void musicEra(int era);        // the era picked in the menus: its own songs join the shuffle (playlist.txt 3rd column)
void musicPodium(bool on);
bool musicPackMissing();
const char* musicForced();    // the fixed piece playing instead of the playlist ("" for the playlist)      // the music pack (Vita: uma0:data/EnduranceMotorRacing2/DATA/music, or ux0:) isn't installed
void musicFile(const char* file, bool once = false);   // play DATA/music/<file> instead of the playlist; nullptr = playlist
float musicPos();              // seconds of the current piece actually heard     // the podium music, straight (not through the PA); off = back to the playlist
}
