// The custom HUD: which in-race HUD elements show, where and how big (pause menu > Customise HUD).
// Each element keeps its own drawing code; the renderer draws it through an offset and a scale
// (gfx::set2DTransform) around its default box -- today's layout. Saved in settings.cfg ("hudlayout").
#pragma once
#include "platform.h"

// (saved by number: add new elements at the end only)
enum HudId { HUD_POSITION = 0, HUD_TIMING, HUD_CLOCK, HUD_SPEED, HUD_STATUS, HUD_NOTICES, HUD_GAPS, HUD_MAP,
             HUD_TELEMETRY, HUD_FLAGS, HUD_MESSAGES, HUD_SPOTTER, HUD_MIRROR, HUD_RIVAL, HUD_COUNT };
extern const char* const HUD_NAME[HUD_COUNT];
static const int HUD_MIN_PCT = 50, HUD_MAX_PCT = 200;    // the size, % of the default

struct HudElem {
    int on = -1;          // -1 the default (see hudDefaultOn), 0 hidden, 1 shown
    int dx = 0, dy = 0;   // moved from the default place, screen units (480 x 272)
    int pct = 100;        // size, % (HUD_MIN_PCT..HUD_MAX_PCT), from the box's top-left corner
};
struct HudBox { float x, y, w, h; };

bool hudDefaultOn(int id);   // all but the telemetry strip; the gaps panel on the Vita (a touch screen)
