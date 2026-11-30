# EMR HD — handoff for freebuff (DeepSeek 4.1 Flash)

You are picking up **EMR HD**, a PS Vita homebrew racing game: a remake of *Endurance Motor Racing 2.0*
with the look of F1 2011 on the Vita. This file tells you what exists, how to build and test it, the
rules to follow, and what to do next. Read it all before you change code.

## 1. The project in one minute

- Repo: `erinthegato/endurance-motor-racing-2`, branch **`emr-hd`** (do not commit to `main`).
- C++17, own engine. Vita build uses sceGxm (`src/platform_vita.cpp`); PC/test builds use OpenGL.
- Screen is 480 x 272 logical units (`SCREEN_W`, `SCREEN_H`). All 2D UI is drawn in these units.
- Target: **60 fps on a real PS Vita**. Keep things cheap: few draw calls, no per-frame allocations.
- Title ID `EMRH00027`, app name "EMR HD". Saves go in `ux0:data/EMRHD` (or `uma0:`).
- The user is a beginner coder. When you report back, keep explanations short and simple.

## 2. Build and test

| What | Command |
|---|---|
| PC test build (headless, used for all tests) | `make -f Makefile.headless -j8` → `./emr_gl` |
| Run one test | `./emr_gl <mode> <args>` (modes are in `tests/pc_main.cpp`, search `mode == "`) |
| Vita VPK | GitHub Actions on push to `emr-hd` (`vita` job). Artifact `EnduranceMotorRacing2-Vita` |

Useful test modes (each prints `<mode>: ok` or `FAIL`):
- `menuhud /tmp/out` — Settings > Music screen and the HUD editor from the menu (grid snap).
- `hudedit /tmp/out` — the in-race HUD editor.
- `interview /tmp/out` — a career race, podium, then the reporter interview.
- `boxclash x` — no two cars share a pit garage.
- `replay lemans /tmp/out` — replays, Director camera must cut.
- `garagerain /tmp/out`, `pitradio`, `boottime x`, `race <track> <car> <laps> <opps> <outdir> <secs...>` (screenshots).

Screenshots come out as `.ppm`; convert with Pillow to look at them. **Always** run the tests that touch
the code you changed, and add a new test mode for a new feature (copy the style of `menuhud`).

### Adding a source file
List it in **all four**: `Makefile.headless`, `Makefile.pc`, `CMakeLists.txt`, `vita/CMakeLists.txt`.

### Known Vita build gotcha
If CI fails with `vita-elf-create ... segment 1 overlaps`, raise `VITA_PAD` in `src/platform_vita.cpp`
(currently 7168) by 1024 and push again.

## 3. Map of the code

| File | What lives there |
|---|---|
| `src/game.h / game.cpp` | `Game`: screens (`enum Screen`), update/draw dispatch, race flow, results, podium |
| `src/menu.cpp` | Menu screens (`screenOptions`, `screenMusic`, `screenControls`, ...). Colours `WHITE DIM ACC GOLD INK` at the top |
| `src/career.h / career.cpp` | Career mode: money ($k), reputation, sponsors, team-mates, `up[UP_COUNT]` upgrades, save/load |
| `src/interview.cpp` | Post-race reporter (3 questions, ad-lib answers, reputation +/-) |
| `src/hud.h / hud.cpp` | Custom HUD: element boxes, the editor (touch drag/pinch, grid snap) |
| `src/render.cpp` | `drawHUD`, `drawSpeedBox`, `hudPanel()` (broadcast-style panel helper), sky, cars |
| `src/render_fx.cpp` | Pit lane, garages (one per team: `GARAGES` in `track.h`), weather |
| `src/racecontrol.cpp` | Pit boxes (`boxS`), team manager, race control |
| `src/sound.h / sound.cpp` | Music (playlist + on/off per song), effects, radio, `voice()` clips |
| `src/settings.h / .cpp` | `Config cfg` saved to `settings.cfg` (optional lines at the end for new settings) |
| `src/walk.cpp` | On-foot garage / pit lane |
| `src/platform_vita.cpp` | Vita graphics, audio thread, data pack reader |
| `tools/make_vpk.py` | Packs DATA/HD into `data.epk` (fast install) |
| `tools/radio/make_reporter_voice.py` | Cuts an ElevenLabs take into `DATA/sfx/iv_*.raw` clips |

## 4. Rules (please follow)

1. **Small, focused changes.** Tweak the existing engine; do not rewrite systems.
2. **Comments**: plain English, explain *why*, same style as the code around it.
3. **Save files must stay compatible.**
   - `settings.cfg`: add a new *optional* line at the end of `Config::save`, read it with `fscanf` in
     `Config::load` with a default if missing (see `hudgrid` / `musicoff`).
   - `career.sav` is a raw struct dump with a version. Add new fields **at the end of `struct Career`**,
     bump `CAREER_VERSION`, and in `Career::load` add a branch like the existing ones:
     `else if (ok && c.version == 3 && n >= (long)offsetof(Career, <first new field>)) { <reset new fields>; old = true; }`
     — otherwise every existing career save stops loading.
4. **Performance**: no `new`/`std::string` building inside per-frame drawing loops; reuse buffers.
5. **Commits**: one feature per commit, clear message. Push to `emr-hd`; CI builds the VPK.
6. Don't add network calls, new libraries, or change the title ID.
7. Run the tests before you push. If a test you didn't touch fails, check whether it already failed
   before your change (`git stash`, rebuild, rerun).

## 5. Done recently (Nov 29 2026)

- Stage 1–4 of the HD look: lighting/sky, cars, track detail, broadcast HUD panels, TV replay overlay
  (red REPLAY tag, lower-third name card), **Director** replay camera (auto cuts TV/chase/far).
- Audio: Vita audio thread back to EMR 2.0 settings with a 2048-frame buffer (fixed "no sound").
- Install time: data packed into one `data.epk` (about 14 files to install instead of 408).
- Garages: a Hypercar and a GT3 of the same make used to share one garage (cars inside each other).
  Now 21 garages: 10 Hypercar, 10 GT3, 1 career team. Team-mates are placed by order, not number.
- Settings > Sound > **Music**: switch each song on/off for the whole game (saved).
- Settings > Camera & HUD > **Customise HUD** works from the main menu; **grid snap** (8 units).
- Career: **post-race reporter interview** with ElevenLabs voice (voice "Sarah").

## 6. Next steps (in priority order)

### 6.1 Research & Development + facilities ("My Team" style) — the user definitely wants this

Model it on F1 25's *My Team*: you spend **Resource Points (RP)** on a **parts tree**, and build up
**facilities** that make R&D faster, cheaper or better. Build on what's there (`Career::up[]`,
`upgradeCost`, `buyUpgrade`), don't throw it away.

**Data (add at the end of `struct Career`, bump `CAREER_VERSION` to 4):**
- `int rp` — Resource Points. Earned after each race: base + by class position + qualifying + reputation
  bonus. Also earned from practice programmes if you add them later.
- Parts tree: 4 departments — Engine/Power unit, Aero, Chassis, Durability. Each has ~6 nodes:
  `struct RdNode { int dept, cost, races, needs; float effect; }` (needs = index of the node required first).
  Keep the tree as a **static const table** in `career.cpp`; save only per-node state:
  `uint8_t rdState[RD_NODES]` (0 locked, 1 available, 2 researching, 3 done) and `int rdLeft[RD_NODES]`
  (races left to finish).
- Only **2 projects at once** (more with the R&D facility). Research takes 1–3 races.
- Facilities: `uint8_t fac[FAC_COUNT]` levels 0..4, e.g.:
  - **Design Centre** — research takes fewer races.
  - **Wind Tunnel** — aero parts give more.
  - **Dyno / Power unit bay** — engine parts cheaper.
  - **Simulator** — better car setup start (ties into the setup engineer) and a few RP per race.
  - **Factory / Manufacturing** — lower repair costs after damage.
  - **Team HQ / Hospitality** — more sponsor money and reputation.
  Upgrading a facility costs **money** ($k) and takes 1–2 races to build. Optional: facilities slowly lose
  condition and need maintenance money (like F1 25).
- Map finished parts onto the car through `Career::apply()`, the same way `up[]` works today, so the
  physics code doesn't change. Keep the old `up[]` levels as the "base" and add the R&D effects on top.

**Screens (menu.cpp + game.cpp, follow `screenCareer` style):**
- "R&D" page: the 4 departments as columns, nodes as boxes (done = green, researching = orange with
  races left, available = white, locked = dim). X starts a project if you have the RP and a free slot.
- "Facilities" page: list with level pips, cost, build time, what the next level does.
- Show RP earned on the post-race career report (next to prize money).

**Tests:** add `rnd` test mode: new career → earn RP over 3 simulated `afterRace` calls → start a
project → it finishes after N races → `apply()` changes the car stat → save/load keeps everything;
load an old version-3 save and check defaults.

**Balance:** a full season should finish roughly one department (about 6 parts). Facilities should
take 2–3 seasons to max out. Keep each part's effect small (1–2 %) so AI teams stay competitive.
Consider giving AI teams a slow automatic "development" too, so the field doesn't fall behind.

### 6.2 Other good next steps (smaller)
1. **Interview polish**: more questions (pole position, team-mate battle, rival beaten), a second take
   of reactions so they don't repeat; mention the rival by name in text.
2. **Garage performance**: the practice garage ran at 38 fps on hardware. Profile `drawWalkPit`
   (it draws the whole outdoor scene plus garage scenery). Try skipping far scenery when inside the
   garage, and cull garages that are off screen.
3. **HUD presets**: save 2–3 named HUD layouts and switch between them in the editor.
4. **Music**: "play now" from the pause menu; show the song name toast on track (exists in menus).
5. **Director camera**: prefer cars in a close battle (gap < 1 s) when it cuts.
6. Update `README.md` / `RELEASE_NOTES.md` for EMR HD.

## 7. How builds reach the user's Vita

The user installs from `ux0:/data/EMRHD.vpk` with VitaShell. Builds are copied over FTP
(`ftp://192.168.3.92:1337`, VitaShell must have FTP on — press SELECT in VitaShell). If you can't
reach the Vita, just tell the user which CI artifact to download and where to put it.
