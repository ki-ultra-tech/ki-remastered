// HD sprites and backdrops, the emulation side: draw lists and erasing (see hd.h).
#include "hd.h"
#include "game.h"
#include "mem.h"
#include "sprites.h"
#include "words.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <direct.h>
#define make_dir(p) _mkdir(p)
#else
#include <sys/stat.h>
#define make_dir(p) mkdir(p, 0755)
#endif

#define MAX_DRAWS 250               // the cover map holds orders up to 254
#define POOL (4u << 20)             // snapshot pixels per list
#define MAX_BACKDROPS HD_MAX_LAYERS
#define BURIED 16                   // stills put over a list's draws

typedef struct {
    uint64_t hash;
    uint16_t palette[128];
    float x0, y0, x1, y1;
    bool mirrored, plain, translucent, glow;
    int clip_x0, clip_y0, clip_x1, clip_y1;
    int rx, ry, rw, rh;             // the snapshot rectangle
    uint32_t under, after;          // where its pixels are in the pool; after: NONE until taken
    bool darkens;                   // a shadow: darkens what is under it
    bool deep;                      // through a table, to as little as 1/8 (the bios' panel)
    bool text;                      // a letter (palette: hd_item_t's)
    bool pic;                       // a picture in its own colours, pw x ph
    int pw, ph;
    const word_t *word;             // a combo's name drawn instead (words.h), or the same one
    float wx0, wy0, wx1, wy1;       // drawn better: erased as the game's picture, put here
} draw_t;

#define NONE 0xffffffffu

typedef struct {
    draw_t d[MAX_DRAWS];
    int n;
    uint32_t used;
    bool presented, full;
    uint16_t *pool;
    // the backdrops, and the pixels they left: where the picture still
    // has them, the HD backdrop shows
    hd_backdrop_t b[MAX_BACKDROPS];
    int nb;
    uint16_t *bd;                   // 320x240
    uint8_t *bd_layer;              // 1 + the backdrop that drew each pixel, 0 none
    int16_t *bd_src;                // and where in its picture: x in half pixels, y
    uint8_t *added;                 // 1 + the cloud added last to a backdrop's pixel, 0 none
    int32_t (*rows)[240][6];        // a floor piece's: where each row is in its texture, its edges
    uint16_t (*ramp)[256];          // a shaded one's colours
    // stills put over what it drew (the VS screen's movies over the
    // portraits the game still draws under them): in each rectangle, draws
    // 0 .. n - 1 are gone
    struct { int x0, y0, x1, y1, n; } buried[BURIED];
    int nburied;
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

// A slot for the hash's index, or NULL if it has one or the table is full.
static index_t *new_index(uint64_t hash)
{
    uint32_t i = (uint32_t)(hash >> 51);
    int tries = 0;
    while (indices[i].hash && indices[i].hash != hash) {
        i = (i + 1) & (INDEX_SLOTS - 1);
        if (++tries == INDEX_SLOTS / 2) return NULL;    // full
    }
    return indices[i].hash ? NULL : &indices[i];
}

// Its index: the colour indices, spread a little into the transparent pixels.
static void spread_index(index_t *ix, uint64_t hash, int w, int h, uint8_t *px)
{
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
    *ix = (index_t){ hash, w, h, px };
}

static void make_index(const sprite_draw_t *d)
{
    index_t *ix = new_index(d->hash);
    if (!ix) return;
    int w = d->w, h = d->h;
    bool glow = sprite_is_glow_mode(d->mode);
    uint8_t *px = malloc((size_t)w * h);
    memset(px, 255, (size_t)w * h);
    const uint8_t *p = d->data + 8;
    for (int y = h - 1; glow && y >= 0; y--) {   // glow rows (sprites.h)
        const uint8_t *end = p + p[0];
        p++;
        int x = 0;
        while (p < end) {
            x += *p++;
            for (; p < end && *p; p++) {
                for (int k = 0; k <= (*p & 7); k++)
                    if (x + k >= 0 && x + k < w) px[y * w + x + k] = *p >> 3;
                x += (*p & 7) + 1;
            }
            p++;                                    // the zero
        }
        p = end;
    }
    for (int y = h - 1; !glow && y >= 0; y--) {  // rows are stored bottom first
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
    spread_index(ix, d->hash, w, h, px);
}

// A combo's name drawn instead of a picture: its index from its colour indices.
static void word_index(const word_t *wd)
{
    index_t *ix = new_index(wd->hash);
    uint8_t *px = ix ? malloc((size_t)wd->w * wd->h) : NULL;
    if (!px) return;
    memcpy(px, wd->px, (size_t)wd->w * wd->h);
    spread_index(ix, wd->hash, wd->w, wd->h, px);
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

// A movie's frame is decoded into a framebuffer once and shown for a few
// frames, with other things drawn over it each time: it stays in the
// buffer's list for as long as the buffer still mostly shows it. Two movies
// can play at once (the VS screen), over a picture copied in whole first
// (the intros' clouds). The last is a picture added over them (the Rare
// logo): px holds the framebuffer where it was added, after.
// seq: the order they were drawn in; where a later one covers an earlier
// one, the earlier one's px has the later one's pixels. over: where the
// game has drawn over it since (letters, a darkened box: the warning
// screen), which doesn't make it gone.
typedef struct { bool has, add; uint64_t hash, seq; int x0, y0, w, rows; uint16_t px[320 * 240]; uint8_t over[320 * 240]; } still_t;
enum { STILLS = 4, ADDED = STILLS - 1 };
static still_t stills[2][STILLS];
static uint64_t still_seq;

static void put_still(list_t *l, const still_t *m)
{
    hd_backdrop_t *b = NULL;
    for (int i = 0; i < l->nb && m->add; i++)      // one added picture at a time
        if (l->b[i].kind == HD_ADD) b = &l->b[i];
    if (!b) {
        if (l->nb == MAX_BACKDROPS) return;
        b = &l->b[l->nb++];
        memset(b, 0, sizeof *b);
        b->layer = l->nb;
    }
    b->hash = m->hash; b->width = m->w; b->rows = m->rows;
    b->x0 = m->x0; b->y0 = m->y0; b->x1 = m->x0 + m->w; b->y1 = m->y0 + m->rows;
    if (m->add) { b->kind = HD_ADD; return; }
    for (int y = 0; y < m->rows; y++)
        for (int x = 0; x < m->w; x++) {
            int p = (m->y0 + y) * 320 + m->x0 + x;
            l->bd[p] = m->px[y * m->w + x];
            l->bd_layer[p] = (uint8_t)l->nb;
            l->bd_src[2 * p] = (int16_t)(2 * x);
            l->bd_src[2 * p + 1] = (int16_t)y;
        }
}

// How many of a still's pixels buffer b shows, or has had drawn over them.
static int still_shown(const still_t *m, int b)
{
    const uint16_t *fb = buffer_pixels(b);
    int same = 0;
    for (int y = 0; y < m->rows; y++)
        for (int x = 0; x < m->w; x++)
            same += m->over[y * m->w + x] || fb[(m->y0 + y) * 320 + m->x0 + x] == m->px[y * m->w + x];
    return same;
}

static bool still_there(const still_t *m, int b)
{
    return still_shown(m, b) * 10 >= m->w * m->rows * 9;
}

/* A movie's frames follow each other the same way every time it plays, and
   each is shown for only a few frames: too soon for its art to load once
   it's seen. Which frame follows which, in the same place, is kept in
   PACK/movies.txt (learnt as they play), so the art of the next ones can
   be loaded ahead. A picture can be followed by more than one: the select
   screen's plain background by a flash or by the first of a lightning
   strike, so each keeps every one seen after it (a few). */
#define CHAIN 65536
#define NEXTS 4
static struct { uint64_t hash, next[NEXTS]; } chain[CHAIN];
static FILE *chain_file;

static uint64_t *chain_at(uint64_t hash, bool add)
{
    uint32_t i = (uint32_t)(hash >> 40) & (CHAIN - 1);
    for (int n = 0; n < CHAIN && chain[i].hash && chain[i].hash != hash; n++) i = (i + 1) & (CHAIN - 1);
    if (chain[i].hash != hash && (chain[i].hash || !add)) return NULL;     // not there, or full
    chain[i].hash = hash;
    return chain[i].next;
}

// to among those that follow a picture (in the last place when they're all
// taken); false if it was there already
static bool chain_add(uint64_t *next, uint64_t to)
{
    int k = 0;
    while (k < NEXTS - 1 && next[k] && next[k] != to) k++;
    if (next[k] == to) return false;
    next[k] = to;
    return true;
}

static void chain_load(void)
{
    if (!*pack) return;
    char path[1200];
    snprintf(path, sizeof path, "%s/movies.txt", pack);
    FILE *f = fopen(path, "r");
    unsigned long long a, b;
    while (f && fscanf(f, "%llx %llx", &a, &b) == 2) {
        uint64_t *n = chain_at(a, true);
        if (n) chain_add(n, b);
    }
    if (f) fclose(f);
}

static void chain_learn(uint64_t from, uint64_t to)
{
    uint64_t *n = from && from != to && *pack ? chain_at(from, true) : NULL;
    if (!n || !chain_add(n, to)) return;
    if (!chain_file) {
        char path[1200];
        snprintf(path, sizeof path, "%s/movies.txt", pack);
        if (!(chain_file = fopen(path, "a"))) return;
    }
    fprintf(chain_file, "%016llx %016llx\n", (unsigned long long)from, (unsigned long long)to);
    fflush(chain_file);
}

// The frame drawn last in each place (whichever buffer it went to): the
// one before this one in its movie.
static void chain_next(int x0, int y0, int w, int h, uint64_t hash)
{
    static struct { int x0, y0, w, h; uint64_t hash; } last[8];
    static int nlast;
    int i = 0;
    while (i < nlast && (last[i].x0 != x0 || last[i].y0 != y0 || last[i].w != w || last[i].h != h)) i++;
    if (i == nlast) {
        if (nlast < 8) nlast++;
        else i = 0;
        last[i].x0 = x0; last[i].y0 = y0; last[i].w = w; last[i].h = h; last[i].hash = 0;
    }
    chain_learn(last[i].hash, hash);
    last[i].hash = hash;
}

static bool listed(const uint64_t *hash, int n, uint64_t h)
{
    for (int i = 0; i < n; i++)
        if (hash[i] == h) return true;
    return false;
}

int hd_upcoming(uint64_t *hash, int *w, int *h, int max)
{
    int n = 0;
    for (int b = 0; b < 2; b++)
        for (int i = 0; i < ADDED; i++) {
            const still_t *m = &stills[b][i];
            if (!m->has || n == max) continue;
            int first = n, end = n + 16 < max ? n + 16 : max;
            hash[n] = m->hash; w[n] = m->w; h[n] = m->rows;     // itself: it may be in the buffer not shown yet
            n++;
            // then what follows, nearest first, up to 12 frames on and 15 in all
            for (int lo = first, hi = n, depth = 0; lo < hi && depth < 12; lo = hi, hi = n, depth++)
                for (int j = lo; j < hi; j++) {
                    const uint64_t *next = chain_at(hash[j], false);
                    for (int k = 0; next && k < NEXTS && next[k] && n < end; k++)
                        if (!listed(hash + first, n - first, next[k])) {
                            hash[n] = next[k]; w[n] = m->w; h[n] = m->rows;
                            n++;
                        }
                }
        }
    return n;
}

// The buffer's stills that it still shows, into a list, earliest first.
// The other buffer's too, where this one shows them: a still screen is
// drawn into one buffer and copied into the other by code that isn't
// watched (the legal screens, and the last frame of the logo's movie over
// the one before it, which is nearly the same).
static void put_stills(list_t *l, int b)
{
    still_t *st = stills[b];
    for (int i = 0; i < STILLS; i++)
        if (st[i].has) st[i].has = still_there(&st[i], b);
    for (int i = 0; i < ADDED; i++) {
        const still_t *o = &stills[!b][i];
        if (!o->has || o->add || !still_there(o, b)) continue;
        int own = -1;                               // its own in that place wins, unless it shows less
        for (int k = 0; k < ADDED; k++)
            if (st[k].has && st[k].x0 == o->x0 && st[k].y0 == o->y0 && st[k].w == o->w && st[k].rows == o->rows) own = k;
        if (own >= 0) {
            if (st[own].hash != o->hash && still_shown(o, b) > still_shown(&st[own], b)) st[own] = *o;
            continue;
        }
        for (int k = 0; k < ADDED; k++)
            if (!st[k].has) { st[k] = *o; break; }
    }
    for (uint64_t last = 0;;) {
        still_t *m = NULL;
        for (int i = 0; i < STILLS; i++)
            if (st[i].has && st[i].seq > last && (!m || st[i].seq < m->seq)) m = &st[i];
        if (!m) return;
        put_still(l, m);
        last = m->seq;
    }
}

// A still screen copied into this buffer by code that isn't watched after
// the game began drawing into it (the legal screen's first showing): put in
// when the buffer is shown, where its list has no pictures of its own.
static void late_stills(list_t *l, int b)
{
    still_t *st = stills[b];
    for (int i = 0; i < ADDED && !l->nb; i++) {
        const still_t *o = &stills[!b][i];
        if (!o->has || o->add || !still_there(o, b)) continue;
        for (int k = 0; k < ADDED; k++)
            if (!st[k].has) {
                st[k] = *o;
                put_still(l, &st[k]);
                break;
            }
    }
}

// What a list drew over its buffer's stills.
static void drawn_over(const list_t *l, int b)
{
    for (int i = 0; i < STILLS; i++) {
        still_t *m = &stills[b][i];
        if (!m->has || m->add) continue;
        for (int k = 0; k < l->n; k++) {
            const draw_t *d = &l->d[k];
            int x0 = clampi(d->rx - m->x0, 0, m->w), x1 = clampi(d->rx + d->rw - m->x0, 0, m->w);
            int y0 = clampi(d->ry - m->y0, 0, m->rows), y1 = clampi(d->ry + d->rh - m->y0, 0, m->rows);
            for (int y = y0; y < y1; y++) memset(&m->over[y * m->w + x0], 1, (size_t)(x1 > x0 ? x1 - x0 : 0));
        }
    }
}

// A new still (px, w x rows at x0, y0) covers the others' pixels where they
// overlap; one it covers whole is gone, unless it's added over them.
static void cover_stills(int b, const still_t *by, int x0, int y0, int w, int rows, const uint16_t *px, bool add)
{
    for (int i = 0; i < STILLS; i++) {
        still_t *m = &stills[b][i];
        if (!m->has || m == by) continue;
        if (!add && x0 <= m->x0 && y0 <= m->y0 && x0 + w >= m->x0 + m->w && y0 + rows >= m->y0 + m->rows) {
            m->has = false;
            continue;
        }
        for (int y = 0; y < rows; y++)
            for (int x = 0; x < w; x++) {
                int mx = x0 + x - m->x0, my = y0 + y - m->y0;
                if (mx >= 0 && my >= 0 && mx < m->w && my < m->rows) m->px[my * m->w + mx] = px[y * w + x];
            }
    }
}

/* A line along the floor's edges softened (sprites.h, edges_watch): what
   changes in its rectangle before the next draw is its blending, which the
   HD floor's straight edges don't need: the layers there still show. */
static struct { bool has; int x0, y0, x1, y1; uint16_t px[320 * 240]; } soft[2];

static void soften(list_t *l, int b)
{
    if (!soft[b].has) return;
    soft[b].has = false;
    const uint16_t *fb = buffer_pixels(b);
    for (int y = soft[b].y0; y < soft[b].y1; y++)
        for (int x = soft[b].x0; x < soft[b].x1; x++) {
            int p = y * 320 + x;
            if (fb[p] != soft[b].px[p] && l->bd_layer[p]) l->bd[p] = fb[p];
        }
}

// The list of a framebuffer the game is drawing into: a new one if what it
// had was shown.
static list_t *begin(int b)
{
    list_t *l = &lists[b];
    if (l->presented) {
        l->n = 0; l->used = 0; l->nb = 0; l->nburied = 0;
        l->presented = l->full = false;
        memset(l->bd_layer, 0, 320 * 240);
        memset(l->added, 0, 320 * 240);
        soft[b].has = false;
        put_stills(l, b);
    }
    soften(l, b);
    return l;
}

static void on_edge(int buffer, int x0, int y0, int x1, int y1)
{
    list_t *l = begin(buffer);
    take_after(l, buffer);
    const uint16_t *fb = buffer_pixels(buffer);
    for (int y = y0; y < y1; y++) memcpy(&soft[buffer].px[y * 320 + x0], &fb[y * 320 + x0], 2 * (size_t)(x1 - x0));
    soft[buffer].x0 = x0; soft[buffer].y0 = y0; soft[buffer].x1 = x1; soft[buffer].y1 = y1;
    soft[buffer].has = true;
}

// Could the draw have written this pixel? Its shape, a little spread: what
// else changed in its rectangle before the next draw was some other code's.
/* A sprite drawn at under half its size: the blitter takes one of the
   several pixels under each of the screen's, not always the middle one, so
   any of them may be the one it drew (the canyon's distant birds, a tenth of
   their size, otherwise left dots of the game's pixels round them). */
static bool covers_shrunk(const draw_t *d, const index_t *ix, float u, float v, float fw, float fh)
{
    if (u + fw <= 0 || v + fh <= 0 || u >= ix->w || v >= ix->h) return false;
    int x0 = u > 0 ? (int)u : 0, y0 = v > 0 ? (int)v : 0;
    int x1 = u + fw < ix->w ? (int)ceilf(u + fw) : ix->w, y1 = v + fh < ix->h ? (int)ceilf(v + fh) : ix->h;
    for (int y = y0; y < y1; y++)
        for (int x = x0; x < x1; x++)
            if (ix->px[y * ix->w + (d->mirrored ? ix->w - 1 - x : x)] != 255) return true;
    return false;
}

static bool covers(const draw_t *d, const index_t *ix, int px, int py)
{
    if (d->text) {                                  // a letter: its pixels, and its shadow's
        int x = px - (int)d->x0, y = py - (int)d->y0;
        for (int s = 0; s < 2; s++, x -= 3, y -= 2)
            if (x >= 0 && y >= 0 && x < ix->w && y < ix->h && ix->px[y * ix->w + x] != 255 &&
                ix->px[y * ix->w + x] > d->palette[1]) return true;
        return false;
    }
    if (d->pic) return px >= d->x0 && px < d->x1 && py >= d->y0 && py < d->y1;    // all of it
    if (d->x1 <= d->x0 || d->y1 <= d->y0) return false;
    float fw = ix->w / (d->x1 - d->x0), fh = ix->h / (d->y1 - d->y0);   // its pixels in one of the screen's
    if (fw >= 2 || fh >= 2) return covers_shrunk(d, ix, (px - d->x0) * fw, (py - d->y0) * fh, fw, fh);
    float u = (px + 0.5f - d->x0) * fw, v = (py + 0.5f - d->y0) * fh;
    if (u < 0 || v < 0 || u >= ix->w || v >= ix->h) return false;
    int x = (int)u, y = (int)v;
    if (d->mirrored) x = ix->w - 1 - x;
    return ix->px[y * ix->w + x] != 255;
}

// Covers, for erasing: a game's picture with a name drawn instead (words.h)
// a column wider each side, as the blitter puts the pictures of names a
// column left of where their origin says, their first column opaque.
static bool erases(const draw_t *d, const index_t *ix, int px, int py)
{
    return covers(d, ix, px, py) || (d->word && (covers(d, ix, px + 1, py) || covers(d, ix, px - 1, py)));
}

static void on_draw(const sprite_draw_t *s)
{
    list_t *l = begin(s->buffer);
    take_after(l, s->buffer);
    if (l->n == MAX_DRAWS || l->full) { l->full = true; return; }
    draw_t *d = &l->d[l->n];
    memset(d, 0, sizeof *d);
    d->hash = s->hash;
    memcpy(d->palette, s->palette, sizeof d->palette);
    d->mirrored = s->mirrored;
    // plain sprites, see-through ones (modes 0x90-0xb0: half the sprite's
    // colour and half what is under it) and glowing ones (added to what is
    // under it, where the profile knows their colours), drawn the same way
    d->translucent = (s->mode & 0xff0) >= 0x90 && (s->mode & 0xff0) <= 0xb0;
    d->glow = sprite_is_glow_mode(s->mode) && game.glow_tables;
    d->plain = ((s->mode & 0xff0) == 0 || d->translucent || d->glow) && !s->upside_down;
    d->darkens = (s->mode & 0xff0) >= 0x30 && (s->mode & 0xff0) <= 0x50;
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
    // a combo's name the announcer says differently (words.h): where the
    // game's picture would go, by the name's own size and origin
    if (d->plain && (d->word = words_instead(s))) {
        const word_t *w = d->word;
        d->wx0 = (float)(ox - w->ox * sx);
        d->wx1 = (float)(d->wx0 + w->w * sx);
        d->wy1 = (float)((s->y + (double)(w->oy - s->y_adjust) * s->sy) / 4096.0 + 1.0);
        d->wy0 = (float)(d->wy1 - w->h * sy);
        word_index(w);
    }
    l->n++;
}

/* A letter: its levels (0: none, as 255) are its index. Its art is made like
   a backdrop's, from a grey picture of them with GLYPH_PAD blank pixels
   round it (upscalers smear what touches the edges), the first time it's
   seen. */
static void want_art(const bg_picture_t *pic);

static void on_glyph(const glyph_draw_t *g)
{
    list_t *l = begin(g->buffer);
    take_after(l, g->buffer);
    if (l->n == MAX_DRAWS || l->full) { l->full = true; return; }
    draw_t *d = &l->d[l->n];
    memset(d, 0, sizeof *d);
    d->hash = g->hash;
    d->text = true;
    d->palette[0] = g->colour; d->palette[1] = (uint16_t)(g->fade < 0 ? 0 : g->fade); d->palette[2] = g->black;
    d->x0 = (float)g->x; d->y0 = (float)g->y; d->x1 = (float)(g->x + g->w); d->y1 = (float)(g->y + g->h);
    d->clip_x0 = 0; d->clip_x1 = 320; d->clip_y0 = g->y + g->row0; d->clip_y1 = g->y + g->row1 + 2;
    int x0 = clampi(g->x, 0, 320), x1 = clampi(g->x + g->w + 3, 0, 320);
    int y0 = clampi(d->clip_y0, 0, 240), y1 = clampi(d->clip_y1, 0, 240);
    if (x1 <= x0 || y1 <= y0) return;
    d->rx = x0; d->ry = y0; d->rw = x1 - x0; d->rh = y1 - y0;
    uint32_t sz = (uint32_t)(d->rw * d->rh);
    if (l->used + sz > POOL) { l->full = true; return; }
    d->under = l->used;
    d->after = NONE;
    l->used += sz;
    snap(l, g->buffer, d, d->under);
    l->n++;
    if (index_of(g->hash)) return;
    uint32_t i = (uint32_t)(g->hash >> 51);
    for (int tries = 0; indices[i].hash; i = (i + 1) & (INDEX_SLOTS - 1))
        if (++tries == INDEX_SLOTS / 2) return;     // full
    uint8_t *px = malloc((size_t)g->w * g->h);
    static uint16_t grey[(64 + 2 * GLYPH_PAD) * (64 + 2 * GLYPH_PAD)];
    int pw = g->w + 2 * GLYPH_PAD, ph = g->h + 2 * GLYPH_PAD;
    memset(grey, 0, sizeof grey);
    for (int p = 0; p < g->w * g->h; p++) {
        px[p] = g->level[p] ? g->level[p] : 255;
        int v = (g->level[p] * 31 + 4) / 8;
        grey[(p / g->w + GLYPH_PAD) * pw + p % g->w + GLYPH_PAD] = (uint16_t)(v | v << 5 | v << 10);
    }
    indices[i] = (index_t){ g->hash, g->w, g->h, px };
    bg_picture_t pic = { g->hash, grey, pw, ph, false };
    want_art(&pic);
}

/* A small picture in its own colours (a portrait): its art is made like a
   backdrop's, the first time it's seen. */
static void on_portrait(const portrait_draw_t *s)
{
    list_t *l = begin(s->buffer);
    take_after(l, s->buffer);
    if (l->n == MAX_DRAWS || l->full) { l->full = true; return; }
    draw_t *d = &l->d[l->n];
    memset(d, 0, sizeof *d);
    d->hash = s->hash;
    d->pic = true;
    d->pw = s->w; d->ph = s->h;
    d->translucent = s->half;
    d->x0 = (float)s->x; d->y0 = (float)s->y; d->x1 = (float)(s->x + s->w); d->y1 = (float)(s->y + s->h);
    d->clip_x0 = 0; d->clip_y0 = 0; d->clip_x1 = 320; d->clip_y1 = 240;
    int x0 = clampi(s->x, 0, 320), x1 = clampi(s->x + s->w, 0, 320), y0 = clampi(s->y, 0, 240), y1 = clampi(s->y + s->h, 0, 240);
    if (x1 <= x0 || y1 <= y0) return;
    d->rx = x0; d->ry = y0; d->rw = x1 - x0; d->rh = y1 - y0;
    uint32_t sz = (uint32_t)(d->rw * d->rh);
    if (l->used + sz > POOL) { l->full = true; return; }
    d->under = l->used;
    d->after = NONE;
    l->used += sz;
    snap(l, s->buffer, d, d->under);
    l->n++;
    bg_picture_t pic = { s->hash, s->pixels, s->w, s->h, false };
    want_art(&pic);
}

// A rectangle darkened: a shadow over whatever is there.
static void on_darken(int buffer, int x0, int y0, int x1, int y1)
{
    list_t *l = begin(buffer);
    take_after(l, buffer);
    if (l->n == MAX_DRAWS || l->full) { l->full = true; return; }
    draw_t *d = &l->d[l->n];
    memset(d, 0, sizeof *d);
    d->darkens = d->deep = true;
    d->rx = x0; d->ry = y0; d->rw = x1 - x0; d->rh = y1 - y0;
    uint32_t sz = (uint32_t)(d->rw * d->rh);
    if (l->used + sz > POOL) { l->full = true; return; }
    d->under = l->used;
    d->after = NONE;
    l->used += sz;
    snap(l, buffer, d, d->under);
    l->n++;
}

// Each colour of a pixel less sub's, as far as 0.
static uint16_t sub555(uint16_t a, uint16_t sub)
{
    uint16_t v = 0;
    for (int c = 0; c < 15; c += 5) {
        int d = (a >> c & 31) - (sub >> c & 31);
        if (d > 0) v |= (uint16_t)(d << c);
    }
    return v;
}

/* A colour taken from the whole picture (sprites.h, fbsub: the danger
   flash): the layers drawn so far are drawn with it taken from them, and
   their pixels are what it leaves. What was drawn over them before it no
   longer looks as it was drawn, and shows as the game has it. */
static void on_fbsub(int buffer, uint16_t sub)
{
    list_t *l = begin(buffer);
    take_after(l, buffer);
    for (int i = 0; i < l->nb; i++)
        for (int c = 0; c < 3; c++) {
            int v = l->b[i].sub[c] + (sub >> 5 * c & 31);
            l->b[i].sub[c] = (uint8_t)(v > 31 ? 31 : v);
        }
    for (int p = 0; p < 320 * 240; p++)
        if (l->bd_layer[p]) l->bd[p] = sub555(l->bd[p], sub);
}

/* The fight's last frame, darker, copied over the whole picture every frame
   (sprites.h, fbcopy: Game over, Continue, Winner), with text drawn over it:
   a layer of its own, the HD frame shown last made as much darker, if the
   copy is the last frame shown that wasn't frozen (last_pic, the last_seq'th)
   made darker. Its hash is that number: the HD frame must be that one. */
static uint16_t last_pic[320 * 240];
static bool last_has;
static uint64_t last_seq;
static struct { uint64_t hash, seq; float darker; } frozen;

// The picture shown has a layer of this kind.
static bool shown_has(int kind)
{
    for (int i = 0; on && i < shown.nb; i++)
        if (shown.b[i].kind == kind) return true;
    return false;
}

// How much darker px is than last (0-1), if each colour of all but a few
// pixels is that much darker, within a step; else 0.
static float darker_than(const uint16_t *px, const uint16_t *last)
{
    double sp = 0, sl = 0;
    for (int p = 0; p < 320 * 240; p++)
        for (int c = 0; c < 15; c += 5) { sp += px[p] >> c & 31; sl += last[p] >> c & 31; }
    if (sl < 320 * 240 || sp >= sl * 0.95) return 0;    // a black picture, or not darker
    double f = sp / sl;
    int near = 0;
    for (int p = 0; p < 320 * 240; p++) {
        bool ok = true;
        for (int c = 0; c < 15 && ok; c += 5) ok = fabs((px[p] >> c & 31) - f * (last[p] >> c & 31)) <= 1.0;
        near += ok;
    }
    return near >= 320 * 240 * 9 / 10 ? (float)(1 - f) : 0;
}

// The list as a frozen frame px, the seq'th picture made darker: nothing
// drawn into it before shows now.
static void set_frozen(list_t *l, const uint16_t *px, float darker, uint64_t seq)
{
    l->n = 0; l->used = 0; l->full = false;
    memset(l->added, 0, 320 * 240);
    hd_backdrop_t *b = &l->b[0];
    memset(b, 0, sizeof *b);
    l->nb = b->layer = 1;
    b->kind = HD_FROZEN;
    b->hash = seq;
    b->darker = darker;
    b->width = 320; b->rows = 240; b->x1 = 320; b->y1 = 240;
    b->screen[0] = b->screen[1] = 0.5f; b->screen[2] = b->screen[3] = 1;
    for (int p = 0; p < 320 * 240; p++) {
        l->bd[p] = px[p];
        l->bd_layer[p] = 1;
        l->bd_src[2 * p] = (int16_t)(2 * (p % 320));
        l->bd_src[2 * p + 1] = (int16_t)(p / 320);
    }
}

static void on_fbcopy(int buffer, const uint16_t *px)
{
    uint64_t h = sprite_hash(px, 320 * 240 * 2);
    if (h != frozen.hash) {
        frozen.hash = h;
        frozen.darker = last_has ? darker_than(px, last_pic) : 0;
        frozen.seq = last_seq;
    }
    if (frozen.darker > 0) set_frozen(begin(buffer), px, frozen.darker, frozen.seq);
}

/* A movie's frame faded in from the last frame shown (sprites.h, fade: the
   dissolve from one attract screen to the next): a layer of its own, the
   HD frame of that picture over the others as much as the game takes of
   it, if it is the last frame shown (last_pic, the last_seq'th). Its hash
   is that number: the HD frame must be that one. The layers' pixels are
   what the fade leaves, and what was drawn over them before shows as the
   game has it. */
static void on_fade(int buffer, const uint16_t *from, const uint16_t *after, float share)
{
    list_t *l = begin(buffer);
    take_after(l, buffer);
    if (!last_has || memcmp(from, last_pic, sizeof last_pic) || l->nb == MAX_BACKDROPS) return;
    hd_backdrop_t *b = &l->b[l->nb++];
    memset(b, 0, sizeof *b);
    b->kind = HD_FADE;
    b->layer = l->nb;
    b->hash = last_seq;
    b->share = share;
    b->width = 320; b->rows = 240; b->x1 = 320; b->y1 = 240;
    for (int p = 0; p < 320 * 240; p++)
        if (l->bd_layer[p]) l->bd[p] = after[p];
}

// The buffer shown again with nothing new drawn into it, but changed: the
// game darkens the last frame where it is before it copies it each frame.
static void frozen_in_place(int b)
{
    const uint16_t *px = buffer_pixels(b);
    float darker;
    if (!game.fbcopy || !last_has || shown_has(HD_FROZEN) || shown_has(HD_FADE) ||
        !memcmp(px, last_pic, sizeof last_pic) || (darker = darker_than(px, last_pic)) <= 0) return;
    set_frozen(&shown, px, darker, last_seq);
}

// A layer of its own for an inset of a backdrop (its billboards, sprites.h):
// its picture, or (live) the HD picture made smaller. 0: no room.
static int inset_layer(list_t *l, const backdrop_inset_t *in)
{
    if (l->nb == MAX_BACKDROPS) return 0;
    hd_backdrop_t *b = &l->b[l->nb];
    memset(b, 0, sizeof *b);
    b->layer = ++l->nb;
    b->width = in->w; b->rows = in->h;
    b->x0 = 320; b->y0 = 240;
    if (in->live) {
        b->kind = HD_SCREEN;
        b->screen[0] = in->from_x; b->screen[1] = in->from_y; b->screen[2] = in->step_x; b->screen[3] = in->step_y;
    } else {
        b->hash = in->hash;
        bg_picture_t pic = { in->hash, in->pixels, in->w, in->h, false };
        want_art(&pic);
    }
    return b->layer;
}

static void on_backdrop(const backdrop_draw_t *s)
{
    list_t *l = begin(s->buffer);
    if (l->nb == MAX_BACKDROPS) return;
    hd_backdrop_t *b = &l->b[l->nb++];
    memset(b, 0, sizeof *b);
    b->hash = s->hash; b->width = s->width; b->rows = s->rows; b->layer = l->nb;
    b->x0 = 0; b->x1 = 320; b->y0 = clampi(s->row, 0, 240); b->y1 = clampi(s->row + s->draw_rows, 0, 240);
    int layer = l->nb, in_layer[MAX_INSETS] = { 0 };    // an inset's: -1 no room
    // what it puts on the screen: column x shows picture column scroll + x,
    // wrapping round; an inset's pixels are in their own layer
    for (int y = s->row < 0 ? 0 : s->row; y < 240 && y < s->row + s->draw_rows; y++) {
        int sy = y - s->row + s->src_row;
        const uint16_t *src = s->pixels + sy * s->width;
        for (int x = 0, c = s->scroll; x < 320; x++, c = c + 1 == s->width ? 0 : c + 1) {
            int p = y * 320 + x, k = 0;
            const backdrop_inset_t *in = s->inset;
            for (; k < s->ninsets; k++, in++)
                if (c >= in->x && c < in->x + in->w && sy >= in->y && sy < in->y + in->h) break;
            if (k == s->ninsets) {
                l->bd[p] = src[c];
                l->bd_layer[p] = (uint8_t)layer;
                l->bd_src[2 * p] = (int16_t)(2 * c);
                l->bd_src[2 * p + 1] = (int16_t)sy;
                continue;
            }
            if (!in_layer[k]) in_layer[k] = inset_layer(l, in);
            if (in_layer[k] <= 0) { in_layer[k] = -1; l->bd_layer[p] = 0; continue; }
            hd_backdrop_t *ib = &l->b[in_layer[k] - 1];
            if (x < ib->x0) ib->x0 = x;
            if (x >= ib->x1) ib->x1 = x + 1;
            if (y < ib->y0) ib->y0 = y;
            if (y >= ib->y1) ib->y1 = y + 1;
            l->bd[p] = in->pixels[(sy - in->y) * in->w + c - in->x];
            l->bd_layer[p] = (uint8_t)in_layer[k];
            l->bd_src[2 * p] = (int16_t)(2 * (c - in->x));
            l->bd_src[2 * p + 1] = (int16_t)(sy - in->y);
        }
    }
}

// What the game does to a pixel when it adds a cloud: each colour added,
// as far as 31 (the carries into each colour's top bit taken back and made
// a full colour, as it does for 4 pixels at a time).
static uint16_t add555(uint16_t a, uint16_t b)
{
    uint32_t s = (uint32_t)a + b, c = (a ^ b ^ s) & 0x8420;
    return (uint16_t)((s - c) | (c - (c >> 5)));
}

/* A cloud added over the backdrops (sprites.h): the backdrops' pixels it
   changes are what the picture has now, and it is drawn added over the HD
   layers (hd_prepare: where its art isn't there yet, they show as the game
   drew them). */
static void on_cloud(const cloud_draw_t *s)
{
    list_t *l = begin(s->buffer);
    if (l->nb == MAX_BACKDROPS) return;
    int w = s->pic.width, h = s->pic.rows, ax = s->x & ~3, x0 = ax < 0 ? 0 : ax;
    int n = ((ax + w < 320 ? ax + w : 320) - x0) & ~3, layer = l->nb + 1, changed = 0;
    for (int r = s->y < 0 ? -s->y : 0; r < h && s->y + r < 240; r++)
        for (int x = x0; x < x0 + n; x++) {
            int p = (s->y + r) * 320 + x;
            uint16_t v = s->shifted[r * w + x - ax];
            if (!v || !l->bd_layer[p]) continue;
            l->bd[p] = add555(l->bd[p], v);
            l->added[p] = (uint8_t)layer;
            changed++;
        }
    if (!changed) return;
    hd_backdrop_t *b = &l->b[l->nb++];
    memset(b, 0, sizeof *b);
    b->hash = s->pic.hash; b->width = w; b->rows = h; b->layer = layer; b->kind = HD_ADD; b->before = true;
    b->x0 = s->x; b->y0 = s->y; b->x1 = s->x + w; b->y1 = s->y + h;
    want_art(&s->pic);
}

/* Frames of the stages' background videos: drawn from the pictures they are
   pieced together from (sprites.h), where the frame shows them. Those aren't
   files on the disk the extractor could find: a picture without art goes to
   PACK/todo/ (as the extractor writes backdrops) the first time its video is
   shown, for tools/upscale.py. */
static void want_art(const bg_picture_t *pic)
{
    if (!*pack) return;                 // watching for the effects only
    enum { SEEN = 256 };
    static uint64_t seen[SEEN];
    static int nseen;
    for (int i = 0; i < nseen; i++)
        if (seen[i] == pic->hash) return;
    if (nseen < SEEN) seen[nseen++] = pic->hash;
    char path[1200];
    snprintf(path, sizeof path, "%s/bg_%016llx.png", pack, (unsigned long long)pic->hash);
    FILE *f = fopen(path, "rb");
    if (f) { fclose(f); return; }
    snprintf(path, sizeof path, "%s/todo", pack);
    make_dir(path);
    snprintf(path, sizeof path, "%s/todo/%s_%016llx.bin", pack, pic->tiled ? "tile" : "backdrop", (unsigned long long)pic->hash);
    if ((f = fopen(path, "rb"))) { fclose(f); return; }
    if (!(f = fopen(path, "wb"))) return;
    int16_t hd[2] = { (int16_t)pic->width, (int16_t)pic->rows };
    fwrite(hd, 2, 2, f);
    fwrite(pic->pixels, 2, (size_t)pic->width * pic->rows, f);
    fclose(f);
}

/* A still put over what the list has drawn (each frame of the VS screen's
   movies over the ladder's portraits, which the game still draws under
   them): those draws are gone in its rectangle. Their pixels there are
   made as they were before each drew, so nothing there is theirs: not
   erased, not covering. The last one's are only taken now, over the still;
   outside it, they are as it left them. */
static void bury(list_t *l, int b, int x0, int y0, int w, int rows)
{
    if (!l->n) return;
    take_after(l, b);
    for (int i = 0; i < l->n; i++) {
        const draw_t *d = &l->d[i];
        if (d->after == NONE) continue;
        int xa = clampi(x0 - d->rx, 0, d->rw), xb = clampi(x0 + w - d->rx, 0, d->rw);
        int ya = clampi(y0 - d->ry, 0, d->rh), yb = clampi(y0 + rows - d->ry, 0, d->rh);
        for (int y = ya; y < yb && xb > xa; y++)
            memcpy(&l->pool[d->after + (uint32_t)(y * d->rw + xa)], &l->pool[d->under + (uint32_t)(y * d->rw + xa)], 2 * (size_t)(xb - xa));
    }
    if (l->nburied == BURIED) return;
    l->buried[l->nburied].x0 = x0; l->buried[l->nburied].y0 = y0;
    l->buried[l->nburied].x1 = x0 + w; l->buried[l->nburied].y1 = y0 + rows;
    l->buried[l->nburied++].n = l->n;
}

static void on_bgframe(const bgframe_draw_t *s)
{
    for (int k = 0; k < s->npics; k++) want_art(&s->pic[k]);
    // a still's pixels are in what it was drawn over before the check for
    // which stills are still there (the bios' box, drawn before anything
    // else that's watched)
    if (s->still && !s->add)
        cover_stills(s->buffer, NULL, s->x0, s->y0, s->pic[0].width, s->pic[0].rows, s->pic[0].pixels, false);
    list_t *l = begin(s->buffer);
    if (s->add) {                       // over what is there: the movie's frame has it now
        const bg_picture_t *pic = &s->pic[0];
        still_t *a = &stills[s->buffer][ADDED];
        a->has = a->add = true; a->hash = pic->hash; a->w = pic->width; a->rows = pic->rows;
        a->x0 = s->x0; a->y0 = s->y0; a->seq = ++still_seq;
        memset(a->over, 0, sizeof a->over);
        for (int y = 0; y < a->rows; y++)
            for (int x = 0; x < a->w; x++) {
                int p = (a->y0 + y) * 320 + a->x0 + x;
                a->px[y * a->w + x] = s->pixels[p];
                if (l->bd_layer[p]) l->bd[p] = s->pixels[p];
            }
        cover_stills(s->buffer, a, a->x0, a->y0, a->w, a->rows, a->px, true);
        put_still(l, a);
        return;
    }
    if (s->still) {
        const bg_picture_t *pic = &s->pic[0];
        bury(l, s->buffer, s->x0, s->y0, pic->width, pic->rows);
        still_t *st = stills[s->buffer], *m = NULL;
        for (int i = 0; i < ADDED && !m; i++)   // the one in the same place, else a free one
            if (st[i].has && st[i].x0 == s->x0 && st[i].y0 == s->y0 && st[i].w == pic->width && st[i].rows == pic->rows) m = &st[i];
        for (int i = 0; i < ADDED && !m; i++)
            if (!st[i].has) m = &st[i];
        if (!m) {                           // else the oldest
            m = &st[0];
            for (int i = 1; i < ADDED; i++)
                if (st[i].seq < m->seq) m = &st[i];
        }
        chain_next(s->x0, s->y0, pic->width, pic->rows, pic->hash);
        m->has = true; m->add = false; m->hash = pic->hash; m->w = pic->width; m->rows = pic->rows;
        m->x0 = s->x0; m->y0 = s->y0; m->seq = ++still_seq;
        memcpy(m->px, pic->pixels, (size_t)pic->width * pic->rows * 2);
        memset(m->over, 0, sizeof m->over);
        cover_stills(s->buffer, m, m->x0, m->y0, m->w, m->rows, m->px, false);
        put_still(l, m);
        return;
    }
    int layer[BGFRAME_PICS] = { 0 };    // -1: no room
    for (int p = 0; p < 320 * 240; p++) {
        int k = s->pic_of[p] - 1;
        if (k < 0) continue;
        if (!layer[k]) {
            if (l->nb == MAX_BACKDROPS) layer[k] = -1;
            else {
                hd_backdrop_t *b = &l->b[l->nb];
                memset(b, 0, sizeof *b);
                b->hash = s->pic[k].hash; b->width = s->pic[k].width; b->rows = s->pic[k].rows;
                b->layer = l->nb + 1;
                b->x0 = 320; b->y0 = 240;
                layer[k] = ++l->nb;
            }
        }
        if (layer[k] < 0) continue;
        hd_backdrop_t *b = &l->b[layer[k] - 1];
        int x = p % 320, y = p / 320;
        if (x < b->x0) b->x0 = x;
        if (x >= b->x1) b->x1 = x + 1;
        if (y < b->y0) b->y0 = y;
        if (y >= b->y1) b->y1 = y + 1;
        l->bd[p] = s->pixels[p];
        l->bd_layer[p] = (uint8_t)layer[k];
        l->bd_src[2 * p] = s->src[2 * p];
        l->bd_src[2 * p + 1] = s->src[2 * p + 1];
    }
    // a layered stage's rim: the sky under it all, its skyline drawn from
    // the art over it (the game's edge steps from pixel to pixel)
    if (s->rim_y1 > s->rim_y0 && s->npics == 2 && layer[0] > 0 && layer[1] > 0)
        for (int k = 0; k < 2; k++) {
            hd_backdrop_t *b = &l->b[layer[k] - 1];
            b->rim_y0 = s->rim_y0; b->rim_y1 = s->rim_y1; b->rim_with = layer[1 - k];
            b->rim_at[0] = (float)s->rim_at[k][0]; b->rim_at[1] = (float)s->rim_at[k][1];
            b->keyed = k == 1;
            b->x0 = 0; b->x1 = 320;
            if (b->y0 > s->rim_y0) b->y0 = s->rim_y0;
            if (b->y1 < s->rim_y1) b->y1 = s->rim_y1;
        }
}

/* A side of a piece of the floor, as straight lines: where each row's first
   pixel is (or one past its last) is within half a pixel of where the edge
   crosses the middle of the row, so a line goes on for as long as every
   row is within 0.75 of it (fitted by least squares). Rows without pixels
   end a line. */
static void fit_side(const float *x, const bool *has, int y0, int y1, float *out)
{
    for (int s = y0; s < y1;) {
        if (!has[s]) { s++; continue; }
        int best = s + 1;
        double ba = x[s], bb = 0;
        for (int e = s + 2; e <= y1 && has[e - 1]; e++) {
            double n = e - s, sy = 0, sx = 0, syy = 0, sxy = 0;
            for (int i = s; i < e; i++) { double t = i - s; sy += t; sx += x[i]; syy += t * t; sxy += t * x[i]; }
            double b = (n * sxy - sy * sx) / (n * syy - sy * sy), a = (sx - b * sy) / n;
            bool ok = true;
            for (int i = s; i < e && ok; i++) ok = fabs(a + b * (i - s) - x[i]) <= 0.75;
            if (!ok) break;
            best = e; ba = a; bb = b;
        }
        for (int i = s; i < best; i++) out[i] = (float)(ba + bb * (i - s));
        s = best;
    }
}

// A piece of the floor: a layer of its own, over what was there.
static void on_floor_piece(const floor_draw_t *s)
{
    if (s->textured) want_art(&s->tex);
    list_t *l = begin(s->buffer);
    if (l->nb == MAX_BACKDROPS) return;
    hd_backdrop_t *b = &l->b[l->nb];
    memset(b, 0, sizeof *b);
    b->layer = ++l->nb;
    b->x0 = s->x0; b->y0 = s->y0; b->x1 = s->x1; b->y1 = s->y1;
    int32_t (*rows)[6] = l->rows[b->layer - 1];
    for (int y = 0; y < 240; y++) rows[y][0] = rows[y][4] = INT32_MIN;
    if (s->textured) {
        b->kind = HD_FLOOR;
        b->hash = s->tex.hash; b->width = s->tex.width; b->rows = s->tex.rows;
        for (int y = 0; y < 240; y++) memcpy(rows[y], s->rows + 4 * y, 16);
    } else if (s->shaded) {
        b->kind = HD_SHADE;
        for (int k = 0; k < 3; k++) b->plane[k] = (float)s->plane[k];
        b->ramp_n = s->ramp_n;
        memcpy(l->ramp[b->layer - 1], s->ramp, 2 * (size_t)s->ramp_n);
    } else {
        b->kind = HD_FLAT;
        b->colour = s->colour;
    }
    // its edges, a little outside, so pieces side by side leave no gaps
    float xl[240] = { 0 }, xr[240] = { 0 }, fl[240] = { 0 }, fr[240] = { 0 };
    bool has[240] = { false };
    for (int y = s->y0; y < s->y1; y++) {
        has[y] = s->left[y] <= s->right[y];
        xl[y] = s->left[y];
        xr[y] = s->right[y] + 1.0f;
    }
    fit_side(xl, has, s->y0, s->y1, fl);
    fit_side(xr, has, s->y0, s->y1, fr);
    for (int y = s->y0; y < s->y1; y++) {
        if (!has[y]) continue;
        rows[y][4] = (int32_t)((fl[y] - 0.25f) * 65536.0f);
        rows[y][5] = (int32_t)((fr[y] + 0.25f) * 65536.0f);
    }
    for (int y = s->y0; y < s->y1; y++)
        for (int x = s->x0; x < s->x1; x++) {
            int p = y * 320 + x;
            if (!s->drawn[p]) continue;
            l->bd[p] = s->pixels[p];
            l->bd_layer[p] = (uint8_t)b->layer;
        }
}

/* Sprites and letters drawn once stay in the framebuffer (the warning
   screen's box and text), and the game may copy them into the other
   buffer: they're kept here, and go into the shown list, first, wherever
   its buffer still shows them and nothing in the list was drawn there
   since. px: under and after each, as the list has them, then what its
   buffer had there once the frame was drawn (the next letter's shadow may
   be over it). */
#define KEPT 512
#define KEPT_PX (1u << 21)                  // their pixels, at most
typedef struct { bool has; draw_t d; uint16_t *px; uint32_t cap; } kept_t;
static kept_t *kept;
static uint32_t kept_px;

// Draw i of a list has a still put over it, at least in part.
static bool is_buried(const list_t *l, int i)
{
    const draw_t *d = &l->d[i];
    for (int r = 0; r < l->nburied; r++)
        if (i < l->buried[r].n && d->rx < l->buried[r].x1 && l->buried[r].x0 < d->rx + d->rw &&
            d->ry < l->buried[r].y1 && l->buried[r].y0 < d->ry + d->rh) return true;
    return false;
}

// A list's draws, as it's shown: kept, in place of any in the same place.
static void keep_draws(const list_t *l, int b)
{
    const uint16_t *fb = buffer_pixels(b);
    for (int i = 0; i < l->n; i++) {
        const draw_t *d = &l->d[i];
        if (d->darkens || d->after == NONE || d->rw <= 0 || d->rh <= 0 || is_buried(l, i)) continue;
        kept_t *k = NULL, *free_one = NULL;
        for (int j = 0; j < KEPT && !k; j++) {
            const draw_t *o = &kept[j].d;
            if (!kept[j].has) { if (!free_one || (!free_one->cap && kept[j].cap)) free_one = &kept[j]; }
            else if (o->rx == d->rx && o->ry == d->ry && o->rw == d->rw && o->rh == d->rh) k = &kept[j];
        }
        if (!k && !(k = free_one)) return;
        uint32_t sz = (uint32_t)(d->rw * d->rh);
        if (k->cap < 3 * sz) {
            if (kept_px - k->cap + 3 * sz > KEPT_PX) { k->has = false; continue; }
            uint16_t *px = realloc(k->px, (size_t)sz * 6);
            if (!px) { k->has = false; continue; }
            kept_px += 3 * sz - k->cap;
            k->px = px; k->cap = 3 * sz;
        }
        k->has = true;
        k->d = *d;
        memcpy(k->px, &l->pool[d->under], (size_t)sz * 2);
        memcpy(k->px + sz, &l->pool[d->after], (size_t)sz * 2);
        for (int y = 0; y < d->rh; y++)
            memcpy(k->px + 2 * sz + (uint32_t)(y * d->rw), &fb[(d->ry + y) * 320 + d->rx], (size_t)d->rw * 2);
    }
}

static bool kept_there(const kept_t *k, int b)
{
    const uint16_t *fb = buffer_pixels(b), *a = k->px + 2 * k->d.rw * k->d.rh;
    for (int y = 0; y < k->d.rh; y++)
        if (memcmp(&fb[(k->d.ry + y) * 320 + k->d.rx], &a[y * k->d.rw], (size_t)k->d.rw * 2)) return false;
    return true;
}

// The kept draws buffer b shows, into the shown list before its own;
// those in neither buffer are gone.
static void put_kept(int b)
{
    static int16_t add[KEPT];
    int m = 0;
    uint32_t used = shown.used;
    for (int j = 0; j < KEPT; j++) {
        kept_t *k = &kept[j];
        if (!k->has) continue;
        if (!kept_there(k, b)) {
            k->has = kept_there(k, !b);
            continue;
        }
        bool newer = false;
        for (int i = 0; i < shown.n && !newer; i++) {
            const draw_t *d = &shown.d[i];
            newer = d->rx < k->d.rx + k->d.rw && k->d.rx < d->rx + d->rw && d->ry < k->d.ry + k->d.rh && k->d.ry < d->ry + d->rh;
        }
        uint32_t sz = (uint32_t)(k->d.rw * k->d.rh);
        if (newer || shown.n + m == MAX_DRAWS || used + 2 * sz > POOL) continue;
        add[m++] = (int16_t)j;
        used += 2 * sz;
    }
    if (!m) return;
    memmove(&shown.d[m], shown.d, sizeof shown.d[0] * (size_t)shown.n);
    for (int r = 0; r < shown.nburied; r++) shown.buried[r].n += m;     // they were drawn before
    for (int i = 0; i < m; i++) {
        const kept_t *k = &kept[add[i]];
        uint32_t sz = (uint32_t)(k->d.rw * k->d.rh);
        draw_t *d = &shown.d[i];
        *d = k->d;
        d->under = shown.used;
        d->after = shown.used + sz;
        memcpy(&shown.pool[shown.used], k->px, (size_t)sz * 4);
        shown.used += 2 * sz;
    }
    shown.n += m;
}

void hd_vblank(int b)
{
    if (!on) return;
    list_t *l = &lists[b];
    if (l->presented) {                             // nothing new drawn into it
        if (shown_buffer != b) {                    // and it isn't what was shown: unknown,
            shown.n = shown.nb = shown.nburied = 0; // but for a movie's frame still there
            shown.used = 0;
            memset(shown.bd_layer, 0, 320 * 240);
            memset(shown.added, 0, 320 * 240);
            put_stills(&shown, b);
            put_kept(b);
            shown_buffer = b;
        } else frozen_in_place(b);
        return;
    }
    soften(l, b);
    take_after(l, b);
    late_stills(l, b);
    drawn_over(l, b);
    shown.n = l->full ? 0 : l->n;
    memcpy(shown.d, l->d, sizeof l->d[0] * (size_t)shown.n);
    memcpy(shown.pool, l->pool, (size_t)l->used * 2);
    shown.used = l->used;
    shown.nb = l->nb;
    memcpy(shown.b, l->b, sizeof l->b);
    shown.nburied = l->full ? 0 : l->nburied;
    memcpy(shown.buried, l->buried, sizeof l->buried);
    memcpy(shown.bd, l->bd, 320 * 240 * 2);
    memcpy(shown.bd_layer, l->bd_layer, 320 * 240);
    memcpy(shown.bd_src, l->bd_src, 320 * 240 * 4);
    memcpy(shown.added, l->added, 320 * 240);
    for (int i = 0; i < l->nb; i++)
        if (l->b[i].kind != HD_PICTURE) memcpy(shown.rows[i], l->rows[i], sizeof l->rows[0]);
    for (int i = 0; i < l->nb; i++)
        if (l->b[i].kind == HD_SHADE) memcpy(shown.ramp[i], l->ramp[i], sizeof l->ramp[0]);
    if (!l->full) {
        keep_draws(l, b);
        put_kept(b);
    }
    shown_buffer = b;
    l->presented = true;
    // what a frozen frame may be made from: not while the picture fades
    // from the last one, whose HD frame it is drawn with
    if (!shown_has(HD_FROZEN) && !shown_has(HD_FADE)) {
        memcpy(last_pic, buffer_pixels(b), sizeof last_pic);
        last_has = true;
        last_seq++;
    }
}

uint64_t hd_keep_seq(void)
{
    return last_has && !hd_frozen() && !memcmp(video_base(), last_pic, sizeof last_pic) ? last_seq : 0;
}

bool hd_frozen(void) { return shown_has(HD_FROZEN); }

bool hd_init(const char *pack_dir)
{
    if (!pack_dir) return on;
    if (on) {                       // watching for the effects: the art too now
        if (!*pack && *pack_dir) { snprintf(pack, sizeof pack, "%s", pack_dir); chain_load(); }
        return on;
    }
    snprintf(pack, sizeof pack, "%s", pack_dir);
    list_t *all[3] = { &lists[0], &lists[1], &shown };
    for (int i = 0; i < 3; i++) {
        all[i]->pool = malloc(POOL * 2);
        all[i]->bd = calloc(320 * 240, 2);
        all[i]->bd_layer = calloc(320 * 240, 1);
        all[i]->bd_src = calloc(320 * 240, 4);
        all[i]->added = calloc(320 * 240, 1);
        all[i]->rows = calloc(MAX_BACKDROPS, sizeof *all[i]->rows);
        all[i]->ramp = calloc(MAX_BACKDROPS, sizeof *all[i]->ramp);
    }
    chain_load();
    indices = calloc(INDEX_SLOTS, sizeof *indices);
    kept = calloc(KEPT, sizeof *kept);
    on = sprites_watch(on_draw);
    if (on) backdrops_watch(on_backdrop);
    if (on) bgframes_watch(on_bgframe);
    if (on) floors_watch(on_floor_piece);
    if (on) glyphs_watch(on_glyph);
    if (on) darkens_watch(on_darken);
    if (on) portraits_watch(on_portrait);
    if (on) clouds_watch(on_cloud);
    if (on) fbsubs_watch(on_fbsub);
    if (on) fbcopies_watch(on_fbcopy);
    if (on) fades_watch(on_fade);
    if (on) edges_watch(on_edge);
    if (on && *pack) fprintf(stderr, "hd: sprites from %s\n", pack);
    return on;
}

bool hd_enabled(void) { return on && *pack; }
bool hd_watching(void) { return on; }
const char *hd_pack_dir(void) { return pack; }

static uint8_t *why;

void hd_explain(uint8_t *w) { why = w; }

const char *hd_why_name(int w)
{
    static const char *names[HD_WHY_N] = {
        "", "unwatched", "sprite not in the pack", "sprite without art", "sprite mode",
        "shadow", "drawn over", "layer without art", "layer changed", "edge",
    };
    return w > 0 && w < HD_WHY_N ? names[w] : "";
}

/* Why each pixel would show as the game drew it, from the last watched
   draw there (hd_explain); hd_prepare refines the backdrops' pixels. */
static void explain(const uint8_t *last, const uint8_t *cover, const bool *hd, const index_t *const *ixs)
{
    for (int p = 0; p < 320 * 240; p++) {
        int i = last[p] - 1;
        if (i < 0) { why[p] = shown.bd_layer[p] ? HD_WHY_EDGE : HD_WHY_UNWATCHED; continue; }
        const draw_t *d = &shown.d[i];
        why[p] = cover[p] == 255 ? HD_WHY_DRAWN_OVER : hd[i] ? HD_WHY_EDGE : d->darkens ? HD_WHY_SHADOW :
                 !d->plain && !d->text ? HD_WHY_SPRITE_MODE : ixs[i] ? HD_WHY_SPRITE_NO_ART : HD_WHY_SPRITE_UNKNOWN;
    }
}

static uint32_t xrgb(uint16_t p)
{
    uint32_t r = (p & 31), g = (p >> 5) & 31, b = (p >> 10) & 31;
    return (r << 19 | (r >> 2) << 16) | (g << 11 | (g >> 2) << 8) | (b << 3 | b >> 2);
}

/* How much a shadow darkened pixel u to a: 1 - a / u, if it is that for
   each colour (the blitter halves them, and blends the edges of its runs
   1/4, 1/2 or 3/4 of the way to that; the bios' panel is darker) and a / u
   is at least least; else 0. */
static int darkening(uint16_t u, uint16_t a, double least)
{
    int su = 0, sa = 0;
    for (int ch = 0; ch < 3; ch++) { su += u >> 5 * ch & 31; sa += a >> 5 * ch & 31; }
    if (su < 6 || sa >= su) return 0;
    double f = (double)sa / su;
    if (f < least) return 0;
    for (int ch = 0; ch < 3; ch++)
        if (fabs((a >> 5 * ch & 31) - f * (u >> 5 * ch & 31)) > 1.5) return 0;
    return (int)((1 - f) * 255 + 0.5);
}

// Each colour at most by steps apart.
static bool near555(uint16_t a, uint16_t b, int by)
{
    for (int c = 0; c < 15; c += 5) {
        int d = (a >> c & 31) - (b >> c & 31);
        if (d < -by || d > by) return false;
    }
    return true;
}

// The cover map (hd_prepare) and last (1 + the last draw that wrote each
// pixel), for the first n shown draws, hd[i]: draw i is drawn in HD.
static void cover_map(uint8_t *cover, uint8_t *last, int n, const bool *hd, const index_t *const *ixs, const uint16_t *f)
{
    memset(cover, 0, 320 * 240);
    memset(last, 0, 320 * 240);
    for (int i = 0; i < n; i++) {
        const draw_t *d = &shown.d[i];
        const index_t *ix = ixs[i];
        if (d->after == NONE) continue;
        const uint16_t *u = &shown.pool[d->under], *a = &shown.pool[d->after];
        for (int y = 0; y < d->rh; y++)
            for (int x = 0; x < d->rw; x++) {
                int j = y * d->rw + x;
                if (u[j] == a[j]) continue;
                if (hd[i] && !erases(d, ix, d->rx + x, d->ry + y)) continue;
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
    // a still put over the draws before it (whose art would show at the
    // edges of what is drawn over the still: the VS screen's Vs)
    for (int r = 0; r < shown.nburied; r++) {
        int k = shown.buried[r].n < n ? shown.buried[r].n : n;
        for (int y = shown.buried[r].y0; y < shown.buried[r].y1 && k; y++)
            for (int x = shown.buried[r].x0; x < shown.buried[r].x1; x++)
                if (cover[y * 320 + x] < k + 1) cover[y * 320 + x] = (uint8_t)(k + 1);
    }
}

static int clampf(double v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : (int)v; }

// The colour draw d put at picture pixel (x, y), from its index; false if none.
static bool colour_at(const draw_t *d, const index_t *ix, int x, int y, uint16_t *c)
{
    float u = (x + 0.5f - d->x0) * ix->w / (d->x1 - d->x0), v = (y + 0.5f - d->y0) * ix->h / (d->y1 - d->y0);
    if (u < 0 || v < 0 || u >= ix->w || v >= ix->h) return false;
    int px = d->mirrored ? ix->w - 1 - (int)u : (int)u;
    uint8_t i = ix->px[(int)v * ix->w + px];
    if (i >= 128) return false;
    *c = d->palette[i];
    return true;
}

// How see-through draws (half each) and glowing ones (added) mix their
// colour c with what is under them.
static uint16_t mix(const draw_t *d, uint16_t under, uint16_t c)
{
    if (!d->glow) return (uint16_t)(((under & 0x7bde) + (c & 0x7bde)) >> 1);
    uint16_t v = 0;
    for (int ch = 0; ch < 15; ch += 5) {
        int s = (under >> ch & 31) + (c >> ch & 31);
        v |= (uint16_t)((s > 31 ? 31 : s) << ch);
    }
    return v;
}

/* A combo's name drawn instead of the game's picture (words.h) at the
   game's resolution, into k (the picture, BGR555, with the HD draws
   erased): the picture erased, the name put in its place with its palette,
   and the draws after it that aren't drawn in HD done again over it where
   they mix with what is under them (the flash as a name comes up); where
   one covers it, or the pixels aren't as the draws say, they stay. The
   cover map is updated. */
static void swap_word(int i, const index_t *const *ixs, const bool *hd, int n, uint16_t *k, uint8_t *cover)
{
    const draw_t *d = &shown.d[i];
    const word_t *w = d->word;
    const uint16_t *ui = &shown.pool[d->under], *ai = &shown.pool[d->after];
    int nx0 = clampf(floor(d->wx0), clampi(d->clip_x0, 0, 320), 320), nx1 = clampf(ceil(d->wx1), 0, clampi(d->clip_x1, 0, 320));
    int ny0 = clampf(floor(d->wy0), clampi(d->clip_y0, 0, 240), 240), ny1 = clampf(ceil(d->wy1), 0, clampi(d->clip_y1, 0, 240));
    int x0 = nx0 < d->rx ? nx0 : d->rx, x1 = nx1 > d->rx + d->rw ? nx1 : d->rx + d->rw;
    int y0 = ny0 < d->ry ? ny0 : d->ry, y1 = ny1 > d->ry + d->rh ? ny1 : d->ry + d->rh;
    // the later draws over it
    int later[MAX_DRAWS], nl = 0;
    for (int j = i + 1; j < n; j++) {
        const draw_t *o = &shown.d[j];
        if (!hd[j] && o->after != NONE && o->rx < x1 && x0 < o->rx + o->rw && o->ry < y1 && y0 < o->ry + o->rh) later[nl++] = j;
    }
    for (int y = y0; y < y1; y++)
        for (int x = x0; x < x1; x++) {
            int p = y * 320 + x, ji = -1;
            bool in_i = x >= d->rx && x < d->rx + d->rw && y >= d->ry && y < d->ry + d->rh;
            if (in_i) ji = (y - d->ry) * d->rw + x - d->rx;
            // what each later draw did here: it must mix, and be redone
            int over[MAX_DRAWS], no = 0;
            bool whole = false;
            for (int m = 0; m < nl && !whole; m++) {
                const draw_t *o = &shown.d[later[m]];
                if (x < o->rx || x >= o->rx + o->rw || y < o->ry || y >= o->ry + o->rh) continue;
                int jo = (y - o->ry) * o->rw + x - o->rx;
                if (shown.pool[o->under + (uint32_t)jo] == shown.pool[o->after + (uint32_t)jo]) continue;
                uint16_t c;
                whole = !(o->translucent || o->glow) || !ixs[later[m]] || !colour_at(o, ixs[later[m]], x, y, &c) ||
                        (mix(o, shown.pool[o->under + (uint32_t)jo], c) & 0x7fff) != (shown.pool[o->after + (uint32_t)jo] & 0x7fff);
                over[no++] = later[m];
            }
            if (whole) continue;
            // what was there after the game's picture, and instead
            uint16_t was = in_i ? ai[ji] : no ? shown.pool[shown.d[over[0]].under + (uint32_t)((y - shown.d[over[0]].ry) * shown.d[over[0]].rw + x - shown.d[over[0]].rx)] : k[p];
            uint16_t now = was;
            bool name = false;
            float fu = (x + 0.5f - d->wx0) * w->w / (d->wx1 - d->wx0), fv = (y + 0.5f - d->wy0) * w->h / (d->wy1 - d->wy0);
            if (x >= nx0 && x < nx1 && y >= ny0 && y < ny1 && fu >= 0 && fv >= 0 && fu < w->w && fv < w->h &&
                w->px[(int)fv * w->w + (int)fu] != 255) {
                now = d->palette[w->px[(int)fv * w->w + (int)fu]];
                name = true;
            } else if (in_i && ui[ji] != ai[ji] && erases(d, ixs[i], x, y)) now = ui[ji];
            for (int m = 0; m < no; m++) {
                const draw_t *o = &shown.d[over[m]];
                uint16_t c;
                colour_at(o, ixs[over[m]], x, y, &c);
                was = mix(o, was, c);
                now = mix(o, now, c);
            }
            if ((was & 0x7fff) != (k[p] & 0x7fff)) continue;    // something else drew here
            k[p] = now;
            if (!no) cover[p] = name ? (uint8_t)(i + 1) : cover[p] == i + 1 ? 0 : cover[p];
        }
}

void hd_words_native(uint32_t *picture)
{
    int n = on ? shown.n : 0, i = 0;
    while (i < n && !(shown.d[i].word && !shown.d[i].word->same && shown.d[i].after != NONE)) i++;
    if (i == n) return;
    static uint16_t k[320 * 240];
    static uint8_t cover[320 * 240], last[320 * 240];
    static bool hd[MAX_DRAWS];
    static const index_t *ixs[MAX_DRAWS];
    const uint16_t *f = video_base();
    memcpy(k, f, sizeof k);
    for (int j = 0; j < n; j++) {
        const draw_t *d = &shown.d[j];
        ixs[j] = (d->plain || d->text) && d->after != NONE ? index_of(d->hash) : NULL;
    }
    cover_map(cover, last, n, hd, ixs, f);
    for (; i < n; i++)
        if (shown.d[i].word && !shown.d[i].word->same && ixs[i] && shown.d[i].after != NONE) swap_word(i, ixs, hd, n, k, cover);
    for (int p = 0; p < 320 * 240; p++)
        if (k[p] != f[p]) picture[p] = xrgb(k[p]);
}

int hd_prepare(uint32_t *picture, uint8_t *cover, hd_item_t *items, int max,
               bool (*ready)(uint64_t, const uint8_t *, int, int),
               uint8_t *bd_mask, int16_t *bd_src, uint8_t *bd_dark, hd_backdrop_t *bds, int *nbd)
{
    static uint16_t k[320 * 240];
    static uint8_t last[320 * 240];               // 1 + the last draw that wrote a pixel
    const uint16_t *f = video_base();
    memcpy(k, f, sizeof k);
    int n = on ? shown.n : 0;
    static bool hd[MAX_DRAWS];
    static const index_t *ixs[MAX_DRAWS];
    for (int i = 0; i < n; i++) {
        const draw_t *d = &shown.d[i];
        const index_t *ix = (d->plain || d->text) && d->after != NONE ? index_of(d->hash) : NULL;
        // a name drawn instead: its own art and index
        const index_t *wix = ix && d->word ? index_of(d->word->hash) : NULL;
        hd[i] = ix && (d->text ? ready(d->hash, NULL, ix->w + 2 * GLYPH_PAD, ix->h + 2 * GLYPH_PAD)
                       : d->word ? wix && ready(d->word->hash, wix->px, wix->w, wix->h)
                       : ready(d->hash, ix->px, ix->w, ix->h));
        if (d->pic) hd[i] = d->after != NONE && ready(d->hash, NULL, d->pw, d->ph);
        ixs[i] = ix;
    }
    cover_map(cover, last, n, hd, ixs, f);
    // shadows over a backdrop's pixels, as it drew them: erased, and the
    // backdrop darkened there instead
    memset(bd_dark, 0, 320 * 240);
    for (int i = 0; on && i < n; i++) {
        const draw_t *d = &shown.d[i];
        if (!d->darkens || d->after == NONE) continue;
        const uint16_t *u = &shown.pool[d->under], *a = &shown.pool[d->after];
        for (int y = 0; y < d->rh; y++)
            for (int x = 0; x < d->rw; x++) {
                int j = y * d->rw + x, p = (d->ry + y) * 320 + d->rx + x, dk;
                if (u[j] == a[j] || last[p] != i + 1 || k[p] != a[j] || !shown.bd_layer[p] || u[j] != shown.bd[p]) continue;
                if (!(dk = darkening(u[j] & 0x7fff, a[j] & 0x7fff, d->deep ? 0.1 : 0.4))) continue;
                k[p] = u[j];
                bd_dark[p] = (uint8_t)dk;
                cover[p] = 0;
            }
    }
    if (why) explain(last, cover, hd, ixs);
    // erase the HD ones, last first: what was under each comes back
    for (int i = n - 1; i >= 0; i--) {
        if (!hd[i]) continue;
        const draw_t *d = &shown.d[i];
        const uint16_t *u = &shown.pool[d->under], *a = &shown.pool[d->after];
        for (int y = 0; y < d->rh; y++)
            for (int x = 0; x < d->rw; x++) {
                int j = y * d->rw + x, p = (d->ry + y) * 320 + d->rx + x;
                if (u[j] != a[j] && k[p] == a[j] && erases(d, ixs[i], d->rx + x, d->ry + y)) k[p] = u[j];
            }
    }
    // names drawn instead whose art isn't in (yet): at the game's resolution
    for (int i = 0; i < n; i++)
        if (shown.d[i].word && !shown.d[i].word->same && !hd[i] && ixs[i]) swap_word(i, ixs, hd, n, k, cover);
    for (int p = 0; p < 320 * 240; p++) picture[p] = xrgb(k[p]);
    // where the picture (without the HD sprites) still shows a backdrop
    *nbd = on ? shown.nb : 0;
    memcpy(bds, shown.b, sizeof shown.b[0] * (size_t)*nbd);
    for (int i = 0; i < *nbd; i++) {
        bds[i].rows_at = bds[i].kind != HD_PICTURE ? &shown.rows[i][0][0] : NULL;
        bds[i].ramp_at = bds[i].kind == HD_SHADE ? shown.ramp[i] : NULL;
    }
    // (a picture's pixels may come out a step brighter or darker: the
    // desert's sky shimmers)
    static uint8_t gone[320 * 240];
    for (int p = 0; p < 320 * 240; p++) {
        int L = shown.bd_layer[p];
        bool same = k[p] == shown.bd[p] || (L && bds[L - 1].kind == HD_PICTURE && near555(k[p], shown.bd[p], 1));
        bd_mask[p] = *nbd && same ? (uint8_t)L : 0;
        gone[p] = L && !same;
        if (why && gone[p] && !last[p]) why[p] = HD_WHY_LAYER_CHANGED;
    }
    // a cloud whose art isn't there yet: the pixels it changed show as the
    // game drew them
    static bool add_ok[MAX_BACKDROPS];
    for (int i = 0; i < *nbd; i++)
        add_ok[i] = bds[i].kind != HD_ADD || ready(bds[i].hash, NULL, bds[i].width, bds[i].rows);
    for (int p = 0; p < 320 * 240 && *nbd; p++) {
        int A = shown.added[p];
        if (!A || !bd_mask[p] || add_ok[A - 1]) continue;
        bd_mask[p] = 0;
        if (why) why[p] = HD_WHY_LAYER_NO_ART;
    }
    // where something unwatched has drawn over a picture, its art round
    // there still has the picture's edges (the warning screen's letters
    // that aren't there any more): the picture's pixels next to one that
    // was far from them go too
    for (int y = 0; y < 240; y++)
        for (int x = 0; x < 320; x++) {
            int p = y * 320 + x, L = bd_mask[p];
            if (!L || bds[L - 1].kind != HD_PICTURE) continue;
            for (int dy = -1; dy <= 1 && bd_mask[p]; dy++)
                for (int dx = -1; dx <= 1; dx++) {
                    int q = p + dy * 320 + dx;
                    if (y + dy < 0 || y + dy >= 240 || x + dx < 0 || x + dx >= 320 || !gone[q] || shown.bd_layer[q] != L ||
                        near555(shown.bd[q], shown.bd[p], 4)) continue;
                    bd_mask[p] = 0;
                    break;
                }
        }
    memcpy(bd_src, shown.bd_src, 320 * 240 * 4);
    int m = 0;
    for (int i = 0; i < n && m < max; i++) {
        if (!hd[i]) continue;
        const draw_t *d = &shown.d[i];
        hd_item_t *it = &items[m++];
        it->hash = d->word ? d->word->hash : d->hash;
        it->x0 = d->x0; it->y0 = d->y0; it->x1 = d->x1; it->y1 = d->y1;
        if (d->word) { it->x0 = d->wx0; it->y0 = d->wy0; it->x1 = d->wx1; it->y1 = d->wy1; }
        if (d->text) { it->x0 -= GLYPH_PAD; it->y0 -= GLYPH_PAD; it->x1 += GLYPH_PAD; it->y1 += GLYPH_PAD; }
        it->mirrored = d->mirrored;
        it->translucent = d->translucent;
        it->glow = d->glow;
        it->text = d->text;
        it->pic = d->pic;
        it->clip_x0 = d->clip_x0; it->clip_y0 = d->clip_y0; it->clip_x1 = d->clip_x1; it->clip_y1 = d->clip_y1;
        it->order = i + 1;
        memcpy(it->palette, d->palette, sizeof it->palette);
    }
    return m;
}

int hd_draws(hd_draw_t *out, int max)
{
    int n = 0;
    for (int i = 0; on && i < shown.n && n < max; i++) {
        const draw_t *d = &shown.d[i];
        if (d->after == NONE || d->text) continue;
        hd_draw_t *o = &out[n++];
        o->hash = d->hash;
        o->glow = d->glow; o->darkens = d->darkens; o->translucent = d->translucent;
        o->x0 = d->x0; o->y0 = d->y0; o->x1 = d->x1; o->y1 = d->y1;
        o->rx = d->rx; o->ry = d->ry; o->rw = d->rw; o->rh = d->rh;
        o->under = &shown.pool[d->under];
        o->after = &shown.pool[d->after];
    }
    return n;
}

int hd_darkening(uint16_t under, uint16_t after) { return darkening(under & 0x7fff, after & 0x7fff, 0.4); }
