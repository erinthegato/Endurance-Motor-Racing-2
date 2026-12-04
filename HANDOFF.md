# Handoff — Endurance Motor Racing 2.0 (PS Vita) — for Claude

You are picking up a game that is **finished and shipping**, not a greenfield project. Every push to
`main` becomes a release the user installs on their Vita. So: small changes, tests first, no rewrites.

State when this was last updated (2 Dec 2026):

| | |
|---|---|
| Repo | `erinthegato/Endurance-Motor-Racing-2` |
| Branch | **`main`** (the old `emr-hd` branch is history; do not resurrect it) |
| Latest release | check GitHub Releases (v3.19 before the 2 Dec batch; CI numbers each push) |
| Next version | CI makes it automatically; you never type a version |

---

## 1. Who you are working for

The user is **not a programmer**. They play the game on a real PS Vita and report what they see in
their own words ("you can walk straight through the glass and drop into the stairwell").

- Reply in short, plain sentences. No jargon, no code dumps, no lecture.
- Show a **picture** of what changed whenever it is visible (see §3 for screenshots), and use a small
  table or list where a chart would help.
- When you finish: say what changed, that it is released as `v3.N`, and what to install.
- They asked for honest reporting: if something could not be tested here, say so.

## 2. What "done" looks like

```text
   symptom / request
        |
        v
   reproduce it (a test mode, or read the exact code path)  <-- never guess
        |
        v
   smallest change that fixes the cause
        |
        v
   build + run the modes that touch it  ---> FAIL? back up one step
        |
        v
   look at a screenshot if it is visible
        |
        v
   one commit  ->  push to main
        |
        v
   CI: Vita VPK + Windows zip + full test suite  (~15-20 min)
        |
        v
   GitHub release v3.<last minor + 1> appears by itself
        |
        v
   tell the user, in plain words, with a picture
```

Do not commit to a side branch and stop there — the user expects the release. (A branch named
`test-…` publishes a **pre-release** VPK instead, which is the safe way to try something risky on the
console before it reaches `main`.)

---

## 3. Build and test here

There is no Vita and no emulator in this workspace, so all testing is the PC build with the game's own
test harness (`tests/pc_main.cpp`).

**The headless build used for every test in the last sessions** (no SDL, no window; the real PC
renderer drawing offscreen through software GL):

```bash
g++ -O2 -std=c++17 -w -Isrc -Itests -I.build-inc -o emr_test \
    $(ls src/*.cpp | grep -v platform_vita | grep -v platform_desktop) \
    tests/pc_main.cpp /usr/lib/x86_64-linux-gnu/libz.so.1
./emr_test hq .shots          # <mode> <outdir> — two arguments, always
```

Other builds, for reference:

| Command | What you get |
|---|---|
| `make -f Makefile.headless -j8` | `emr_gl`: the **real PC renderer** (`platform_desktop.cpp`) offscreen through Mesa EGL. Use it for anything PC-only (photo capture, the picture's size): `emr_test` uses the software renderer (`platform_pc.cpp`) and will not show those bugs. `EMR_W=1920 EMR_H=1080` sets the window |
| `make -f Makefile.pc asan` | `emr_test_asan`, what CI runs (address + UB sanitizer) |
| `cmake -S vita -B build-vita` | the real Vita build — **only CI has the toolchain**, don't try it here |

Test modes print one line each, ending in `ok` or `FAIL`; the exit code is the truth. `.github/workflows/build.yml`
holds the authoritative list of what CI runs. The modes you will actually need:

| Area | Mode |
|---|---|
| Headquarters room, stairs, parapet, class from the garages | `hq` |
| The team computer (settings only) | `hqmenu` |
| The principal's voice lines at HQ | `hqvoice` |
| Walking in the pits / garages | `walk`, `garage`, `garagerain` |
| Menus, Settings, HUD editor | `menuhud`, `hudsessions`, `hudedit` |
| Career, R&D, facilities, saves, history | `careerhist`, `careerrival`, `careereng`, `careerlen`, `careerdebt` |
| A race, replays, photos | `race <track> <car> <laps> <opps> <outdir>`, `replay lemans …`, `podium` |
| Performance and memory | `potato`, `memcycle`, `boottime`, `perf`, `bench` (writes `perf.log` with each scene's heap peak) |
| Save backups | `careerbak` |
| Captions, the photo album, HUD layouts + Settings reset | `captions`, `photoalbum`, `layouts` |
| The R&D simulator's quali run, pit stop practice | `simrun`, `pitpractice` |
| What each scene on foot costs to draw (before / after a speed-up) | `walkperf [outdir]` (not a pass / fail test) |
| Data files intact | `swapcheck DATA HD PC` |

Run tests **from the repo folder, one at a time**: they share `settings.cfg` and the career saves there, and
`careerdebt` / `careerhist` read fixture files by relative path. (A test you need to run while another is
going: run it from a scratch folder with `DATA`, `HD` and `PC` linked in -- everything but those two passes
there.) Every mode above is in CI. **CI's check is the test's last line, exactly `<mode>: ok`**: a new mode
that ends on anything else ("ok (0 bad)") fails the build even when it passed. The quickest whole check
before a push: pull each `run:` of the `pc-test` job out of `.github/workflows/build.yml` into one script
and run it against `make -f Makefile.pc asan` (about 45 minutes).

**Screenshots** come out as `.ppm` at 1280×720 in the `outdir` (`pc::saveShot` silently writes
nothing if the directory does not exist — `mkdir -p` first). Convert them with this script (there is no
Pillow or ImageMagick in this image):

```python
# ppm2png.py — python3 ppm2png.py shots/hq_0.ppm
import sys, zlib, struct
def read_ppm(path):
    data = open(path, 'rb').read(); assert data[:2] == b'P6'
    i = 2; v = []
    while len(v) < 3:
        while data[i] in b' \t\r\n': i += 1
        if data[i:i+1] == b'#':
            while data[i] not in b'\r\n': i += 1
            continue
        s = i
        while data[i] not in b' \t\r\n': i += 1
        v.append(int(data[s:i]))
    i += 1; w, h, _ = v
    return w, h, data[i:i + w*h*3]
def write_png(w, h, rgb, out):
    raw = b''.join(b'\x00' + rgb[y*w*3:(y+1)*w*3] for y in range(h))
    ch = lambda t, d: struct.pack('>I', len(d)) + t + d + struct.pack('>I', zlib.crc32(t+d) & 0xffffffff)
    open(out, 'wb').write(b'\x89PNG\r\n\x1a\n'
        + ch(b'IHDR', struct.pack('>IIBBBBB', w, h, 8, 2, 0, 0, 0))
        + ch(b'IDAT', zlib.compress(raw, 9)) + ch(b'IEND', b''))
for p in sys.argv[1:]:
    w, h, rgb = read_ppm(p); out = p.rsplit('.', 1)[0] + '.png'
    write_png(w, h, rgb, out); print(out, w, 'x', h)
```

Tests also drop stray `.ppm` files in the repo root — **never commit those** (`.gitignore` does not
catch all of them). `.preview/` holds the pictures that were shown to the user; add yours there.

**Adding a source file** means listing it in all four build files: `Makefile.headless`, `Makefile.pc`,
`CMakeLists.txt`, `vita/CMakeLists.txt`. Miss one and CI fails.

**Vita build gotcha**: if CI stops with `vita-elf-create … segment 1 overlaps`, raise `VITA_PAD` in
`src/platform_vita.cpp` (currently 7168) by 1024 and push.

---

## 4. Rules that will break the game if you ignore them

1. **Saves must keep loading.** The user has a career going.
   - `settings.cfg`: append a new *optional* line at the end of `Config::save`, read it in
     `Config::load` with `fscanf` and a default (copy `hudgrid` / `musicoff`).
   - `career.sav`: a raw `struct Career` dump, `CAREER_VERSION = 4`. New fields go **last**, bump the
     version, and add a load branch (`else if (ok && c.version == 3 && n >= offsetof(...)) { reset the
     new fields; old = true; }`). Never reorder or remove a field.
   - `setups.sav` (`EMSU2`) and race saves (version 10) follow the same "append, then branch" idea.
   - Every save keeps the old file as `<name>.bak` first (`src/savebak.h`); loads fall back to it only when
     the main file is there but damaged. A save deleted on purpose uses `savebak::drop` so its backup goes too.
     Never use `rename` for saves: only `fopen` / `remove` are wrapped to the saves' folder.
2. **The stairwell has one source of truth**: `src/stairwell.h`. The lobby well, the flight, the
   landing's head and the walk triggers (`stair::atTop`, `stair::atFoot`) are all derived from those
   numbers. Do not copy a coordinate into `walk.cpp` or `menu.cpp` — that is exactly how the stairs
   once stopped working.
3. **60 fps on a real Vita.** No `new`, no `std::string` building, no big temporaries inside per-frame
   draw loops; reuse buffers. `potato` measures draw calls, vertices and heap.
4. **No new libraries, no network calls, no title-ID change** (`EMRH00027`), no changes to
   `.env` (never read or print it; the ElevenLabs key in it is the user's).
5. **One feature per commit**, plain-English message in the existing style ("Make the stair parapet
   solid, and give the computer the settings only"). Comments explain *why*, in the same voice as the
   code around them.
6. Run the tests that touch your change **before** pushing. If an unrelated mode fails, check whether
   it already failed on a clean tree before blaming yourself.

---

## 5. Map of the code

| File | What lives there |
|---|---|
| `src/game.h` / `game.cpp` | `Game`: `enum Screen`, update/draw dispatch, race flow, pause menu, photo mode, results |
| `src/menu.cpp` | Menu screens, HQ lobby build (`buildHQ`), Settings, career pages, showroom |
| `src/walk.cpp` / `walk.h` | On foot: the lobby, the garage level (`WALK_HALL`), the pits, the R&D HQ; `Walker`, stations, collision, first-person view |
| `src/stairwell.h` | The stairwell's numbers and the two walk triggers (see §4.2) |
| `src/career.h` / `career.cpp` | Career: money, sponsors, drivers, R&D projects (`RdProj`), facilities, rival, history, save/load |
| `src/race.cpp` / `race.h` | Physics, race control, pit stops, driver changes, tyre model |
| `src/racecontrol.cpp` | Pit boxes, team manager, race control messages |
| `src/render.cpp`, `render_fx.cpp` | HUD, sky, cars, pit lane, garages, weather |
| `src/hud.cpp` / `hud.h` | Custom HUD elements and the in-race editor |
| `src/sound.cpp` / `sound.h` | Music playlist, effects, radio, `voice()` clips from `DATA/sfx` |
| `src/settings.cpp` | `Config cfg` ↔ `settings.cfg` |
| `src/platform_vita.cpp` | GXM renderer, audio thread, data pack reader, save paths |
| `src/platform_desktop.cpp` | PC/Windows renderer (SDL2 + OpenGL, Moonlight streaming) |
| `src/png.h` | PNG **reader** only (textures) — there is no writer yet |
| `tools/make_vpk.py` | Packs `DATA`/`HD` into `data.epk` |
| `tools/radio/*.py` | Cut ElevenLabs takes into `DATA/sfx/*.raw` clips |
| `tests/pc_main.cpp` | Every test mode |
| `.github/workflows/build.yml` | Vita VPK, Windows zip, the whole test suite, the release |

**Install layout (easy to get wrong):** the release is called *Endurance Motor Racing 2.0*, but the
game's own folder is still **`uma0:data/EMRHD`** (`ux0:` if there is no `uma0:`), kept that way so old
saves load. The music pack installed for EMR 2.0 is read from `uma0:data/EnduranceMotorRacing2/DATA/music`.
Both are handled in `src/platform_vita.cpp` (`saveDir`, `packRoot`).

---

## 5b. The PS3 edition (on main since 3 Dec 2026, v3.28)

- `src/platform_ps3.cpp` (PSL1GHT) + `ps3/shaders` (Cg, compiled offline by `cgcomp`) + `ps3/Makefile`
  -> `EnduranceMotorRacing2-PS3.pkg`. CI job `ps3` builds it on every push; releases attach it when it
  builds (a failed PS3 build never holds up the Vita / PC release).
- Assets: read in the order `PS3/`, `PC/`, `HD/`, `DATA/` (the PC set, minus its `crew_*` models).
  Blender cars (`.ecm`) are turned round for the big-endian Cell by `endian::fixEcm` (`swapcheck` covers them).
- Textures: palette ones become A8R8G8B8 (big opaque ones DXT1); the Blender cars' pictures are always
  DXT1/DXT5 (`src/dxt.h`, tested by `emr_test dxtcheck`). Our car up to 2048 px, the others 512 (data.cpp).
- Lighting: the Vita's programs (time-of-day tint, grade, lit cars, two headlights); the lamps' beam frames
  are built on the CPU (`lampFrame`). Fragment constants: a patched copy of the program per distinct set
  of values, in a double-buffered video-memory ring (`fragmentCopy`).
- The PC's sun shadows, side mirrors and see-through glass (`pcGlass()` true): a 2048 x 2048 depth map
  (`beginShadow`; the RSX compares and blends 4 texels itself: `shadow.cgh`), received by `world_sh` and
  `mesh_sh`; each mirror drawn into its own picture (`beginMirrorView`), the glass `mesh_glass`. A shadow
  map older than the last frame is not used. The Potato preset turns shadows and mirrors off.
- Ground detail (`setSurface`): `world_gnd*` / `world_road*` (the PC's patches, grain, dry grass, the road's
  sheen -- wet from the road's material). Noise from a 64 x 64 tiling picture (`noiseTex`), not maths.
- The PC set's models with normals (`attachNormals`, 'EMN1') are drawn lit by the cars' programs
  (`drawLitModel` / `litSetup`), the baked sun taken out of their colours (the PC's `litVboFor`).
- Settings > Display (PC and PS3, rows 33-36 when `gfx::pcGlass()`): Shadows, Side mirrors, Ground detail,
  Lit scenery -> `perf.shadows / sideMirrors / ground / litScenery` (all off with Potato); lit scenery
  reaches the platforms as `Lighting::litModels`. Saved as settings.cfg's last line `gfx a b c d`
  (test `gfxsettings`). Settings lists past 12 rows scroll. The cars' shadows: 5 taps (`sunVis5`).
- Vibration (`input::rumble(light, heavy)`, every platform; `Game::updateHaptics`, called from `update`):
  kerbs, grass / gravel, the plank, sausage kerbs, knocks (`Race::Handling::jolt`, set in collide / wallHit),
  flat spots, lock-ups, wheelspin, the rev limiter, gear changes. Settings > Camera and cockpit > Vibration
  (Off / Light / Normal / Strong), settings.cfg `vibration` line. Test `haptics`. The Vita: PS TV pads only.
- Safe area (Settings > Display, PC and PS3: `cfg.safeArea` 80-100 %, `gfx::setSafeArea`): every platform's
  drawSprites2D / beginInset pull 2D in round the middle (`gfx::safeRect`); full-screen rectangles stay;
  `gfx::SafeOff` for 3D-placed 2D (sun glare, rain). Test `safearea` writes the two pictures.
- PS3 resolution (Settings > Display > Resolution, `gfx::resolution*`): 720p, 1080p at 1280 / 1600 wide
  (the PS3's scaler) or 1920; default 1600 x 1080; kept in save/video.cfg, used from the next start.
- The menus' car (car select, showroom): a change waits 0.15 s, then loads over a few frames while the
  old car stays up (`Renderer::loadCarStep`, menu.cpp). Its Blender pictures are deferred
  (`CarMesh::deferTextures`): only those level 0 shows for numbers[0] and medium tyres are loaded
  (`markWanted`; a draw that finds one missing marks it, `pumpCarTextures`). Where the platform has
  `createTextureDXT` + `sys::startWorker` (PC, PS3) the worker thread reads, decodes, sizes and
  compresses them (`workerStep`, data.cpp; job states JOB_*); the main thread only uploads. PS3: disk
  cache save/texcache/*.pxc. Test `carselect [teams] [shot]` (emr_gl: frame times; EMR_NOWORKER /
  EMR_NOTEXCACHE to compare). PC llvmpipe: worst frame 1800 -> ~65 ms (normal ~43).
  PC / PS3 (`memLimitKB() == 0`): once settled 0.3 s, the teams above and below load in the background
  (`menuNeighbours`); a step to one swaps the next frame (`isCarComplete`). The test prints frames until on show.
- Sound (PC, PS3: `EMR_HQ_MIX` in sound.cpp; `-DEMR_HQ_MIX_FORCE` turns it on in emr_test): sfx are
  decoded to 16-bit at load and played with cubic (Hermite) interpolation, as are the engine loops and the
  music. PS3 audioMain: 16-tap windowed-sinc resampler 44.1 -> 48 kHz (was linear). New sfx format
  'PCM1' (u32 rate, u32 samples, 16-bit LE; endian.h fixRaw): the code-made UI sounds at 44.1 kHz in
  PC/sfx (`make_ui_sfx.py --hq PC/sfx`; the Vita's DATA/sfx stay mu-law). The original recordings are
  not in the repo, so the other sounds cannot be re-made at a higher rate from here.
- Remote Play: `PARAM.SFO` `ATTRIBUTE` 128 (Vita, 852 x 480), set in `ps3/Makefile` (`REMOTE_PLAY`).
- Controls: L1 / R1 brake / throttle (as on the Vita); L2 / R2 analogue brake / throttle (pressure).
- **Not run on a PS3 or in RPCS3 yet.** Build locally: ps3toolchain tarball (see the CI job) + `libCg.so`
  from Ubuntu's `libcg` package, then `make -C ps3 pkg`.

## 6. Just done — don't redo it

| Release | Change |
|---|---|
| v3.15 | The stairs work from **both** ends (walking at them from the lobby goes down; from the landing it goes up, not just O) |
| v3.16 | `src/stairwell.h` created; room and triggers share those numbers; the dead lift code removed |
| v3.17 | The glass parapet is **solid** (only the open end of the flight lets you down); the team computer opens **Settings only** — the class now comes from walking into a garage |
| 2 Dec (evening) | Manager TV HUD follows the watched car; simulator rain runs; footstep echo; R&D carry-over shown + progress bar fix; tests `mgrhud`, `rdcarry` |
| 2 Dec (later) | The R&D simulator is a quali run with gates; pit stop practice; HUD layouts; Settings reset; full-size PC photos and deleting them in the album; the R&D strip; the practice garage much cheaper to draw; the welcome line re-recorded; nine more test modes in CI; the PC's shadow-map size checked |
| 2 Dec | PC photo mode saves the whole picture (it read a corner of the window); the PC picture fills 16:9 screens; save backups; HARVEST / OVR / photo-mode lines kept inside their boxes; the HQ computer's small lines readable; the benchmark logs each scene's heap peak and the Vita's spare heap; `Makefile.headless` links again; docs fixed (save folder is `EMRHD`) |

The class is *not* picked at the computer any more, and `hqMenuSel` is gone with the class rows. If you
read code or notes that say otherwise, they are older than this file.

What it looks like now (pictures from the PC renderer, `.preview/`):

![the top of the flight, parapet on the right](.preview/v317_stairs_top.png)
![the team computer, settings only](.preview/v317_computer.png)

---

## 7. Next steps — pick one, ship it, then stop

Judgement, not orders: the user may want something else entirely. Sizes are a rough evening's work.

| # | Job | Why it matters | Size | Risk |
|---|---|---|---|---|
| 1 | ~~Photo mode saves a picture~~ | **Done, in v3.18** (see below) | — | — |
| 2 | ~~Save backups before every write~~ | **Done** (2 Dec 2026, `src/savebak.h`, test `careerbak`) | — | — |
| 3 | ~~The lobby shows where the stairs are~~ | **Done** (v3.20: an arrow on the floor, a line at the glass) | — | — |
| 4 | ~~Captions for the voice lines~~ | **Done** (v3.20, Settings > Sound) | — | — |
| 5 | ~~Measure, then fix, the walk scenes' frame rate~~ | **Done for the practice garage** (2 Dec: `walkperf`; 319 -> 228 calls, 220k -> 86k vertices). Measure on the Vita next | — | — |
| 6 | ~~R&D page: one strip~~ | **Done** (2 Dec). Still open: a warning on the season-end screen when a project would be lost | S | low |
| 7 | The season-end warning above | A project lost at the year's end is a surprise | S | low |
| 8 | Ask the user for a Vita frame-rate number in the practice garage | The draw cut is measured here, the fps is not | — | — |

### 7.1 Photo mode saves a picture — done

SELECT in photo mode now saves the view as `photos/photo_001.png` in the game's folder (the Vita's
`sceIoMkdir` makes it; the PC makes it beside `settings.cfg`), with a shutter flick and a "Picture saved"
line. The help box, that line and the shutter are kept out of the picture (`phShot` in `Game::frame` draws
the frame clean, then `gfx::readFrame` hands it back and `Game::photoSave` writes it; a PNG writer is
`png::encode` in `src/png.h`). Numbering reads `photos/list.txt`, because **the Vita has no `opendir`** —
remember that for anything else that needs to list a folder. The `photos` test mode covers it (in CI too).
Still to do here if the user wants: a way to look at or copy the pictures from the game, and a cap on how
many there are.

### 7.1b The old plan (kept for the reasoning)

`SCR_PHOTO` (in `src/game.cpp`: `updatePhoto`, `drawPhotoHud`) is a free camera: you can fly round the
car, change the lens, then you leave and the photo is gone. Add a capture on a free button — SELECT is
unused there (X / TRIANGLE toggle the help, SQUARE is the lens, L / R move the camera) — which writes
`EMRHD/photos/photo_001.png` next to the saves, with a toast: "Saved photo 001". `src/png.h` only *reads*
PNG, so add a small writer beside it (zlib is already linked; ~40 lines, same chunk layout as the
reader expects). Keep the capture out of the audio thread.

Test: new mode `photo` — enter from the pause menu, capture, check the file exists, decodes with
`png::decode`, has the screen's size, and the next capture is numbered. Screenshot the toast for the user.

### 7.2 Save backups

Every save is a straight overwrite of a raw struct. Before writing `career.sav`, `settings.cfg`,
`setups.sav` or a race save, copy the old file to `<name>.bak` (one line with `std::rename`); when a
load fails, try the `.bak` once and tell the player plainly ("Career restored from the backup").
Cheap insurance, and it makes future `CAREER_VERSION` bumps much safer.

Test: `careerbak` — save, save again over it, corrupt the main file, load, expect the backup's contents.

### 7.3 The lobby shows where the stairs are

The parapet is solid now, so a player who walks at the glass just stops. Two cheap touches, both from
`stair::*` (no new numbers): a painted line / arrow on the floor at `Y0 + stair::OPEN` pointing down the
flight, and a one-line prompt when the walker is pressed against the parapet box — "The way down is at
the top of the flight" — instead of silence. Nothing new to install: it is drawing and one string.

Test: extend `hq` — walk into the glass, expect the hint; walk round the end, expect the stairs.

### 7.4 Captions for the voice

The principal, the race engineer and the radio all speak. Voice lines already carry their words in some
places (`setupeng::text`, `hqSay`'s subtitle), but a new Settings > Sound row ("Captions: On / Off",
optional line in `settings.cfg`) that draws the words under the HUD for **every** voice line would make
the game playable with the sound off — useful on a handheld, and for anyone hard of hearing.

Test: `captions` — play one HQ line and one engineer call with captions on, assert the HUD text buffer
holds the words; off, assert it is empty.

### 7.5 The walk scenes' frame rate

The practice garage ran at ~38 fps on hardware. **Measure first**: add a `walkperf` mode that loads each
walk scene (lobby, hall, R&D HQ, pits) and prints frames, draw calls and millisecond averages, the way
`potato` does for a race. Then fix what the numbers say — most likely: skip far outdoor scenery while
inside a garage, cull off-screen garages, merge the static walls. Report the before/after numbers to the
user; do not claim a speed-up without them.

### 7.6 The R&D page, one strip

The R&D and facilities pages already list five departments and three facilities (`careerPage` 3 and 4). Put one summary strip at the top:
what each test rig did this week, the season's regulation change, and the races left on each running
project — plus a warning on the season-end screen if a project would be lost when the year rolls over.
Everything it needs is already in `Career` (`rd[]`, `testUsed[]`, `ruleDept`).

Test: extend `careerhist` (where the R&D checks live) with the strip's strings.

### 7.7 Already suggested to the user, not built

Offer these only if they ask; they were floated and left to them:

- A startup card showing which class the game thinks you picked.
- A floor plan of the headquarters drawn on the team computer's screen (instead of Settings only).
- A settings shortcut line in the HUD prompts.
- A soft tap sound + line when you bump the parapet (needs a generated voice clip).

Quick wins if you want a tiny commit: stairs have no footstep sound; the PC window title still says "EMR HD".

### 7.8 Built on 2 Dec (after v3.20) -- the shape of each

- **The R&D simulator is a quali run** (`walk.cpp`: `startSimRun`, `simBegin`, `simUpdate`, `simEnd`): a time
  trial underneath (`ttMode` + `simRun`), the next round's circuit, straight onto a flying lap; 12 gates on the
  racing line (`Race::simGates`, drawn by `Renderer::drawSimGates`), 5 % a gate, 50 % cap (`career.h`
  `SIM_GATE_BOOST`, `SIM_BOOST_MAX`). `Career::runTest(RDT_SIM, boost)`: the test day, then that share of the
  races left. The simulator helps the project with the most races to go (`rdTestDept`). Leaving early calls it
  off (`leaveRace` restores the game's own settings). The result screen is `SCR_SIMRES`.
- **Pit stop practice** (`game.cpp`: `startPitPractice` .. `ppQuit`): a race session with no one else, the car put
  in its box (`ppNext`) and `Race::pitStopManual` doing the prompts. `pitbest.txt` keeps the best.
- **HUD layouts** (`settings.h`: `hudSlot`, `saveSlot`, `loadSlot`; the picker in `hud.cpp`): optional `hudslot`
  lines in settings.cfg. **Settings > Reset to defaults** keeps the HUD layout and the slots.
- **Photos**: `gfx::photoSize` (the PC saves at the window's picture size); the album shrinks big ones; SQUARE
  deletes; `PHOTO_CAP` 200.
- **Walk speed-up**: `Renderer::walkInGarage` / `hiddenInGarage` -- the other garages' parked cars, their
  crews and shadows are skipped while you stand 2 m inside your own. Each garage now has both side walls.
- **Manager HUD** (`render.h` `hudCar` / `hudCarIdx`): on TV the HUD and `drawRaceInfo` follow `teamCar(mgrSel)`,
  not the player; QTE / launch hidden while managing; the cockpit-muffled sounds check `plan.aiDrives` too;
  the dashcam clears `mirrorsLive`. Test `mgrhud` (use car 4: the hypercar car 0 never reaches its box when
  `aiDrivesPlayer` is turned off in the pit lane, a test quirk).
- **Simulator in the rain**: `simAsk` (the X / SQUARE / O panel in the R&D hall), `simWet`, `RaceSettings::ttRain`
  (the only wet time trial). `SIM_GATE_BOOST_WET` 7.5 %, `SIM_BOOST_MAX_WET` 75 %; `runTest` clamps at the wet cap,
  `simEnd` at the run's own.
- **Footstep echo**: `Walker::later()` (6-slot queue, emptied by `Walker::clear()` on every scene change),
  `echo` / `echoGap` / `echoTaps` set per scene each frame. Only 4 effect channels exist (`sound.cpp`), so keep
  taps few.
- **The stairs are gone (3 Dec)**: on the Vita the lobby <-> garage-level stairs froze the game (the loop
  spun at 500-1000 "fps" without showing a frame on screens 24/32; not chased further). The team computer picks
  the class again (`hqMenuSel`: HYPERCAR, LMGT3, SETTINGS; X on a class = `enterGarage`), O from the main menu
  goes to `SCR_HQ`. The lobby floor is whole (no well, arrow, parapet or sign). `SCR_HALL`, `walkHallLayout`,
  `stairwell.h` are still in the code but nothing leads there. `hq_welcome.raw` is cut after "Everything's ready".
- **3 Dec, later**: pit box stall fixed (`pitDrive`: within 3 m and under 0.5 m/s counts as stopped); the garage
  level deleted (`SCR_UNUSED` keeps the screen numbers); `sound::setRoom` (engine echo bus) set in `raceAudio`;
  `Game::mgrRadio` (pit wall orders on the radio); simulator night mode (`simNight`, `startSimRun(2)`); career page 8
  = the R&D season review (`rdSeasonMark` / `rdSeasonStart`, rdseason_<class>.txt). New test: garageroom.
  A local-only flake was seen twice in `tyrewear` (the car never drove: wear 0, 45 C) while local runs overlapped;
  clean since. The test now prints a "(never drove)" state line if it happens again.
- **Vita headlights**: `startLamps` builds lamp versions of the world / model, ground and car programs (two lamps);
  `drawLamp` / `drawMesh` use them while `lampsOn()`. Confirmed compiling on the console (log: "lamps: ready").
- **Debug log** (`src/dlog.h`): Settings > Display; `log_prev.txt` keeps the last run's log. **Cars shown**:
  `Renderer::pickShownCars` (cfg.carsShown, 0 = all).
- **Real night (PC)**: `gfx::Lighting` has up to 4 lamps (`lamps`, `lampPos/Dir/K`, camera-relative);
  `Renderer::setLamps` picks ours + the nearest cars in view; `LIT_FS` `lamps()` (low-beam shape, ~100 m).
  `gfx::realLight()` is true only on the PC shader: there `sceneLight` drops ambient to moonlight (x0.05,
  `pitLit` 0.42 floor in the garage), `drawNight` only adds rain gloom, `drawBeam` draws nothing and
  `cabinDark` is 0. Vita/test renderer: overlay 0.84. Test `nightlight` (use `emr_gl` to see the real one).
  Cockpit: beam + `drawEffects` now go BEFORE `drawCockpit` (the cabin clears depth).
- **Stint timer**: `Car::sinceStop` / `stopLap` (race save v11), reset when the car stops in its box;
  pit wall STINT row (menu.cpp) and the TV panel (`drawManage`).
- **R&D carry-over**: projects were never lost at season end; `Career::rdCarryRound()` feeds the R&D page and
  the hub's season-over line. Test `rdcarry`.
- **3 Dec, night**: the Vita freeze's cause was `drawWalkHall` never calling `finishFrame`; `Game::frame` now
  ends any frame a screen left open (`gfx::frameOpen()`, `framesRescued`, logged). Test `frameends`.
  **Pit glow**: `Renderer::drawPitGlow` (called from `drawBeam`, so every view): two puff pools per garage at
  night. **PC sky bug**: desktop `drawWorld` keeps a VBO per vertex pointer; anything rebuilt in place must call
  `gfx::flushCache` first -- the sky dome and the horizon did not, so the sky stayed day-blue. Test `pitglow`
  (run it on `emr_gl` too: only there does the sky check bite). **Pace on the radio**: `mgrRadio(c, 0)` queues
  `16_pace_push/save/normal` (group `pace` in make_radio.py; the clips need the user's ElevenLabs mp3).
  **Season review** has two tabs (`reviewTab`, LEFT/RIGHT): the season (standings, rival) then R&D.
  **Pit lane lights**: `pitLightRel` (buildPit: floodlight posts every `PIT_LIGHT_STEP` m on the wall),
  `drawPitGlow` also lights the stands and their screens. **Manager rival**: `checkRival` measures the higher
  of our team cars when `race.managing()`; the timing screen's `rowFor` / `rvExtra` keep the rival listed.
  Test `mgrrival`. **Rival HUD**: `HUD_RIVAL` (appended last: saved layouts load), `Renderer::drawRivalLine`
  (`hudRival` set by Game; hidden while managing, the TV team panel has it), `Race::gapText(c, ref)`,
  `Game::rivalCar()`.
- **The welcome line** says "the stairs are on your right" (re-recorded in the same ElevenLabs voice;
  `tools/radio/make_hq_voice.py`).

---

## 8. Known limits of this workspace

- **No Vita, no emulator.** Hardware-only reports (a freeze, a real frame rate, an audio glitch) cannot
  be reproduced here. Ask the user for the exact screen and buttons; fix what the code shows and say
  plainly that the console itself is untested.
- Screenshots show the **PC renderer**, not the Vita's. Layout and text are faithful; shaders and
  performance are not.
- CI is the only place the Vita binary is built. It takes ~15–20 minutes per run; check GitHub
  Releases rather than polling a workflow run.
- Headless tests are stdout-based: grep for `FAIL`, and keep the command's exit status (use
  `set -o pipefail` if you pipe into `head`/`tail`).

## 9. Habits that made the last three releases go well

- Fix the trigger *and* the thing it points at, then walk it in a test — the stairs bug was two
  rectangles that disagreed, and looking at the code alone would never have shown it.
- For a pure refactor, render before and after and compare pixels (v3.16: 0 of 130,560 pixels differed
  on three shots). It is the cheapest proof that nothing moved.
- When the user describes a symptom, quote their words back in the commit message — that is what the
  release notes are built from.
