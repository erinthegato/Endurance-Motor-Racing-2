// The debug log (Settings > Display > Debug log). Everything goes to log.txt in the game's folder
// (Vita: uma0:data/EMRHD/log.txt, PC: %APPDATA%\CODE4\EMRHD\log.txt), each line with the seconds since
// the game started. The start-up's own notes (the shaders, the headlights' programs, memory) are always
// written; with the debug log on the game adds each session, the lighting and a frame-rate line every
// 10 seconds. The log of the last run is kept as log_prev.txt (keepPrevious at start-up), so a crash's log
// is still there after the game is started again.
#pragma once
#include "platform.h"
#include "settings.h"
#include <cstdarg>
#include <cstdio>

namespace dlog {
inline bool on() { return cfg.debugLog; }
// a line, only with the debug log on
inline void note(const char* fmt, ...) {
    if (!on()) return;
    char b[512];
    va_list a; va_start(a, fmt); vsnprintf(b, sizeof b, fmt, a); va_end(a);
    sys::log("[%8.1f] %s\n", sys::timeSec(), b);
}
// at start-up, before the new log begins: last run's log.txt becomes log_prev.txt
inline void keepPrevious() {
    FILE* in = fopen("log.txt", "rb");
    if (!in) return;
    FILE* out = fopen("log_prev.txt", "wb");
    if (out) {
        char buf[4096]; size_t n;
        while ((n = fread(buf, 1, sizeof buf, in)) > 0) fwrite(buf, 1, n, out);
        fclose(out);
    }
    fclose(in);
}
}
