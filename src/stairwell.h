// The stairwell between the headquarters lobby (2nd floor) and the garage level: one set of numbers for the
// opening in the lobby floor, the flight in it and the head at the bottom of it. The room geometry
// (menu.cpp, walk.cpp) and the walk triggers (walk.cpp) all read them from here, so a trigger and the
// stairs it belongs to cannot drift apart again -- which is what once left the stairs doing nothing at all
// when you walked at them.
#pragma once

namespace stair {

// ---- the lobby: an open well in the floor by the right wall, with a short flight down to a landing
constexpr float X0 = 6.45f, X1 = 7.95f;         // the opening (x across, in from the right wall)
constexpr float Y0 = -1.95f, Y1 = 2.25f;        // (y along the room: the flight starts at the near end, Y0)
constexpr int STEPS = 6;                        // treads down to the landing
constexpr float RUN = 0.42f;                    // how deep a tread is
constexpr float START = 0.10f;                  // the first tread starts this far in from the near end
constexpr float DROP = 1.11f;                   // the landing, this far below the lobby floor
constexpr float RAIL = 0.05f;                   // the balustrade, this far in from the opening's room side
constexpr float PARAPET = 0.10f;                // its thickness (the solid walker meets where it is drawn)
// the open end of the well: the flight starts here and the floor before it is the way in. The rest of the
// room side (Y0 + OPEN .. Y1) is the glass parapet, and it is solid: without it you walked straight through
// the glass and dropped into the well anywhere along the stairs
constexpr float OPEN = 1.15f;

// walking in at the top: you step onto the flight from the near end, so the floor in front of it belongs to
// the stairs. The room side of the well is open, and the trigger reaches out over that floor (the strip in
// front of the flight was once a dead end against the wall)
constexpr float LIP = 0.15f;                    // past the opening's room side (X0)
constexpr float ENTRY = 0.65f;                  // past its near end (Y0), where you walk in by the wall
inline bool atTop(float x, float y) { return x > X0 - LIP && x < X1 && y > Y0 - ENTRY && y < Y0 + OPEN; }

// ---- the garage level: the head of the same flight, in the landing's near wall
constexpr float HX0 = -1.06f, HX1 = 1.06f;      // the opening in that wall
constexpr float HDEPTH = 3.20f, HRISE = 1.90f;  // the shaft's depth, and how far the flight climbs
constexpr int HSTEPS = 12;                      // treads up to the lobby
constexpr float HEAD = 2.38f;                   // how high the opening is

// walking in at the bottom: the landing's wall stops the walker short of the opening, so the trigger has to
// reach out onto the floor in front of it (it once sat just out of reach, and only the O button worked)
constexpr float FOOT_X = 1.00f;                 // how wide, across the opening
constexpr float FOOT_IN = 0.70f;                // and how far out from the wall line (-HALL_HY in walk.cpp)
inline bool atFoot(float x, float y, float wallY) { return x > -FOOT_X && x < FOOT_X && y < wallY + FOOT_IN; }

}   // namespace stair
