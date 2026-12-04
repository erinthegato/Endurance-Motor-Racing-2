// PS3 platform (the PS3 edition): PSL1GHT. The RSX graphics chip driven directly (GCM commands and the
// Cg programs in ps3/shaders), the controller, sound, files. Same rules as the Vita layer, so the game
// runs unchanged, with the PC edition's assets and the Vita's lighting:
//  * the game lays out its screens at 480 x 272; 2D is drawn through an orthographic 480 x 272
//    projection onto the TV picture (1280 x 720, or what the TV offers), 3D renders at the full size;
//  * the world (ps3/shaders/world.*): texture x vertex colour x the time of day, the colour grade, the
//    fog -- the Vita's programs. The alpha test and blending are the RSX's own fixed stages;
//  * the Blender cars (mesh.*): lit per pixel -- the sky and the ground by the way a surface faces, the
//    sun, a highlight, the sky reflected in the paint (the Vita's lit program);
//  * the headlights at night (world_lamp, mesh_lamp; Settings > Display > Headlights): two lamps per
//    pixel on the world and the cars. The beam's frame is worked out here once per lamp (lampFrame);
//  * the sun's shadows (world_sh, mesh_sh; the PC's): what stands up near the camera is drawn as seen from
//    the sun into a 2048 x 2048 depth picture (beginShadow / endShadow); the RSX compares against it
//    itself when the world and the cars are drawn, blending four texels (soft edges; the cars and the
//    lit models take five such looks, as the PC does);
//  * the ground's detail (world_gnd, world_road; the PC's look): big soft patches, fine grain up close,
//    dry patches in the grass, the road's sheen (satin dry, a blurred mirror wet) -- from a small tiling
//    noise picture read at several sizes (setSurface says which ground is being drawn);
//  * the PC set's models with normals ('EMN1', attachNormals) are lit like the Blender cars (the sun, the
//    sky, the shadows, the headlights), the sun baked into their colours taken back out first;
//  * the side mirrors and the glass (the PC's): each mirror's view is drawn into its own picture
//    (beginMirrorView) and put on the mirror's glass; the Blender cars' glass is see-through (mesh_glass),
//    the cabin drawn inside;
//  * fragment program constants live inside the program's code on the RSX. Each draw that needs other
//    values gets its own patched copy of the program in a ring of video memory (two halves, used on
//    alternate frames, so the RSX never reads a copy the CPU is rewriting); copies are shared within a
//    frame when the values are the same;
//  * textures: the 8-bit palette textures become 32-bit RSX textures the first time they are bound
//    (mipmapped, 4x anisotropic); big opaque ones are compressed to DXT1. The Blender cars' full-colour
//    pictures are always compressed here (DXT1, or DXT5 with see-through texels), so the PC set's
//    2048-pixel pictures fit the RSX's 256 MB: 4 to 8 times smaller than plain 32-bit;
//  * per-frame vertex memory (frameAlloc) is mapped main memory the RSX reads directly (two halves on
//    alternate frames); static vertex arrays are copied to video memory on their first draw and kept
//    until the game rewrites or frees that memory (gfx::flushCache);
//  * the Cell is big-endian: the data files are turned round as they load (src/endian.h);
//  * relative paths are mapped: "DATA/x" is read from the game's folder, the PS3's own set first
//    (USRDIR/PS3/), then the PC edition's (USRDIR/PC/: denser models, the Blender cars, bigger
//    textures), the Vita's (USRDIR/HD/), then USRDIR/DATA/. "BASE/x" is DATA/ itself. Anything else
//    (saves, settings, logs, photos) lives in USRDIR/save/.
//  * PS Vita Remote Play: ps3/Makefile sets the PARAM.SFO flag; the game itself needs nothing.
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cstdarg>
#include <cmath>
#include <malloc.h>
#include <unistd.h>
#include <vector>
#include <unordered_map>
#include <map>
#include <string>
#include <zlib.h>

#include <ppu-types.h>
#include <sys/process.h>
#include <sys/thread.h>
#include <lv2/systime.h>
#include <sys/stat.h>
#include <rsx/rsx.h>
#include <sysutil/video.h>
#include <sysutil/sysutil.h>
#include <io/pad.h>
#include <audio/audio.h>

#include "platform.h"
#include "game.h"
#include "data.h"
#include "endian.h"
#include "dxt.h"

#include "world_vpo.h"
#include "mesh_vpo.h"
#include "world_fpo.h"
#include "world_lamp_fpo.h"
#include "mesh_fpo.h"
#include "mesh_lamp_fpo.h"
#include "world_sh_fpo.h"
#include "mesh_sh_fpo.h"
#include "mesh_glass_fpo.h"
#include "shadow_fpo.h"
#include "world_gnd_fpo.h"
#include "world_gnd_sh_fpo.h"
#include "world_gnd_lamp_fpo.h"
#include "world_road_fpo.h"
#include "world_road_sh_fpo.h"

SYS_PROCESS_PARAM(1001, 0x100000);

// ---------------------------------------------------------------- paths
static std::string gameDir = "/dev_hdd0/game/EMRW00027/USRDIR";      // (from argv[0] in main)
static std::string saveDir() { return gameDir + "/save"; }

extern "C" FILE* __real_fopen(const char* path, const char* mode);
extern "C" int __real_remove(const char* path);

static std::string mapPath(const char* in, const char* sub) {
    if (in[0] == '/') return in;                                    // already a full path
    if (!strncmp(in, "./", 2)) in += 2;
    if (!strncmp(in, "DATA/", 5)) return gameDir + "/" + sub + "/" + (in + 5);
    if (!strncmp(in, "BASE/", 5)) return gameDir + "/DATA/" + (in + 5);
    return saveDir() + "/" + in;
}

extern "C" FILE* __wrap_fopen(const char* path, const char* mode) {
    if (!path || !mode) return nullptr;
    bool reading = mode[0] == 'r';
    if (reading && (!strncmp(path, "DATA/", 5) || !strncmp(path, "./DATA/", 7))) {
        for (const char* sub : {"PS3", "PC", "HD", "DATA"})
            if (FILE* f = __real_fopen(mapPath(path, sub).c_str(), mode)) return f;
        return nullptr;
    }
    return __real_fopen(mapPath(path, "DATA").c_str(), mode);
}
extern "C" int __wrap_remove(const char* path) { return path ? __real_remove(mapPath(path, "DATA").c_str()) : -1; }

// a picture at half size (box filter), R G B A bytes
static void halveRGBA(std::vector<u8>& px, int& w, int& h) {
    int nw = w > 1 ? w / 2 : 1, nh = h > 1 ? h / 2 : 1;
    std::vector<u8> o((size_t)nw * nh * 4);
    for (int y = 0; y < nh; y++)
        for (int x = 0; x < nw; x++)
            for (int c = 0; c < 4; c++) {
                int x0 = x * 2, y0 = y * 2, x1 = x0 + 1 < w ? x0 + 1 : x0, y1 = y0 + 1 < h ? y0 + 1 : y0;
                int s = px[((size_t)y0 * w + x0) * 4 + c] + px[((size_t)y0 * w + x1) * 4 + c] +
                        px[((size_t)y1 * w + x0) * 4 + c] + px[((size_t)y1 * w + x1) * 4 + c];
                o[((size_t)y * nw + x) * 4 + c] = (u8)((s + 2) / 4);
            }
    px.swap(o); w = nw; h = nh;
}

// ---------------------------------------------------------------- graphics
namespace {
gcmContextData* ctx = nullptr;
u32 dispW = 1280, dispH = 720;
const int FB_COUNT = 2;
u32* colorBuf[FB_COUNT]; u32 colorOff[FB_COUNT]; u32 colorPitch = 0;
u32* depthBuf = nullptr; u32 depthOff = 0, depthPitch = 0;
u32 curFb = 0; bool firstFlip = true;
const u8 FENCE_LABEL = 254;
u32 frameNo = 0;                 // frames handed to the RSX so far
bool inFrame = false;            // beginFrame called and endFrame not yet
// the fence label: the RSX writes frame N + 1 there when it has finished frame N
inline bool frameDone(u32 n) { return (s32)(*(volatile u32*)gcmGetLabelAddress(FENCE_LABEL) - (n + 1)) >= 0; }

// mapped main memory: the command buffer, then the two per-frame halves (frameAlloc)
const u32 CB_SIZE = 2 << 20;
const u32 ARENA_HALF = 16 << 20;
const u32 HOST_SIZE = CB_SIZE + 2 * ARENA_HALF + (1 << 20);
u8* hostMem = nullptr;
u8* arena[2] = {nullptr, nullptr};
int arenaUsed = 0;
inline u8* curArena() { return arena[frameNo & 1]; }
inline bool inArena(const void* p) {
    const u8* b = (const u8*)p;
    return hostMem && b >= arena[0] && b < arena[0] + 2 * ARENA_HALF;
}

// video memory that the RSX may still be reading: freed two frames later
struct LateFree { void* p; u32 frame; int kb; };
std::vector<LateFree> lateFree;
int vramKB = 0;
void freeLater(void* p, int kb) { if (p) lateFree.push_back(LateFree{p, frameNo, kb}); }
void* vramAlloc(u32 bytes, u32 align, const char* what) {
    void* p = rsxMemalign(align, bytes);
    if (!p) { static int told = 0; if (told++ < 8) sys::log("rsx: out of video memory (%s, %u KB; %d KB in use)\n", what, bytes / 1024, vramKB); return nullptr; }
    vramKB += (int)(bytes / 1024);
    return p;
}

// ---- the programs
struct VProg {
    rsxVertexProgram* vp = nullptr; void* ucode = nullptr;
    rsxProgramConst *mvp = nullptr, *mv = nullptr, *model = nullptr, *prm = nullptr, *shm = nullptr, *eyeOff = nullptr;
};
// a fragment program and the names of its float4 constants, in the order draw() passes their values
const int FP_MAX_CONST = 20;
struct FProg {
    const char* name = "";
    rsxFragmentProgram* fp = nullptr; void* ucode = nullptr; u32 size = 0;
    int texUnit = 0, shadowUnit = -1, noiseUnit = -1;   // (-1: not read)
    int nConst = 0; rsxProgramConst* c[FP_MAX_CONST] = {}; const char* cn[FP_MAX_CONST] = {};
};
// the PS3's vertex layout for lit things (the Blender cars, the PC set's models with normals): 36 bytes
// (the RSX has no signed-byte attribute for the normal)
struct PsMeshVertex { float x, y, z; float nx, ny, nz; u8 r, g, b, a; float u, v; };
VProg vWorld, vMesh;
FProg fWorld, fWorldLamp, fMesh, fMeshLamp, fWorldSh, fMeshSh, fMeshGlass, fShadow;
FProg fGnd, fGndSh, fGndLamp, fRoad, fRoadSh;      // the ground's detail
bool shadowProgs = false, glassProgs = false, groundProgs = false;
const VProg* curVp = nullptr;
bool lampsReady = false;          // the lamp programs are there (they always are on the PS3: built offline)

// the ring of patched fragment programs in video memory: two halves, one per frame parity
const u32 FP_RING_HALF = 4 << 20;
u8* fpRing = nullptr; u32 fpRingOff = 0; u32 fpUsed = 0;
std::unordered_map<uint64_t, u32> fpShare;     // this frame's copies, by program and values
u32 fpCopies = 0, fpRingFull = 0;

uint64_t hashBytes(const void* p, size_t n, uint64_t h = 1469598103934665603ull) {
    const u8* b = (const u8*)p;
    for (size_t i = 0; i < n; i++) { h ^= b[i]; h *= 1099511628211ull; }
    return h;
}

// a copy of `f` with these constant values, ready to load: its offset in video memory
bool fragmentCopy(const FProg& f, const float (*val)[4], u32& off) {
    uint64_t key = hashBytes(val, sizeof(float) * 4 * f.nConst, (uint64_t)(uintptr_t)&f * 0x9e3779b97f4a7c15ull);
    auto it = fpShare.find(key);
    if (it != fpShare.end()) { off = it->second; return true; }
    u32 need = (f.size + 63) & ~63u;
    if (fpUsed + need > FP_RING_HALF) { fpRingFull++; return false; }
    u8* dst = fpRing + (frameNo & 1) * FP_RING_HALF + fpUsed;
    memcpy(dst, f.ucode, f.size);
    for (int i = 0; i < f.nConst; i++) {
        const rsxProgramConst* c = f.c[i];
        if (!c || c->index == 0xffffffffu) continue;                // (compiled away: unused)
        rsxConstOffsetTable* t = rsxFragmentProgramGetConstOffsetTable(f.fp, c->index);
        for (u32 k = 0; k < t->num; k++) {
            u32* w = (u32*)(dst + t->offset[k]);
            for (int j = 0; j < 4; j++) {
                u32 b; memcpy(&b, &val[i][j], 4);
                w[j] = (b >> 16) | (b << 16);                       // (the RSX keeps a float's two halves swapped)
            }
        }
    }
    off = fpRingOff + (frameNo & 1) * FP_RING_HALF + fpUsed;
    fpUsed += need; fpCopies++;
    fpShare[key] = off;
    return true;
}

// ---- what the game asked for
M4 projM = M4::identity(), viewM = M4::identity(), orthoM = M4::identity();
bool fogWanted = false; float fogEnd = 1e20f, fogInv = 1; float fogCol[4] = {0.72f, 0.78f, 0.86f, 1};
bool depthWanted = true, depthWriteOn = true, in2D = false, insetOn = false, blendOn = false;
float vpX = 0, vpY = 0, vpW = 0, vpH = 0;       // the 3D viewport in screen pixels (full screen or the inset)
float t2x = 0, t2y = 0, t2s = 1;                // set2DTransform
u32 surfW = 1280, surfH = 720;                  // the picture being drawn into (the screen, a mirror, the shadow map)
bool glassOn = false;                           // setGlass
int surfKind = 0;                               // setSurface: 0 none, 1 road, 2 grass / earth, 3 gravel, 4 kerb
// ---- the sun's shadows
const u32 SHADOW_N = 2048;                      // ~9 cm a texel over the PC's 180 m square
void* shadowBuf = nullptr; u32 shadowOff = 0;
bool shadowPass = false, shadowValid = false, lightShadows = true;
u32 shadowFrame = 0;                            // the frame that last drew the map (the mirrors, drawn first, use the one before)
M4 shadowLW = M4::identity();                   // world -> the shadow map's clip space
V3 sceneEye;                                    // the camera's world position (positions arrive relative to it)
M4 savedView, savedProj;
float shadeTint[4] = {1, 1, 1, 1};              // the time of day where the sun does not reach
// ---- the side mirrors: a picture each, one depth buffer
struct MirrorRT { void* col = nullptr; u32 off = 0, pitch = 0; int w = 0, h = 0; };
MirrorRT mirrorRT[2];
void* mirrorDepth = nullptr; u32 mirrorDepthOff = 0, mirrorDepthPitch = 0; int mirrorDepthW = 0, mirrorDepthH = 0;
bool mirrorPass = false;
float mSaved[4];
// the lighting (the Vita's numbers): the time of day on the baked circuit, the grade, the sun and sky
float litTint[4] = {1, 1, 1, 1};
bool litOn = false, lampsWanted = true, litModelsOn = true;
const float GRADE[4] = {0.32f, 1.14f, 0, 0}, NO_GRADE[4] = {0, 1, 0, 0}, NO_TINT[4] = {1, 1, 1, 1};
float litSun[4] = {0.45f, 0.35f, 0.82f, 0}, litSunCol[4] = {0.6f, 0.58f, 0.52f, 0}, litSky[4] = {0.66f, 0.72f, 0.82f, 0};
float litGround[4] = {0.40f, 0.40f, 0.38f, 0}, litZenith[4] = {0.47f, 0.67f, 0.90f, 0}, litMat[4] = {0.08f, 12, 0, 0};
int lampsN = 0;
float lampW[2][2][4] = {};       // [lamp][0 position, 1 direction + brightness], the camera-centred world
inline bool lampsOn() { return lampsReady && lampsWanted && lampsN > 0; }
inline bool shadowsOn() { return shadowProgs && shadowValid && lightShadows && !shadowPass && frameNo - shadowFrame <= 1; }
// the model's points -> the shadow map: x, y 0..1 across it (row 0 at the top, as the RSX draws it), z its
// depth 0..1 less a small bias
M4 shadowMatrix(const M4& model, float zBias) {
    M4 b = M4::identity();
    b.m[0] = 0.5f; b.m[5] = -0.5f; b.m[10] = 0.5f;
    b.m[12] = 0.5f; b.m[13] = 0.5f; b.m[14] = 0.5f - zBias;
    return b * shadowLW * M4::translate(sceneEye) * model;
}
const float LAMP_WORLD_K = 0.7f;   // (the world's colours are lit as they are, not in linear light)

// ---- textures
struct GpuTex { void* mem = nullptr; gcmTexture t; int levels = 1; int kb = 0; bool opaque = true; bool low = false; u32 bytes = 0; bool dxt = false; };
GpuTex whiteTex, noiseTex;
// RSX copies of the game's palette textures, found by (pixels, palette, size)
struct PalTex { const u8* pix; const u32* pal; int w, h; GpuTex g; };
std::unordered_map<uint64_t, PalTex*> texIndex;
inline uint64_t palKey(const Texture* t) {
    return ((uint64_t)(uintptr_t)t->pixels * 0x9e3779b97f4a7c15ull) ^ ((uint64_t)(uintptr_t)t->palette << 7) ^ ((uint64_t)t->w << 48) ^ ((uint64_t)t->h << 32);
}
const Texture* curTex = nullptr;
const GpuTex* curGpu = &whiteTex;
long upBudget = 0, upUsed = 0;
std::vector<const Texture*> pending;            // textures drawn from their stand-in, waiting for their turn
gfx::TexStats tsNow, tsLast;

inline bool overlaps(const void* a, int an, const void* b, int bn) {
    const u8 *x = (const u8*)a, *y = (const u8*)b;
    return x < y + bn && y < x + an;
}

// RSX swizzled layout: the bits of x and y interleaved (x first), the longer side's extra bits on top
inline u32 swz(u32 x, u32 y, u32 w, u32 h) {
    u32 r = 0, bit = 0;
    for (u32 i = 0; (1u << i) < w || (1u << i) < h; i++) {
        if ((1u << i) < w) r |= ((x >> i) & 1) << bit++;
        if ((1u << i) < h) r |= ((y >> i) & 1) << bit++;
    }
    return r;
}
const u32 REMAP = ((GCM_TEXTURE_REMAP_TYPE_REMAP << GCM_TEXTURE_REMAP_TYPE_B_SHIFT) |
                   (GCM_TEXTURE_REMAP_TYPE_REMAP << GCM_TEXTURE_REMAP_TYPE_G_SHIFT) |
                   (GCM_TEXTURE_REMAP_TYPE_REMAP << GCM_TEXTURE_REMAP_TYPE_R_SHIFT) |
                   (GCM_TEXTURE_REMAP_TYPE_REMAP << GCM_TEXTURE_REMAP_TYPE_A_SHIFT) |
                   (GCM_TEXTURE_REMAP_COLOR_B << GCM_TEXTURE_REMAP_COLOR_B_SHIFT) |
                   (GCM_TEXTURE_REMAP_COLOR_G << GCM_TEXTURE_REMAP_COLOR_G_SHIFT) |
                   (GCM_TEXTURE_REMAP_COLOR_R << GCM_TEXTURE_REMAP_COLOR_R_SHIFT) |
                   (GCM_TEXTURE_REMAP_COLOR_A << GCM_TEXTURE_REMAP_COLOR_A_SHIFT));

// Build an RSX texture from R G B A bytes, rows top to bottom. Powers of two get mipmaps; `compress`:
// DXT1 (opaque) or DXT5 (with see-through texels) for pictures at least 16 x 16. Others: A8R8G8B8.
bool buildTexture(std::vector<u8>& rgba, int w, int h, bool opaque, bool compress, GpuTex& g, const char* what) {
    bool pow2 = !(w & (w - 1)) && !(h & (h - 1));
    bool mip = pow2 && w >= 16 && h >= 16;
    bool dxt = compress && pow2 && w >= 16 && h >= 16;
    int levels = 1;
    if (mip) { int s = w > h ? w : h; while (s > 1) { s >>= 1; levels++; } }
    // the size of every level, one after another
    size_t bytes = 0; u32 pitch = 0;
    for (int l = 0, lw = w, lh = h; l < levels; l++, lw = lw > 1 ? lw / 2 : 1, lh = lh > 1 ? lh / 2 : 1)
        bytes += dxt ? dxt::levelBytes(lw, lh, !opaque) : (pow2 ? (size_t)lw * lh * 4 : 0);
    if (!pow2) { pitch = ((u32)w * 4 + 63) & ~63u; bytes = (size_t)pitch * h; }
    g.mem = vramAlloc((u32)bytes, 128, what);
    if (!g.mem) return false;
    g.kb = (int)(bytes / 1024); g.levels = levels; g.opaque = opaque; g.bytes = (u32)bytes; g.dxt = dxt;
    u8* dst = (u8*)g.mem;
    if (pow2) {
        std::vector<u8> tmp;
        int lw = w, lh = h;
        std::vector<u8> next = rgba;            // (the level being written; halved for the next)
        for (int l = 0; l < levels; l++) {
            if (dxt) {
                size_t n = dxt::levelBytes(lw, lh, !opaque);
                tmp.resize(n);
                dxt::compress(next.data(), lw, lh, !opaque, tmp.data());
                memcpy(dst, tmp.data(), n);     // (one pass over video memory: the CPU writes it slowly)
                dst += n;
            } else {
                tmp.resize((size_t)lw * lh * 4);
                u32* o = (u32*)tmp.data();
                for (int y = 0; y < lh; y++)
                    for (int x = 0; x < lw; x++) {
                        const u8* s = &next[((size_t)y * lw + x) * 4];
                        o[swz(x, y, lw, lh)] = ((u32)s[3] << 24) | ((u32)s[0] << 16) | ((u32)s[1] << 8) | s[2];
                    }
                memcpy(dst, tmp.data(), tmp.size());
                dst += tmp.size();
            }
            if (l + 1 < levels) halveRGBA(next, lw, lh);
        }
    } else {
        std::vector<u8> row(pitch);
        for (int y = 0; y < h; y++) {
            u32* o = (u32*)row.data();
            for (int x = 0; x < w; x++) {
                const u8* s = &rgba[((size_t)y * w + x) * 4];
                o[x] = ((u32)s[3] << 24) | ((u32)s[0] << 16) | ((u32)s[1] << 8) | s[2];
            }
            memcpy(dst + (size_t)y * pitch, row.data(), pitch);
        }
    }
    u32 off = 0; rsxAddressToOffset(g.mem, &off);
    u8 fmt = dxt ? (opaque ? GCM_TEXTURE_FORMAT_DXT1 : GCM_TEXTURE_FORMAT_DXT45) : GCM_TEXTURE_FORMAT_A8R8G8B8;
    g.t.format = fmt | (pow2 ? GCM_TEXTURE_FORMAT_SWZ : GCM_TEXTURE_FORMAT_LIN);
    g.t.mipmap = (u8)levels;
    g.t.dimension = GCM_TEXTURE_DIMS_2D;
    g.t.cubemap = GCM_FALSE;
    g.t.remap = REMAP;
    g.t.width = (u16)w; g.t.height = (u16)h; g.t.depth = 1;
    g.t.location = GCM_LOCATION_RSX;
    g.t.pitch = pow2 ? 0 : pitch;
    g.t.offset = off;
    rsxInvalidateTextureCache(ctx, GCM_INVALIDATE_TEXTURE);
    return true;
}
void dropTexture(GpuTex& g) { if (g.mem) freeLater(g.mem, g.kb); g.mem = nullptr; }

// the palette texture's R G B A bytes (the PSP layout: 16 x 8 blocks)
bool unpackPalette(const Texture* t, std::vector<u8>& rgba) {
    int w = t->w, h = t->h, bw = w / 16 > 0 ? w / 16 : 1;
    rgba.resize((size_t)w * h * 4);
    bool opaque = true;
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            int off = ((y >> 3) * bw + (x >> 4)) * 128 + (y & 7) * 16 + (x & 15);
            u32 c = t->palette[t->pixels[off]];                    // 0xAABBGGRR
            u8* o = &rgba[((size_t)y * w + x) * 4];
            o[0] = c & 255; o[1] = (c >> 8) & 255; o[2] = (c >> 16) & 255; o[3] = c >> 24;
            if (o[3] != 255) opaque = false;
        }
    return opaque;
}
// the palette texture on the RSX: now (force, or within this frame's budget) or an 8 x 8 stand-in until
// a later frame has room (beginFrame uploads the waiting ones)
const GpuTex* upload(const Texture* t, bool force) {
    uint64_t k = palKey(t);
    auto it = texIndex.find(k);
    PalTex* p = it != texIndex.end() ? it->second : nullptr;
    if (p && p->pix == t->pixels && p->pal == t->palette && p->w == t->w && p->h == t->h) {
        if (!p->g.low || !force) return &p->g;
    } else if (p) { if (curGpu == &p->g) curGpu = &whiteTex; dropTexture(p->g); delete p; texIndex.erase(it); p = nullptr; }
    long texels = (long)t->w * t->h;
    bool big = texels > 64 * 64;
    bool now = force || !big || upBudget <= 0 || upUsed + texels <= upBudget || upUsed == 0;
    std::vector<u8> rgba;
    bool opaque = unpackPalette(t, rgba);
    int w = t->w, h = t->h;
    if (!now) {   // the stand-in: the picture at 8 x 8 (box filter all the way down)
        while (w > 8 || h > 8) halveRGBA(rgba, w, h);
        tsNow.deferred++;
        pending.push_back(t);
    } else { upUsed += texels; tsNow.uploads++; tsNow.texels += texels; if (big) { tsNow.bigTexels += texels; tsNow.bigCount++; } }
    GpuTex g;
    // big opaque pictures: DXT1 (the circuit's ground, the buildings); the rest stay sharp 32-bit
    if (!buildTexture(rgba, w, h, opaque, now && opaque && t->w >= 256 && t->h >= 256, g, "texture")) return nullptr;
    g.low = !now;
    if (p) { dropTexture(p->g); p->g = g; return &p->g; }
    p = new PalTex{t->pixels, t->palette, t->w, t->h, g};
    texIndex[k] = p;
    return &p->g;
}

// forget RSX copies made from memory in [p, p + n)
void forget(const void* p, int n) {
    for (auto it = texIndex.begin(); it != texIndex.end();) {
        PalTex* t = it->second;
        if (overlaps(p, n, t->pix, t->w * t->h) || overlaps(p, n, t->pal, 1024)) {
            for (size_t i = 0; i < pending.size();) { if (pending[i]->pixels == t->pix) { pending[i] = pending.back(); pending.pop_back(); } else i++; }
            if (curGpu == &t->g) { curGpu = &whiteTex; curTex = nullptr; }
            dropTexture(t->g); delete t; it = texIndex.erase(it);
        } else ++it;
    }
}

// static vertex arrays in video memory (as WorldVertex floats)
struct Vbo { const u8* ptr; int bytes; void* mem; u32 off; int kb; };
std::unordered_map<uint64_t, Vbo> vbos;
inline uint64_t vkey(const void* p, int count, bool model) { return ((uint64_t)(uintptr_t)p << 1) ^ ((uint64_t)count << 40) ^ (model ? 1 : 0); }
// the normals the PC set's models brought ('EMN1': per vertex int8 x y z, uint8 the sun baked into the
// colour), by the vertex memory they belong to (the renderer draws parts of a model too)
struct NormRange { const ModelVertex* v; int count; const int8_t* n; };
std::map<uintptr_t, NormRange> normRanges;
const int8_t* normalsFor(const ModelVertex* v, int count) {
    auto it = normRanges.upper_bound((uintptr_t)v);
    if (it == normRanges.begin()) return nullptr;
    --it;
    const NormRange& r = it->second;
    if (v < r.v || v + count > r.v + r.count) return nullptr;
    return r.n + (v - r.v) * 4;
}
std::unordered_map<uint64_t, Vbo> litVbos;        // their lit copies in video memory (PsMeshVertex)
void forgetVbos(const void* p, int n) {
    for (auto* m : {&vbos, &litVbos})
        for (auto it = m->begin(); it != m->end();) {
            if (overlaps(p, n, it->second.ptr, it->second.bytes)) { freeLater(it->second.mem, it->second.kb); it = m->erase(it); }
            else ++it;
        }
    for (auto it = normRanges.begin(); it != normRanges.end();) {
        const NormRange& r = it->second;
        if (overlaps(p, n, r.v, r.count * (int)sizeof(ModelVertex)) || overlaps(p, n, r.n, r.count * 4)) it = normRanges.erase(it);
        else ++it;
    }
}
// the lit copy of a model's vertices (the PC's litVboFor): the baked sun taken back out of the colour
bool litVboFor(const ModelVertex* v, int count, const int8_t* n, u32& off) {
    uint64_t k = vkey(v, count, true) ^ 0x5bd1e995ull;
    auto it = litVbos.find(k);
    if (it == litVbos.end()) {
        u32 bytes = (u32)count * sizeof(PsMeshVertex);
        void* mem = vramAlloc(bytes, 128, "lit model");
        if (!mem) return false;
        std::vector<PsMeshVertex> tmp((size_t)count);
        const float kk = 1.0f / 32768.0f;
        for (int i = 0; i < count; i++) {
            const u8* nb = (const u8*)n + i * 4;
            float baked = nb[3] * (1.5f / 255.0f), inv = baked > 0.05f ? 1.0f / baked : 1.0f;
            u32 c = v[i].color;
            PsMeshVertex& o = tmp[i];
            o.x = v[i].x * kk; o.y = v[i].y * kk; o.z = v[i].z * kk;
            o.nx = (int8_t)nb[0] / 127.0f; o.ny = (int8_t)nb[1] / 127.0f; o.nz = (int8_t)nb[2] / 127.0f;
            o.r = (u8)fminf((c & 255) * inv, 255); o.g = (u8)fminf(((c >> 8) & 255) * inv, 255);
            o.b = (u8)fminf(((c >> 16) & 255) * inv, 255); o.a = (u8)(c >> 24);
            o.u = v[i].u * kk; o.v = v[i].v * kk;
        }
        memcpy(mem, tmp.data(), bytes);
        Vbo b{(const u8*)v, count * (int)sizeof(ModelVertex), mem, 0, (int)(bytes / 1024)};
        rsxAddressToOffset(mem, &b.off);
        it = litVbos.emplace(k, b).first;
        tsNow.vbos++; tsNow.vboBytes += bytes;
    }
    off = it->second.off;
    return true;
}
inline void toWorld(WorldVertex* w, const ModelVertex* v, int count) {
    const float k = 1.0f / 32768.0f;
    for (int i = 0; i < count; i++) {
        const ModelVertex& q = v[i];
        w[i] = WorldVertex{q.u * k, q.v * k, q.color, q.x * k, q.y * k, q.z * k};
    }
}
// where the RSX can read `count` vertices from: (offset, location). Static arrays are copied to video
// memory once; frame memory is read where it is; ModelVertex arrays in frame memory are converted.
bool vertexSource(const void* src, int count, bool model, u32& off, u32& loc) {
    if (inArena(src)) {
        const WorldVertex* w = (const WorldVertex*)src;
        if (model) {
            WorldVertex* c = (WorldVertex*)gfx::frameAlloc(count * (int)sizeof(WorldVertex));
            if (!c) return false;
            toWorld(c, (const ModelVertex*)src, count);
            w = c;
        }
        rsxAddressToOffset((void*)w, &off); loc = GCM_LOCATION_CELL;
        return true;
    }
    uint64_t k = vkey(src, count, model);
    auto it = vbos.find(k);
    if (it == vbos.end()) {
        u32 bytes = (u32)count * sizeof(WorldVertex);
        void* mem = vramAlloc(bytes, 128, "vertices");
        if (!mem) return false;
        if (model) toWorld((WorldVertex*)mem, (const ModelVertex*)src, count);
        else memcpy(mem, src, bytes);
        Vbo v{(const u8*)src, count * (int)(model ? sizeof(ModelVertex) : sizeof(WorldVertex)), mem, 0, (int)(bytes / 1024)};
        rsxAddressToOffset(mem, &v.off);
        it = vbos.emplace(k, v).first;
        tsNow.vbos++; tsNow.vboBytes += bytes;
    }
    off = it->second.off; loc = GCM_LOCATION_RSX;
    return true;
}

void setViewport(float x, float y, float w, float h) {
    // (x, y) the top left in screen pixels
    f32 scale[4] = {w * 0.5f, h * -0.5f, 0.5f, 0.0f};
    f32 offset[4] = {x + w * 0.5f, y + h * 0.5f, 0.5f, 0.0f};
    rsxSetViewport(ctx, (u16)x, (u16)y, (u16)w, (u16)h, 0.0f, 1.0f, scale, offset);
}
void fullScissor() { rsxSetScissor(ctx, 0, 0, (u16)dispW, (u16)dispH); }

// row-major 4x4 for Cg's mul(matrix, vector) from the game's column-major M4
inline void rows(const M4& m, float* out) { for (int r = 0; r < 4; r++) for (int c = 0; c < 4; c++) out[r * 4 + c] = m.m[c * 4 + r]; }

void useVp(const VProg& v) {
    if (curVp == &v) return;
    curVp = &v;
    rsxLoadVertexProgram(ctx, v.vp, v.ucode);
}
void bindTex(int unit, const GpuTex* g) {
    rsxLoadTexture(ctx, unit, &g->t);
    rsxTextureControl(ctx, unit, GCM_TRUE, 0 << 8, (u16)((g->levels - 1) << 8), g->levels > 1 ? GCM_TEXTURE_MAX_ANISO_4 : GCM_TEXTURE_MAX_ANISO_1);
    rsxTextureFilter(ctx, unit, 0, g->levels > 1 ? GCM_TEXTURE_LINEAR_MIPMAP_LINEAR : GCM_TEXTURE_LINEAR, GCM_TEXTURE_LINEAR, GCM_TEXTURE_CONVOLUTION_QUINCUNX);
    rsxTextureWrapMode(ctx, unit, GCM_TEXTURE_REPEAT, GCM_TEXTURE_REPEAT, GCM_TEXTURE_CLAMP_TO_EDGE, 0, GCM_TEXTURE_ZFUNC_LESS, 0);
}
// the shadow map as a texture: 24-bit depth, compared by the RSX (lit where the point is no further from
// the sun than what the map saw), the four nearest texels blended
void bindShadowTex(int unit) {
    gcmTexture t;
    memset(&t, 0, sizeof t);
    t.format = GCM_TEXTURE_FORMAT_DEPTH24_D8 | GCM_TEXTURE_FORMAT_LIN;
    t.mipmap = 1; t.dimension = GCM_TEXTURE_DIMS_2D; t.cubemap = GCM_FALSE; t.remap = REMAP;
    t.width = (u16)SHADOW_N; t.height = (u16)SHADOW_N; t.depth = 1;
    t.location = GCM_LOCATION_RSX; t.pitch = SHADOW_N * 4; t.offset = shadowOff;
    rsxLoadTexture(ctx, unit, &t);
    rsxTextureControl(ctx, unit, GCM_TRUE, 0, 0, GCM_TEXTURE_MAX_ANISO_1);
    rsxTextureFilter(ctx, unit, 0, GCM_TEXTURE_LINEAR, GCM_TEXTURE_LINEAR, GCM_TEXTURE_CONVOLUTION_QUINCUNX);
    rsxTextureWrapMode(ctx, unit, GCM_TEXTURE_CLAMP_TO_EDGE, GCM_TEXTURE_CLAMP_TO_EDGE, GCM_TEXTURE_CLAMP_TO_EDGE, 0, GCM_TEXTURE_ZFUNC_LEQUAL, 0);
}
// a fragment program with these values, and its texture (and the shadow map, when it reads it)
bool useFp(const FProg& f, const float (*val)[4], const GpuTex* tex) {
    u32 off;
    if (!fragmentCopy(f, val, off)) return false;
    rsxLoadFragmentProgramLocation(ctx, f.fp, off, GCM_LOCATION_RSX);
    bindTex(f.texUnit, tex ? tex : &whiteTex);
    if (f.shadowUnit >= 0) bindShadowTex(f.shadowUnit);
    if (f.noiseUnit >= 0) bindTex(f.noiseUnit, &noiseTex);
    return true;
}
// the same with the values given by name (in any order; a name the program lacks is ignored, a constant
// not given is 0)
struct FV { const char* n; const float* v; };
bool useFpN(const FProg& f, std::initializer_list<FV> vals, const GpuTex* tex) {
    float val[FP_MAX_CONST][4];
    memset(val, 0, sizeof val);
    for (const FV& x : vals)
        for (int i = 0; i < f.nConst; i++)
            if (!strcmp(f.cn[i], x.n)) { memcpy(val[i], x.v, 16); break; }
    return useFp(f, val, tex);
}

// the headlights into eye space for the world's program (the view turns the camera-centred world, where
// they were given) and each beam's frame (lamp.cgh): out[lamp] = position, direction + brightness,
// side / half-width, up / half-height; up: which way is up in eye space
void lampFrame(const float pos[3], const float dir[3], float k, const float up[3], float out[4][4]) {
    float d[3] = {dir[0], dir[1], dir[2]};
    float s[3] = {d[1] * up[2] - d[2] * up[1], d[2] * up[0] - d[0] * up[2], d[0] * up[1] - d[1] * up[0]};
    float n = sqrtf(s[0] * s[0] + s[1] * s[1] + s[2] * s[2]);
    if (n < 1e-5f) { s[0] = 1; s[1] = 0; s[2] = 0; n = 1; }          // (straight up or down: any side will do)
    for (float& x : s) x /= n;
    float u[3] = {s[1] * d[2] - s[2] * d[1], s[2] * d[0] - s[0] * d[2], s[0] * d[1] - s[1] * d[0]};
    for (int j = 0; j < 3; j++) {
        out[0][j] = pos[j]; out[1][j] = d[j]; out[2][j] = s[j] / 0.42f; out[3][j] = u[j] / 0.13f;
    }
    out[0][3] = 0; out[1][3] = k; out[2][3] = 0; out[3][3] = 0;
}
void lampsEye(float L[2][4][4], float up[4]) {
    const float* m = viewM.m;
    up[0] = m[8]; up[1] = m[9]; up[2] = m[10]; up[3] = 0;
    for (int i = 0; i < 2; i++) {
        const float* p = lampW[i][0]; const float* d = lampW[i][1];
        float pe[3], de[3];
        for (int j = 0; j < 3; j++) {
            pe[j] = m[j] * p[0] + m[4 + j] * p[1] + m[8 + j] * p[2] + m[12 + j];
            de[j] = m[j] * d[0] + m[4 + j] * d[1] + m[8 + j] * d[2];
        }
        lampFrame(pe, de, i < lampsN ? d[3] * LAMP_WORLD_K : 0, up, L[i]);
    }
}

void enter3D() {
    if (!in2D) return;
    in2D = false;
    setViewport(vpX, vpY, vpW, vpH);
    rsxSetDepthTestEnable(ctx, depthWanted ? GCM_TRUE : GCM_FALSE);
}
void enter2D() {
    if (in2D) return;
    in2D = true;
    setViewport(0, 0, (float)surfW, (float)surfH);
    rsxSetDepthTestEnable(ctx, GCM_FALSE);
}

// one draw of the world's vertices (WorldVertex floats): the matrices, the program and its values
void drawFrom(u32 off, u32 loc, int count, u32 type, const M4& model, bool plain, const GpuTex* texOver = nullptr) {
    useVp(vWorld);
    float mvp[16], mv[16];
    M4 mvM = in2D ? model : viewM * model;
    rows(in2D ? orthoM * model : projM * mvM, mvp);
    rows(mvM, mv);
    bool fogNow = fogWanted && !in2D && !plain;
    float prm[4] = {0, 0, fogNow ? fogEnd : 1e20f, fogNow ? fogInv : 1.0f};
    rsxSetVertexProgramParameter(ctx, vWorld.vp, vWorld.mvp, mvp);
    rsxSetVertexProgramParameter(ctx, vWorld.vp, vWorld.mv, mv);
    rsxSetVertexProgramParameter(ctx, vWorld.vp, vWorld.prm, prm);
    const bool lit = litOn && !in2D && !plain;
    const bool sh = lit && shadowsOn() && !blendOn;
    if (sh) { float shm[16]; rows(shadowMatrix(model, 0.0004f), shm); rsxSetVertexProgramParameter(ctx, vWorld.vp, vWorld.shm, shm); }
    const GpuTex* tx = texOver ? texOver : (plain ? &whiteTex : curGpu);
    const bool gnd = groundProgs && lit && surfKind > 0 && !blendOn && !shadowPass;
    if (gnd) {
        float mdl[16]; rows(model, mdl);
        float eo[4] = {fmodf(sceneEye.x, 256.0f), fmodf(sceneEye.y, 256.0f), 0, 0};
        rsxSetVertexProgramParameter(ctx, vWorld.vp, vWorld.model, mdl);
        rsxSetVertexProgramParameter(ctx, vWorld.vp, vWorld.eyeOff, eo);
    }
    bool ok;
    if (gnd) {
        // the PC's numbers for each ground: the patches, the grain, the grass's dry patches, the road's sheen
        static const float MK[5] = {0, 0.10f, 0.30f, 0.18f, 0.06f}, GK[5] = {0, 0.10f, 0.22f, 0.20f, 0.06f};
        int k = surfKind < 5 ? surfKind : 4;
        bool road = k == 1;
        float sf[4] = {MK[k], GK[k], k == 2 ? 0.45f : 0.0f, road ? fminf(litMat[0] * 1.2f, 1.0f) : 0.0f};
        float sfB[4] = {1.0f - fminf(fmaxf(litMat[1] / 300.0f, 0.0f), 1.0f), 0, 0, 0};
        float tn[4] = {litTint[0], litTint[1], litTint[2], 1};
        if (lampsOn()) {
            float L[2][4][4], up[4];
            lampsEye(L, up);
            ok = useFpN(fGndLamp, {{"fog", fogCol}, {"grade", GRADE}, {"tint", tn}, {"surf", sf}, {"up", up},
                                   {"lp0", L[0][0]}, {"ld0", L[0][1]}, {"ls0", L[0][2]}, {"lu0", L[0][3]},
                                   {"lp1", L[1][0]}, {"ld1", L[1][1]}, {"ls1", L[1][2]}, {"lu1", L[1][3]}}, tx);
        } else {
            const FProg& f = road ? (sh ? fRoadSh : fRoad) : (sh ? fGndSh : fGnd);
            ok = useFpN(f, {{"fog", fogCol}, {"grade", GRADE}, {"tint", tn}, {"shade", shadeTint}, {"surf", sf}, {"surfB", sfB},
                            {"sun", litSun}, {"sunCol", litSunCol}, {"zenith", litZenith}, {"ground", litGround}}, tx);
        }
    } else if (shadowPass) {                       // (into the shadow map: only the depth, and the alpha test)
        float none[1][4] = {{0, 0, 0, 0}};
        ok = useFp(fShadow, none, tx);
    } else if (lit && lampsOn() && !blendOn) {
        float L[2][4][4], up[4];
        lampsEye(L, up);
        float v[12][4];
        memcpy(v[0], fogCol, 16); memcpy(v[1], GRADE, 16); memcpy(v[2], litTint, 16);
        memcpy(v[3], L[0], 64); memcpy(v[7], L[1], 64); memcpy(v[11], up, 16);
        ok = useFp(fWorldLamp, v, tx);
    } else {
        float v[4][4];
        memcpy(v[0], fogCol, 16);
        memcpy(v[1], (in2D || plain) ? NO_GRADE : GRADE, 16);
        memcpy(v[2], lit ? litTint : NO_TINT, 16);
        v[2][3] = glassOn && !plain ? 0.45f : 1.0f;     // (the .emm cars' see-through glass)
        memcpy(v[3], shadeTint, 16);
        ok = useFp(sh ? fWorldSh : fWorld, v, tx);
    }
    if (!ok) return;            // (the program ring is full this frame: skip rather than draw wrongly)
    const u32 S = sizeof(WorldVertex);
    rsxBindVertexArrayAttrib(ctx, GCM_VERTEX_ATTRIB_POS, 0, off + offsetof(WorldVertex, x), S, 3, GCM_VERTEX_DATA_TYPE_F32, loc);
    rsxBindVertexArrayAttrib(ctx, GCM_VERTEX_ATTRIB_COLOR0, 0, off + offsetof(WorldVertex, color), S, 4, GCM_VERTEX_DATA_TYPE_U8, loc);
    rsxBindVertexArrayAttrib(ctx, GCM_VERTEX_ATTRIB_TEX0, 0, off + offsetof(WorldVertex, u), S, 2, GCM_VERTEX_DATA_TYPE_F32, loc);
    rsxBindVertexArrayAttrib(ctx, GCM_VERTEX_ATTRIB_NORMAL, 0, 0, 0, 0, GCM_VERTEX_DATA_TYPE_F32, GCM_LOCATION_RSX);   // (off: the cars' only)
    rsxDrawVertexArray(ctx, type, 0, (u32)count);
}

// a rectangle of the screen (pixels) filled with a colour and the far depth, whatever the scissor
// (the inset's clear): drawn as two triangles through the 2D projection, depth test "always"
void clearRect(float x, float y, float w, float h, u32 color, bool colour) {
    bool was2D = in2D;
    enter2D();
    float k = (float)SCREEN_W / dispW, l = (float)SCREEN_H / dispH;
    float x0 = x * k, y0 = y * l, x1 = (x + w) * k, y1 = (y + h) * l;
    WorldVertex* q = (WorldVertex*)gfx::frameAlloc(6 * sizeof(WorldVertex));
    if (!q) return;
    WorldVertex a{0, 0, color, x0, y0, 1}, b{0, 0, color, x1, y0, 1}, c{0, 0, color, x1, y1, 1}, d{0, 0, color, x0, y1, 1};
    q[0] = a; q[1] = b; q[2] = c; q[3] = a; q[4] = c; q[5] = d;
    rsxSetDepthTestEnable(ctx, GCM_TRUE);
    rsxSetDepthFunc(ctx, GCM_ALWAYS);
    rsxSetDepthWriteEnable(ctx, GCM_TRUE);
    rsxSetBlendEnable(ctx, GCM_FALSE);
    rsxSetAlphaTestEnable(ctx, GCM_FALSE);            // (a depth-only clear draws with alpha 0)
    if (!colour) rsxSetColorMask(ctx, 0);
    u32 off; rsxAddressToOffset(q, &off);
    drawFrom(off, GCM_LOCATION_CELL, 6, GCM_TYPE_TRIANGLES, M4::identity(), true);
    if (!colour) rsxSetColorMask(ctx, GCM_COLOR_MASK_R | GCM_COLOR_MASK_G | GCM_COLOR_MASK_B | GCM_COLOR_MASK_A);
    rsxSetAlphaTestEnable(ctx, GCM_TRUE);
    rsxSetDepthFunc(ctx, GCM_LEQUAL);
    rsxSetDepthWriteEnable(ctx, depthWriteOn ? GCM_TRUE : GCM_FALSE);
    rsxSetBlendEnable(ctx, blendOn ? GCM_TRUE : GCM_FALSE);
    rsxSetDepthTestEnable(ctx, GCM_FALSE);
    if (!was2D) enter3D();
}

void setRenderTarget(u32 i) {
    gcmSurface sf;
    memset(&sf, 0, sizeof sf);
    sf.colorFormat = GCM_SURFACE_X8R8G8B8;
    sf.colorTarget = GCM_SURFACE_TARGET_0;
    sf.colorLocation[0] = GCM_LOCATION_RSX; sf.colorOffset[0] = colorOff[i]; sf.colorPitch[0] = colorPitch;
    for (int k = 1; k < 4; k++) { sf.colorLocation[k] = GCM_LOCATION_RSX; sf.colorOffset[k] = 0; sf.colorPitch[k] = 64; }
    sf.depthFormat = GCM_SURFACE_ZETA_Z24S8;
    sf.depthLocation = GCM_LOCATION_RSX; sf.depthOffset = depthOff; sf.depthPitch = depthPitch;
    sf.type = GCM_SURFACE_TYPE_LINEAR;
    sf.antiAlias = GCM_SURFACE_CENTER_1;
    sf.width = (u16)dispW; sf.height = (u16)dispH; sf.x = 0; sf.y = 0;
    rsxSetSurface(ctx, &sf);
}

void defaultState() {
    rsxSetColorMask(ctx, GCM_COLOR_MASK_R | GCM_COLOR_MASK_G | GCM_COLOR_MASK_B | GCM_COLOR_MASK_A);
    rsxSetColorMaskMrt(ctx, 0);
    rsxSetShadeModel(ctx, GCM_SHADE_MODEL_SMOOTH);
    rsxSetCullFaceEnable(ctx, GCM_FALSE);           // the models are not consistently wound
    rsxSetDepthFunc(ctx, GCM_LEQUAL);
    rsxSetDepthTestEnable(ctx, GCM_TRUE);
    rsxSetDepthWriteEnable(ctx, GCM_TRUE);
    rsxSetAlphaFunc(ctx, GCM_GREATER, 8);
    rsxSetAlphaTestEnable(ctx, GCM_TRUE);
    rsxSetBlendFunc(ctx, GCM_SRC_ALPHA, GCM_ONE_MINUS_SRC_ALPHA, GCM_SRC_ALPHA, GCM_ONE_MINUS_SRC_ALPHA);
    rsxSetBlendEquation(ctx, GCM_FUNC_ADD, GCM_FUNC_ADD);
    rsxSetBlendEnable(ctx, GCM_FALSE);
    rsxSetZMinMaxControl(ctx, GCM_FALSE, GCM_TRUE, GCM_FALSE);
    for (int i = 0; i < 8; i++) rsxSetViewportClip(ctx, i, dispW, dispH);
    rsxSetUserClipPlaneControl(ctx, GCM_USER_CLIP_PLANE_DISABLE, GCM_USER_CLIP_PLANE_DISABLE, GCM_USER_CLIP_PLANE_DISABLE,
                               GCM_USER_CLIP_PLANE_DISABLE, GCM_USER_CLIP_PLANE_DISABLE, GCM_USER_CLIP_PLANE_DISABLE);
    curVp = nullptr;
    blendOn = false;
}

// the output resolutions (Settings > Display > Resolution). The 1280 and 1600 wide 1080p modes are drawn
// at that width and stretched to 1920 by the PS3's own scaler (as many PS3 games do): most of 1080p's
// sharpness for less of its cost. The choice is kept in USRDIR/save/video.cfg and used from the next
// start; a mode the TV can't show falls back to the next one down, then 720p, 576p, 480p
struct ResMode { u32 id; const char* name; };
const ResMode RES[4] = {{VIDEO_RESOLUTION_720, "720p (1280 x 720)"}, {VIDEO_RESOLUTION_1280x1080, "1080p (1280 x 1080)"},
                        {VIDEO_RESOLUTION_1600x1080, "1080p (1600 x 1080)"}, {VIDEO_RESOLUTION_1080, "1080p (1920 x 1080)"}};
const int RES_DEFAULT = 2;
int resWanted = RES_DEFAULT, resNow = 0;
bool initVideo() {
    {   FILE* f = fopen("video.cfg", "rb");       // (wrapped: USRDIR/save/video.cfg)
        int w = -1;
        if (f) { if (fscanf(f, "%d", &w) != 1) w = -1; fclose(f); }
        if (w >= 0 && w < 4) resWanted = w;
    }
    std::vector<u32> tryIds;
    std::vector<int> tryIdx;
    for (int i = resWanted; i >= 0; i--) { tryIds.push_back(RES[i].id); tryIdx.push_back(i); }
    tryIds.push_back(VIDEO_RESOLUTION_576); tryIdx.push_back(0);
    tryIds.push_back(VIDEO_RESOLUTION_480); tryIdx.push_back(0);
    videoResolution res; s32 resId = -1;
    for (size_t k = 0; k < tryIds.size(); k++) {
        if (videoGetResolutionAvailability(VIDEO_PRIMARY, tryIds[k], VIDEO_ASPECT_AUTO, 0) != 1) continue;
        if (videoGetResolution(tryIds[k], &res) == 0) { resId = (s32)tryIds[k]; resNow = tryIdx[k]; break; }
    }
    if (resId < 0) return false;
    videoConfiguration cfg;
    memset(&cfg, 0, sizeof cfg);
    cfg.resolution = (u8)resId;
    cfg.format = VIDEO_BUFFER_FORMAT_XRGB;
    cfg.aspect = VIDEO_ASPECT_AUTO;
    cfg.pitch = (u32)res.width * 4;
    if (videoConfigure(VIDEO_PRIMARY, &cfg, nullptr, 0) != 0) return false;
    dispW = res.width; dispH = res.height;
    return true;
}

// the programs: vertex code stays in main memory, fragment code is copied per draw (fragmentCopy)
bool loadVp(VProg& v, const u8* blob, const char* name) {
    v.vp = (rsxVertexProgram*)blob;
    u32 size = 0; rsxVertexProgramGetUCode(v.vp, &v.ucode, &size);
    v.mvp = rsxVertexProgramGetConst(v.vp, "mvp");
    v.mv = rsxVertexProgramGetConst(v.vp, "mv");
    v.model = rsxVertexProgramGetConst(v.vp, "model");
    v.prm = rsxVertexProgramGetConst(v.vp, "prm");
    v.shm = rsxVertexProgramGetConst(v.vp, "shm");
    v.eyeOff = rsxVertexProgramGetConst(v.vp, "eyeOff");
    if (!v.ucode || !v.mvp || !v.mv || !v.prm) { sys::log("rsx: vertex program %s is missing a constant\n", name); return false; }
    return true;
}
bool loadFp(FProg& f, const u8* blob, const char* name, std::initializer_list<const char*> consts) {
    f.name = name;
    f.fp = (rsxFragmentProgram*)blob;
    rsxFragmentProgramGetUCode(f.fp, &f.ucode, &f.size);
    rsxProgramAttrib* tu = rsxFragmentProgramGetAttrib(f.fp, "tex");
    f.texUnit = tu ? tu->index : 0;
    rsxProgramAttrib* su = rsxFragmentProgramGetAttrib(f.fp, "shadowMap");
    f.shadowUnit = su ? (int)su->index : -1;
    rsxProgramAttrib* nu = rsxFragmentProgramGetAttrib(f.fp, "noise");
    f.noiseUnit = nu ? (int)nu->index : -1;
    f.nConst = 0;
    for (const char* c : consts) {
        if (f.nConst >= FP_MAX_CONST) return false;
        f.cn[f.nConst] = c;
        f.c[f.nConst++] = rsxFragmentProgramGetConst(f.fp, c);    // (null: compiled away, nothing to patch)
    }
    if (!f.ucode || !f.size) { sys::log("rsx: fragment program %s is empty\n", name); return false; }
    sys::log("rsx: %s: %u bytes, texture unit %d%s\n", name, f.size, f.texUnit, f.shadowUnit >= 0 ? " + the shadow map" : "");
    return true;
}
}

namespace gfx {
static int syncEvery = 1;
static float waitSec = 0;
static double lastFlip = 0;
float lastWaitSec() { return waitSec; }
float lastGpuWaitSec() { return 0; }
// vsync off (the benchmark): flip at once, so the frame rate shows the real headroom above 60
void setSync(bool vsync, int every) {
    syncEvery = every < 1 ? 1 : every;
    gcmSetFlipMode(vsync || syncEvery > 1 ? GCM_FLIP_VSYNC : GCM_FLIP_HSYNC);
}

void beginFrame(u32 clear) {
    // this frame's halves of the frame memory and the program ring were last used two frames ago: wait
    // until the RSX is done with them
    if (frameNo >= 2) while (!frameDone(frameNo - 2)) usleep(20);
    arenaUsed = 0; fpUsed = 0; fpShare.clear();
    for (size_t i = 0; i < lateFree.size();) {
        if (frameDone(lateFree[i].frame)) { rsxFree(lateFree[i].p); vramKB -= lateFree[i].kb; lateFree[i] = lateFree.back(); lateFree.pop_back(); }
        else i++;
    }
    tsLast = tsNow; tsLast.pending = (int)pending.size(); tsNow = TexStats();
    upUsed = 0;
    inFrame = true;
    setRenderTarget(curFb);
    surfW = dispW; surfH = dispH;
    shadowPass = false; mirrorPass = false;
    defaultState();
    insetOn = false;
    vpX = 0; vpY = 0; vpW = (float)dispW; vpH = (float)dispH;
    fullScissor();
    setViewport(0, 0, (float)dispW, (float)dispH);
    rsxSetClearColor(ctx, 0xFF000000u | ((clear & 255) << 16) | (clear & 0xFF00) | ((clear >> 16) & 255));
    rsxSetClearDepthStencil(ctx, 0xFFFFFF00u);
    rsxClearSurface(ctx, GCM_CLEAR_R | GCM_CLEAR_G | GCM_CLEAR_B | GCM_CLEAR_A | GCM_CLEAR_S | GCM_CLEAR_Z);
    depthWanted = true; depthWriteOn = true;
    in2D = true; enter3D();
    curTex = nullptr; curGpu = &whiteTex;
    // the textures waiting for room: their full pictures, within this frame's budget
    while (!pending.empty()) {
        const Texture* t = pending.back();
        long tx = (long)t->w * t->h;
        if (upBudget > 0 && upUsed > 0 && upUsed + tx > upBudget) break;
        pending.pop_back();
        if (upload(t, true)) tsNow.upgraded++;
    }
}

void endFrame() {
    if (!inFrame) return;
    inFrame = false;
    rsxSetWriteBackendLabel(ctx, FENCE_LABEL, frameNo + 1);
    double t0 = sys::timeSec();
    if (!firstFlip) { while (gcmGetFlipStatus() != 0) usleep(200); }
    // 30 fps: at least two screen refreshes between pictures
    if (syncEvery > 1) { double want = lastFlip + syncEvery / 60.0 - 0.002; while (sys::timeSec() < want) usleep(500); }
    gcmResetFlipStatus();
    gcmSetFlip(ctx, (u8)curFb);
    rsxFlushBuffer(ctx);
    gcmSetWaitFlip(ctx);
    lastFlip = sys::timeSec();
    waitSec = (float)(lastFlip - t0);
    firstFlip = false;
    curFb ^= 1;
    frameNo++;
    if (fpRingFull) { static int told = 0; if (told++ < 4) sys::log("rsx: program ring full (%u draws skipped)\n", fpRingFull); fpRingFull = 0; }
}
bool frameOpen() { return inFrame; }

void clearDepth() {
    if (insetOn) { clearRect(vpX, vpY, vpW, vpH, 0, false); return; }
    rsxSetDepthWriteEnable(ctx, GCM_TRUE);
    rsxClearSurface(ctx, GCM_CLEAR_Z | GCM_CLEAR_S);
    rsxSetDepthWriteEnable(ctx, depthWriteOn ? GCM_TRUE : GCM_FALSE);
}
bool beginInset(float x, float y, float w, float h, u32 c) {
    { float x1 = x + w, y1 = y + h; safeRect(x, y, x1, y1); w = x1 - x; h = y1 - y; }   // (the safe area)
    float kx = (float)dispW / SCREEN_W, ky = (float)dispH / SCREEN_H;
    vpX = floorf(x * kx); vpY = floorf(y * ky); vpW = floorf(w * kx); vpH = floorf(h * ky);
    insetOn = true;
    rsxSetScissor(ctx, (u16)vpX, (u16)vpY, (u16)vpW, (u16)vpH);
    clearRect(vpX, vpY, vpW, vpH, c | 0xFF000000u, true);
    setViewport(vpX, vpY, vpW, vpH);
    in2D = false;
    rsxSetDepthTestEnable(ctx, depthWanted ? GCM_TRUE : GCM_FALSE);
    return true;
}
void endInset() {
    insetOn = false;
    vpX = 0; vpY = 0; vpW = (float)dispW; vpH = (float)dispH;
    fullScissor();
    if (!in2D) setViewport(vpX, vpY, vpW, vpH);
}
void setProjection(const M4& p) { projM = p; }
void setView(const M4& v) { viewM = v; }
void setFog(bool on, float n, float f, u32 c) {
    fogWanted = on;
    if (on) {
        fogEnd = f; fogInv = f > n ? 1.0f / (f - n) : 1e6f;
        fogCol[0] = (c & 255) / 255.0f; fogCol[1] = ((c >> 8) & 255) / 255.0f; fogCol[2] = ((c >> 16) & 255) / 255.0f; fogCol[3] = 1;
    }
}
void bindTexture(const Texture* t) {
    const Texture* want = (t && t->pixels && t->palette) ? t : nullptr;
    if (want == curTex && (want || curGpu == &whiteTex)) return;
    curTex = want; curGpu = &whiteTex;
    if (want) { tsNow.binds++; const GpuTex* g = upload(want, false); if (g) curGpu = g; else curTex = nullptr; }
}
TexStats texStats() { return tsLast; }
void setUploadBudget(long texelsPerFrame) { upBudget = texelsPerFrame > 0 ? texelsPerFrame : 0; }
void prepareTexture(const Texture* t) { if (t && t->pixels && t->palette) upload(t, true); }
void setBlend(bool on) { blendOn = on; rsxSetBlendEnable(ctx, on ? GCM_TRUE : GCM_FALSE); }
void setDepthTest(bool on) { depthWanted = on; if (!in2D) rsxSetDepthTestEnable(ctx, on ? GCM_TRUE : GCM_FALSE); }
void setDepthWrite(bool on) { depthWriteOn = on; rsxSetDepthWriteEnable(ctx, on ? GCM_TRUE : GCM_FALSE); }

static bool drawLitModel(const ModelVertex* v, int count, const M4& model);
void drawModel(const ModelVertex* v, int count, const M4& model) {
    if (count <= 0 || !inFrame) return;
    enter3D();
    if (drawLitModel(v, count, model)) return;
    u32 off, loc;
    if (!vertexSource(v, count, true, off, loc)) return;
    drawFrom(off, loc, count, GCM_TYPE_TRIANGLES, model, false);
}
void drawWorld(const WorldVertex* v, int count, Prim prim, const M4& model) {
    if (count <= 0 || !inFrame) return;
    static const u32 P[4] = {GCM_TYPE_TRIANGLES, GCM_TYPE_TRIANGLE_STRIP, GCM_TYPE_LINES, GCM_TYPE_LINE_STRIP};
    enter3D();
    u32 off, loc;
    if (!vertexSource(v, count, false, off, loc)) return;
    drawFrom(off, loc, count, P[prim], model, false);
}
void set2DTransform(float ox, float oy, float s) { t2x = ox; t2y = oy; t2s = s; }
int resolutionCount() { return 4; }
const char* resolutionName(int i) { return i >= 0 && i < 4 ? RES[i].name : ""; }
int resolutionWanted() { return resWanted; }
int resolutionNow() { return resNow; }
void setResolution(int i) {
    if (i < 0 || i > 3) return;
    resWanted = i;
    FILE* f = fopen("video.cfg", "wb");
    if (f) { fprintf(f, "%d\n", i); fclose(f); }
}
void drawSprites2D(const Sprite2D* s, int n) {
    if (n <= 0 || !inFrame) return;
    enter2D();
    WorldVertex* w = (WorldVertex*)frameAlloc(n * 6 * (int)sizeof(WorldVertex));
    if (!w) return;
    const float tx = t2x, ty = t2y, ts = t2s;
    for (int i = 0; i < n; i++) {
        const Sprite2D& r = s[i];
        float x0 = tx + r.x * ts, y0 = ty + r.y * ts, x1 = x0 + r.w * ts, y1 = y0 + r.h * ts;
        safeRect(x0, y0, x1, y1);
        WorldVertex a{r.u0, r.v0, r.color, x0, y0, 0}, b{r.u1, r.v0, r.color, x1, y0, 0};
        WorldVertex c{r.u1, r.v1, r.color, x1, y1, 0}, d{r.u0, r.v1, r.color, x0, y1, 0};
        WorldVertex* q = w + i * 6;
        q[0] = a; q[1] = b; q[2] = c; q[3] = a; q[4] = c; q[5] = d;
    }
    u32 off; rsxAddressToOffset(w, &off);
    drawFrom(off, GCM_LOCATION_CELL, n * 6, GCM_TYPE_TRIANGLES, M4::identity(), false);
}
void drawRect2D(float x, float y, float w, float h, float u0, float v0, float u1, float v1, u32 color) {
    Sprite2D s{x, y, w, h, u0, v0, u1, v1, color};
    drawSprites2D(&s, 1);
}
void drawFill2D(float x, float y, float w, float h, u32 color) {
    const Texture* t = curTex;
    bindTexture(nullptr);
    drawRect2D(x, y, w, h, 0, 0, 0, 0, color);
    bindTexture(t);
}
void* frameAlloc(int bytes) {
    bytes = (bytes + 127) & ~127;                 // (vertex arrays start on 128 bytes)
    if (!hostMem || arenaUsed + bytes > (int)ARENA_HALF) return nullptr;
    void* p = curArena() + arenaUsed; arenaUsed += bytes; return p;
}
void frameTrim(void* p, int keepBytes) {
    u8* b = (u8*)p;
    u8* a = curArena();
    if (!b || b < a || b > a + arenaUsed) return;
    int end = (int)(b - a) + ((keepBytes + 127) & ~127);
    if (end < arenaUsed) arenaUsed = end;
}
void flushCache(const void* p, int bytes) { if (p && bytes > 0 && !inArena(p)) { forget(p, bytes); forgetVbos(p, bytes); } }
bool gpuClips() { return true; }
bool highDetail() { return true; }
bool moveToFastMemory(Texture&) { return false; }     // textures already live in video memory once bound
int fastMark() { return 0; }
int vramUsedKB() { return vramKB; }
void fastRelease(int) {}

// ---- photo mode: the picture the frame that just ended drew, read straight from video memory
void photoSize(int& w, int& h) { w = (int)dispW; h = (int)dispH; }
int readFrame(unsigned char* rgb, int w, int h, unsigned char, unsigned char, unsigned char) {
    if (!rgb || w < 1 || h < 1 || frameNo < 1) return 0;
    while (!frameDone(frameNo - 1)) usleep(100);
    const u8* src = (const u8*)colorBuf[curFb ^ 1];               // (endFrame has moved on to the other one)
    std::vector<u8> row((size_t)colorPitch);
    for (int y = 0; y < h; y++) {
        int sy = (int)((long)y * dispH / h);
        memcpy(row.data(), src + (size_t)sy * colorPitch, colorPitch);   // (one read of video memory a row)
        for (int x = 0; x < w; x++) {
            int sx = (int)((long)x * dispW / w);
            const u8* p = &row[(size_t)sx * 4];                       // X8R8G8B8: bytes X R G B
            unsigned char* o = rgb + ((size_t)y * w + x) * 3;
            o[0] = p[1]; o[1] = p[2]; o[2] = p[3];
        }
    }
    return w * h;
}
bool makeFolder(const char* name) {
    std::string p = saveDir() + "/" + name;
    if (mkdir(p.c_str(), 0755) == 0) return true;
    struct stat st;
    return stat(p.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
}

// ---- the lighting (the Vita's numbers; see platform_vita.cpp setLighting)
void setLighting(const Lighting& l) {
    float n = sqrtf(l.sun.x * l.sun.x + l.sun.y * l.sun.y + l.sun.z * l.sun.z);
    if (n < 1e-6f) n = 1;
    litSun[0] = l.sun.x / n; litSun[1] = l.sun.y / n; litSun[2] = l.sun.z / n;
    for (int i = 0; i < 3; i++) { litSunCol[i] = l.sunCol[i]; litSky[i] = l.sky[i]; litGround[i] = l.ground[i]; litZenith[i] = l.zenith[i]; }
    float keep = realLight() ? (l.ambientKeep > 0.01f ? l.ambientKeep : 0.01f) : 1.0f;
    for (int i = 0; i < 3; i++) {
        float raw = (l.worldA[i] + l.worldB[i]) / keep;
        float t = 0.45f + 0.55f * raw;
        t = t < 0.45f ? 0.45f : (t > 1.15f ? 1.15f : t);
        litTint[i] = t * keep;
        float rawA = l.worldA[i] / keep;            // (in the shadow: the sky's part only)
        float ta = 0.45f + 0.55f * rawA;
        ta = ta < 0.45f ? 0.45f : (ta > 1.15f ? 1.15f : ta);
        shadeTint[i] = ta * keep;
    }
    lightShadows = l.shadows;
    litModelsOn = l.litModels;
    lampsN = l.lamps < 2 ? l.lamps : 2;
    for (int i = 0; i < 2; i++)
        for (int j = 0; j < 3; j++) {
            lampW[i][0][j] = i < lampsN ? l.lampPos[i][j] : 0;
            lampW[i][1][j] = i < lampsN ? l.lampDir[i][j] : (j == 0 ? 1.0f : 0.0f);
        }
    for (int i = 0; i < 2; i++) { lampW[i][0][3] = 0; lampW[i][1][3] = i < lampsN ? l.lampK[i] : 0; }
}
void setLit(bool on) { litOn = on; }
bool realLight() { return lampsReady && lampsWanted; }
void setRealLight(bool want) { lampsWanted = want; }
void setEye(const V3& e) { sceneEye = e; }
void setSurface(int kind) { surfKind = kind; }
// ---- the glass and the side mirrors (the PC's)
bool pcGlass() { return glassProgs; }
void setGlass(bool on) { glassOn = on; }
// a surface to draw into: colour (X8R8G8B8, or none) and depth (Z24S8), w x h
static void setSurfaceTo(u32 colOff, u32 colPitch, bool colour, u32 dOff, u32 dPitch, u32 w, u32 h) {
    gcmSurface sf;
    memset(&sf, 0, sizeof sf);
    sf.colorFormat = GCM_SURFACE_X8R8G8B8;
    sf.colorTarget = colour ? GCM_SURFACE_TARGET_0 : GCM_SURFACE_TARGET_NONE;
    sf.colorLocation[0] = GCM_LOCATION_RSX; sf.colorOffset[0] = colour ? colOff : 0; sf.colorPitch[0] = colour ? colPitch : 64;
    for (int k = 1; k < 4; k++) { sf.colorLocation[k] = GCM_LOCATION_RSX; sf.colorOffset[k] = 0; sf.colorPitch[k] = 64; }
    sf.depthFormat = GCM_SURFACE_ZETA_Z24S8;
    sf.depthLocation = GCM_LOCATION_RSX; sf.depthOffset = dOff; sf.depthPitch = dPitch;
    sf.type = GCM_SURFACE_TYPE_LINEAR;
    sf.antiAlias = GCM_SURFACE_CENTER_1;
    sf.width = (u16)w; sf.height = (u16)h; sf.x = 0; sf.y = 0;
    rsxSetSurface(ctx, &sf);
    surfW = w; surfH = h;
}
// back to the screen after a mirror or the shadow map (the inset's scissor if one is open)
static void backToScreen() {
    setRenderTarget(curFb);
    surfW = dispW; surfH = dispH;
    if (insetOn) rsxSetScissor(ctx, (u16)vpX, (u16)vpY, (u16)vpW, (u16)vpH); else fullScissor();
    if (in2D) setViewport(0, 0, (float)dispW, (float)dispH); else setViewport(vpX, vpY, vpW, vpH);
    rsxInvalidateTextureCache(ctx, GCM_INVALIDATE_TEXTURE);   // (what was just drawn is read as a texture next)
}
static bool makeMirrorRT(MirrorRT& m, int w, int h) {
    if (m.col && m.w == w && m.h == h) return true;
    if (m.col) { freeLater(m.col, (int)(m.pitch * m.h / 1024)); m.col = nullptr; }
    u32 pitch = ((u32)w * 4 + 63) & ~63u;
    m.col = vramAlloc(pitch * (u32)h, 128, "mirror");
    if (!m.col) return false;
    m.pitch = pitch; m.w = w; m.h = h;
    rsxAddressToOffset(m.col, &m.off);
    if (!mirrorDepth || mirrorDepthW < w || mirrorDepthH < h) {
        if (mirrorDepth) freeLater(mirrorDepth, (int)(mirrorDepthPitch * mirrorDepthH / 1024));
        mirrorDepthW = w > mirrorDepthW ? w : mirrorDepthW; mirrorDepthH = h > mirrorDepthH ? h : mirrorDepthH;
        mirrorDepthPitch = ((u32)mirrorDepthW * 4 + 63) & ~63u;
        mirrorDepth = vramAlloc(mirrorDepthPitch * (u32)mirrorDepthH, 128, "mirror depth");
        if (!mirrorDepth) return false;
        rsxAddressToOffset(mirrorDepth, &mirrorDepthOff);
    }
    return true;
}
bool beginMirrorView(int i, int w, int h, u32 c) {
    if (i < 0 || i > 1 || !glassProgs || mirrorPass || shadowPass || !inFrame || w < 8 || h < 8 || w > 1024 || h > 1024) return false;
    if (!makeMirrorRT(mirrorRT[i], w, h)) return false;
    enter3D();
    mSaved[0] = vpX; mSaved[1] = vpY; mSaved[2] = vpW; mSaved[3] = vpH;
    const MirrorRT& m = mirrorRT[i];
    setSurfaceTo(m.off, m.pitch, true, mirrorDepthOff, mirrorDepthPitch, (u32)w, (u32)h);
    vpX = 0; vpY = 0; vpW = (float)w; vpH = (float)h;
    rsxSetScissor(ctx, 0, 0, (u16)w, (u16)h);
    setViewport(0, 0, (float)w, (float)h);
    rsxSetClearColor(ctx, 0xFF000000u | ((c & 255) << 16) | (c & 0xFF00) | ((c >> 16) & 255));
    rsxSetDepthWriteEnable(ctx, GCM_TRUE);
    rsxClearSurface(ctx, GCM_CLEAR_R | GCM_CLEAR_G | GCM_CLEAR_B | GCM_CLEAR_A | GCM_CLEAR_S | GCM_CLEAR_Z);
    rsxSetDepthWriteEnable(ctx, depthWriteOn ? GCM_TRUE : GCM_FALSE);
    mirrorPass = true;
    return true;
}
void endMirrorView() {
    if (!mirrorPass) return;
    mirrorPass = false;
    vpX = mSaved[0]; vpY = mSaved[1]; vpW = mSaved[2]; vpH = mSaved[3];
    backToScreen();
}
// the mirror's glass: its picture on a quad facing back (-x in place's space); q = x, y, z, half width,
// half height. (the picture's row 0 is its top: v 0 at the top of the glass)
void drawMirrorGlass(int i, const M4& place, const float* q) {
    if (i < 0 || i > 1 || !mirrorRT[i].col || mirrorPass || shadowPass || !inFrame) return;
    const MirrorRT& m = mirrorRT[i];
    GpuTex g;
    g.levels = 1;
    g.t.format = GCM_TEXTURE_FORMAT_A8R8G8B8 | GCM_TEXTURE_FORMAT_LIN;
    g.t.mipmap = 1; g.t.dimension = GCM_TEXTURE_DIMS_2D; g.t.cubemap = GCM_FALSE;
    g.t.remap = (REMAP & ~(3u << GCM_TEXTURE_REMAP_TYPE_A_SHIFT)) | (GCM_TEXTURE_REMAP_TYPE_ONE << GCM_TEXTURE_REMAP_TYPE_A_SHIFT);   // (X8: alpha 1)
    g.t.width = (u16)m.w; g.t.height = (u16)m.h; g.t.depth = 1;
    g.t.location = GCM_LOCATION_RSX; g.t.pitch = m.pitch; g.t.offset = m.off;
    enter3D();
    float x = q[0], y = q[1], z = q[2], hw = q[3], hh = q[4];
    WorldVertex* v = (WorldVertex*)frameAlloc(6 * (int)sizeof(WorldVertex));
    if (!v) return;
    WorldVertex a{0, 1, 0xFFFFFFFFu, x, y + hw, z - hh}, b{1, 1, 0xFFFFFFFFu, x, y - hw, z - hh};
    WorldVertex c{1, 0, 0xFFFFFFFFu, x, y - hw, z + hh}, d{0, 0, 0xFFFFFFFFu, x, y + hw, z + hh};
    v[0] = a; v[1] = b; v[2] = c; v[3] = a; v[4] = c; v[5] = d;
    u32 off; rsxAddressToOffset(v, &off);
    drawFrom(off, GCM_LOCATION_CELL, 6, GCM_TYPE_TRIANGLES, place, true, &g);
}
// ---- the sun's shadows
bool beginShadow(const V3& sun, const V3& centreRel, float radius) {
    if (!shadowProgs || !shadowBuf || !lightShadows || shadowPass || mirrorPass || !inFrame) return false;
    enter3D();
    // the sun's view: a rotation only, then a box round the centre (snapped to whole texels so the shadow
    // edges don't crawl as the camera moves) -- the PC's numbers
    V3 sd = norm(sun);
    M4 L = M4::lookDir(V3(0, 0, 0), sd * -1.0f, fabsf(sd.z) > 0.95f ? V3(1, 0, 0) : V3(0, 0, 1));
    V3 c = L.point(sceneEye + centreRel);
    float texel = 2 * radius / SHADOW_N;
    c.x = floorf(c.x / texel) * texel; c.y = floorf(c.y / texel) * texel;
    const float DEPTH = 350;
    float l = c.x - radius, r = c.x + radius, b = c.y - radius, t = c.y + radius, n = -(c.z + DEPTH), f = -(c.z - DEPTH);
    M4 P = M4::identity();
    P.m[0] = 2 / (r - l); P.m[5] = 2 / (t - b); P.m[10] = -2 / (f - n);
    P.m[12] = -(r + l) / (r - l); P.m[13] = -(t + b) / (t - b); P.m[14] = -(f + n) / (f - n);
    shadowLW = P * L;
    savedView = viewM; savedProj = projM;
    viewM = L * M4::translate(sceneEye);
    projM = P;
    setSurfaceTo(0, 0, false, shadowOff, SHADOW_N * 4, SHADOW_N, SHADOW_N);
    rsxSetScissor(ctx, 0, 0, (u16)SHADOW_N, (u16)SHADOW_N);
    setViewport(0, 0, (float)SHADOW_N, (float)SHADOW_N);
    rsxSetColorMask(ctx, 0);
    rsxSetDepthTestEnable(ctx, GCM_TRUE);
    rsxSetDepthWriteEnable(ctx, GCM_TRUE);
    rsxClearSurface(ctx, GCM_CLEAR_Z | GCM_CLEAR_S);
    rsxSetPolygonOffsetFillEnable(ctx, GCM_TRUE);
    rsxSetPolygonOffset(ctx, 1.6f, 3.0f);
    shadowPass = true;
    return true;
}
void endShadow() {
    if (!shadowPass) return;
    shadowPass = false;
    rsxSetPolygonOffsetFillEnable(ctx, GCM_FALSE);
    rsxSetColorMask(ctx, GCM_COLOR_MASK_R | GCM_COLOR_MASK_G | GCM_COLOR_MASK_B | GCM_COLOR_MASK_A);
    viewM = savedView; projM = savedProj;
    backToScreen();
    rsxSetDepthTestEnable(ctx, depthWanted && !in2D ? GCM_TRUE : GCM_FALSE);
    rsxSetDepthWriteEnable(ctx, depthWriteOn ? GCM_TRUE : GCM_FALSE);
    shadowValid = true; shadowFrame = frameNo;
}
void setMaterial(float spec, float gloss) { litMat[0] = spec; litMat[1] = gloss; }
void attachNormals(const ModelVertex* v, const int8_t* n, int count) { if (v && n && count > 0) normRanges[(uintptr_t)v] = NormRange{v, count, n}; }

// ---- the Blender cars (CarMesh): meshes and compressed full-colour textures in video memory
struct GMesh { void* verts = nullptr; void* idx = nullptr; u32 vOff = 0, iOff = 0; int vc = 0, ic = 0, kb = 0; };
static std::vector<GMesh> gMeshes;
static std::vector<GpuTex*> gTexRGBA;              // (pointers: stable addresses)
bool meshesSupported() { return ctx != nullptr; }
int createMesh(const MeshVertex* v, int vc, const uint32_t* idx, int ic) {
    if (!ctx || !v || !idx || vc <= 0 || ic <= 0) return 0;
    GMesh m; m.vc = vc; m.ic = ic;
    u32 vb = (u32)vc * sizeof(PsMeshVertex), ib = (u32)ic * 4;
    m.verts = vramAlloc(vb, 128, "car mesh");
    m.idx = m.verts ? vramAlloc(ib, 128, "car mesh indices") : nullptr;
    if (!m.verts || !m.idx) { if (m.verts) { rsxFree(m.verts); vramKB -= (int)(vb / 1024); } return 0; }
    m.kb = (int)((vb + ib) / 1024);
    std::vector<PsMeshVertex> tmp((size_t)vc);
    for (int i = 0; i < vc; i++) {
        const MeshVertex& s = v[i];
        PsMeshVertex& o = tmp[i];
        o.x = s.x; o.y = s.y; o.z = s.z;
        o.nx = s.nx / 127.0f; o.ny = s.ny / 127.0f; o.nz = s.nz / 127.0f;
        o.r = s.color & 255; o.g = (s.color >> 8) & 255; o.b = (s.color >> 16) & 255; o.a = s.color >> 24;
        o.u = s.u; o.v = s.v;
    }
    memcpy(m.verts, tmp.data(), vb);
    memcpy(m.idx, idx, ib);
    rsxAddressToOffset(m.verts, &m.vOff); rsxAddressToOffset(m.idx, &m.iOff);
    for (size_t i = 0; i < gMeshes.size(); i++) if (!gMeshes[i].verts) { gMeshes[i] = m; return (int)i + 1; }
    gMeshes.push_back(m);
    return (int)gMeshes.size();
}
void freeMesh(int mesh) {
    if (mesh <= 0 || mesh > (int)gMeshes.size()) return;
    GMesh& m = gMeshes[mesh - 1];
    freeLater(m.verts, (int)((u32)m.vc * sizeof(PsMeshVertex) / 1024)); freeLater(m.idx, (int)((u32)m.ic * 4 / 1024));
    m = GMesh();
}
// (the pictures come at 2048 px for our car, 512 for the others: data.cpp; never past 2048 here)
const int RGBA_MAX = 2048;
int createTextureRGBA(const u8* rgba, int w, int h) {
    if (!ctx || !rgba || w <= 0 || h <= 0) return 0;
    std::vector<u8> px(rgba, rgba + (size_t)w * h * 4);
    while (w > RGBA_MAX || h > RGBA_MAX) halveRGBA(px, w, h);
    bool opaque = true;
    for (size_t i = 3; i < px.size() && opaque; i += 4) opaque = px[i] == 255;
    GpuTex* t = new GpuTex();
    if (!buildTexture(px, w, h, opaque, true, *t, "car texture")) { delete t; return 0; }
    for (size_t i = 0; i < gTexRGBA.size(); i++) if (!gTexRGBA[i]) { gTexRGBA[i] = t; return (int)i + 1; }
    gTexRGBA.push_back(t);
    return (int)gTexRGBA.size();
}
void freeTextureRGBA(int tex) {
    if (tex <= 0 || tex > (int)gTexRGBA.size() || !gTexRGBA[tex - 1]) return;
    dropTexture(*gTexRGBA[tex - 1]);
    delete gTexRGBA[tex - 1];
    gTexRGBA[tex - 1] = nullptr;
}
int textureKB(int tex) { return tex > 0 && tex <= (int)gTexRGBA.size() && gTexRGBA[tex - 1] ? gTexRGBA[tex - 1]->kb : 0; }
// already compressed (the car pictures' worker thread, or the disk cache): copied straight to video memory
static int addTextureRGBA(GpuTex* t) {
    for (size_t i = 0; i < gTexRGBA.size(); i++) if (!gTexRGBA[i]) { gTexRGBA[i] = t; return (int)i + 1; }
    gTexRGBA.push_back(t);
    return (int)gTexRGBA.size();
}
int createTextureDXT(const u8* blocks, int w, int h, int levels, bool alpha) {
    if (!ctx || !blocks || w < 16 || h < 16 || (w & (w - 1)) || (h & (h - 1)) || w > 4096 || h > 4096 || levels < 1 || levels > 13) return 0;
    size_t bytes = 0;
    for (int l = 0, lw = w, lh = h; l < levels; l++, lw = lw > 1 ? lw / 2 : 1, lh = lh > 1 ? lh / 2 : 1) bytes += dxt::levelBytes(lw, lh, alpha);
    GpuTex* g = new GpuTex();
    g->mem = vramAlloc((u32)bytes, 128, "car texture");
    if (!g->mem) { delete g; return 0; }
    memcpy(g->mem, blocks, bytes);
    g->kb = (int)(bytes / 1024); g->levels = levels; g->opaque = !alpha; g->bytes = (u32)bytes; g->dxt = true;
    u32 off = 0; rsxAddressToOffset(g->mem, &off);
    g->t.format = (alpha ? GCM_TEXTURE_FORMAT_DXT45 : GCM_TEXTURE_FORMAT_DXT1) | GCM_TEXTURE_FORMAT_SWZ;
    g->t.mipmap = (u8)levels; g->t.dimension = GCM_TEXTURE_DIMS_2D; g->t.cubemap = GCM_FALSE; g->t.remap = REMAP;
    g->t.width = (u16)w; g->t.height = (u16)h; g->t.depth = 1;
    g->t.location = GCM_LOCATION_RSX; g->t.pitch = 0; g->t.offset = off;
    rsxInvalidateTextureCache(ctx, GCM_INVALIDATE_TEXTURE);
    return addTextureRGBA(g);
}
// The car pictures, compressed, kept on the hard disk (USRDIR/save/texcache/<key>.pxc): made once, then
// read straight back -- no PNG decoding or compressing on later visits (the PC does the same).
// 'PXC1', version, alpha, width, height, levels, bytes; then the blocks
static std::string texCachePath(uint64_t key) {
    char n[48]; snprintf(n, sizeof n, "/texcache/%016llx.pxc", (unsigned long long)key);
    return saveDir() + n;
}
int loadCachedTexture(uint64_t key) {
    FILE* f = fopen(texCachePath(key).c_str(), "rb");
    if (!f) return 0;
    uint32_t h[7] = {};
    int id = 0;
    if (fread(h, 4, 7, f) == 7 && !memcmp(h, "PXC1", 4) && h[1] == 1 && h[6] > 0 && h[6] < (64u << 20)) {
        std::vector<u8> b(h[6]);
        if (fread(b.data(), 1, h[6], f) == h[6]) id = createTextureDXT(b.data(), (int)h[3], (int)h[4], (int)h[5], h[2] != 0);
    }
    fclose(f);
    return id;
}
void saveCachedTexture(int tex, uint64_t key) {
    if (tex <= 0 || tex > (int)gTexRGBA.size() || !gTexRGBA[tex - 1] || !gTexRGBA[tex - 1]->dxt) return;
    const GpuTex& g = *gTexRGBA[tex - 1];
    std::string path = texCachePath(key), tmp = path + ".tmp";
    FILE* f = fopen(tmp.c_str(), "wb");
    if (!f) return;
    uint32_t h[7] = {0, 1, g.opaque ? 0u : 1u, g.t.width, g.t.height, (uint32_t)g.levels, g.bytes};
    memcpy(h, "PXC1", 4);
    std::vector<u8> b(g.bytes);
    memcpy(b.data(), g.mem, g.bytes);              // (one read of video memory)
    bool ok = fwrite(h, 4, 7, f) == 7 && fwrite(b.data(), 1, g.bytes, f) == g.bytes;
    fclose(f);
    if (ok) rename(tmp.c_str(), path.c_str()); else remove(tmp.c_str());
}
// the lit programs (the Blender cars, the PC set's models with normals): the matrices, the program for
// what is being drawn (the shadow map, glass, the headlights, the sun's shadows, plain) and its values,
// the vertex arrays (PsMeshVertex at `off` in `loc`)
static bool litSetup(const M4& model, const GpuTex* gt, u32 off, u32 loc) {
    useVp(vMesh);
    float mvp[16], mv[16], mdl[16];
    M4 mvM = viewM * model;
    rows(projM * mvM, mvp); rows(mvM, mv); rows(model, mdl);
    float prm[4] = {0, 0, fogWanted ? fogEnd : 1e20f, fogWanted ? fogInv : 1.0f};
    rsxSetVertexProgramParameter(ctx, vMesh.vp, vMesh.mvp, mvp);
    rsxSetVertexProgramParameter(ctx, vMesh.vp, vMesh.mv, mv);
    rsxSetVertexProgramParameter(ctx, vMesh.vp, vMesh.model, mdl);
    rsxSetVertexProgramParameter(ctx, vMesh.vp, vMesh.prm, prm);
    const bool sh = shadowsOn() && !blendOn;
    if (sh) { float shm[16]; rows(shadowMatrix(model, 0.0002f), shm); rsxSetVertexProgramParameter(ctx, vMesh.vp, vMesh.shm, shm); }
    float v[15][4];
    memcpy(v[0], fogCol, 16); memcpy(v[1], litSun, 16); memcpy(v[2], litSunCol, 16); memcpy(v[3], litSky, 16);
    memcpy(v[4], litGround, 16); memcpy(v[5], litZenith, 16); memcpy(v[6], litMat, 16);
    const GpuTex* tx = gt ? gt : &whiteTex;
    bool ok;
    if (shadowPass) {                 // (into the shadow map: only the depth)
        float none[1][4] = {{0, 0, 0, 0}};
        ok = useFp(fShadow, none, tx);
    } else if (glassOn && blendOn && glassProgs) ok = useFp(fMeshGlass, v, tx);
    else if (lampsOn() && !blendOn) {      // the headlights (not on the glass): the camera-centred world, z up
        const float up[3] = {0, 0, 1};
        float L[2][4][4];
        for (int i = 0; i < 2; i++) lampFrame(lampW[i][0], lampW[i][1], i < lampsN ? lampW[i][1][3] : 0, up, L[i]);
        memcpy(v[7], L[0], 64); memcpy(v[11], L[1], 64);
        ok = useFp(fMeshLamp, v, tx);
    } else {
        v[7][0] = 1.0f / SHADOW_N; v[7][1] = v[7][2] = v[7][3] = 0;     // (mesh_sh: one texel, its five taps)
        ok = useFp(sh ? fMeshSh : fMesh, v, tx);
    }
    if (!ok) return false;
    const u32 S = sizeof(PsMeshVertex);
    rsxBindVertexArrayAttrib(ctx, GCM_VERTEX_ATTRIB_POS, 0, off + offsetof(PsMeshVertex, x), S, 3, GCM_VERTEX_DATA_TYPE_F32, loc);
    rsxBindVertexArrayAttrib(ctx, GCM_VERTEX_ATTRIB_NORMAL, 0, off + offsetof(PsMeshVertex, nx), S, 3, GCM_VERTEX_DATA_TYPE_F32, loc);
    rsxBindVertexArrayAttrib(ctx, GCM_VERTEX_ATTRIB_COLOR0, 0, off + offsetof(PsMeshVertex, r), S, 4, GCM_VERTEX_DATA_TYPE_U8, loc);
    rsxBindVertexArrayAttrib(ctx, GCM_VERTEX_ATTRIB_TEX0, 0, off + offsetof(PsMeshVertex, u), S, 2, GCM_VERTEX_DATA_TYPE_F32, loc);
    return true;
}
void drawMesh(int mesh, int tex, int first, int count, const M4& model) {
    if (!inFrame || mesh <= 0 || mesh > (int)gMeshes.size() || count <= 0) return;
    const GMesh& m = gMeshes[mesh - 1];
    if (!m.verts || first < 0 || first + count > m.ic) return;
    enter3D();
    const GpuTex* gt = tex > 0 && tex <= (int)gTexRGBA.size() ? gTexRGBA[tex - 1] : nullptr;
    if (!litSetup(model, gt, m.vOff, GCM_LOCATION_RSX)) return;
    rsxDrawIndexArray(ctx, GCM_TYPE_TRIANGLES, m.iOff + (u32)first * 4, (u32)count, GCM_INDEX_TYPE_32B, GCM_LOCATION_RSX);
}
// a PC-set model with its normals, lit (the PC: the lit program when the model has normals, and either
// not blended or the see-through glass). Static models only (frame memory has no normals attached)
static bool drawLitModel(const ModelVertex* v, int count, const M4& model) {
    if (!litOn || !litModelsOn || in2D || shadowPass || (blendOn && !glassOn) || inArena(v)) return false;
    const int8_t* n = normalsFor(v, count);
    if (!n) return false;
    u32 off;
    if (!litVboFor(v, count, n, off)) return false;
    if (!litSetup(model, curGpu, off, GCM_LOCATION_RSX)) return true;
    rsxDrawVertexArray(ctx, GCM_TYPE_TRIANGLES, 0, (u32)count);
    return true;
}
}

// ---------------------------------------------------------------- input
namespace sys { static bool runningFlag = true; }
extern "C" {
static void onSysutil(u64 status, u64, void*) { if (status == SYSUTIL_EXIT_GAME) sys::runningFlag = false; }
}
namespace input {
static int rumblePort = -1;      // (the pad poll found last)
bool hasTouch() { return false; }
// vibration: the DualShock 3 / Sixaxis -- the small motor only on or off (on past a third), the big one
// 0..255. Sent only when it changes. (Remote Play: the Vita has no motor; the PS3 keeps it to itself)
void rumble(float light, float heavy) {
    static int lastS = -1, lastL = -1, lastPort = -2;
    int s = light > 0.33f ? 1 : 0, l = (int)(fminf(fmaxf(heavy, 0), 1) * 255);
    if (rumblePort < 0 || (s == lastS && l == lastL && rumblePort == lastPort)) return;
    lastS = s; lastL = l; lastPort = rumblePort;
    padActParam a;
    memset(&a, 0, sizeof a);
    a.small_motor = (u8)s; a.large_motor = (u8)l;
    ioPadSetActDirect((u32)rumblePort, &a);
}
void poll(Pad& p) {
    sysUtilCheckCallback();
    static padData last;
    static bool haveLast = false;
    static int pressPort = -1;
    padInfo info;
    ioPadGetInfo(&info);
    int port = -1;
    for (int i = 0; i < 7; i++) if (info.status[i]) { port = i; break; }
    if (port >= 0) {
        // the pressure-sensitive buttons (a DualShock 3 / Sixaxis): L2 and R2 work as analogue brake and throttle
        if (port != pressPort) { ioPadSetPressMode(port, 1); pressPort = port; }
        padData d;
        if (ioPadGetData(port, &d) == 0 && d.len > 0) { last = d; haveLast = true; }
    } else { haveLast = false; pressPort = -1; }
    rumblePort = port;
    p = Pad{};
    if (!haveLast) return;
    const padData& d = last;
    p.stickX = ((int)d.ANA_L_H - 128) / 127.0f; p.stickY = ((int)d.ANA_L_V - 128) / 127.0f;
    if (fabsf(p.stickX) < 0.12f) p.stickX = 0;
    if (fabsf(p.stickY) < 0.12f) p.stickY = 0;
    p.rstickX = ((int)d.ANA_R_H - 128) / 127.0f; p.rstickY = ((int)d.ANA_R_V - 128) / 127.0f;
    if (fabsf(p.rstickX) < 0.10f) p.rstickX = 0;
    if (fabsf(p.rstickY) < 0.10f) p.rstickY = 0;
    p.up = d.BTN_UP; p.down = d.BTN_DOWN; p.left = d.BTN_LEFT; p.right = d.BTN_RIGHT;
    p.cross = d.BTN_CROSS; p.circle = d.BTN_CIRCLE; p.square = d.BTN_SQUARE; p.triangle = d.BTN_TRIANGLE;
    p.l = d.BTN_L1; p.r = d.BTN_R1;
    p.start = d.BTN_START; p.select = d.BTN_SELECT;
    // L2 / R2: the pressure when the pad sends it (0..255), else the button as fully pressed or not
    // (a controller without pressure, or Remote Play's L2 / R2 from the Vita)
    int pl = d.len >= 20 ? (int)d.PRE_L2 : 0, pr = d.len >= 20 ? (int)d.PRE_R2 : 0;      // (words 18, 19)
    p.trigL = d.BTN_L2 ? (pl > 8 ? pl / 255.0f : 1.0f) : 0.0f;
    p.trigR = d.BTN_R2 ? (pr > 8 ? pr / 255.0f : 1.0f) : 0.0f;
    if (p.trigL > 1) p.trigL = 1;
    if (p.trigR > 1) p.trigR = 1;
}
}

// ---------------------------------------------------------------- audio
// The game mixes 44100 Hz 16-bit stereo; the PS3 plays 48000 Hz floats in blocks of 256 frames.
// (a high-quality sample-rate converter between the two: rsKern)
namespace audio {
static MixFn mixFn = nullptr;
static volatile bool audioRun = false;
static sys_ppu_thread_t audioThread;
static u32 portNum = 0;
static audioPortConfig portCfg;

// 44100 -> 48000 Hz: a windowed-sinc filter (16 taps, Blackman window, 256 phases), not straight lines
// between samples -- the highs stay clear and nothing folds back as hiss. ~1.5 M multiply-adds a second
const int RS_TAPS = 16, RS_HALF = RS_TAPS / 2, RS_PH = 256;
static float rsKern[RS_PH + 1][RS_TAPS];
static void rsBuild() {
    const float fc = 0.94f;                 // (the cut-off: 94 % of 22050 Hz)
    for (int p = 0; p <= RS_PH; p++) {
        float f = p / (float)RS_PH, sum = 0;
        for (int k = 0; k < RS_TAPS; k++) {
            float x = (float)(k - (RS_HALF - 1)) - f;               // (taps at i - 7 .. i + 8 round i + f)
            float sinc = fabsf(x) < 1e-6f ? 1.0f : sinf((float)M_PI * x * fc) / ((float)M_PI * x * fc);
            float w = (x + RS_HALF) / RS_TAPS;                       // 0..1 across the window
            float win = 0.42f - 0.5f * cosf(2 * (float)M_PI * w) + 0.08f * cosf(4 * (float)M_PI * w);
            rsKern[p][k] = sinc * (win > 0 ? win : 0);
            sum += rsKern[p][k];
        }
        for (int k = 0; k < RS_TAPS; k++) rsKern[p][k] /= sum;      // (unity gain at every phase)
    }
}
static void audioMain(void*) {
    const int IN = 512;
    static int16_t mixed[IN * 2];
    static float src[(IN + RS_TAPS) * 2];   // the game's samples (float stereo), the last RS_TAPS kept
    int have = RS_TAPS;                     // frames in src (starts with silence)
    memset(src, 0, sizeof src);
    double pos = RS_HALF - 1;               // where the next output sample falls in src
    u32 block = 1;
    const double step = 44100.0 / 48000.0;
    rsBuild();
    while (audioRun) {
        u64 reading = *(volatile u64*)(u64)portCfg.readIndex;
        if (block == reading) { usleep(1000); continue; }
        float* out = (float*)(u64)portCfg.audioDataStart + block * 2 * AUDIO_BLOCK_SAMPLES;
        for (int i = 0; i < AUDIO_BLOCK_SAMPLES; i++) {
            while ((int)pos + RS_HALF >= have) {
                // keep the last RS_TAPS frames (all a tap can still reach), then mix the next stretch
                int drop = have - RS_TAPS;
                if (drop > 0) { memmove(src, src + drop * 2, RS_TAPS * 2 * sizeof(float)); have = RS_TAPS; pos -= drop; }
                MixFn f = mixFn;
                if (f) f(mixed, IN); else memset(mixed, 0, sizeof mixed);
                for (int k = 0; k < IN * 2; k++) src[have * 2 + k] = mixed[k] * (1.0f / 32768.0f);
                have += IN;
            }
            int a = (int)pos;
            const float* kk = rsKern[(int)((pos - a) * RS_PH + 0.5)];
            const float* s0 = src + (a - (RS_HALF - 1)) * 2;
            float l = 0, r = 0;
            for (int k = 0; k < RS_TAPS; k++) { l += s0[k * 2] * kk[k]; r += s0[k * 2 + 1] * kk[k]; }
            out[i * 2] = l; out[i * 2 + 1] = r;
            pos += step;
        }
        block = (block + 1) % (u32)portCfg.numBlocks;
    }
    sysThreadExit(0);
}

void start(MixFn fn) {
    mixFn = fn;
    if (audioRun) return;
    if (audioInit() != 0) { sys::log("audioInit failed\n"); return; }
    audioPortParam params;
    params.numChannels = AUDIO_PORT_2CH;
    params.numBlocks = AUDIO_BLOCK_8;
    params.attrib = 0;
    params.level = 1;
    if (audioPortOpen(&params, &portNum) != 0) { sys::log("audioPortOpen failed\n"); return; }
    audioGetPortConfig(portNum, &portCfg);
    audioPortStart(portNum);
    audioRun = true;
    sysThreadCreate(&audioThread, audioMain, nullptr, 900, 0x10000, THREAD_JOINABLE, (char*)"emr_audio");
}
void stop() {
    if (!audioRun) return;
    audioRun = false;
    u64 r; sysThreadJoin(audioThread, &r);
    audioPortStop(portNum);
    audioPortClose(portNum);
    audioQuit();
}
}

// ---------------------------------------------------------------- system
namespace sys {
// the worker thread (the car pictures): on the Cell's second hardware thread, a little below the game's
// priority; it runs until the program ends, resting 2 ms whenever it has nothing to do
static bool (*workerFn)() = nullptr;
static sys_ppu_thread_t workerThread;
static void workerMain(void*) { for (;;) if (!workerFn()) usleep(2000); }
bool startWorker(bool (*step)()) {
    if (!step || workerFn) return workerFn != nullptr;
    workerFn = step;
    if (sysThreadCreate(&workerThread, workerMain, nullptr, 1500, 0x40000, 0, (char*)"emr_textures") != 0) { workerFn = nullptr; return false; }
    return true;
}
long filesRead = 0, bytesRead = 0;
bool init() {
    // the RSX: mapped main memory for its commands and the per-frame vertices, two screens and a depth buffer
    hostMem = (u8*)memalign(1024 * 1024, HOST_SIZE);
    if (!hostMem || rsxInit(&ctx, CB_SIZE, HOST_SIZE, hostMem) != 0) return false;
    arena[0] = hostMem + CB_SIZE + (1 << 20); arena[1] = arena[0] + ARENA_HALF;
    if (!initVideo()) return false;
    gcmSetFlipMode(GCM_FLIP_VSYNC);
    colorPitch = dispW * 4; depthPitch = dispW * 4;
    for (int i = 0; i < FB_COUNT; i++) {
        colorBuf[i] = (u32*)vramAlloc(dispH * colorPitch, 64, "screen");
        if (!colorBuf[i]) return false;
        rsxAddressToOffset(colorBuf[i], &colorOff[i]);
        gcmSetDisplayBuffer((u8)i, colorOff[i], colorPitch, dispW, dispH);
    }
    depthBuf = (u32*)vramAlloc(dispH * depthPitch, 64, "depth");
    if (!depthBuf) return false;
    rsxAddressToOffset(depthBuf, &depthOff);
    *(volatile u32*)gcmGetLabelAddress(FENCE_LABEL) = 0;

    // the programs
    bool ok = loadVp(vWorld, world_vpo, "world") && loadVp(vMesh, mesh_vpo, "mesh") && vMesh.model;
    ok = ok && loadFp(fWorld, world_fpo, "world", {"fog", "grade", "tint"});
    ok = ok && loadFp(fMesh, mesh_fpo, "mesh", {"fog", "sun", "sunCol", "sky", "ground", "zenith", "mat"});
    lampsReady = loadFp(fWorldLamp, world_lamp_fpo, "world_lamp", {"fog", "grade", "tint", "lp0", "ld0", "ls0", "lu0", "lp1", "ld1", "ls1", "lu1", "up"}) &&
                 loadFp(fMeshLamp, mesh_lamp_fpo, "mesh_lamp", {"fog", "sun", "sunCol", "sky", "ground", "zenith", "mat",
                                                                "lp0", "ld0", "ls0", "lu0", "lp1", "ld1", "ls1", "lu1"});
    if (!ok) { log("rsx: the programs did not load\n"); return false; }
    // the sun's shadows and the PC's glass and mirrors (without them: the Vita's look)
    glassProgs = loadFp(fMeshGlass, mesh_glass_fpo, "mesh_glass", {"fog", "sun", "sunCol", "sky", "ground", "zenith", "mat"});
    shadowProgs = loadFp(fShadow, shadow_fpo, "shadow", {}) &&
                  loadFp(fWorldSh, world_sh_fpo, "world_sh", {"fog", "grade", "tint", "shade"}) &&
                  loadFp(fMeshSh, mesh_sh_fpo, "mesh_sh", {"fog", "sun", "sunCol", "sky", "ground", "zenith", "mat", "shTex"}) &&
                  fWorldSh.shadowUnit >= 0 && fMeshSh.shadowUnit >= 0 && vWorld.shm && vMesh.shm;
    fpRing = (u8*)vramAlloc(2 * FP_RING_HALF, 64, "program ring");
    if (!fpRing) return false;
    rsxAddressToOffset(fpRing, &fpRingOff);
    // the ground's detail: its programs and the noise picture they read
    groundProgs = vWorld.model && vWorld.eyeOff &&
        loadFp(fGnd, world_gnd_fpo, "world_gnd", {"fog", "grade", "tint", "surf"}) &&
        loadFp(fGndLamp, world_gnd_lamp_fpo, "world_gnd_lamp", {"fog", "grade", "tint", "surf", "up", "lp0", "ld0", "ls0", "lu0", "lp1", "ld1", "ls1", "lu1"}) &&
        loadFp(fRoad, world_road_fpo, "world_road", {"fog", "grade", "tint", "surf", "surfB", "sun", "sunCol", "zenith", "ground"}) &&
        loadFp(fGndSh, world_gnd_sh_fpo, "world_gnd_sh", {"fog", "grade", "tint", "shade", "surf"}) &&
        loadFp(fRoadSh, world_road_sh_fpo, "world_road_sh", {"fog", "grade", "tint", "shade", "surf", "surfB", "sun", "sunCol", "zenith", "ground"}) &&
        fGnd.noiseUnit >= 0 && fRoad.noiseUnit >= 0;
    if (groundProgs) {
        // 64 x 64, four independent smooth noises (r g b a), each 8 x 8 features and tiling: the ground's
        // shader reads it at several sizes. Its mipmaps average the grain away with distance (no shimmer)
        const int N = 64, CELL = 8, G = N / CELL;
        std::vector<u8> px((size_t)N * N * 4);
        for (int ch = 0; ch < 4; ch++) {
            float lat[G][G];
            uint32_t h = 0x9e3779b9u * (ch + 1);
            for (int y = 0; y < G; y++) for (int x = 0; x < G; x++) { h ^= h << 13; h ^= h >> 17; h ^= h << 5; lat[y][x] = (h & 0xFFFF) / 65535.0f; }
            for (int y = 0; y < N; y++)
                for (int x = 0; x < N; x++) {
                    int x0 = x / CELL, y0 = y / CELL, x1 = (x0 + 1) % G, y1 = (y0 + 1) % G;
                    float fx = (x % CELL) / (float)CELL, fy = (y % CELL) / (float)CELL;
                    fx = fx * fx * (3 - 2 * fx); fy = fy * fy * (3 - 2 * fy);
                    float a = lat[y0][x0] + (lat[y0][x1] - lat[y0][x0]) * fx, b = lat[y1][x0] + (lat[y1][x1] - lat[y1][x0]) * fx;
                    px[((size_t)y * N + x) * 4 + ch] = (u8)((a + (b - a) * fy) * 255.0f + 0.5f);
                }
        }
        if (!buildTexture(px, N, N, true, false, noiseTex, "noise")) groundProgs = false;
    }
    if (shadowProgs) {
        shadowBuf = vramAlloc(SHADOW_N * SHADOW_N * 4, 128, "shadow map");
        if (shadowBuf) rsxAddressToOffset(shadowBuf, &shadowOff); else shadowProgs = false;
    }

    // "no texture": 4 x 4 white
    {
        std::vector<u8> w(4 * 4 * 4, 255);
        if (!buildTexture(w, 4, 4, true, false, whiteTex, "white")) return false;
    }
    // the 2D projection: x 0..480 to the right, y 0..272 down, z as it is (the inset clear draws at z 1)
    orthoM = M4::identity();
    orthoM.m[0] = 2.0f / SCREEN_W; orthoM.m[12] = -1;
    orthoM.m[5] = -2.0f / SCREEN_H; orthoM.m[13] = 1;
    orthoM.m[10] = 1;

    ioPadInit(7);
    sysUtilRegisterCallback(0, onSysutil, nullptr);
    mkdir(saveDir().c_str(), 0755);
    mkdir((saveDir() + "/texcache").c_str(), 0755);
    log("Endurance Motor Racing 2.0 (PS3 edition): %ux%u (%s), game folder %s, video memory %d KB used at start, lamps %s, shadows %s, glass and mirrors %s, ground detail %s\n",
        dispW, dispH, RES[resNow].name, gameDir.c_str(), vramKB, lampsReady ? "on" : "OFF", shadowProgs ? "on" : "OFF", glassProgs ? "on" : "OFF", groundProgs ? "on" : "OFF");
    return true;
}
void shutdown() {
    gcmSetWaitFlip(ctx);
    rsxFinish(ctx, 1);
}
bool running() { return runningFlag; }
void quit() { runningFlag = false; }
int memUsedKB() { struct mallinfo mi = mallinfo(); return (int)(mi.uordblks / 1024); }
int memLimitKB() { return 0; }
double timeSec() { return sysGetSystemTime() / 1000000.0; }
void* loadFile(const char* path, int* size) {
    FILE* f = fopen(path, "rb");    // wrapped: DATA/ -> PS3/, PC/, HD/, DATA/
    if (!f) return nullptr;
    fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    void* p = memalign(64, (n + 63) & ~63);
    if (!p) { fclose(f); return nullptr; }
    if (fread(p, 1, n, f) != (size_t)n) { fclose(f); free(p); return nullptr; }
    fclose(f);
    filesRead++; bytesRead += n;
    // 'FLZ1' u32 size (little-endian), then a zlib stream (tools/pack_files.py)
    if (n >= 8 && !memcmp(p, "FLZ1", 4)) {
        uint32_t raw = endian::le32((char*)p + 4);
        void* q = memalign(64, (raw + 63) & ~63);
        uLongf got = raw;
        if (!q || uncompress((Bytef*)q, &got, (const Bytef*)p + 8, (uLong)(n - 8)) != Z_OK || got != raw) { free(p); free(q); return nullptr; }
        free(p); p = q; n = (long)raw;
    }
    if (size) *size = (int)n;
    gfx::flushCache(p, (int)n);   // memory reused from a freed file: drop old copies made from it
    return p;
}
void freeFile(void* p) {
    if (!p) return;
    gfx::flushCache(p, (int)malloc_usable_size(p));
    free(p);
}
void log(const char* fmt, ...) {
    char buf[1024];
    va_list a; va_start(a, fmt); vsnprintf(buf, sizeof buf, fmt, a); va_end(a);
    fputs(buf, stdout);              // (RPCS3 shows this in its TTY log)
    FILE* f = fopen("log.txt", "a");
    if (f) { fputs(buf, f); fclose(f); }
}
}

// ---------------------------------------------------------------- main
static Game game;
int main(int argc, char** argv) {
    // the game's folder: where this EBOOT.BIN is (/dev_hdd0/game/EMRW00027/USRDIR)
    if (argc > 0 && argv[0]) {
        std::string self = argv[0];
        size_t k = self.rfind('/');
        if (k != std::string::npos && self.find("/USRDIR") != std::string::npos) gameDir = self.substr(0, k);
    }
    if (!sys::init()) return 1;
    remove("log.txt");
    if (!game.init()) sys::log("DATA folder missing or incomplete\n");
    double last = sys::timeSec();
    while (sys::running()) {
        double now = sys::timeSec();
        float dt = (float)(now - last);
        last = now;
        Pad p;
        input::poll(p);
        game.frame(dt, p);
    }
    game.shutdown();
    audio::stop();
    sys::shutdown();
    return 0;
}
