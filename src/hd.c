// HD sprites, the emulation side: draw lists and erasing (see hd.h).
#include "hd.h"
#include "game.h"
#include "mem.h"
#include "sprites.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_DRAWS 250               // the cover map holds orders up to 254
#define POOL (4u << 20)             // snapshot pixels per list

typedef struct {
    uint64_t hash;
    uint16_t palette[128];
    float x0, y0, x1, y1;
    bool mirrored, plain;
    int clip_x0, clip_y0, clip_x1, clip_y1;
    int rx, ry, rw, rh;             // the snapshot rectangle
    uint32_t under, after;          // where its pixels are in the pool; after: NONE until taken
} draw_t;

#define NONE 0xffffffffu

typedef struct {
    draw_t d[MAX_DRAWS];
    int n;
    uint32_t used;
    bool presented, full;
    uint16_t *pool;
} list_t;

static list_t lists[2], shown;
static int shown_buffer = -1;
static bool on;
static char pack[1024];

// The sprite's colour indices at its own size (255 = transparent), the right
// way up, with the colours spread a little into the transparent pixels, so
// the HD art's soft edges get recoloured too.
typedef struct { uint64_t hash; int w, h; uint8_t *px; } index_t;
#define INDEX_SLOTS 8192
static index_t *indices;

static const index_t *index_of(uint64_t hash)
{
    uint32_t i = (uint32_t)(hash >> 51);
    while (indices[i].hash && indices[i].hash != hash) i = (i + 1) & (INDEX_SLOTS - 1);
    return indices[i].hash ? &indices[i] : NULL;
}

static void make_index(const sprite_draw_t *d)
{
    uint32_t i = (uint32_t)(d->hash >> 51);
    int tries = 0;
    while (indices[i].hash && indices[i].hash != d->hash) {
        i = (i + 1) & (INDEX_SLOTS - 1);
        if (++tries == INDEX_SLOTS / 2) return;     // full
    }
    if (indices[i].hash) return;
    int w = d->w, h = d->h;
    uint8_t *px = malloc((size_t)w * h);
    memset(px, 255, (size_t)w * h);
    const uint8_t *p = d->data + 8;
    for (int y = h - 1; y >= 0; y--) {              // rows are stored bottom first
        const uint8_t *end = p + p[0];
        p++;
        int x = 0;
        while (p + 3 <= end) {
            int skip = p[1], count = p[2];
            p += 3;
            x += skip;
            for (int k = 0; k < count && p + k < end; k++)
                if (x + k >= 0 && x + k < w) px[y * w + x + k] = p[k] >> 1;
            p += count;
            x += count;
        }
        p = end;
    }
    for (int pass = 0; pass < 2; pass++) {          // spread into transparent neighbours
        uint8_t *nx = malloc((size_t)w * h);
        memcpy(nx, px, (size_t)w * h);
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++) {
                if (px[y * w + x] != 255) continue;
                if (x > 0 && px[y * w + x - 1] != 255) nx[y * w + x] = px[y * w + x - 1];
                else if (x < w - 1 && px[y * w + x + 1] != 255) nx[y * w + x] = px[y * w + x + 1];
                else if (y > 0 && px[(y - 1) * w + x] != 255) nx[y * w + x] = px[(y - 1) * w + x];
                else if (y < h - 1 && px[(y + 1) * w + x] != 255) nx[y * w + x] = px[(y + 1) * w + x];
            }
        free(px);
        px = nx;
    }
    indices[i] = (index_t){ d->hash, w, h, px };
}

static const uint16_t *buffer_pixels(int b) { return (const uint16_t *)&ram0[b ? 0x58000 : 0x30000]; }

static void snap(list_t *l, int b, const draw_t *d, uint32_t at)
{
    const uint16_t *fb = buffer_pixels(b);
    for (int y = 0; y < d->rh; y++)
        memcpy(&l->pool[at + (uint32_t)(y * d->rw)], &fb[(d->ry + y) * 320 + d->rx], (size_t)d->rw * 2);
}

static void take_after(list_t *l, int b)
{
    if (!l->n) return;
    draw_t *d = &l->d[l->n - 1];
    if (d->after != NONE) return;
    uint32_t sz = (uint32_t)(d->rw * d->rh);
    if (l->used + sz > POOL) { l->full = true; return; }
    d->after = l->used;
    l->used += sz;
    snap(l, b, d, d->after);
}

static int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

// Could the draw have written this pixel? Its shape, a little spread: what
// else changed in its rectangle before the next draw was some other code's.
static bool covers(const draw_t *d, const index_t *ix, int px, int py)
{
    float u = (px + 0.5f - d->x0) * ix->w / (d->x1 - d->x0), v = (py + 0.5f - d->y0) * ix->h / (d->y1 - d->y0);
    if (u < 0 || v < 0 || u >= ix->w || v >= ix->h) return false;
    int x = (int)u, y = (int)v;
    if (d->mirrored) x = ix->w - 1 - x;
    return ix->px[y * ix->w + x] != 255;
}

static void on_draw(const sprite_draw_t *s)
{
    list_t *l = &lists[s->buffer];
    if (l->presented) { l->n = 0; l->used = 0; l->presented = l->full = false; }
    take_after(l, s->buffer);
    if (l->n == MAX_DRAWS || l->full) { l->full = true; return; }
    draw_t *d = &l->d[l->n];
    memset(d, 0, sizeof *d);
    d->hash = s->hash;
    memcpy(d->palette, s->palette, sizeof d->palette);
    d->mirrored = s->mirrored;
    d->plain = (s->mode & 0xff0) == 0 && !s->upside_down;
    // where the blitter puts it: the origin less the scaled origin offset;
    // rows are drawn upwards from the bottom one
    double sx = s->sx / 4096.0, sy = s->sy / 4096.0, ox = s->x / 4096.0;
    double yb = (s->y + (double)(s->oy - s->y_adjust) * s->sy) / 4096.0;
    d->x0 = (float)(s->mirrored ? ox + s->ox * sx - s->w * sx : ox - s->ox * sx);
    d->x1 = (float)(d->x0 + s->w * sx);
    d->y1 = (float)(yb + 1.0);
    d->y0 = (float)(d->y1 - s->h * sy);
    d->clip_x0 = s->clip_x0; d->clip_x1 = s->clip_x1; d->clip_y0 = s->clip_y0; d->clip_y1 = s->clip_y1;
    // the snapshot: around where it goes; generous for the others (shadows,
    // upside down), which are placed differently and only need to cover
    int x0, x1, y0, y1;
    if (d->plain) {
        x0 = (int)d->x0 - 2; x1 = (int)d->x1 + 3; y0 = (int)d->y0 - 2; y1 = (int)d->y1 + 3;
    } else {
        double reach = (abs(s->ox) + s->w) * sx + 4, up = (abs(s->oy) + abs(s->y_adjust) + s->h) * (sy > 1 ? sy : 1) + 4;
        x0 = (int)(ox - reach); x1 = (int)(ox + reach) + 1;
        y0 = (int)(s->y / 4096.0 - up); y1 = (int)(s->y / 4096.0 + up) + 1;
    }
    x0 = clampi(x0, clampi(s->clip_x0, 0, 320), 320); x1 = clampi(x1, 0, clampi(s->clip_x1, 0, 320));
    y0 = clampi(y0, clampi(s->clip_y0, 0, 240), 240); y1 = clampi(y1, 0, clampi(s->clip_y1, 0, 240));
    if (x1 <= x0 || y1 <= y0) return;               // nothing of it can show
    d->rx = x0; d->ry = y0; d->rw = x1 - x0; d->rh = y1 - y0;
    uint32_t sz = (uint32_t)(d->rw * d->rh);
    if (l->used + sz > POOL) { l->full = true; return; }
    d->under = l->used;
    d->after = NONE;
    l->used += sz;
    snap(l, s->buffer, d, d->under);
    if (d->plain) make_index(s);
    l->n++;
}

void hd_vblank(int b)
{
    if (!on) return;
    list_t *l = &lists[b];
    if (l->presented) {                             // nothing new drawn into it
        if (shown_buffer != b) shown.n = 0;         // and it isn't what was shown: unknown
        return;
    }
    take_after(l, b);
    shown.n = l->full ? 0 : l->n;
    memcpy(shown.d, l->d, sizeof l->d[0] * (size_t)shown.n);
    memcpy(shown.pool, l->pool, (size_t)l->used * 2);
    shown.used = l->used;
    shown_buffer = b;
    l->presented = true;
}

bool hd_init(const char *pack_dir)
{
    if (on || !pack_dir || !*pack_dir) return on;
    snprintf(pack, sizeof pack, "%s", pack_dir);
    for (int i = 0; i < 2; i++) lists[i].pool = malloc(POOL * 2);
    shown.pool = malloc(POOL * 2);
    indices = calloc(INDEX_SLOTS, sizeof *indices);
    on = sprites_watch(on_draw);
    if (on) fprintf(stderr, "hd: sprites from %s\n", pack);
    return on;
}

bool hd_enabled(void) { return on; }
const char *hd_pack_dir(void) { return pack; }

static uint32_t xrgb(uint16_t p)
{
    uint32_t r = (p & 31), g = (p >> 5) & 31, b = (p >> 10) & 31;
    return (r << 19 | (r >> 2) << 16) | (g << 11 | (g >> 2) << 8) | (b << 3 | b >> 2);
}

int hd_prepare(uint32_t *picture, uint8_t *cover, hd_item_t *items, int max,
               bool (*ready)(uint64_t, const uint8_t *, int, int))
{
    static uint16_t k[320 * 240];
    static uint8_t last[320 * 240];               // 1 + the last draw that wrote a pixel
    const uint16_t *f = video_base();
    memcpy(k, f, sizeof k);
    memset(cover, 0, 320 * 240);
    memset(last, 0, sizeof last);
    int n = on ? shown.n : 0;
    bool hd[MAX_DRAWS];
    const index_t *ixs[MAX_DRAWS];
    for (int i = 0; i < n; i++) {
        const draw_t *d = &shown.d[i];
        const index_t *ix = d->plain && d->after != NONE ? index_of(d->hash) : NULL;
        hd[i] = ix && ready(d->hash, ix->px, ix->w, ix->h);
        ixs[i] = ix;
        if (d->after == NONE) continue;
        const uint16_t *u = &shown.pool[d->under], *a = &shown.pool[d->after];
        for (int y = 0; y < d->rh; y++)
            for (int x = 0; x < d->rw; x++) {
                int j = y * d->rw + x;
                if (u[j] == a[j]) continue;
                if (hd[i] && !covers(d, ix, d->rx + x, d->ry + y)) continue;
                int p = (d->ry + y) * 320 + d->rx + x;
                last[p] = (uint8_t)(i + 1);
                if (!hd[i]) cover[p] = (uint8_t)(i + 1);
            }
    }
    // something other than the blitter drew over the last draw there
    for (int p = 0; p < 320 * 240; p++) {
        if (!last[p]) continue;
        const draw_t *d = &shown.d[last[p] - 1];
        int x = p % 320 - d->rx, y = p / 320 - d->ry;
        if (shown.pool[d->after + (uint32_t)(y * d->rw + x)] != f[p]) cover[p] = 255;
    }
    // erase the HD ones, last first: what was under each comes back
    for (int i = n - 1; i >= 0; i--) {
        if (!hd[i]) continue;
        const draw_t *d = &shown.d[i];
        const uint16_t *u = &shown.pool[d->under], *a = &shown.pool[d->after];
        for (int y = 0; y < d->rh; y++)
            for (int x = 0; x < d->rw; x++) {
                int j = y * d->rw + x, p = (d->ry + y) * 320 + d->rx + x;
                if (u[j] != a[j] && k[p] == a[j] && covers(d, ixs[i], d->rx + x, d->ry + y)) k[p] = u[j];
            }
    }
    for (int p = 0; p < 320 * 240; p++) picture[p] = xrgb(k[p]);
    int m = 0;
    for (int i = 0; i < n && m < max; i++) {
        if (!hd[i]) continue;
        const draw_t *d = &shown.d[i];
        hd_item_t *it = &items[m++];
        it->hash = d->hash;
        it->x0 = d->x0; it->y0 = d->y0; it->x1 = d->x1; it->y1 = d->y1;
        it->mirrored = d->mirrored;
        it->clip_x0 = d->clip_x0; it->clip_y0 = d->clip_y0; it->clip_x1 = d->clip_x1; it->clip_y1 = d->clip_y1;
        it->order = i + 1;
        memcpy(it->palette, d->palette, sizeof it->palette);
    }
    return m;
}
