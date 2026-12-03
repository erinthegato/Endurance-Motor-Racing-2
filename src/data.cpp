#include "data.h"
#include <unordered_map>
#include "endian.h"
#include "png.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <atomic>
#include <string>
#include <zlib.h>
#include "dxt.h"

static u32 C(float r, float g, float b) { return RGBA((int)(r * 255), (int)(g * 255), (int)(b * 255)); }

// The 2027 FIA WEC field: 10 Hypercar makes (LMH and LMDh) and 10 LMGT3 makes, two cars each, fictional
// names in the style of the real ones, in each class's pecking order; then the career cars (your own team).
// Mass includes the driver; power is the BoP-limited output at the wheels (Hypercar ~500 kW, LMGT3 ~400 kW).
CarDef CARS[] = {
    // id              make        model          team                     numbers     class        era        type       engine                            sound                    idle  max    kg    kW   gain     aero   grip    len    colour                   wheels
    {"ardenza499",   "Ardenza",  "499X",        "Ardenza Corse",         {50, 51},   CLASS_HYPER, ERA_HYPER, TYPE_LMH,  "3.0 V6 twin-turbo hybrid (4WD)",  "engine_hyper_v6",       3200, 9000,  1112, 507,  0.000f, 1.000f, 1.012f, 4.98f, C(0.78f, 0.04f, 0.05f), false},
    {"kaizen10",     "Kaizen",   "TR-010",      "Kaizen Racing Works",   {7, 8},     CLASS_HYPER, ERA_HYPER, TYPE_LMH,  "3.5 V6 twin-turbo hybrid (4WD)",  "engine_hyper_v6",       3000, 8500,  1120, 505,  0.010f, 1.002f, 1.011f, 4.99f, C(0.80f, 0.06f, 0.08f), false},
    {"regalvr8",     "Regal",    "VR-8",        "Regal Motorsport",      {12, 38},   CLASS_HYPER, ERA_HYPER, TYPE_LMDH, "5.5 V8 naturally aspirated hybrid", "engine_hyper_v8_na",  2800, 8600,  1108, 506,  0.020f, 0.995f, 1.008f, 5.08f, C(1.00f, 0.78f, 0.05f), false},
    {"isarmh8",      "Isar",     "MH-8",        "Isar Werks Team",       {15, 20},   CLASS_HYPER, ERA_HYPER, TYPE_LMDH, "4.0 V8 twin-turbo hybrid",        "engine_hyper_v8_turbo", 2900, 8500,  1110, 506,  0.008f, 0.993f, 1.007f, 5.08f, C(0.95f, 0.95f, 0.97f), false},
    {"lionne9x9",    "Lionne",   "9X9",         "Lionne Sport",          {93, 94},   CLASS_HYPER, ERA_HYPER, TYPE_LMH,  "2.6 V6 twin-turbo hybrid (4WD)",  "engine_hyper_v6",       3300, 9500,  1104, 508, -0.010f, 0.990f, 1.006f, 4.99f, C(0.13f, 0.13f, 0.15f), false},
    {"montagne27",   "Montagne", "MA-27",       "Montagne Endurance",    {35, 36},   CLASS_HYPER, ERA_HYPER, TYPE_LMDH, "3.4 V6 twin-turbo hybrid",        "engine_hyper_v6",       3200, 9000,  1112, 506, -0.010f, 1.000f, 1.005f, 5.08f, C(0.10f, 0.38f, 0.84f), false},
    {"ashcombevalkyr","Ashcombe","Valkyr",      "Ashcombe Thunder",      {107, 109}, CLASS_HYPER, ERA_HYPER, TYPE_LMH,  "6.5 V12 naturally aspirated",     "engine_v12",            3500, 10800, 1108, 504,  0.004f, 1.006f, 1.003f, 4.99f, C(0.02f, 0.40f, 0.38f), false},
    {"origingx01",   "Origin",   "GX-01",       "Origin Racing",         {17, 19},   CLASS_HYPER, ERA_HYPER, TYPE_LMDH, "3.2 V8 twin-turbo hybrid",        "engine_hyper_v8_turbo", 3000, 9000,  1114, 505,  0.000f, 1.000f, 1.002f, 5.08f, C(0.05f, 0.09f, 0.22f), false},
    {"wokingw1",     "Woking",   "W-LMDh",      "Woking Hypercar Team",  {58, 59},   CLASS_HYPER, ERA_HYPER, TYPE_LMDH, "2.9 V6 twin-turbo hybrid",        "engine_hyper_v6",       3200, 9200,  1112, 504,  0.000f, 0.998f, 1.000f, 5.08f, C(1.00f, 0.48f, 0.04f), false},
    {"dearbornlmdh", "Dearborn", "Stallion LMDh","Dearborn Performance", {60, 61},   CLASS_HYPER, ERA_HYPER, TYPE_LMDH, "5.0 V8 naturally aspirated hybrid", "engine_hyper_v8_na",  2800, 8500,  1116, 504,  0.004f, 1.002f, 0.998f, 5.08f, C(0.10f, 0.20f, 0.55f), false},

    {"ardenza296",   "Ardenza",  "296 GT",      "Velo Corse",            {21, 54},   CLASS_GT3,   ERA_GT3,   TYPE_GT3,  "3.0 V6 twin-turbo",               "engine_gt_v6_turbo",    2500, 8000,  1350, 405,  0.008f, 1.000f, 1.007f, 4.60f, C(0.82f, 0.05f, 0.05f), false},
    {"zuffen911",    "Zuffen",   "9-R GT",      "Grello Motorsport",     {91, 92},   CLASS_GT3,   ERA_GT3,   TYPE_GT3,  "4.2 flat-6 naturally aspirated",  "engine_flat6",          2800, 9400,  1352, 398,  0.030f, 1.010f, 1.005f, 4.62f, C(0.20f, 0.55f, 0.92f), false},
    {"isarm4",       "Isar",     "M4 GT",       "Werks Team W",          {31, 46},   CLASS_GT3,   ERA_GT3,   TYPE_GT3,  "3.0 I6 twin-turbo",               "engine_i6_turbo",       2400, 7500,  1344, 404,  0.023f, 0.990f, 1.004f, 4.85f, C(0.06f, 0.10f, 0.30f), false},
    {"kentuckyz6",   "Kentucky", "Z6.R",        "Bluegrass Racing",      {33, 81},   CLASS_GT3,   ERA_GT3,   TYPE_GT3,  "5.5 V8 flat-plane",               "engine_v8_flatplane",   2600, 8800,  1360, 405,  0.030f, 1.000f, 1.004f, 4.72f, C(1.00f, 0.80f, 0.04f), false},
    {"ashcombevanguard","Ashcombe","Vanguard GT","Ashcombe Heartland",   {23, 27},   CLASS_GT3,   ERA_GT3,   TYPE_GT3,  "4.0 V8 twin-turbo",               "engine_gt_v8_turbo",    2300, 7500,  1358, 400,  0.006f, 1.000f, 1.003f, 4.70f, C(0.00f, 0.30f, 0.22f), false},
    {"woking720",    "Woking",   "W720 GT",     "Papaya Union",          {95, 69},   CLASS_GT3,   ERA_GT3,   TYPE_GT3,  "4.0 V8 twin-turbo flat-plane",    "engine_gt_v8_turbo",    2600, 8000,  1351, 403,  0.020f, 1.005f, 1.002f, 4.60f, C(1.00f, 0.48f, 0.04f), false},
    {"sterneamg",    "Sterne",   "AMG-R GT",    "Ferro Lince",           {61, 79},   CLASS_GT3,   ERA_GT3,   TYPE_GT3,  "6.2 V8 naturally aspirated",      "engine_v8_na",          2200, 7500,  1371, 402,  0.040f, 0.990f, 1.000f, 4.75f, C(0.18f, 0.16f, 0.45f), false},
    {"kotobukigr",   "Kotobuki", "GR-G GT",     "Akita Sport",           {78, 87},   CLASS_GT3,   ERA_GT3,   TYPE_GT3,  "4.0 V8 twin-turbo",               "engine_gt_v8_turbo",    2300, 7800,  1354, 404,  0.000f, 0.995f, 0.999f, 4.70f, C(0.95f, 0.95f, 0.95f), false},
    {"dearbornstallion","Dearborn","Stallion GT","Rail City Racing",     {77, 88},   CLASS_GT3,   ERA_GT3,   TYPE_GT3,  "5.4 V8 cross-plane",              "engine_v8_na",          2000, 7800,  1349, 410, -0.020f, 0.985f, 0.998f, 4.85f, C(0.92f, 0.92f, 0.94f), false},
    {"torotgt",      "Toro",     "T-GT3",       "Iron Toro",             {63, 85},   CLASS_GT3,   ERA_GT3,   TYPE_GT3,  "4.0 V8 twin-turbo hybrid-ready",  "engine_v8_flatplane",   2600, 9000,  1355, 402,  0.000f, 1.000f, 0.996f, 4.70f, C(0.40f, 0.80f, 0.10f), false},

    // career mode: your own team's car, one per class (name, number, livery and upgrades set by the career)
    {"careerhyper",  "Your",     "Hypercar",    "Your Team",             {0, 0},     CLASS_HYPER, ERA_HYPER, TYPE_LMDH, "3.0 V6 twin-turbo hybrid",        "engine_hyper_v6",       3200, 9000,  1118, 500,  0.000f, 1.000f, 0.995f, 5.08f, C(0.90f, 0.45f, 0.05f), false, 1.0f, true},
    {"careergt3",    "Your",     "LMGT3",       "Your Team",             {0, 0},     CLASS_GT3,   ERA_GT3,   TYPE_GT3,  "4.0 V8 twin-turbo",               "engine_gt_v8_turbo",    2400, 7800,  1365, 398,  0.000f, 1.000f, 0.995f, 4.70f, C(0.90f, 0.45f, 0.05f), false, 1.0f, true},
};
const int CAR_COUNT = sizeof(CARS) / sizeof(CARS[0]);
const int CAR_PICK = CAR_COUNT - ERA_COUNT;
int careerCarIndex(int era) { return CAR_PICK + (era < 0 ? 0 : era % ERA_COUNT); }
int eraFirstCar(int era) { return era * TEAMS_PER_ERA; }

// The 2027 FIA WEC circuits (tools/build_tracks.py): real layouts and heights, scaled to the official lap.
// Formula Legends' circuits (bacinger/f1-circuits) plus Le Mans and Fuji from OpenStreetMap.
//  id             name                                   location                     start  hours  laps  street floodlit
const TrackDef TRACKS[] = {
    {"lusail",      "Lusail International Circuit",       "Lusail, Qatar",               13.0f, 10.0f, 334, false, true},
    {"imola",       "Imola",                              "Emilia-Romagna, Italy",       13.0f, 6.0f,  207, false, false},
    {"silverstone", "Silverstone",                        "Northamptonshire, UK",        12.0f, 6.0f,  195, false, false},
    {"spa",         "Spa-Francorchamps",                  "Ardennes, Belgium",           13.5f, 6.0f,  146, false, false},
    {"lemans",      "Circuit de la Sarthe",               "Le Mans, France",             16.0f, 24.0f, 387, false, false},
    {"interlagos",  "Interlagos",                         "Sao Paulo, Brazil",           11.5f, 6.0f,  236, false, false},
    {"cota",        "Circuit of the Americas",            "Austin, Texas, USA",          12.0f, 6.0f,  182, false, false},
    {"fuji",        "Fuji Speedway",                      "Oyama, Shizuoka, Japan",      11.0f, 6.0f,  226, false, false},
    {"bahrain",     "Bahrain International Circuit",      "Sakhir, Bahrain",             14.0f, 8.0f,  250, false, true},
};
const int TRACK_COUNT = sizeof(TRACKS) / sizeof(TRACKS[0]);

const char* ERA_NAME[ERA_COUNT] = {"Hypercar", "LMGT3"};
const char* ERA_SHORT[ERA_COUNT] = {"HYPERCAR", "LMGT3"};
const char* ERA_ID[ERA_COUNT] = {"hyper", "gt3"};
const char* TYPE_NAME[3] = {"LMH", "LMDh", "LMGT3"};

static int T(const char* id) { for (int i = 0; i < TRACK_COUNT; i++) if (!strcmp(TRACKS[i].id, id)) return i; return 0; }
// the 2027 FIA WEC calendar: Qatar 1812 km (27 Mar), Imola 6 h (11 Apr), Silverstone 6 h (25 Apr),
// Spa 6 h (15 May), Le Mans 24 h (13 Jun), Sao Paulo 6 h (11 Jul), Lone Star Le Mans (12 Sep),
// Fuji 6 h (26 Sep), Bahrain 8 h (6 Nov). Both classes race every round.
const int ERA_CAL[ERA_COUNT][ERA_ROUNDS] = {
    {T("lusail"), T("imola"), T("silverstone"), T("spa"), T("lemans"), T("interlagos"), T("cota"), T("fuji"), T("bahrain")},
    {T("lusail"), T("imola"), T("silverstone"), T("spa"), T("lemans"), T("interlagos"), T("cota"), T("fuji"), T("bahrain")},
};
// start times (local): Qatar and Bahrain run into the night under floodlights, Le Mans through it on headlights
const float ERA_HOUR[ERA_COUNT][ERA_ROUNDS] = {
    {13, 13, 12, 13.5f, 16, 11.5f, 12, 11, 14},
    {13, 13, 12, 13.5f, 16, 11.5f, 12, 11, 14},
};
const char* ROUND_NAME[ERA_ROUNDS] = {"Qatar 1812 km", "6 Hours of Imola", "6 Hours of Silverstone", "6 Hours of Spa-Francorchamps",
                                      "24 Hours of Le Mans", "6 Hours of Sao Paulo", "Lone Star Le Mans", "6 Hours of Fuji", "8 Hours of Bahrain"};
// WEC points (the same in both classes); Le Mans pays double
float roundPointsK(int round) { return round == 4 ? 2.0f : 1.0f; }
bool trackInEra(int track, int era) { for (int k = 0; k < ERA_ROUNDS; k++) if (ERA_CAL[era][k] == track) return true; return false; }
int eraTrackCount(int) { return ERA_ROUNDS; }
int eraTrack(int era, int k) { return ERA_CAL[era][((k % ERA_ROUNDS) + ERA_ROUNDS) % ERA_ROUNDS]; }

// ---------------------------------------------------------------- loaders
bool Model::load(const char* path) {
    int size = 0;
    blob = sys::loadFile(path, &size);
    if (!blob) return false;
    blobBytes = size;
#if EMR_SWAP
    if (!endian::fixEmm(blob, size, true)) { sys::log("bad model %s\n", path); unload(); return false; }
#endif
    const u8* p = (const u8*)blob;
    if (memcmp(p, "EMM1", 4) != 0) { unload(); return false; }
    p += 4;
    axleF = axleR = wheelR = 0; wheelY = 0.86f; ownWheels = false; flags = 0;
    uint32_t n; memcpy(&n, p, 4); p += 4;
    memcpy(scale, p, 12); p += 12;
    memcpy(offset, p, 12); p += 12;
    lodCount = (int)(n > 4 ? 4 : n);
    sharedTex = 0;
    for (int i = 0; i < lodCount; i++) {
        uint32_t vc, ts, gl; memcpy(&vc, p, 4); memcpy(&ts, p + 4, 4); memcpy(&gl, p + 8, 4);
        if (i == 0) memcpy(&cabX, p + 12, 4);
        if (i == 1) memcpy(&panelY, p + 12, 4);
        if (i == 2) memcpy(&panelX, p + 12, 4);
        lod[i].glass = gl <= vc ? (int)gl : 0;
        p += 16;
        lod[i].tex.w = lod[i].tex.h = (int)ts;
        if (ts) { lod[i].tex.palette = (const u32*)p; p += 1024; lod[i].tex.pixels = p; p += ts * ts; }
        else if (i > 0 && lod[0].tex.pixels) { lod[i].tex = lod[0].tex; sharedTex |= (uint8_t)(1u << i); }   // shares level 0's
        else { lod[i].tex.palette = nullptr; lod[i].tex.pixels = nullptr; }   // no texture: borrows another model's
        lod[i].verts = (const ModelVertex*)p; lod[i].count = (int)vc; p += vc * sizeof(ModelVertex);
    }
    // extras (Vita models): 'EMX1', f32 axleF, axleR, wheelY, wheelR, u32 flags (bit 0: own wheels)
    if (p + 24 <= (const u8*)blob + size && !memcmp(p, "EMX1", 4)) {
        memcpy(&axleF, p + 4, 4); memcpy(&axleR, p + 8, 4); memcpy(&wheelY, p + 12, 4); memcpy(&wheelR, p + 16, 4);
        uint32_t fl; memcpy(&fl, p + 20, 4); ownWheels = fl & 1; flags = fl;
        p += 24;
    }
    // the PC edition's models: 'EMN1', then per level per vertex int8 normal x, y, z and uint8 shade
    for (int i = 0; i < lodCount; i++) lod[i].normals = nullptr;
    if (p + 4 <= (const u8*)blob + size && !memcmp(p, "EMN1", 4)) {
        p += 4;
        size_t need = 0;
        for (int i = 0; i < lodCount; i++) need += (size_t)lod[i].count * 4;
        if (p + need <= (const u8*)blob + size)
            for (int i = 0; i < lodCount; i++) {
                lod[i].normals = (const int8_t*)p; p += lod[i].count * 4;
            }
    }
    // the PC's cars: 'EMQ1', where the side mirrors' glass is
    mirrorCount = 0;
    if (p + 8 <= (const u8*)blob + size && !memcmp(p, "EMQ1", 4)) {
        uint32_t n; memcpy(&n, p + 4, 4); p += 8;
        for (uint32_t i = 0; i < n && p + 20 <= (const u8*)blob + size; i++, p += 20)
            if (mirrorCount < 2) memcpy(mirror[mirrorCount++], p, 20);
    }
    // the plain models made from the Blender cars (tools/plain_from_ecm.py): 'EMP1', the number's height
    panelZ = -1;
    if (p + 8 <= (const u8*)blob + size && !memcmp(p, "EMP1", 4)) { memcpy(&panelZ, p + 4, 4); p += 8; }
    noseR = 0;
    if (p + 28 <= (const u8*)blob + size && !memcmp(p, "EMZ1", 4)) {
        memcpy(&noseX, p + 4, 4); memcpy(&noseZ, p + 8, 4); memcpy(&noseNX, p + 12, 4);
        memcpy(&noseNZ, p + 16, 4); memcpy(&noseR, p + 20, 4); memcpy(&noseCol, p + 24, 4); p += 28;
    }
    gfx::flushCache(blob, size);        // (forgets what the GPU had from this memory: attach after it)
    for (int i = 0; i < lodCount; i++)
        if (lod[i].normals) gfx::attachNormals(lod[i].verts, lod[i].normals, lod[i].count);
    return true;
}
void Model::unload() { if (blob) sys::freeFile(blob); blob = nullptr; blobBytes = 0; lodCount = 0; }
int Model::trimForMesh(int keep) {
    if (!blob || lodCount < 2) return 0;
    if (keep < 1) keep = 1;
    if (keep >= lodCount) keep = lodCount - 1;
    for (int i = 0; i < lodCount; i++) if (lod[i].normals) return 0;
    int old = blobBytes;
    auto texBytes = [](const Texture& t) { return t.pixels ? 1024 + (size_t)t.w * t.h : 0; };
    bool ownK = !(sharedTex & (1u << keep)) && lod[keep].tex.pixels && lod[keep].tex.pixels != lod[0].tex.pixels;
    size_t t0 = texBytes(lod[0].tex), tk = ownK ? texBytes(lod[keep].tex) : 0, vk = (size_t)lod[keep].count * sizeof(ModelVertex);
    size_t need = t0 + tk + vk;
    if (need + 4096 >= (size_t)old) return 0;            // (nothing worth the copy)
    u8* nb = (u8*)malloc(need + 64);
    if (!nb) return 0;
    u8* q = nb;
    auto copyTex = [&](Texture& t) {
        if (!t.pixels) return;
        memcpy(q, t.palette, 1024); t.palette = (const u32*)q; q += 1024;
        memcpy(q, t.pixels, (size_t)t.w * t.h); t.pixels = q; q += (size_t)t.w * t.h;
    };
    Texture tex0 = lod[0].tex, texK = lod[keep].tex;
    copyTex(tex0);
    if (ownK) copyTex(texK); else texK = tex0;
    memcpy(q, lod[keep].verts, vk);
    ModelLod lk = lod[keep];
    lk.verts = (const ModelVertex*)q; lk.tex = texK; lk.normals = nullptr;
    for (int i = 0; i < 4; i++) lod[i] = lk;              // every level reads the kept one's vertices
    lod[0].tex = tex0;                                    // (level 0 with its own, larger picture)
    lodCount = 2; sharedTex = ownK ? 0 : 2;
    sys::freeFile(blob);                                  // (forgets the GPU's copies made from the old memory)
    blob = nb;
    gfx::flushCache(nb, (int)need);
    blobBytes = (int)need;
    return old - (int)need;
}

// ---------------------------------------------------------------- the PC edition's Blender cars
// 'ECM1' u32 lodCount, matCount, texCount; f32 size[3], head[3], wheel[4][4] (x, y, z, radius)
// textures: u32 role, i32 arg, u32 nameLen, name (a PNG next to the file)
// materials: i32 texture (-1: none), f32 spec, f32 gloss, u32 flags
// per level: u32 partCount; per part: u32 kind, u32 vertCount, u32 indexCount, u32 drawCount,
//   drawCount x {u32 material, u32 firstIndex, u32 indexCount}, MeshVertex[vertCount], u32 index[indexCount]
namespace {
struct Reader {
    const uint8_t* p; const uint8_t* end; bool ok = true;
    template <class T> T get() { T v{}; if (p + sizeof(T) > end) { ok = false; return v; } memcpy(&v, p, sizeof(T)); p += sizeof(T); return v; }
    const uint8_t* take(size_t n) { if ((size_t)(end - p) < n) { ok = false; return nullptr; } const uint8_t* q = p; p += n; return q; }
};
}
namespace {
struct SharedTex { int id; int refs; };
// the car pictures already made, by their file's bytes (and the size they were made at): shared, counted
std::unordered_map<uint64_t, SharedTex>& texCache() { static std::unordered_map<uint64_t, SharedTex> m; return m; }
uint64_t texKey(const void* p, int n, bool hd) {
    uint64_t h = 1469598103934665603ull ^ (uint64_t)n ^ (hd ? 0x9e3779b97f4a7c15ull : 0);
    const uint8_t* b = (const uint8_t*)p;
    for (int i = 0; i < n; i++) { h ^= b[i]; h *= 1099511628211ull; }
    return h;
}
}
bool CarMesh::smallTex = false;
bool CarMesh::deferTextures = false;

// ---- the car pictures' worker thread (the menus' deferred pictures, where the platform has one: the PC,
// the PS3). A job goes: the main thread asks for a file (JOB_READ); the worker reads it and works out its
// key (JOB_READ_DONE); the main thread looks in the shared pictures and the disk cache, and only if it is
// in neither asks for it to be made (JOB_SQUEEZE); the worker decodes, sizes and compresses it with its
// mipmaps (JOB_DONE); the main thread hands the blocks to the GPU (a copy: ~1 ms). Each job's state is the
// one thing both threads touch; the main thread owns a job in FREE / READ_DONE / DONE / FAILED, the worker
// in READ / SQUEEZE / BUSY.
namespace {
enum { JOB_FREE, JOB_READ, JOB_BUSY, JOB_READ_DONE, JOB_SQUEEZE, JOB_DONE, JOB_FAILED };
struct TexJob {
    std::atomic<int> state{JOB_FREE};
    std::atomic<bool> cancelled{false};          // (its car let go: the worker drops what it makes)
    CarMesh* owner = nullptr; uint32_t gen = 0; int tex = -1;
    std::string file; bool hd = false, small = false;
    std::vector<uint8_t> bytes;                  // the file
    uint64_t key = 0;
    std::vector<uint8_t> out; int w = 0, h = 0, levels = 0; bool alpha = false, dxt = false;   // (dxt false: out is R G B A)
    void clear() { std::vector<uint8_t>().swap(bytes); std::vector<uint8_t>().swap(out); owner = nullptr; tex = -1; cancelled = false; }
};
const int JOBS = 8;
TexJob jobs[JOBS];
int workerState = -1;                            // -1 not tried, 0 none (the main thread does it all), 1 running

// a whole file (no gfx calls: the worker can't touch the GPU's caches). 'FLZ1' files unpacked
bool readWhole(const char* path, std::vector<uint8_t>& out) {
    FILE* f = fopen(path, "rb");
    if (!f) return false;
    fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    if (n <= 0) { fclose(f); return false; }
    out.resize((size_t)n);
    bool ok = fread(out.data(), 1, (size_t)n, f) == (size_t)n;
    fclose(f);
    if (ok && n >= 8 && !memcmp(out.data(), "FLZ1", 4)) {
        uint32_t raw = endian::le32((const char*)out.data() + 4);
        std::vector<uint8_t> u(raw);
        uLongf got = raw;
        ok = uncompress(u.data(), &got, out.data() + 8, (uLong)(n - 8)) == Z_OK && got == raw;
        if (ok) out.swap(u);
    }
    return ok;
}
// how big a car picture is made: the other cars' halved (see loadTexture)
void sizeForUse(std::vector<uint8_t>& px, int& w, int& h, bool hd, bool small) {
#if PLATFORM_VITA
    const int HALVE_FROM = 512;
#else
    const int HALVE_FROM = 2048;
#endif
    if (!hd && w >= HALVE_FROM && h >= HALVE_FROM) png::halve(px, w, h);
#if PLATFORM_PS3
    while (!hd && (w > 512 || h > 512) && w >= 8 && h >= 8) png::halve(px, w, h);
    while (w > 2048 || h > 2048) png::halve(px, w, h);          // (the PS3's largest)
#endif
    if (!hd && small && w >= 256 && h >= 256) png::halve(px, w, h);
}
bool workerStep() {
    for (TexJob& j : jobs) {
        int s = j.state.load();
        if (s != JOB_READ && s != JOB_SQUEEZE) continue;
        j.state = JOB_BUSY;
        bool ok;
        if (s == JOB_READ) {
            ok = readWhole(j.file.c_str(), j.bytes);
            if (ok) {
                uint64_t h = 1469598103934665603ull ^ (uint64_t)j.bytes.size() ^ (j.hd ? 0x9e3779b97f4a7c15ull : 0);
                for (uint8_t b : j.bytes) { h ^= b; h *= 1099511628211ull; }
                j.key = h ^ (!j.hd && j.small ? 0x5bd1e995ull : 0);      // (as texKey)
            }
        } else {
            std::vector<uint8_t> px; int w = 0, h = 0;
            ok = png::decode(j.bytes.data(), j.bytes.size(), px, w, h);
            std::vector<uint8_t>().swap(j.bytes);
            if (ok) {
                sizeForUse(px, w, h, j.hd, j.small);
                bool alpha = false;
                for (size_t i = 3; i < px.size() && !alpha; i += 4) alpha = px[i] < 255;
                j.w = w; j.h = h; j.alpha = alpha;
                bool pow2 = !(w & (w - 1)) && !(h & (h - 1));
                j.dxt = pow2 && w >= 16 && h >= 16;
                if (j.dxt) {
                    // every mipmap down to 1 x 1, one after another
                    size_t total = 0; int levels = 0;
                    for (int lw = w, lh = h;; lw = lw > 1 ? lw / 2 : 1, lh = lh > 1 ? lh / 2 : 1) { total += dxt::levelBytes(lw, lh, alpha); levels++; if (lw == 1 && lh == 1) break; }
                    j.out.resize(total); j.levels = levels;
                    size_t at = 0;
                    for (int l = 0; l < levels; l++) {
                        dxt::compress(px.data(), w, h, alpha, j.out.data() + at);
                        at += dxt::levelBytes(w, h, alpha);
                        if (l + 1 < levels) png::halve(px, w, h);
                    }
                } else { j.out.swap(px); j.levels = 1; }
            }
        }
        if (j.cancelled) { j.clear(); j.state = JOB_FREE; return true; }
        j.state = ok ? (s == JOB_READ ? JOB_READ_DONE : JOB_DONE) : JOB_FAILED;
        return true;
    }
    return false;
}
bool useWorker() {
    if (workerState < 0) {
        workerState = 0;
        // (the platform must take compressed pictures: a 4 x 4 test one)
        uint8_t b[8] = {};
        int id = gfx::createTextureDXT(b, 4, 4, 1, false);
        if (id) { gfx::freeTextureRGBA(id); workerState = sys::startWorker(workerStep) ? 1 : 0; }
        sys::log("car pictures: %s\n", workerState ? "decoded and compressed on a worker thread" : "made on the main thread");
    }
    return workerState == 1;
}
// jobs whose car was let go and that are back in the main thread's hands: freed
void reapJobs() {
    for (TexJob& j : jobs) {
        int s = j.state.load();
        if ((s == JOB_READ_DONE || s == JOB_DONE || s == JOB_FAILED) && (j.cancelled || !j.owner || j.owner->loadGen != j.gen)) { j.clear(); j.state = JOB_FREE; }
    }
}
}
// one picture of the model: shared with a car that has the same file, or compressed on an earlier run
// and kept on disk, or decoded (and halved for the other cars) and sent to the GPU
bool CarMesh::loadTexture(Tex& t) {
    const char* tp = t.file.c_str();
    const bool hd = hdTex;
    int ts = 0; void* tb = sys::loadFile(tp, &ts);
    // the same picture twice (the liveries' per-level copies, a class's tyres on every car): one texture
    uint64_t key = tb ? texKey(tb, ts, hd) ^ (!hd && smallTex ? 0x5bd1e995ull : 0) : 0;
    if (tb) { auto it = texCache().find(key); if (it != texCache().end()) { it->second.refs++; t.id = it->second.id; sys::freeFile(tb); return true; } }
    // (the PC) compressed on an earlier run and kept on disk: no decoding, no compressing
    if (tb && (t.id = gfx::loadCachedTexture(key)) != 0) {
        t.kb = gfx::textureKB(t.id); textureKB += t.kb;
        texCache()[key] = SharedTex{t.id, 1};
        sys::freeFile(tb);
        return true;
    }
    std::vector<uint8_t> px; int w = 0, h = 0;
    if (tb && png::decode(tb, (size_t)ts, px, w, h)) {
        // the AI cars' pictures at half size (mipmaps would never reach the top level anyway). The PC's
        // come at 2048-4096 px; the Vita's set (HD/cars) is made at 512-1024 px and halved from 512
#if PLATFORM_VITA
        const int HALVE_FROM = 512;
#else
        const int HALVE_FROM = 2048;
#endif
        if (!hd && w >= HALVE_FROM && h >= HALVE_FROM) png::halve(px, w, h);
#if PLATFORM_PS3
        // the PS3 (256 MB of video memory for up to 40 cars): the other cars' pictures at 512 px at
        // most; ours keeps the PC set's 2048 (the platform compresses both to DXT)
        while (!hd && (w > 512 || h > 512) && w >= 8 && h >= 8) png::halve(px, w, h);
#endif
        if (!hd && smallTex && w >= 256 && h >= 256) png::halve(px, w, h);
        t.id = gfx::createTextureRGBA(px.data(), w, h);
        t.kb = gfx::textureKB(t.id); textureKB += t.kb;
        if (t.id) { texCache()[key] = SharedTex{t.id, 1}; gfx::saveCachedTexture(t.id, key); }
    } else sys::log("car texture %s missing or not a PNG this reader takes\n", tp);
    if (tb) sys::freeFile(tb);
    return t.id != 0;
}
int CarMesh::texIndexFor(const Mat& m, int number, int compound) const {
    int want = (m.flags & MAT_LIVERY) ? TEX_LIVERY : (m.flags & MAT_BOARD) ? TEX_BOARD : (m.flags & MAT_TYRE) ? TEX_TYRE : -1;
    if (want < 0 && (m.flags & MAT_HELMET) && m.tex >= 0 && m.tex < (int)texs.size() && texs[m.tex].role == TEX_LIVERY) want = TEX_LIVERY;
    if (want >= 0) {
        int fam = (want == TEX_LIVERY && m.tex >= 0 && m.tex < (int)texs.size()) ? (texs[m.tex].arg >> 16) : 0;
        int arg = want == TEX_TYRE ? compound : (number | fam << 16);
        for (size_t i = 0; i < texs.size(); i++) if (texs[i].role == want && texs[i].arg == arg && (texs[i].id || texs[i].pending)) return (int)i;
    }
    return m.tex >= 0 && m.tex < (int)texs.size() ? m.tex : -1;
}
void CarMesh::markWanted(int number, int compound) {
    if (!lodCount) return;
    for (int p = 0; p < PART_COUNT; p++) {
        const Part& pt = lod[0].part[p];
        int comp = p >= PART_FL && p <= PART_RR ? compound : 1;    // (as the renderer: the body asks for compound 1)
        for (int d = pt.drawFirst; d < pt.drawFirst + pt.drawCount; d++) {
            int i = texIndexFor(mats[draws[d].mat], number, comp);
            if (i >= 0) texs[i].wanted = true;
        }
    }
}
bool CarMesh::loadWanted(double budgetSec) {
    reapJobs();
    bool left = false;
    if (useWorker()) {
        // finished work, this car's
        for (TexJob& j : jobs) {
            if (j.owner != this || j.gen != loadGen || j.tex < 0 || j.tex >= (int)texs.size()) continue;
            int s = j.state.load();
            Tex& t = texs[j.tex];
            if (s == JOB_READ_DONE) {
                // already made (shared with another car, or compressed on an earlier run): no decoding
                auto it = texCache().find(j.key);
                if (it != texCache().end()) { it->second.refs++; t.id = it->second.id; }
                else if ((t.id = gfx::loadCachedTexture(j.key)) != 0) { t.kb = gfx::textureKB(t.id); textureKB += t.kb; texCache()[j.key] = SharedTex{t.id, 1}; }
                else { std::vector<uint8_t>().swap(j.out); j.state = JOB_SQUEEZE; continue; }
                t.pending = false; j.clear(); j.state = JOB_FREE;
            } else if (s == JOB_DONE) {
                auto it = texCache().find(j.key);
                if (it != texCache().end()) { it->second.refs++; t.id = it->second.id; }
                else {
                    t.id = j.dxt ? gfx::createTextureDXT(j.out.data(), j.w, j.h, j.levels, j.alpha) : gfx::createTextureRGBA(j.out.data(), j.w, j.h);
                    t.kb = gfx::textureKB(t.id); textureKB += t.kb;
                    if (t.id) { texCache()[j.key] = SharedTex{t.id, 1}; gfx::saveCachedTexture(t.id, j.key); }
                }
                t.pending = false; j.clear(); j.state = JOB_FREE;
            } else if (s == JOB_FAILED) {
                sys::log("car texture %s missing or not a PNG this reader takes\n", t.file.c_str());
                t.pending = false; j.clear(); j.state = JOB_FREE;
            }
        }
        // the wanted pictures not asked for yet: to the worker while there are free jobs
        for (int i = 0; i < (int)texs.size(); i++) {
            Tex& t = texs[i];
            if (!t.pending || !t.wanted) continue;
            left = true;
            if (t.queued) continue;
            for (TexJob& j : jobs) {
                if (j.state.load() != JOB_FREE) continue;
                j.clear(); j.owner = this; j.gen = loadGen; j.tex = i; j.file = t.file; j.hd = hdTex; j.small = smallTex;
                t.queued = true;
                j.state = JOB_READ;
                break;
            }
        }
        return !left;
    }
    // (no worker: one at a time on this thread, while there is time)
    double t0 = sys::timeSec();
    bool did = false;
    for (Tex& t : texs) {
        if (!t.pending || !t.wanted) continue;
        if (did && sys::timeSec() - t0 > budgetSec) return false;
        t.pending = false;
        loadTexture(t);
        did = true;
    }
    return true;
}
bool CarMesh::load(const char* id, bool hd, bool ownSkin) {
    unload();
    hdTex = hd;
    if (!gfx::meshesSupported()) return false;
    char path[160];
    snprintf(path, sizeof path, "DATA/cars/%s/%s.ecm", id, id);
    int fileSize = 0;
    void* blob = sys::loadFile(path, &fileSize);
    if (!blob) return false;
    Reader r{(const uint8_t*)blob, (const uint8_t*)blob + fileSize};
    bool good = fileSize > 16 && !memcmp(blob, "ECM1", 4);
    if (EMR_SWAP && good) good = endian::fixEcm(blob, (size_t)fileSize, true);   // (the PS3: big-endian)
    r.p += 4;
    uint32_t nl = r.get<uint32_t>(), nm = r.get<uint32_t>(), nt = r.get<uint32_t>();
    good = good && r.ok && nl >= 1 && nl <= 4 && nm < 4096 && nt < 1024;
    if (good) {
        for (float& f : size) f = r.get<float>();
        for (float& f : head) f = r.get<float>();
        for (int k = 0; k < 4; k++) { for (float& f : hub[k]) f = r.get<float>(); wheelR[k] = r.get<float>(); }
        texs.resize(nt);
        for (Tex& t : texs) {
            t.role = (int)r.get<uint32_t>(); t.arg = r.get<int32_t>();
            uint32_t n = r.get<uint32_t>();
            const uint8_t* name = r.take(n);
            if (!r.ok || n > 120) { good = false; break; }
            if (ownSkin && (t.role == TEX_LIVERY || t.role == TEX_BOARD)) continue;   // (the career car's own)
            char tp[300]; snprintf(tp, sizeof tp, "DATA/cars/%s/%.*s", id, (int)n, (const char*)name);
            t.file = tp;
            if (deferTextures) { t.pending = true; continue; }       // (the menus: loadWanted, later)
            loadTexture(t);
        }
    }
    if (good) {
        mats.resize(nm);
        for (Mat& m : mats) { m.tex = r.get<int32_t>(); m.spec = r.get<float>(); m.gloss = r.get<float>(); m.flags = r.get<uint32_t>(); }
        good = r.ok;
    }
    for (uint32_t l = 0; good && l < nl; l++) {
        uint32_t np = r.get<uint32_t>();
        if (!r.ok || np > PART_COUNT) { good = false; break; }
        for (uint32_t k = 0; k < np && good; k++) {
            uint32_t kind = r.get<uint32_t>(), vc = r.get<uint32_t>(), ic = r.get<uint32_t>(), dc = r.get<uint32_t>();
            if (!r.ok || kind >= PART_COUNT || dc > 4096) { good = false; break; }
            Part& pt = lod[l].part[kind];
            pt.drawFirst = (int)draws.size(); pt.drawCount = (int)dc;
            for (uint32_t d = 0; d < dc; d++) {
                Draw dr; dr.mat = (int)r.get<uint32_t>(); dr.first = (int)r.get<uint32_t>(); dr.count = (int)r.get<uint32_t>();
                if (dr.mat < 0 || dr.mat >= (int)nm || (uint32_t)dr.first + dr.count > ic) good = false;
                draws.push_back(dr);
            }
            const uint8_t* vv = r.take((size_t)vc * sizeof(MeshVertex));
            const uint8_t* ii = r.take((size_t)ic * 4);
            if (!r.ok || !good) { good = false; break; }
            // (copied out: the file's bytes needn't be aligned for the floats)
            std::vector<MeshVertex> verts(vc); memcpy(verts.data(), vv, (size_t)vc * sizeof(MeshVertex));
            std::vector<uint32_t> idx(ic); memcpy(idx.data(), ii, (size_t)ic * 4);
            for (uint32_t& i : idx) if (i >= vc) { good = false; break; }
            if (!good) break;
            // the glass, unrolled into triangles, and whether there is a cabin to see through it
            for (int d = pt.drawFirst; d < pt.drawFirst + pt.drawCount; d++) {
                Draw& dr = draws[d];
                uint32_t fl = mats[dr.mat].flags;
                if (fl & (MAT_INTERIOR | MAT_HELMET)) lod[l].cabin = true;
                if (!(fl & MAT_GLASS)) continue;
                dr.gv = (int)glassVerts.size();
                for (int i = 0; i < dr.count; i++) {
                    const MeshVertex& q = verts[idx[dr.first + i]];
                    glassVerts.push_back(GlassVert{q.x, q.y, q.z, q.nx, q.ny, q.nz, 0});
                }
            }
            // (Potato) the other cars only ever show their plainest level: the others stay off the GPU
            bool skip = !hd && smallTex && l + 1 < nl;
            pt.mesh = skip ? 0 : gfx::createMesh(verts.data(), (int)vc, idx.data(), (int)ic);
            pt.tris = (int)ic / 3; lod[l].tris += pt.tris;
            if (!pt.mesh && !skip) good = false;
        }
        if (good) lodCount = (int)l + 1;
    }
    minLod = !hd && smallTex && lodCount > 0 ? lodCount - 1 : 0;
    // (optional) the doors: 'DOR1', count, then per door: kind, pivot xyz, axis xyz, the opening angle
    if (good && lodCount == (int)nl && r.end - r.p >= 8 && !memcmp(r.p, "DOR1", 4)) {
        r.p += 4;
        uint32_t nd = r.get<uint32_t>();
        for (uint32_t k = 0; k < nd && r.ok; k++) {
            Door d; d.kind = (int)r.get<uint32_t>();
            for (float& f : d.pivot) f = r.get<float>();
            for (float& f : d.axis) f = r.get<float>();
            d.maxAngle = r.get<float>();
            float al = sqrtf(d.axis[0] * d.axis[0] + d.axis[1] * d.axis[1] + d.axis[2] * d.axis[2]);
            if (!r.ok || (d.kind != PART_DOOR_L && d.kind != PART_DOOR_R) || al < 1e-4f || doorCount >= 2) continue;
            for (float& f : d.axis) f /= al;
            doors[doorCount++] = d;
        }
    }
    sys::freeFile(blob);
    if (!good || !lodCount) { sys::log("car %s: %s is damaged or not an ECM1 file\n", id, path); unload(); return false; }
    sys::log("car %s: Blender model, %d levels (%d / %d / %d / %d triangles), textures %d KB\n", id, lodCount,
             lod[0].tris, lod[1].tris, lod[2].tris, lod[3].tris, textureKB);
    return true;
}
void CarMesh::unload() {
    loadGen++;
    for (TexJob& j : jobs) if (j.owner == this && j.state.load() != JOB_FREE) j.cancelled = true;
    reapJobs();
    for (Lod& l : lod) { for (Part& p : l.part) { if (p.mesh) gfx::freeMesh(p.mesh); p = Part(); } l.tris = 0; }
    for (Tex& t : texs) if (t.id) {
        for (auto it = texCache().begin(); it != texCache().end(); ++it)
            if (it->second.id == t.id) { if (--it->second.refs <= 0) { gfx::freeTextureRGBA(t.id); texCache().erase(it); } break; }
    }
    setSkin(0, 0);
    texs.clear(); mats.clear(); draws.clear(); glassVerts.clear();
    for (Lod& l : lod) l.cabin = false;
    lodCount = 0; minLod = 0; textureKB = 0; doorCount = 0;
}
void CarMesh::setSkin(int livery, int board) {
    if (skinLivery && skinLivery != livery) gfx::freeTextureRGBA(skinLivery);
    if (skinBoard && skinBoard != board) gfx::freeTextureRGBA(skinBoard);
    skinLivery = livery; skinBoard = board;
}
int CarMesh::texFor(const Mat& m, int number, int compound) const {
    int want = (m.flags & MAT_LIVERY) ? TEX_LIVERY : (m.flags & MAT_BOARD) ? TEX_BOARD : -1;
    if (want < 0 && (m.flags & MAT_HELMET) && m.tex >= 0 && m.tex < (int)texs.size() && texs[m.tex].role == TEX_LIVERY) want = TEX_LIVERY;
    if (want == TEX_LIVERY && skinLivery) return skinLivery;
    if (want == TEX_BOARD && skinBoard) return skinBoard;
    int i = texIndexFor(m, number, compound);
    if (i < 0) return 0;
    const Tex& t = texs[i];
    if (t.pending) { t.wanted = true; return 0; }      // (not loaded yet: loadWanted will, next frames)
    return t.id;
}

bool TexFile::load(const char* path) {
    int size = 0;
    blob = sys::loadFile(path, &size);
    if (!blob) return false;
    const u8* p = (const u8*)blob;
    if (memcmp(p, "TEX1", 4) != 0) { unload(); return false; }
#if EMR_SWAP
    if (!endian::fixTex(blob, size, true)) { unload(); return false; }
#endif
    uint32_t s; memcpy(&s, p + 4, 4);
    tex.w = tex.h = (int)s; tex.palette = (const u32*)(p + 16); tex.pixels = p + 16 + 1024;
    gfx::flushCache(blob, size);
    return true;
}
void TexFile::unload() { if (blob) sys::freeFile(blob); blob = nullptr; }

bool Font::load(const char* path) {
    int size = 0;
    blob = sys::loadFile(path, &size);
    if (!blob) return false;
    const u8* p = (const u8*)blob;
    bool v2 = memcmp(p, "FNT2", 4) == 0;
    if (!v2 && memcmp(p, "FNT1", 4) != 0) return false;
#if EMR_SWAP
    if (!endian::fixFont(blob, size, true)) return false;
#endif
    uint32_t w, h, lh; memcpy(&w, p + 4, 4); memcpy(&h, p + 8, 4); memcpy(&lh, p + 12, 4);
    texScale = v2 ? (int)(lh >> 16) : 1;
    if (texScale < 1) texScale = 1;
    lineH = (int)(lh & 0xFFFF);
    tex.w = (int)w; tex.h = (int)h; tex.palette = (const u32*)(p + 16); tex.pixels = p + 16 + 1024;
    memcpy(g, p + 16 + 1024 + w * h, sizeof g);
    gfx::flushCache(blob, size);
    return true;
}

int Font::width(const char* s, float scale) const {
    float x = 0;
    for (; *s; s++) { int c = (unsigned char)*s; if (c < 32 || c > 126) c = '?'; x += g[c - 32].adv * scale; }
    return (int)(x + 0.5f);
}

void Font::draw(float x, float y, const char* s, u32 color, float scale) const {
    if (!blob) return;
    gfx::Sprite2D buf[96];
    int n = 0;
    for (; *s; s++) {
        int c = (unsigned char)*s; if (c < 32 || c > 126) c = '?';
        const Glyph& q = g[c - 32];
        if (c != ' ') {
            buf[n++] = gfx::Sprite2D{x + q.xoff * scale, y, q.w * scale, q.h * scale, u(q.x), v(q.y),
                                     u(q.x + q.w), v(q.y + q.h), color};
            if (n == 96) { gfx::bindTexture(&tex); gfx::drawSprites2D(buf, n); n = 0; }
        }
        x += q.adv * scale;
    }
    gfx::bindTexture(&tex);
    gfx::drawSprites2D(buf, n);   // the whole string in one draw call
}
