// Clean HD lettering from a small picture of a word (xbr.h).
//
// Two of Hyllian's pixel-art scalers, ported from their GLSL shaders
// (shaders/xbr/ has the originals) to run once on the CPU:
//
// Super-xBR, Copyright (c) 2015 Hyllian - sergiogdb@gmail.com
// xBR level 2, Copyright (C) 2011-2016 Hyllian - sergiogdb@gmail.com
//
// Permission is hereby granted, free of charge, to any person obtaining a
// copy of this software and associated documentation files (the
// "Software"), to deal in the Software without restriction, including
// without limitation the rights to use, copy, modify, merge, publish,
// distribute, sublicense, and/or sell copies of the Software, and to permit
// persons to whom the Software is furnished to do so, subject to the
// following conditions:
//
// The above copyright notice and this permission notice shall be included
// in all copies or substantial portions of the Software.
//
// THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS
// OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF
// MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN
// NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM,
// DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR
// OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE
// USE OR OTHER DEALINGS IN THE SOFTWARE.
#include "xbr.h"
#include <math.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

// Pictures here are RGBA floats, 0..1, premultiplied; outside them is
// transparent black.
typedef struct { int w, h; float *p; } img_t;

static const float zero[4];

static const float *at(const img_t *m, int x, int y)
{
    return x < 0 || y < 0 || x >= m->w || y >= m->h ? zero : &m->p[((size_t)y * m->w + x) * 4];
}

static float clampf(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }

/* ---------------------------------------------------------------- */
/* Super-xBR: each 2x is three passes                                */
/* ---------------------------------------------------------------- */

enum { P0, P1, P2, P3, B, C, D, E, F, G, H, I, F4, I4, H5, I5, TAPS };

// Where each tap is: from the pixel for passes 0 and 2 (E at 0,0, I at 1,1),
// along two directions for pass 1.
static const int taps0[TAPS][2] = {
    { -1, -1 }, { 2, -1 }, { -1, 2 }, { 2, 2 }, { 0, -1 }, { 1, -1 }, { -1, 0 }, { 0, 0 },
    { 1, 0 }, { -1, 1 }, { 0, 1 }, { 1, 1 }, { 2, 0 }, { 2, 1 }, { 0, 2 }, { 1, 2 },
};
static const int taps1[TAPS][2] = {
    { -3, 0 }, { 0, -3 }, { 0, 3 }, { 3, 0 }, { -2, -1 }, { -1, -2 }, { -2, 1 }, { -1, 0 },
    { 0, -1 }, { -1, 2 }, { 0, 1 }, { 1, 0 }, { 1, -2 }, { 2, -1 }, { 1, 2 }, { 2, 1 },
};

typedef struct { float wp[6], weight1, weight2; } pass_t;
static const pass_t pass0 = { { 2, 1, -1, 4, -1, 1 }, 1.29633f / 10, 1.75068f / 20 };
static const pass_t pass1 = { { 8, 0, 0, 0, 0, 0 }, 1.75068f / 10, 1.29633f / 20 };
static const pass_t pass2 = { { 1, 0, 2, 3, -2, 1 }, 1.29633f / 10, 1.75068f / 20 };

// A new pixel from its taps: interpolated along the diagonal or the
// straight edge the taps show, no brighter or darker than the four
// nearest.
static void core(const float *const t[TAPS], const pass_t *ps, float *out)
{
    float y[TAPS];
    for (int k = 0; k < TAPS; k++) y[k] = (t[k][0] * 0.2126f + t[k][1] * 0.7152f + t[k][2] * 0.0722f) * 0.5f + t[k][3] * 0.5f;
#define DF(a, b) fabsf(y[a] - y[b])
    const float *wp = ps->wp;
#define D_WD(b0, b1, c0, c1, c2, d0, d1, d2, d3, e1, e2, e3, f2, f3)                                   \
    (wp[0] * (DF(c1, c2) + DF(c1, c0) + DF(e2, e1) + DF(e2, e3)) + wp[1] * (DF(d2, d3) + DF(d0, d1)) + \
     wp[2] * (DF(d1, d3) + DF(d0, d2)) + wp[3] * DF(d1, d2) + wp[4] * (DF(c0, c2) + DF(e1, e3)) +       \
     wp[5] * (DF(b0, b1) + DF(f2, f3)))
#define HV_WD(i1, i2, i3, i4, e1, e2, e3, e4)                                                   \
    (wp[3] * (DF(i1, i2) + DF(i3, i4)) + wp[0] * (DF(i1, e1) + DF(i2, e2) + DF(i3, e3) + DF(i4, e4)) + \
     wp[2] * (DF(i1, e2) + DF(i3, e4) + DF(e1, i2) + DF(e3, i4)))
    float d_edge = D_WD(D, B, G, E, C, P2, H, F, P1, H5, I, F4, I5, I4) - D_WD(C, F4, B, F, I4, P0, E, I, P3, D, H, I5, G, H5);
    float hv_edge = HV_WD(F, I, E, H, C, I5, B, H5) - HV_WD(E, F, H, I, D, F4, G, I4);
#undef D_WD
#undef HV_WD
#undef DF
    float s = clampf(fabsf(d_edge) / 0.6f, 0, 1), es = s * s * (3 - 2 * s);
    float w1 = ps->weight1, w2 = ps->weight2;
    for (int c = 0; c < 4; c++) {
#define T(k) t[k][c]
        float c1 = -w1 * T(P2) + (w1 + 0.5f) * T(H) + (w1 + 0.5f) * T(F) - w1 * T(P1);
        float c2 = -w1 * T(P0) + (w1 + 0.5f) * T(E) + (w1 + 0.5f) * T(I) - w1 * T(P3);
        float c3 = -w2 * (T(D) + T(G)) + (w2 + 0.25f) * (T(E) + T(H)) + (w2 + 0.25f) * (T(F) + T(I)) - w2 * (T(F4) + T(I4));
        float c4 = -w2 * (T(C) + T(B)) + (w2 + 0.25f) * (T(F) + T(E)) + (w2 + 0.25f) * (T(I) + T(H)) - w2 * (T(I5) + T(H5));
        float v = (d_edge >= 0 ? c2 : c1) * es + (hv_edge >= 0 ? c4 : c3) * (1 - es);
        float lo = fminf(fminf(T(E), T(F)), fminf(T(H), T(I))), hi = fmaxf(fmaxf(T(E), T(F)), fmaxf(T(H), T(I)));
#undef T
        out[c] = clampf(v, lo, hi);
    }
}

// Twice the size. Pass 0 makes the centre of each 2x2 block, pass 1 the
// other two new pixels, pass 2 goes over every pixel again.
static bool x2(const img_t *in, img_t *out)
{
    int w = in->w * 2, h = in->h * 2;
    img_t g = { w, h, calloc((size_t)w * h, 16) };
    *out = (img_t){ w, h, calloc((size_t)w * h, 16) };
    if (!g.p || !out->p) { free(g.p); free(out->p); return false; }
    const float *t[TAPS];
    for (int y = 0; y < in->h; y++)
        for (int x = 0; x < in->w; x++) {
            memcpy(&g.p[((size_t)(2 * y) * w + 2 * x) * 4], at(in, x, y), 16);
            for (int k = 0; k < TAPS; k++) t[k] = at(in, x + taps0[k][0], y + taps0[k][1]);
            core(t, &pass0, &g.p[((size_t)(2 * y + 1) * w + 2 * x + 1) * 4]);
        }
    img_t m = { w, h, malloc((size_t)w * h * 16) };
    if (!m.p) { free(g.p); free(out->p); return false; }
    memcpy(m.p, g.p, (size_t)w * h * 16);
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            if ((x & 1) == (y & 1)) continue;
            int g1x = x & 1, g1y = y & 1, g2x = g1y, g2y = g1x;     // (1,0),(0,1) or (0,1),(1,0)
            for (int k = 0; k < TAPS; k++)
                t[k] = at(&g, x + taps1[k][0] * g1x + taps1[k][1] * g2x, y + taps1[k][0] * g1y + taps1[k][1] * g2y);
            core(t, &pass1, &m.p[((size_t)y * w + x) * 4]);
        }
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            for (int k = 0; k < TAPS; k++) t[k] = at(&m, x + taps0[k][0] - 1, y + taps0[k][1] - 1);
            core(t, &pass2, &out->p[((size_t)y * w + x) * 4]);
        }
    free(g.p);
    free(m.p);
    return true;
}

/* ---------------------------------------------------------------- */
/* xBR level 2 (corner C, smooth tips): any scale                    */
/* ---------------------------------------------------------------- */

static const float Ao[4] = { 1, -1, -1, 1 }, Bo[4] = { 1, 1, -1, -1 }, Co[4] = { 1.5f, 0.5f, -0.5f, 0.5f };
static const float Ax[4] = { 1, -1, -1, 1 }, Bx[4] = { 0.5f, 2, -0.5f, -2 }, Cx[4] = { 1, 1, -0.5f, 0 };
static const float Ay[4] = { 1, -1, -1, 1 }, By[4] = { 2, 0.5f, -2, -0.5f }, Cy[4] = { 2, 0, -1, 0.5f };

static float lv2_luma(const float *p) { return p[0] * 14.352f + p[1] * 28.176f + p[2] * 5.472f - 48 * (1 - p[3]); }

// The alpha of the picture s times the size: its edges straight or at 30,
// 45 or 60 degrees, as xBR finds them.
static float *lv2_alpha(const img_t *in, int s)
{
    int W = in->w * s;
    float *out = malloc((size_t)W * in->h * s * sizeof *out);
    if (!out) return NULL;
    for (int sy = 0; sy < in->h; sy++)
        for (int sx = 0; sx < in->w; sx++) {
#define PX(dx, dy) at(in, sx + (dx), sy + (dy))
#define Y(dx, dy) lv2_luma(PX(dx, dy))
            float vA1 = Y(-1, -2), vB1 = Y(0, -2), vC1 = Y(1, -2), vA = Y(-1, -1), vB = Y(0, -1), vC = Y(1, -1);
            float vD = Y(-1, 0), vE = Y(0, 0), vF = Y(1, 0), vG = Y(-1, 1), vH = Y(0, 1), vI = Y(1, 1);
            float vG5 = Y(-1, 2), vH5 = Y(0, 2), vI5 = Y(1, 2), vA0 = Y(-2, -1), vD0 = Y(-2, 0), vG0 = Y(-2, 1);
            float vC4 = Y(2, -1), vF4 = Y(2, 0), vI4 = Y(2, 1);
            // the four directions at once, as the shader's vectors
            float b[4] = { vB, vD, vH, vF }, c[4] = { vC, vA, vG, vI };
            float d[4] = { b[1], b[2], b[3], b[0] }, f[4] = { b[3], b[0], b[1], b[2] };
            float g[4] = { c[2], c[3], c[0], c[1] }, h[4] = { b[2], b[3], b[0], b[1] }, i[4] = { c[3], c[0], c[1], c[2] };
            float i4[4] = { vI4, vC1, vA0, vG5 }, i5[4] = { vI5, vC4, vA1, vG0 }, h5[4] = { vH5, vF4, vB1, vD0 };
            float f4[4] = { h5[1], h5[2], h5[3], h5[0] }, e = vE;
            float edr[4], edri[4], edr_l[4], edr_u[4], px[4];
            for (int k = 0; k < 4; k++) {
#define EQ(a, b2) (fabsf((a) - (b2)) <= 15.0f)
                float irlv0 = (e != f[k]) * (e != h[k]);
                float irlv1 = irlv0 * ((!EQ(f[k], b[k]) && !EQ(f[k], c[k])) + (!EQ(h[k], d[k]) && !EQ(h[k], g[k])) +
                                       EQ(e, i[k]) * ((!EQ(f[k], f4[k]) && !EQ(f[k], i4[k])) + (!EQ(h[k], h5[k]) && !EQ(h[k], i5[k]))) +
                                       EQ(e, g[k]) + EQ(e, c[k]));
#undef EQ
                float irlv2l = (e != g[k]) * (d[k] != g[k]), irlv2u = (e != c[k]) * (b[k] != c[k]);
                float wd1 = fabsf(e - c[k]) + fabsf(e - g[k]) + fabsf(i[k] - h5[k]) + fabsf(i[k] - f4[k]) + 4 * fabsf(h[k] - f[k]);
                float wd2 = fabsf(h[k] - d[k]) + fabsf(h[k] - i5[k]) + fabsf(f[k] - i4[k]) + fabsf(f[k] - b[k]) + 4 * fabsf(e - i[k]);
                edri[k] = (wd2 >= wd1) * irlv0;
                edr[k] = (wd2 >= wd1 + 0.1f) * (irlv1 >= 0.5f);
                edr_l[k] = (fabsf(h[k] - c[k]) >= 2 * fabsf(f[k] - g[k])) * irlv2l * edr[k];
                edr_u[k] = (fabsf(f[k] - g[k]) >= 2 * fabsf(h[k] - c[k])) * irlv2u * edr[k];
                px[k] = fabsf(e - h[k]) >= fabsf(e - f[k]);
            }
            const float *pE = PX(0, 0), *pF = PX(1, 0), *pH = PX(0, 1), *pB = PX(0, -1), *pD = PX(-1, 0);
#undef Y
#undef PX
            for (int oy = 0; oy < s; oy++)
                for (int ox = 0; ox < s; ox++) {
                    float fy = (oy + 0.5f) / s, fx = (ox + 0.5f) / s, delta = 1.0f / s, mx[4];
                    for (int k = 0; k < 4; k++) {
                        float dl = (k & 1 ? 1.0f : 0.5f) / s, du = (k & 1 ? 0.5f : 1.0f) / s;
                        float f45 = Ao[k] * fy + Bo[k] * fx, fl = Ax[k] * fy + Bx[k] * fx, fu = Ay[k] * fy + By[k] * fx;
                        float fx45i = edri[k] * clampf((f45 + delta - Co[k] - 0.25f) / (2 * delta), 0, 1);
                        float fx45 = edr[k] * clampf((f45 + delta - Co[k]) / (2 * delta), 0, 1);
                        float fx30 = edr_l[k] * clampf((fl + dl - Cx[k]) / (2 * dl), 0, 1);
                        float fx60 = edr_u[k] * clampf((fu + du - Cy[k]) / (2 * du), 0, 1);
                        mx[k] = fmaxf(fmaxf(fx30, fx60), fmaxf(fx45, fx45i));
                    }
                    float r1[4], r2[4], d1 = 0, d2 = 0;
                    for (int c2 = 0; c2 < 4; c2++) {
                        float a = pE[c2] + ((pH[c2] + (pF[c2] - pH[c2]) * px[0]) - pE[c2]) * mx[0];
                        r1[c2] = a + ((pB[c2] + (pD[c2] - pB[c2]) * px[2]) - a) * mx[2];
                        a = pE[c2] + ((pF[c2] + (pB[c2] - pF[c2]) * px[1]) - pE[c2]) * mx[1];
                        r2[c2] = a + ((pD[c2] + (pH[c2] - pD[c2]) * px[3]) - a) * mx[3];
                        d1 += fabsf(pE[c2] - r1[c2]);
                        d2 += fabsf(pE[c2] - r2[c2]);
                    }
                    out[(size_t)(sy * s + oy) * W + sx * s + ox] = clampf(d2 >= d1 ? r2[3] : r1[3], 0, 1);
                }
        }
    return out;
}

/* ---------------------------------------------------------------- */

// A Gaussian blur of the colours (rgb of 4 floats a pixel), for sharpening.
static bool blur(const float *src, float *dst, int w, int h, float sigma)
{
    int r = (int)ceilf(sigma * 3);
    float *k = malloc(sizeof *k * (size_t)(2 * r + 1)), *tmp = malloc((size_t)w * h * 16), sum = 0;
    if (!k || !tmp) { free(k); free(tmp); return false; }
    for (int i = -r; i <= r; i++) sum += k[i + r] = expf(-(float)(i * i) / (2 * sigma * sigma));
    for (int i = 0; i <= 2 * r; i++) k[i] /= sum;
    for (int pass = 0; pass < 2; pass++) {
        const float *in = pass ? tmp : src;
        float *out = pass ? dst : tmp;
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++) {
                float acc[3] = { 0 };
                for (int i = -r; i <= r; i++) {
                    int u = pass ? x : x + i, v = pass ? y + i : y;     // edges: the nearest pixel
                    u = u < 0 ? 0 : u >= w ? w - 1 : u;
                    v = v < 0 ? 0 : v >= h ? h - 1 : v;
                    for (int c = 0; c < 3; c++) acc[c] += in[((size_t)v * w + u) * 4 + c] * k[i + r];
                }
                memcpy(&out[((size_t)y * w + x) * 4], acc, 12);
            }
    }
    free(k);
    free(tmp);
    return true;
}

uint8_t *xbr_lettering(const uint8_t *rgba, int w, int h)
{
    img_t m = { w, h, malloc((size_t)w * h * 16) };
    if (!m.p) return NULL;
    for (size_t i = 0; i < (size_t)w * h; i++) {
        float a = rgba[i * 4 + 3] / 255.0f;
        for (int c = 0; c < 3; c++) m.p[i * 4 + c] = rgba[i * 4 + c] / 255.0f * a;
        m.p[i * 4 + 3] = a;
    }
    float *alpha = lv2_alpha(&m, XBR_SCALE);
    if (!alpha) { free(m.p); return NULL; }
    for (int s = 1; s < XBR_SCALE; s *= 2) {
        img_t big;
        bool ok = x2(&m, &big);
        free(m.p);
        m = ok ? big : (img_t){ 0, 0, NULL };
        if (!ok) break;
    }
    int W = w * XBR_SCALE, H = h * XBR_SCALE;
    float *soft = m.p ? malloc((size_t)W * H * 16) : NULL;
    uint8_t *out = soft ? malloc((size_t)W * H * 4) : NULL;
    if (!out) { free(alpha); free(m.p); free(soft); return NULL; }
    // Super-xBR's colours, straight (black where it has none)
    for (size_t i = 0; i < (size_t)W * H; i++) {
        float a = m.p[i * 4 + 3];
        for (int c = 0; c < 3; c++) m.p[i * 4 + c] = a > 1e-4f ? clampf(m.p[i * 4 + c] / a, 0, 1) : 0;
    }
    // a light unsharp mask: the shading's highlights keep their snap
    if (!blur(m.p, soft, W, H, XBR_SCALE * 0.66f)) memcpy(soft, m.p, (size_t)W * H * 16);
    for (size_t i = 0; i < (size_t)W * H; i++) {
        for (int c = 0; c < 3; c++) {
            float v = m.p[i * 4 + c] + 0.5f * (m.p[i * 4 + c] - soft[i * 4 + c]);
            out[i * 4 + c] = (uint8_t)(clampf(v, 0, 1) * 255 + 0.5f);
        }
        out[i * 4 + 3] = (uint8_t)(alpha[i] * 255 + 0.5f);
    }
    free(alpha);
    free(m.p);
    free(soft);
    return out;
}
