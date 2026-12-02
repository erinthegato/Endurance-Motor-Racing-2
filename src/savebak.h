#pragma once
// Save backups. Every save is a straight overwrite, so a save cut short (the battery runs out, the
// game is closed mid-write, the card fills up) would leave a file the game refuses -- a whole career
// gone. So before a save writes, the file that is there is copied to <name>.bak; when the main file
// will not load, the load tries the .bak once, and says so (restored()).
// The copy goes through fopen, not rename: on the Vita and the PC the game's fopen / remove are
// wrapped to find the saves' folder (uma0:data/EMRHD/, %APPDATA%\CODE4\EMRHD\), and rename is not.
#include <cstdio>
#include <cstring>

namespace savebak {

// "<path>.bak" (four of them in turn, so two names can be held at once)
inline const char* name(const char* path) {
    static char b[4][96]; static int k = 0; k = (k + 1) & 3;
    snprintf(b[k], sizeof b[k], "%s.bak", path);
    return b[k];
}

// copy the save that is there now to <path>.bak (nothing there, or empty: the old backup is kept)
inline bool keep(const char* path) {
    FILE* in = fopen(path, "rb");
    if (!in) return false;
    static unsigned char buf[16384];
    size_t n = fread(buf, 1, sizeof buf, in);
    if (n == 0) { fclose(in); return false; }
    FILE* out = fopen(name(path), "wb");
    if (!out) { fclose(in); return false; }
    bool ok = true;
    do { ok = fwrite(buf, 1, n, out) == n; } while (ok && (n = fread(buf, 1, sizeof buf, in)) > 0);
    fclose(in);
    ok = fclose(out) == 0 && ok;
    return ok;
}

// a save deleted on purpose (a career given up): its backup goes too, or the next load would bring it back
inline void drop(const char* path) { remove(path); remove(name(path)); }

// the last load that had to use a backup: "career", "settings"... (cleared once read)
inline char* lastRestored() { static char s[24] = ""; return s; }
inline void noteRestored(const char* what) { snprintf(lastRestored(), 24, "%s", what); }
inline bool restored(char* what, size_t n) {
    if (!lastRestored()[0]) return false;
    snprintf(what, n, "%s", lastRestored()); lastRestored()[0] = 0;
    return true;
}

}
