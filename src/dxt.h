// DXT1 / DXT5 texture compression (the PS3 edition: platform_ps3.cpp compresses the big pictures as they
// go to the RSX). Portable: the PC test (emr_test dxtcheck) runs the same code and decodes it back.
#pragma once
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <cstddef>

// A small, fast block compressor (the endpoints from the block's colour box, inset a little, on the
// diagonal its colours lean along; each texel the nearest of the four colours on that line). Good
// enough for paint, decals and asphalt; the RSX decodes it for free and it is 4-8 times smaller.
// Blocks are written in the standard (little-endian) DXT byte order, which the RSX reads.
namespace dxt {
inline uint16_t to565(int r, int g, int b) { return (uint16_t)(((r * 31 + 127) / 255) << 11 | ((g * 63 + 127) / 255) << 5 | ((b * 31 + 127) / 255)); }
inline void from565(uint16_t c, int& r, int& g, int& b) {
    r = (c >> 11) & 31; g = (c >> 5) & 63; b = c & 31;
    r = (r << 3) | (r >> 2); g = (g << 2) | (g >> 4); b = (b << 3) | (b >> 2);
}
inline void put16(uint8_t* o, uint16_t v) { o[0] = (uint8_t)v; o[1] = (uint8_t)(v >> 8); }
inline void put32(uint8_t* o, uint32_t v) { o[0] = (uint8_t)v; o[1] = (uint8_t)(v >> 8); o[2] = (uint8_t)(v >> 16); o[3] = (uint8_t)(v >> 24); }

// px: 16 texels, bytes R G B A. out: 8 bytes. (opaque only: DXT1's four-colour mode)
inline void colourBlock(const uint8_t* px, uint8_t* out) {
    int mn[3] = {255, 255, 255}, mx[3] = {0, 0, 0};
    long mean[3] = {0, 0, 0};
    for (int i = 0; i < 16; i++)
        for (int c = 0; c < 3; c++) { int v = px[i * 4 + c]; if (v < mn[c]) mn[c] = v; if (v > mx[c]) mx[c] = v; mean[c] += v; }
    // which way the colours lean: the sign of green's and blue's covariance with red (or with green when
    // red is flat) decides the box's diagonal
    long cov[3] = {0, 0, 0};
    for (int i = 0; i < 16; i++) {
        int r = px[i * 4] * 16 - (int)mean[0], g = px[i * 4 + 1] * 16 - (int)mean[1], b = px[i * 4 + 2] * 16 - (int)mean[2];
        cov[0] += (long)r * g; cov[1] += (long)r * b; cov[2] += (long)g * b;
    }
    int lo[3] = {mn[0], mn[1], mn[2]}, hi[3] = {mx[0], mx[1], mx[2]};
    bool redFlat = mx[0] - mn[0] < 4;
    if (!redFlat) {
        if (cov[0] < 0) { int t = lo[1]; lo[1] = hi[1]; hi[1] = t; }
        if (cov[1] < 0) { int t = lo[2]; lo[2] = hi[2]; hi[2] = t; }
    } else if (cov[2] < 0) { int t = lo[2]; lo[2] = hi[2]; hi[2] = t; }
    // inset by 1/16 of the range (the extremes are usually noise)
    for (int c = 0; c < 3; c++) {
        int d = (hi[c] - lo[c]) / 16;
        hi[c] -= d; lo[c] += d;
    }
    uint16_t c0 = to565(hi[0], hi[1], hi[2]), c1 = to565(lo[0], lo[1], lo[2]);
    if (c0 < c1) { uint16_t t = c0; c0 = c1; c1 = t; }
    uint32_t idx = 0;
    if (c0 != c1) {
        int pal[4][3];
        from565(c0, pal[0][0], pal[0][1], pal[0][2]); from565(c1, pal[1][0], pal[1][1], pal[1][2]);
        for (int c = 0; c < 3; c++) { pal[2][c] = (2 * pal[0][c] + pal[1][c]) / 3; pal[3][c] = (pal[0][c] + 2 * pal[1][c]) / 3; }
        for (int i = 0; i < 16; i++) {
            int best = 0, bd = 1 << 30;
            for (int k = 0; k < 4; k++) {
                int dr = px[i * 4] - pal[k][0], dg = px[i * 4 + 1] - pal[k][1], db = px[i * 4 + 2] - pal[k][2];
                int d = dr * dr * 3 + dg * dg * 4 + db * db * 2;
                if (d < bd) { bd = d; best = k; }
            }
            idx |= (uint32_t)best << (i * 2);
        }
    }
    put16(out, c0); put16(out + 2, c1); put32(out + 4, idx);
}
// DXT5's alpha block: 8 bytes (the two ends, then 16 three-bit indices)
inline void alphaBlock(const uint8_t* px, uint8_t* out) {
    int a0 = 0, a1 = 255;
    for (int i = 0; i < 16; i++) { int a = px[i * 4 + 3]; if (a > a0) a0 = a; if (a < a1) a1 = a; }
    out[0] = (uint8_t)a0; out[1] = (uint8_t)a1;
    uint64_t bits = 0;
    if (a0 != a1) {
        int pal[8]; pal[0] = a0; pal[1] = a1;
        for (int k = 1; k < 7; k++) pal[k + 1] = ((7 - k) * a0 + k * a1) / 7;
        for (int i = 0; i < 16; i++) {
            int a = px[i * 4 + 3], best = 0, bd = 999;
            for (int k = 0; k < 8; k++) { int d = abs(a - pal[k]); if (d < bd) { bd = d; best = k; } }
            bits |= (uint64_t)best << (i * 3);
        }
    }
    for (int k = 0; k < 6; k++) out[2 + k] = (uint8_t)(bits >> (k * 8));
}
// a whole level: w, h at least 4 (smaller levels are padded by repeating the edge). rgba: R G B A bytes
inline void compress(const uint8_t* rgba, int w, int h, bool alpha, uint8_t* out) {
    uint8_t blk[64];
    for (int by = 0; by < (h + 3) / 4; by++)
        for (int bx = 0; bx < (w + 3) / 4; bx++) {
            for (int y = 0; y < 4; y++)
                for (int x = 0; x < 4; x++) {
                    int sx = bx * 4 + x, sy = by * 4 + y;
                    if (sx >= w) sx = w - 1;
                    if (sy >= h) sy = h - 1;
                    memcpy(blk + (y * 4 + x) * 4, rgba + ((size_t)sy * w + sx) * 4, 4);
                }
            if (alpha) { alphaBlock(blk, out); out += 8; }
            colourBlock(blk, out); out += 8;
        }
}
inline size_t levelBytes(int w, int h, bool alpha) { return (size_t)((w + 3) / 4) * ((h + 3) / 4) * (alpha ? 16 : 8); }
}


namespace dxt {
// (the test) a DXT1 / DXT5 level back to R G B A bytes
inline void decompress(const uint8_t* in, int w, int h, bool alpha, uint8_t* rgba) {
    for (int by = 0; by < (h + 3) / 4; by++)
        for (int bx = 0; bx < (w + 3) / 4; bx++) {
            int al[8] = {255, 255, 255, 255, 255, 255, 255, 255}; uint64_t abits = 0;
            if (alpha) {
                al[0] = in[0]; al[1] = in[1];
                for (int k = 1; k < 7; k++) al[k + 1] = ((7 - k) * al[0] + k * al[1]) / 7;
                for (int k = 0; k < 6; k++) abits |= (uint64_t)in[2 + k] << (k * 8);
                in += 8;
            }
            uint16_t c0 = (uint16_t)(in[0] | in[1] << 8), c1 = (uint16_t)(in[2] | in[3] << 8);
            uint32_t idx = (uint32_t)in[4] | (uint32_t)in[5] << 8 | (uint32_t)in[6] << 16 | (uint32_t)in[7] << 24;
            in += 8;
            int p[4][3];
            from565(c0, p[0][0], p[0][1], p[0][2]); from565(c1, p[1][0], p[1][1], p[1][2]);
            for (int c = 0; c < 3; c++) {
                if (c0 > c1 || alpha) { p[2][c] = (2 * p[0][c] + p[1][c]) / 3; p[3][c] = (p[0][c] + 2 * p[1][c]) / 3; }
                else { p[2][c] = (p[0][c] + p[1][c]) / 2; p[3][c] = 0; }
            }
            for (int i = 0; i < 16; i++) {
                int x = bx * 4 + (i & 3), y = by * 4 + (i >> 2);
                if (x >= w || y >= h) continue;
                int k = (idx >> (i * 2)) & 3;
                uint8_t* o = rgba + ((size_t)y * w + x) * 4;
                o[0] = (uint8_t)p[k][0]; o[1] = (uint8_t)p[k][1]; o[2] = (uint8_t)p[k][2];
                o[3] = (uint8_t)(alpha ? al[(abits >> (i * 3)) & 7] : 255);
            }
        }
}
}
