// Chrome lettering in HD (chrome.h).
//
// The shapes of the picture's facets are made big with Hyllian's xBR level
// 2 pixel-art scaler, ported from its GLSL shader (shaders/xbr/ has the
// original) to run once on the CPU:
//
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
#include "chrome.h"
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
/* The chrome                                                        */
/* ---------------------------------------------------------------- */

#define S CHROME_SCALE
static const float bands[CHROME_BANDS - 1] = { 70, 140, 200 };    // brightness where each band starts

// A Gaussian blur of a w x h picture of floats, in place; edges: the
// nearest pixel.
static bool blur(float *a, int w, int h, float sigma)
{
    int r = (int)(sigma * 3);
    float *k = malloc(sizeof *k * (size_t)(2 * r + 1)), *tmp = malloc(sizeof *tmp * (size_t)w * h), sum = 0;
    if (!k || !tmp) { free(k); free(tmp); return false; }
    for (int i = -r; i <= r; i++) sum += k[i + r] = expf(-(float)(i * i) / (2 * sigma * sigma));
    for (int i = 0; i <= 2 * r; i++) k[i] /= sum;
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            float acc = 0;
            for (int i = -r; i <= r; i++) acc += a[(size_t)(y + i < 0 ? 0 : y + i >= h ? h - 1 : y + i) * w + x] * k[i + r];
            tmp[(size_t)y * w + x] = acc;
        }
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            float acc = 0;
            for (int i = -r; i <= r; i++) acc += tmp[(size_t)y * w + (x + i < 0 ? 0 : x + i >= w ? w - 1 : x + i)] * k[i + r];
            a[(size_t)y * w + x] = acc;
        }
    free(k);
    free(tmp);
    return true;
}

// Squared distance along one line to the nearest zero of f (Felzenszwalb
// and Huttenlocher's lower envelope of parabolas). In doubles: "far" is
// 1e10, which a square added to it must not get lost in.
static void edt1(const double *f, double *d, int n, int *v, double *z)
{
    int k = 0;
    v[0] = 0;
    z[0] = -HUGE_VAL;
    z[1] = HUGE_VAL;
    for (int q = 1; q < n; q++) {
        double s;
        for (;;) {
            s = ((f[q] + (double)q * q) - (f[v[k]] + (double)v[k] * v[k])) / (2.0 * q - 2.0 * v[k]);
            if (s > z[k]) break;
            k--;                        // never past 0: z[0] is -infinity
        }
        k++;
        v[k] = q;
        z[k] = s;
        z[k + 1] = HUGE_VAL;
    }
    k = 0;
    for (int q = 0; q < n; q++) {
        while (z[k + 1] < q) k++;
        d[q] = (double)(q - v[k]) * (q - v[k]) + f[v[k]];
    }
}

// How far each pixel where m > 0.5 is from the nearest one where it isn't.
static float *distance(const float *m, int w, int h)
{
    int n = w > h ? w : h;
    double *sq = malloc(sizeof *sq * (size_t)w * h), *f = calloc((size_t)n, sizeof *f), *o = malloc(sizeof *o * n), *z = malloc(sizeof *z * (n + 1));
    int *v = malloc(sizeof *v * n);
    float *d = malloc(sizeof *d * (size_t)w * h);
    if (sq && f && o && z && v && d) {
        for (size_t i = 0; i < (size_t)w * h; i++) sq[i] = m[i] > 0.5f ? 1e10 : 0;
        for (int x = 0; x < w; x++) {
            for (int y = 0; y < h; y++) f[y] = sq[(size_t)y * w + x];
            edt1(f, o, h, v, z);
            for (int y = 0; y < h; y++) sq[(size_t)y * w + x] = o[y];
        }
        for (int y = 0; y < h; y++) {
            edt1(&sq[(size_t)y * w], o, w, v, z);
            for (int x = 0; x < w; x++) d[(size_t)y * w + x] = (float)sqrt(o[x]);
        }
    } else {
        free(d);
        d = NULL;
    }
    free(sq); free(f); free(o); free(z); free(v);
    return d;
}

// The band's pixels (1) made big: xBR's edges, rounded off a little, with
// a soft edge a pixel or two wide.
static float *big(const uint8_t *m, int w, int h)
{
    img_t in = { w, h, calloc((size_t)w * h, 16) };
    if (!in.p) return NULL;
    for (size_t i = 0; i < (size_t)w * h; i++)
        if (m[i]) for (int c = 0; c < 4; c++) in.p[i * 4 + c] = 1;
    float *a = lv2_alpha(&in, S);
    free(in.p);
    if (!a || !blur(a, w * S, h * S, 1.5f)) { free(a); return NULL; }
    for (size_t i = 0; i < (size_t)w * h * S * S; i++) a[i] = clampf((a[i] - 0.5f) * 2.2f + 0.5f, 0, 1);
    return a;
}

// Lone pixels of a band go, and lone holes in it inside the band under it
// are filled (four neighbours).
static void tidy(uint8_t *m, const uint8_t *under, int w, int h)
{
    uint8_t *was = malloc((size_t)w * h);
    if (!was) return;
    memcpy(was, m, (size_t)w * h);
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            int n = (x > 0 && was[y * w + x - 1]) + (x < w - 1 && was[y * w + x + 1]) +
                    (y > 0 && was[(y - 1) * w + x]) + (y < h - 1 && was[(y + 1) * w + x]);
            uint8_t *p = &m[y * w + x];
            *p = (*p && n) || (!*p && under[y * w + x] && n == 4);
            *p = *p && under[y * w + x];
        }
    free(was);
}

static void colour_at(const chrome_stop_t *st, float t, float *rgb)
{
    int i = 0;
    while (i + 1 < CHROME_STOPS && st[i + 1].rgb && st[i + 1].at < t) i++;
    const chrome_stop_t *a = &st[i], *b = i + 1 < CHROME_STOPS && st[i + 1].rgb ? &st[i + 1] : a;
    float f = b->at > a->at ? clampf((t - a->at) / (b->at - a->at), 0, 1) : 0;
    for (int c = 0; c < 3; c++) {
        float ca = (float)(a->rgb >> (16 - 8 * c) & 255), cb = (float)(b->rgb >> (16 - 8 * c) & 255);
        rgb[c] = ca + (cb - ca) * f;
    }
}

// A picture's own chrome colours: each band's mean colour at a few heights
// down the faces (v 0 at their top, 1 at their bottom), so gold stays gold
// and a horizon in it stays where it was. A band with no pixels of its own
// takes the colours of the one under it (or over it).
static void own_stops(const uint8_t *rgba, int w, int h, uint8_t *const *m, int pw, int top, int bot,
                      chrome_stop_t st[CHROME_BANDS][CHROME_STOPS])
{
    double sum[CHROME_BANDS][CHROME_STOPS][4];
    memset(sum, 0, sizeof sum);
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            size_t i = (size_t)(y + 1) * pw + x + 1;
            int b = CHROME_BANDS - 1;
            while (b >= 0 && !m[b][i]) b--;
            if (b < 0) continue;
            const uint8_t *p = &rgba[((size_t)y * w + x) * 4];
            float v = clampf(((float)y + 1.5f - top) / (float)(bot - top), 0, 1) * (CHROME_STOPS - 1);
            for (int k = 0; k < CHROME_STOPS; k++) {
                double wt = 1 - fabs(v - k);
                if (wt <= 0) continue;
                for (int c = 0; c < 3; c++) sum[b][k][c] += wt * p[c];
                sum[b][k][3] += wt;
            }
        }
    memset(st, 0, sizeof(chrome_stop_t) * CHROME_BANDS * CHROME_STOPS);
    int have[CHROME_BANDS] = { 0 };
    for (int b = 0; b < CHROME_BANDS; b++)
        for (int k = 0; k < CHROME_STOPS; k++) {
            if (sum[b][k][3] < 0.5) continue;
            uint32_t rgb = 0;
            for (int c = 0; c < 3; c++) rgb = rgb << 8 | (uint32_t)(sum[b][k][c] / sum[b][k][3] + 0.5);
            st[b][have[b]++] = (chrome_stop_t){ (float)k / (CHROME_STOPS - 1), rgb ? rgb : 1 };  // 0 ends a list
        }
    for (int b = 1; b < CHROME_BANDS; b++)
        if (!have[b] && have[b - 1]) { memcpy(st[b], st[b - 1], sizeof st[b]); have[b] = 1; }
    for (int b = CHROME_BANDS - 2; b >= 0; b--)
        if (!have[b] && have[b + 1]) { memcpy(st[b], st[b + 1], sizeof st[b]); have[b] = 1; }
}

uint8_t *chrome_lettering(const uint8_t *rgba, int w, int h, const chrome_stop_t stops[CHROME_BANDS][CHROME_STOPS])
{
    // a pixel of room round it, for the scaler and the blur
    int pw = w + 2, ph = h + 2, W = pw * S, H = ph * S;
    uint8_t *m[CHROME_BANDS] = { 0 };
    float *a[CHROME_BANDS] = { 0 }, *inside = NULL, *edge = NULL;
    uint8_t *out = NULL;
    bool ok = true;
    for (int b = 0; b < CHROME_BANDS; b++) ok = ok && (m[b] = calloc((size_t)pw * ph, 1));
    // the bands: the picture, then where it is at least so bright
    for (int y = 0; y < h && ok; y++)
        for (int x = 0; x < w; x++) {
            const uint8_t *p = &rgba[((size_t)y * w + x) * 4];
            float lum = p[0] * 0.2126f + p[1] * 0.7152f + p[2] * 0.0722f;
            size_t i = (size_t)(y + 1) * pw + x + 1;
            m[0][i] = p[3] != 0;
            for (int b = 1; b < CHROME_BANDS; b++) m[b][i] = p[3] && lum >= bands[b - 1];
        }
    for (int b = 1; b < CHROME_BANDS && ok; b++) tidy(m[b], m[b - 1], pw, ph);
    // the letters' faces, top to bottom: the rows of the faces' band
    int top = ph, bot = 0;
    for (int y = 0; y < ph && ok; y++)
        for (int x = 0; x < pw; x++)
            if (m[2][y * pw + x]) { if (y < top) top = y; bot = y + 1; }
    if (bot <= top) { top = 0; bot = ph; }
    chrome_stop_t own[CHROME_BANDS][CHROME_STOPS];
    if (!stops && ok) {
        own_stops(rgba, w, h, m, pw, top, bot, own);
        stops = (const chrome_stop_t (*)[CHROME_STOPS])own;
    }
    for (int b = 0; b < CHROME_BANDS && ok; b++) {
        ok = (a[b] = big(m[b], pw, ph)) != NULL;
        for (size_t i = 0; ok && b && i < (size_t)W * H; i++) a[b][i] = fminf(a[b][i], a[b - 1][i]);
    }
    ok = ok && (inside = distance(a[1], W, H)) && (edge = distance(a[0], W, H)) && (out = malloc((size_t)w * h * S * S * 4));
    // a small bevel round the light facets, lit from the top left
    const float rim = 3;
    for (size_t i = 0; ok && i < (size_t)W * H; i++) inside[i] = fminf(inside[i] / rim, 1);
    ok = ok && blur(inside, W, H, 0.8f);
    for (int y = S; ok && y < H - S; y++) {
        float v = ((float)y - top * S) / (float)((bot - top) * S), band[CHROME_BANDS][3];
        for (int b = 0; b < CHROME_BANDS; b++) colour_at(stops[b], v, band[b]);
        for (int x = S; x < W - S; x++) {
            size_t i = (size_t)y * W + x;
            float col[3];
            memcpy(col, band[0], sizeof col);
            for (int b = 1; b < CHROME_BANDS; b++)
                for (int c = 0; c < 3; c++) col[c] += (band[b][c] - col[c]) * a[b][i];
            float gx = (inside[i + 1] - inside[i - 1]) / 2, gy = (inside[i + W] - inside[i - W]) / 2;
            float lit = clampf(-(gx * 0.6f + gy * 0.8f) * rim, -1, 1);
            float dark = 1 - 0.45f * clampf(1 - edge[i] / 2, 0, 1);    // a thin dark line round it all
            uint8_t *o = &out[((size_t)(y - S) * w * S + x - S) * 4];
            for (int c = 0; c < 3; c++) {
                float v2 = lit < 0 ? col[c] * (1 + 0.35f * lit) : col[c] + (255 - col[c]) * 0.55f * lit;
                o[c] = (uint8_t)(clampf(v2 * dark, 0, 255) + 0.5f);
            }
            o[3] = (uint8_t)(a[0][i] * 255 + 0.5f);
        }
    }
    for (int b = 0; b < CHROME_BANDS; b++) { free(m[b]); free(a[b]); }
    free(inside);
    free(edge);
    if (!ok) { free(out); return NULL; }
    return out;
}
