// Offscreen test build (Makefile.headless): what tests/pc_main.cpp expects of its platform (the
// software renderer's pc:: names), on top of the real PC layer (src/platform_desktop.cpp) drawing
// with OpenGL into an offscreen picture. saveShot reads that picture back.
#include <SDL.h>
#include <SDL_opengl.h>
#include <cstdio>
#include <vector>
#include <cstdlib>
#include <cstring>
extern "C" unsigned glGetError(void);
#include "platform.h"

// The picture the frame that just ended drew (gfx::readFrame): the offscreen window, whole, as 8-bit RGB.
// The tests that take photo mode's pictures make the window exactly the screen's size (`size 480
// 272`), so the picture is the whole window; anything bigger is taken from its top left corner.
namespace gfx {
int readFrame(unsigned char* rgb, int w, int h, unsigned char, unsigned char, unsigned char) {
    if (!rgb || w < 1 || h < 1) return 0;
    int ww = sdlshim::win().w, wh = sdlshim::win().h;
    std::vector<unsigned char> px((size_t)ww * wh * 3);
    glFinish();
    glPixelStorei(0x0D05, 1);             // GL_PACK_ALIGNMENT
    glReadBuffer(0x0405);                 // GL_BACK: the game drew there (no real swap here)
    while (glGetError()) {}               // (an error left over from earlier: not this read's)
    glReadPixels(0, 0, ww, wh, GL_RGB, GL_UNSIGNED_BYTE, px.data());
    for (int y = 0; y < h && y < wh; y++) {
        int row = wh - 1 - y;             // (OpenGL's rows start at the bottom)
        for (int x = 0; x < w && x < ww; x++)
            memcpy(&rgb[((size_t)y * w + x) * 3], &px[((size_t)row * ww + x) * 3], 3);
    }
    return w * h;
}
// the folder photo mode's pictures go in (tests/headless/SDL.h's stub has no folders: the saves' folder
// in /tmp, which its SDL_GetPrefPath makes)
bool makeFolder(const char*) {
    std::string p = std::string(SDL_GetPrefPath(nullptr, nullptr)) + "photos";
    mkdir(p.c_str(), 0777);
    return true;
}
}

namespace pc {
float fakeWait = 0;
Pad pad;
long trisDrawn = 0, drawCalls = 0, vertsSent = 0;
// the game's mixer, as the PC layer gave it to the (stand-in) sound device
static void mixThroughDevice(int16_t* out, int frames) {
    if (sdlshim::audioCb()) sdlshim::audioCb()(sdlshim::audioUser(), (Uint8*)out, frames * 4);
    else for (int i = 0; i < frames * 2; i++) out[i] = 0;
}
audio::MixFn mixFn = mixThroughDevice;
void saveShot(const char* path) {
    int w = sdlshim::win().w, h = sdlshim::win().h;
    std::vector<unsigned char> px((size_t)w * h * 3);
    glFinish();
    if (getenv("EMR_GLDEBUG")) {

        GLint db = 0, rb = 0, vp[4] = {0, 0, 0, 0}; glGetIntegerv(0x0C01, &db); glGetIntegerv(0x0C02, &rb); glGetIntegerv(0x0BA2, vp);
        fprintf(stderr, "gl error %x, draw buffer %x, read buffer %x, viewport %d %d %d %d\n", glGetError(), db, rb, vp[0], vp[1], vp[2], vp[3]);
    }
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadBuffer(0x0405);                 // the back buffer: the game drew there (no real swap here)
    glReadPixels(0, 0, w, h, GL_RGB, GL_UNSIGNED_BYTE, px.data());
    FILE* f = fopen(path, "wb");
    if (!f) return;
    fprintf(f, "P6\n%d %d\n255\n", w, h);
    for (int y = h - 1; y >= 0; y--) fwrite(&px[(size_t)y * w * 3], 1, (size_t)w * 3, f);   // (OpenGL's rows start at the bottom)
    fclose(f);
}
}
