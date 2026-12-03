// Everything the game needs from the machine: drawing, buttons, sound, files, time.
// platform_vita.cpp implements it for the PS Vita (vitaGL), platform_desktop.cpp for Windows / Linux
// (SDL2 + OpenGL), and platform_pc.cpp with a small software renderer for the tests.
#pragma once
#include <cstdint>
#include "math3d.h"

typedef uint32_t u32;
typedef uint16_t u16;
typedef uint8_t u8;

#define SCREEN_W 480
#define SCREEN_H 272

// Colours are 0xAABBGGRR like the PSP.
inline u32 RGBA(int r, int g, int b, int a = 255) { return (u32)(r & 255) | ((u32)(g & 255) << 8) | ((u32)(b & 255) << 16) | ((u32)(a & 255) << 24); }

// 8-bit palette texture (swizzled like the PSP wants), size w x h (powers of two).
struct Texture {
    int w = 0, h = 0;
    const u32* palette = nullptr;   // 256 entries ABGR
    const u8* pixels = nullptr;     // swizzled 16x8 blocks
};

// Model vertex (16 bytes): GU_TEXTURE_16BIT | GU_COLOR_8888 | GU_VERTEX_16BIT
struct ModelVertex { u16 u, v; u32 color; int16_t x, y, z, pad; };
// World vertex (24 bytes): GU_TEXTURE_32BITF | GU_COLOR_8888 | GU_VERTEX_32BITF
struct WorldVertex { float u, v; u32 color; float x, y, z; };
// (the PC) mesh vertex (28 bytes) for the cars made in Blender ('ECM1', see CarMesh): metres, a normal
// (int8, -127..127), the material's colour (sRGB, multiplies the texture) and the texture coordinate
struct MeshVertex { float x, y, z; int8_t nx, ny, nz, pad; u32 color; float u, v; };

enum Prim { PRIM_TRIANGLES = 0, PRIM_TRIANGLE_STRIP = 1, PRIM_LINES = 2, PRIM_LINE_STRIP = 3 };

namespace gfx {
void beginFrame(u32 clearColor);
// wait for the screen's refresh before showing a frame (no tearing); every = 2 halves the frame rate to 30
void setSync(bool vsync, int every);
void endFrame();
// a frame begun and not ended yet (Game::frame ends it, and logs the screen, if a draw path forgot: on the Vita
// an unended frame is never shown -- the picture freezes and the loop runs flat out)
bool frameOpen();
void clearDepth();
// draw the 3D scene into a small rectangle of the screen (480 x 272 units), cleared to clearColor.
// false where it isn't supported (the PSP); endInset() goes back to the whole screen
bool beginInset(float x, float y, float w, float h, u32 clearColor);
void endInset();
void setProjection(const M4& p);
void setView(const M4& v);
void setFog(bool on, float nearDist, float farDist, u32 color);
void bindTexture(const Texture* t);          // nullptr = vertex colour only
// Texture streaming. A palette texture goes to the GPU the first time it is bound; during play that
// can cost a big upload (and its mipmaps) in the middle of a frame. With a budget set (texels per
// frame, 0 = no limit) a texture past the budget is drawn from a tiny 8 x 8 stand-in this frame and
// uploaded in full at the start of a later frame, one at a time within the budget. prepareTexture
// uploads at once, ignoring the budget (loading screens, title cards).
// (bigTexels: of pictures over 64 x 64 -- the small ones always go up at once, they cost next to nothing)
struct TexStats { int binds = 0, uploads = 0, deferred = 0, upgraded = 0, pending = 0, cached = 0, scans = 0; long texels = 0, bigTexels = 0, cachedTexels = 0; int bigCount = 0, vbos = 0; long vboBytes = 0; };   // (vbos: vertex arrays copied to the GPU on first draw)
TexStats texStats();                          // the last finished frame's counts (pending/cached: now)
void setUploadBudget(long texelsPerFrame);
void prepareTexture(const Texture* t);
void setBlend(bool on);
void setDepthTest(bool on);
void setDepthWrite(bool on);
// 16-bit model: positions are -1..1 (value/32768); `model` must include the size scale.
void drawModel(const ModelVertex* v, int count, const M4& model);
// float vertices; `model` places them (usually just a translation relative to the camera)
void drawWorld(const WorldVertex* v, int count, Prim prim, const M4& model);
// screen-space textured rectangles (sprites); colour multiplies the texture
void drawRect2D(float x, float y, float w, float h, float u0, float v0, float u1, float v1, u32 color);
void drawFill2D(float x, float y, float w, float h, u32 color);
// every 2D rectangle drawn after this goes to (ox + x * s, oy + y * s) at s times its size (the custom
// HUD's moved / resized elements); set2DTransform(0, 0, 1) puts it back. Not for beginInset.
void set2DTransform(float ox, float oy, float s);
// The TV's safe area (Settings > Display > Safe area, the PC and the PS3): the HUD, the menus and the
// rear-view mirror drawn this share of the screen's size round its middle, clear of a TV's cut-off edges.
// A picture or fill covering the whole screen (a menu's backdrop, the night, a flash) stays full-screen;
// what is placed by the 3D view (the sun's glare) is drawn with it at 1 (SafeOff). Applied by each
// platform in drawSprites2D and beginInset, after set2DTransform
inline float& safeScale() { static float s = 1; return s; }
inline void setSafeArea(float s) { safeScale() = s < 0.8f ? 0.8f : (s > 1 ? 1 : s); }
inline float safeArea() { return safeScale(); }
inline void safeRect(float& x0, float& y0, float& x1, float& y1) {     // (corners, 480 x 272 units)
    const float s = safeScale();
    if (s >= 0.999f || (x0 <= 0 && y0 <= 0 && x1 >= SCREEN_W && y1 >= SCREEN_H)) return;
    const float cx = SCREEN_W * 0.5f, cy = SCREEN_H * 0.5f;
    x0 = cx + (x0 - cx) * s; x1 = cx + (x1 - cx) * s; y0 = cy + (y0 - cy) * s; y1 = cy + (y1 - cy) * s;
}
struct SafeOff { float k = safeScale(); SafeOff() { safeScale() = 1; } ~SafeOff() { safeScale() = k; } };
// The output resolution, where the platform offers a choice (the PS3; elsewhere resolutionCount() 0).
// setResolution keeps the choice for the next start; resolutionNow() is the one running
int resolutionCount();
const char* resolutionName(int i);
int resolutionWanted();
int resolutionNow();
void setResolution(int i);
// a folder next to the saves that a screen makes for itself (photo mode's pictures): "photos" on the PC,
// the game's folder on the Vita (the memory card). Not every machine has folders to make (false: this one
// does not, so the screen says the pictures cannot be kept rather than saving them somewhere else)
bool makeFolder(const char* name);
// many rectangles in one draw call (text, map dots); uses the bound texture (or none)
struct Sprite2D { float x, y, w, h, u0, v0, u1, v1; u32 color; };
void drawSprites2D(const Sprite2D* s, int n);
// The picture the last finished frame drew, full screen, as 8-bit RGB with three bytes a pixel and its
// rows top to bottom (what a screen photograph looks like, not OpenGL's bottom-up order). Call it after
// endFrame and before the next beginFrame: photo mode's pictures. flat fills one colour (something the
// machine cannot read back). Returns the pixel count, 0 if `rgb` is too small.
int readFrame(unsigned char* rgb, int w, int h, unsigned char r, unsigned char g, unsigned char b);
// the size photo mode saves a picture at: the PC, the picture as big as it is drawn in the window; the Vita
// (and the test build), the game's own 480 x 272
void photoSize(int& w, int& h);
// per-frame scratch memory for vertices that are built while drawing (freed at endFrame)
void* frameAlloc(int bytes);
// give back the end of the LAST frameAlloc block: only the first keepBytes of it are used
void frameTrim(void* p, int keepBytes);
void flushCache(const void* p, int bytes);   // make data written by the CPU visible to the GPU
// true where the graphics chip clips big triangles itself (the Vita): clip.h then draws straight through
bool gpuClips();
// true on the stronger machines (the PS Vita, the PC edition): the rear-view mirror, the denser rain on the glass
bool highDetail();
// Real lighting (the PC edition; a no-op elsewhere, where the light stays baked into the vertex colours).
// The renderer sets the sun and sky once per scene and switches lighting on around the 3D world;
// models from the PC set carry their normals ('EMN1', see Model::load) and are lit per pixel.
struct Lighting {
    V3 sun = V3(0.45f, 0.35f, 0.82f);          // towards the sun, world space (z up)
    float sunCol[3] = {0.6f, 0.58f, 0.52f};      // the sun's light (0 when it's down)
    float sky[3] = {0.66f, 0.72f, 0.82f};        // light from the sky above
    float ground[3] = {0.40f, 0.40f, 0.38f};     // light bounced up from the ground
    float worldA[3] = {1, 1, 1};                 // the circuit's baked colours (no normals): x this (the sky's part)
    float worldB[3] = {0, 0, 0};                 //   + this where the sun reaches (its part)
    float zenith[3] = {0.47f, 0.67f, 0.90f};     // the sky overhead (what shiny things reflect)
    bool shadows = true;                         // use the sun's shadow map (not in the showroom)
    bool litModels = true;                       // light the models that brought normals (Settings > Display > Lit scenery)
    // headlights (realLight() only): up to LAMPS lamps lighting what is in front of them. Positions are
    // relative to the camera (as the scene is drawn), directions unit vectors, k how bright (0: off)
    float ambientKeep = 1;                       // the share of the sky's light the night leaves (1 by day)
    static const int LAMPS = 4;
    int lamps = 0;
    float lampPos[LAMPS][3] = {}, lampDir[LAMPS][3] = {}, lampK[LAMPS] = {};
};
void setLighting(const Lighting& l);
// true where setLighting really lights the scene per pixel, headlights included (the PC edition's
// shader): the night is then dark in the light itself, not an overlay
bool realLight();
void setRealLight(bool want);   // (Settings > Headlights) off: the night is the old overlay again
void setLit(bool on);
// the sun's shadows (PC): the renderer tells where the camera is, then draws what casts shadows
// between beginShadow (false: no shadows here, draw nothing) and endShadow, before the scene
void setEye(const V3& eyeWorld);
enum { SURF_NONE, SURF_ROAD, SURF_GRASS, SURF_GRAVEL, SURF_KERB };
void setSurface(int kind);
// the PC's glass and side mirrors: see-through glass (with the cabin drawn inside the car), and each
// side mirror a live picture: the renderer draws the view into mirror i between beginMirrorView and
// endMirrorView, then puts it on the glass with drawMirrorGlass (q: x, y, z, half width, half height)
bool pcGlass();
void setGlass(bool on);
bool beginMirrorView(int i, int w, int h, u32 clearColour);
void endMirrorView();
void drawMirrorGlass(int i, const M4& place, const float* q);                     // what the next ground draws are (fine grain, sheen)
bool beginShadow(const V3& sunDir, const V3& centreRel, float radius);
void endShadow();                          // light the 3D drawing that follows
void setMaterial(float spec, float gloss);     // shine of what follows: 0..1, and the highlight's tightness
void attachNormals(const ModelVertex* v, const int8_t* normals4, int count);   // (Model::load)
// (the PC) meshes and full-colour textures kept in video memory: the cars made in Blender (CarMesh).
// Elsewhere meshesSupported() is false, the create calls return 0 and the game keeps its .emm models.
bool meshesSupported();
int createMesh(const MeshVertex* v, int vertCount, const uint32_t* indices, int indexCount);   // 0: failed
void freeMesh(int mesh);
// RGBA, rows top to bottom, any power-of-two size: mipmapped, S3TC-compressed where the card has it
int createTextureRGBA(const u8* rgba, int w, int h);   // 0: failed
// the same picture already compressed (src/dxt.h's blocks: DXT5 with see-through texels, else DXT1), its
// `levels` mipmaps one after another down to 1 x 1. Cheap: nothing left to work out. 0: not on this
// machine (the Vita, the tests) -- use createTextureRGBA
int createTextureDXT(const u8* blocks, int w, int h, int levels, bool alpha);
void freeTextureRGBA(int tex);
int textureKB(int tex);                                // video memory it takes (for the performance log)
// (the PC) the compressed texture kept on disk under a key, with its mipmaps: 0 when there is none (or the
// card doesn't compress). save stores one made by createTextureRGBA. Elsewhere: 0 and nothing.
int loadCachedTexture(uint64_t key);
void saveCachedTexture(int tex, uint64_t key);
// triangles [firstIndex, firstIndex + indexCount) of a mesh, with a texture (0: the colours only), lit
// like the models (normals, the sun's shadow, setMaterial's shine, setGlass's see-through glass)
void drawMesh(int mesh, int tex, int firstIndex, int indexCount, const M4& model);
// Copy a texture's pixels into video memory (faster for the GPU to read). Returns false when full.
// fastMark / fastRelease free everything moved after a mark (used for the cars of one race).
bool moveToFastMemory(Texture& t);
int fastMark();
int vramUsedKB();            // video memory in use (screen buffers + textures moved there)
float lastWaitSec();         // how long the last frame waited for the screen (vsync): idle time, not work
float lastGpuWaitSec();      // how long the CPU waited for the graphics chip to finish the previous frame
void fastRelease(int mark);
}

struct Pad {
    float stickX = 0, stickY = 0;   // -1..1
    bool up, down, left, right, cross, circle, square, triangle, l, r, start, select;
    // PS Vita extras (zero elsewhere)
    float rstickX = 0, rstickY = 0;     // right stick, -1..1 (dead zone applied)
    bool hasTilt = false; float tilt = 0;   // motion sensor: roll of the console in radians (+ = turned right)
    int touches = 0; float tx[2] = {0, 0}, ty[2] = {0, 0};   // front touch screen, in 480 x 272 screen units
    // rear touch pad (the PS Vita): the fingers on it now, each with the id it keeps while it stays down
    // and where it is, 0..1 (x left to right as seen from the front, y top to bottom) -- the pit radio's taps
    // and swipes (Game::pitRadioTouch); resting fingers and palms are told apart there, not here
    int backN = 0; int backId[4] = {0, 0, 0, 0}; float bx[4] = {0, 0, 0, 0}, by[4] = {0, 0, 0, 0};
    // PC game controllers: analogue triggers, 0..1 (left = brake, right = throttle)
    float trigL = 0, trigR = 0;
};
namespace input {
void poll(Pad& p);
bool hasTouch();                // a touch screen (the PS Vita)
// the controller's vibration (Settings > Controls > Vibration): light the small, quick motor (a buzz),
// heavy the big, slow one (a thump), each 0..1; 0, 0 stops it. Called every frame while it should run.
// The PC: every SDL game controller. The PS3: the DualShock 3 / Sixaxis (the small motor is on or off).
// The Vita: a paired controller on a PS TV (the handheld has no motor; nor does Remote Play pass it on)
void rumble(float light, float heavy);
}

namespace audio {
typedef void (*MixFn)(int16_t* stereo, int frames);   // 44100 Hz, interleaved L R
void start(MixFn fn);
void stop();
}

namespace sys {
// a second thread calling step() over and over (resting ~2 ms whenever it returns false): the car
// pictures' decoding and compressing, off the frame. false: no such thread here (the work stays on the
// main thread). Started once; step() must touch nothing the main thread uses unguarded
bool startWorker(bool (*step)());
bool init();
void shutdown();
bool running();
double timeSec();
// whole file into memory (malloc'd, 16-byte aligned); nullptr if missing
void* loadFile(const char* path, int* size);
extern long filesRead, bytesRead;   // files loaded so far and their bytes on disk (the stream/hitch tests read them)
void freeFile(void* p);
void log(const char* fmt, ...);
void quit();                 // leave the game (the benchmark ends this way)
int memUsedKB();             // heap in use (malloc), for the performance log
int memLimitKB();            // the heap's fixed size (the Vita: _newlib_heap_size_user); 0 = no fixed limit (the PC)
}
