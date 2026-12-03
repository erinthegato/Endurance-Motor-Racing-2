## Endurance Motor Racing 2.0

The 2027 FIA World Endurance Championship on the PS Vita: 20 Hypercars (LMH and LMDh) and 20 LMGT3s,
built in code to the 2027 technical regulations, on the nine circuits of the 2027 season.

### Install
1. **EnduranceMotorRacing2.vpk**: install with VitaShell.
2. **EnduranceMotorRacing2-music.zip** (once): copy it to the Vita, open it in VitaShell, select all,
   copy, and paste at the root of `uma0:` (or `ux0:` if your Vita has no `uma0:` drive). It unpacks to
   `uma0:data/EnduranceMotorRacing2/DATA/music/`.
   Later updates only need the new VPK.

Your saves, settings and photos are in `uma0:data/EMRHD/` (or `ux0:data/EMRHD/` if there is no `uma0:`).
On the PC edition they are in `%APPDATA%\CODE4\EMRHD\`.

### In this version
- Fixed: the PS Vita could freeze when a screen never finished its frame (it was the old stairs); every
  screen is now checked each frame and finished for it if needed, and the debug log notes which one
- Night pit stops: each garage's lights spill a warm pool over its floor and the pit box in front
  (PC and Vita)
- Fixed (PC edition): the sky stayed daytime blue at night; it now darkens with the clock
- Team manager: the engineer says the pace order on the radio too (push / save fuel / normal pace)
  once the voice clips are added
- Night pit lane: floodlights on the pit wall light the lane, and each team's pit wall stand is lit with
  its screens glowing
- Team manager in a career race: the engineer calls the rival against your car by its number ("Rival
  ... is past our #55"), and the pit wall's timing screen always lists the rival (orange, with its gap to
  your selected car); the map marks it too
- Career races: a "Career rival" HUD line (the rival's class place and its gap to you; move or hide it in
  Customise HUD), and the TV team view lists the rival with its gap while you manage
- Career: the season review opens on the season (the class's final standings with you and your rival
  marked, your wins, podiums and poles, and the rival's result and head to head); LEFT/RIGHT for R&D
- Fixed: a car could stop just short of its pit box and sit there at 0 km/h for the rest of the race
  (any car, AI ones too)
- Pit garage echo: footsteps echo inside the garage, and the engines ring with a concrete-room echo in the
  garage (a little in the pit lane)
- Team manager: orders are read out on the radio by the engineer (box this lap, stop cancelled, the
  next stop's tyres, fuel and driver change) and written on screen; pace and strategy are written
- R&D simulator: TRIANGLE for a night run on the headlights (6.5 % a gate, up to 65 %), with its own
  best, ghost and an "At night" column in Records
- Career: at the end of a season, SEASON OVER first shows the R&D season review (each department's level
  at the start and now, what carries on and when it lands, what is researched); X starts the new season
- Headquarters: the class is picked at the team computer again (HYPERCAR, LMGT3 or SETTINGS; X on a
  class goes on to the main menu). The stairs to the garage level are gone (they froze on the Vita)
- PS Vita: the headlights are real light too (Settings > Display > Headlights: Real light / Classic)
- Settings > Display > Cars shown: draw only the nearest 6-12 cars (or All) for more frames; the others
  pop in as they come near
- Settings > Display > Debug log: log.txt notes each session and the frame rate every 10 s; the last
  run's log is kept as log_prev.txt, so a crash's log survives a restart
- Night is really dark now (PC edition): the sky's light falls to faint moonlight and the headlights
  light the road, kerbs and barriers in front of the car, reaching about 100 m. Turn them off and the road
  ahead is black. Floodlit circuits (Qatar, Bahrain) stay lit, and the garage has its own lights. On the
  Vita the night overlay is darker, so the beam is what you see by
- Fixed: from the cockpit, the headlight beam and other cars' lamps showed through the dash, barriers,
  trees and cars
- Team manager: a stint timer on each car's pit wall screen (time and laps since the last stop) and the
  driver's time in the car against the 4 h limit; also on the TV team panel
- Team manager: switch to TV and pick your other car with LEFT / RIGHT, and the HUD now shows that car
  (it stayed on your own car before). The pit-stop button prompts no longer show while a team-mate drives,
  rain and crowd no longer sound as if you were still in the cockpit, and the dashcam drops the old
  mirror pictures from your drive
- The R&D simulator asks dry or rain: a rain lap is harder but each gate is worth 7.5 % (up to 75 %
  faster research instead of 50 %). Wet laps keep their own best and ghost
- Footsteps echo in the big R&D hall, the garage-level corridor and by the lobby's stairwell
- R&D projects carry on into next season (they were never lost): the R&D page now says which round they
  land after. Fixed the project progress bar drawing backwards across the page after the rules changed
- Photo mode keeps its pictures: SELECT in photo mode saves the view as a picture (a PNG) in a photos
  folder in the game's folder (uma0:data/EMRHD/photos, or ux0: if there is no uma0), numbered 1, 2, 3 and
  on as you take them, with a shutter flick and a line telling you it saved. The help box, the saving line
  and the shutter stay out of the picture, so you get the view and nothing else. On the PC edition it is a
  photos folder beside settings.cfg. If the memory card is full, the game says so instead of losing it
- Two classes on one grid: pick Hypercar or LMGT3 by walking into its garage below headquarters; class positions, blue flags, class points
- The 2027 calendar: Qatar 1812 km, Imola, Silverstone, Spa, Le Mans 24 Hours, Sao Paulo, Lone Star Le Mans,
  Fuji, Bahrain 8 Hours
- WEC rules: rolling starts, full-course yellows and slow zones, refuelling, three drivers per car and driver changes
- Full-length races in real time (6 / 8 / 24 hours), in the championship too
- The garage computer: SETUP, WEATHER (forecast with icons) and TIMING (live map and timing) tabs, L / R to switch
- Inters and wets selectable in practice and qualifying
- Team manager mode (Role in the race settings): run both of your cars from the pit wall, with live
  timing, a live track map, a screen per car with its orders, DRIVE to get in at a stop, and a dashcam
- Overall position next to your class position on the HUD and the dash; overall timing with class colours
- New engine sounds (ElevenLabs), much louder: a high hybrid whine on every Hypercar; LMGT3s with a muffled
  rumble underneath and a high gear whine on each shift
- The game's folder (saves, settings, music pack) on uma0 when the Vita has one
- New LiveArea: icon, background and start gate with the game's own Hypercar and LMGT3
- Steering help Strong: the car can never spin, not even from a hard barrier hit
- Pit stops: a Driver row to hand the car to a team-mate (you go to the pit wall as manager); the screen
  opens on RELEASE THE CAR
- Career: timed and full-length races (6 h to 24 h), chosen for a new career or changed in the team hub
- The headquarters is the spawn now, and it is a spawn only: one clean white room with the team computer
  in the middle (it opens the real Settings screen) and stairs
  down through the floor on the right. Walk in at the top of the flight and you are on the garage level: a
  landing, then a corridor each way -- Hypercars to the left, LMGT3 to the right, each ending at its own
  garage. Headquarters is the second floor now (trackside: garages, upstairs, headquarters), and the flight
  up out of the landing brings you back into the room. Stepping across is a scene change, not a ride, so
  each floor is built as it is needed (the three rooms together are 145 KB of vertices: they all stay in
  memory rather than being unloaded and rebuilt)
- The stairs work from both ends: walking at them from the lobby takes you down (the strip in front of the
  flight used to be a dead end against the wall, and the stairs did nothing) and walking into them on the
  garage landing brings you back up (that trigger sat just out of reach, so only O worked)
- The stairwell's numbers now live in one place (src/stairwell.h): the opening in the floor, the flight, the
  head at the bottom and where walking counts as using them. The room is built from them and the triggers
  are derived from them, so a trigger can no longer point at floor that isn't there -- the way the last
  one drifted. What was left of the lift the stairs replaced has been cleared out of the code with it
- The glass parapet beside the stairs is solid: before, you could walk straight through it and drop into
  the well anywhere along the stairs. It now stands only along the room side of the well -- the open end at
  the top of the flight is the way in, so the stairs still work from both ends
- The team computer no longer picks your class: it opens the settings and nothing else, and the screen and
  the prompt say so. Your class comes from the garage you walk into at the end of the corridor below
  (Hypercars to the left, GT3 to the right), and the showroom shows it before you go
- A new headquarters theme, "Second Floor" (ElevenLabs): electronics under an orchestra -- warm pads, a felt
  piano figure, string ostinato and low brass over a pulsing synth and soft electronic drums -- starting
  quietly, opening out through the middle and resolving on a held D major chord. It plays through the lobby
  visit and keeps going as you walk round the room, down the stairs, across the garage level below and on
  into the R&D headquarters, so the whole place is one continuous piece (2:15, looped, at the same loudness
  as the rest of the music). It is in Settings > Sound > Music too, tagged Headquarters, to listen to without
  walking in (switched off there, the songs play at headquarters instead). It replaces the two 30-second
  class themes
- The R&D headquarters on foot, from the R&D page: the office, the wind tunnel with the car on its rolling
  road (fan and smoke running during a test), the simulator (laps and a crew drill), the machine shop and the
  test bench; each rig runs one test day between races and brings its department's project a race forward
- Career R&D: five departments whose levels are projects that take races to arrive; research before the
  build to save money and a race, three facilities (design office, machine shop, test bench) and a
  regulation change for one department every season
- A voice at headquarters: the team principal (ElevenLabs) welcomes you as you walk in and says a word
  about each class as you go down the computer's list; the stairs and each garage door have lines of their
  own (a line with no clip yet shows its words on screen while the game carries on)
- The race engineer says much more: rain on the way, the radar, the tyres (cold, up to temperature, overheating),
  full-course yellows and slow zones, blue flags, night falling and sunrise, a tired driver, the driving-time
  limit, one hour and ten minutes to go, and other cars retiring (your sister car, the class leader, the car ahead)
- A bad result gets its own line (last in class, out of the points, a DNF...). Settings > Sound > "Engineer on
  a bad day": Clean or Swears
- Physics:
  - Tyres grip a touch more just past the limit, then less and less as they slide (steering help off or Light)
  - Each tyre wears on its own (the outside ones in long corners, the fronts under braking); the dash shows all four
  - Tyre pressures (garage): they rise as the tyres heat up; best hot at about 1.80 bar
  - Air and track temperatures follow the clock and the weather (garage WEATHER tab): hot tarmac wears
    tyres faster, cool nights keep them colder
  - Ride height (garage): low gives more downforce but bottoms out over bumps (sparks, a moment's less grip)
  - Differential (garage): open turns in better, locked gives more traction but slides out of corners
  - Hypercar hybrids: the LMH's front motor drives the front wheels above 190 km/h (more traction); regen
    braking moves the brake balance (rearward on an LMDh, forward on an LMH) while the battery charges
  - Yellow sausage kerbs behind the chicanes: cut them and the car is thrown up and twitches
