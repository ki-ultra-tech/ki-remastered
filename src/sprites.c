// The sprites the games draw: watching the blitter, capture and extraction
// (see sprites.h).
#include "sprites.h"
#include "game.h"
#include "hooks.h"
#include "ide.h"
#include "machine.h"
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

#define MAX_SPRITE (256 * 1024)     // far above the largest seen (~6 KB)
#define MAX_WATCH 4

static sprite_watch_fn watchers[MAX_WATCH];
static int nwatch;
static bool hooked, checked, off;

uint64_t sprite_hash(const void *p, size_t n)
{
    uint64_t h = 0xcbf29ce484222325ull;
    for (size_t i = 0; i < n; i++) h = (h ^ ((const uint8_t *)p)[i]) * 0x100000001b3ull;
    return h | 1;                   // never 0: 0 marks a free slot
}

bool sprite_is_glow_mode(int mode) { return (mode & 0xff0) >= 0x60 && (mode & 0xff0) <= 0xb0; }

static int16_t rd16(const uint8_t *p) { return (int16_t)(p[0] | p[1] << 8); }

// One row of either kind, data[0..len): true if it parses exactly and stays
// within the width.
static bool row_plain(const uint8_t *r, int len, int w)
{
    int p = 0, x = 0;
    while (p < len) {
        if (p + 3 > len) return false;
        int skip = r[p + 1], count = r[p + 2];
        if (r[p] & 0xc9) return false;          // no other flag bits are used
        p += 3;
        if (p + count > len) return false;
        for (int i = 0; i < count; i++) if (r[p + i] & 1) return false;
        x += skip + count;
        if (x > w) return false;
        p += count;
    }
    return true;
}

static bool row_glow(const uint8_t *r, int len, int w)
{
    int p = 0, x = 0;
    while (p < len) {
        x += r[p++];
        while (p < len && r[p]) { x += (r[p] & 7) + 1; p++; }
        if (p < len) p++;                       // the zero before the next skip
        if (x > w) return false;
    }
    return true;
}

uint32_t sprite_check(const uint8_t *d, size_t n, bool *glow)
{
    if (n < 9) return 0;
    int ox = rd16(d), oy = rd16(d + 2), w = rd16(d + 4), h = rd16(d + 6);
    if (w <= 0 || w > 512 || h <= 0 || h > 512 || ox < -1024 || ox > 1024 || oy < -1024 || oy > 1024) return 0;
    bool plain = true, gl = true, any = false;
    size_t p = 8;
    for (int y = 0; y < h; y++) {
        if (p >= n) return 0;
        int len = d[p];
        if (!len || p + len > n) return 0;
        if (len > 1) any = true;
        if (plain) plain = row_plain(d + p + 1, len - 1, w);
        if (gl) gl = row_glow(d + p + 1, len - 1, w);
        if (!plain && !gl) return 0;
        p += len;
    }
    if (!any) return 0;
    if (glow) *glow = !plain;
    return (uint32_t)p;
}

/* ---------------------------------------------------------------- */
/* Watching the blitter                                             */
/* ---------------------------------------------------------------- */

static void on_blit(uint32_t pc, bool link, const cpu_t *c, void *user)
{
    (void)pc; (void)link; (void)user;
    if (off) return;
    if (!checked) {                 // the code is loaded from disk after boot
        uint32_t op;
        if (!hook_peek(game.blit, &op, 4)) return;
        if (op != game.blit_op) {
            fprintf(stderr, "sprites: no blitter at %08x in this version (%08x)\n", game.blit, op);
            off = true;
            return;
        }
        checked = true;
    }
    static uint8_t buf[MAX_SPRITE];
    static sprite_draw_t d;
    uint32_t va = (uint32_t)c->r[3];
    if (va < 0x88000000u || va >= 0x88800000u || (va & 1)) return;   // the blitter ignores these too
    if (!hook_peek(va, buf, 8)) return;
    int16_t h = rd16(buf + 6);
    if (h <= 0) return;
    size_t n = 8;
    for (int y = 0; y < h; y++) {   // walk the rows by their length bytes
        uint8_t len;
        if (!hook_peek(va + (uint32_t)n, &len, 1) || !len) return;
        n += len;
        if (n > MAX_SPRITE) return;
    }
    if (!hook_peek(va, buf, n)) return;
    if (!hook_peek(0x88000000u + game.blit_palette, d.palette, sizeof d.palette)) return;
    d.va = va;
    d.data = buf;
    d.size = (uint32_t)n;
    d.hash = sprite_hash(buf, n);
    d.ox = rd16(buf); d.oy = rd16(buf + 2); d.w = rd16(buf + 4); d.h = h;
    d.x = (int32_t)c->r[23] * 16;
    d.y = (int32_t)c->r[24] * 16;
    d.sx = (int32_t)c->r[9];
    d.sy = (int32_t)c->r[11];
    d.y_adjust = (int32_t)c->r[4];
    d.mirrored = (int32_t)c->r[12] < 0;
    d.upside_down = (int32_t)c->r[18] < 0;
    d.mode = (int32_t)c->r[22];
    d.clip_x0 = (int32_t)c->r[26]; d.clip_x1 = (int32_t)c->r[27];
    d.clip_y0 = (int32_t)c->r[28]; d.clip_y1 = (int32_t)c->r[30];
    uint32_t dest = 0;
    if (game.blit_dest_ptr) hook_peek(0x88000000u + game.blit_dest, &dest, 4);
    else { uint8_t b = 0; hook_peek(0x88000000u + game.blit_dest, &b, 1); dest = (b & 1) ? 0x58000 : 0x30000; }
    d.buffer = (dest & 0xfffff) == 0x58000;
    for (int i = 0; i < nwatch; i++) watchers[i](&d);
}

bool sprites_watch(sprite_watch_fn fn)
{
    if (!game.blit || nwatch == MAX_WATCH) return false;
    watchers[nwatch++] = fn;
    if (!hooked) hooked = hook_add(game.blit, on_blit, NULL);
    return hooked;
}

/* ---------------------------------------------------------------- */
/* Capture and extraction                                           */
/* ---------------------------------------------------------------- */

#define SEEN_SLOTS (1 << 17)        // sprites and palettes already written

static FILE *draws;
static char dir[1024];
static uint64_t *seen;
static int nseen;

// True the first time a hash is seen.
static bool first_sight(uint64_t h)
{
    if (!seen) seen = calloc(SEEN_SLOTS, sizeof *seen);
    uint32_t i = (uint32_t)(h >> 47);
    while (seen[i] && seen[i] != h) i = (i + 1) & (SEEN_SLOTS - 1);
    if (seen[i] || nseen == SEEN_SLOTS * 3 / 4) return false;
    seen[i] = h;
    nseen++;
    return true;
}

static void save(const char *kind, uint64_t h, const void *p, size_t n)
{
    if (!first_sight(h)) return;
    char path[1100];
    snprintf(path, sizeof path, "%s/%s_%016llx.bin", dir, kind, (unsigned long long)h);
    FILE *f = fopen(path, "wb");
    if (f) { fwrite(p, 1, n, f); fclose(f); }
}

static void capture(const sprite_draw_t *d)
{
    uint64_t hp = sprite_hash(d->palette, sizeof d->palette);
    save("sprite", d->hash, d->data, d->size);
    save("pal", hp, d->palette, sizeof d->palette);
    // frame sprite palette x y scale_x scale_y mirrored upside_down mode buffer address
    fprintf(draws, "%llu %016llx %016llx %d %d %x %x %d %d %d %d %08x\n",
            (unsigned long long)machine_frame(), (unsigned long long)d->hash, (unsigned long long)hp,
            d->x, d->y, d->sx, d->sy, d->mirrored, d->upside_down, d->mode, d->buffer, d->va);
}

static void close_draws(void) { if (draws) fclose(draws); }

void sprites_debug_init(void)
{
    const char *d = getenv("KI2_SPRITES");
    if (!d || draws) return;
    if (!game.blit) { fprintf(stderr, "KI2_SPRITES: the blitter of %s is not known\n", game.title); return; }
    snprintf(dir, sizeof dir, "%s", d);
    char path[1100];
    snprintf(path, sizeof path, "%s/draws.txt", dir);
    if (!(draws = fopen(path, "w"))) { fprintf(stderr, "KI2_SPRITES: cannot write %s\n", path); return; }
    fprintf(draws, "# frame sprite palette x y scale_x scale_y mirrored upside_down mode buffer address\n");
    atexit(close_draws);
    sprites_watch(capture);
}

// A palette block on the disk: 256 bytes on a 256-byte boundary, colour 0
// black, 125 colours, 3 zero words of padding; colours are 15-bit.
static bool is_palette(const uint8_t *p)
{
    uint16_t c[128];
    memcpy(c, p, sizeof c);
    if (c[0] || c[125] || c[126] || c[127]) return false;
    int distinct = 0;
    for (int i = 1; i < 125; i++) {
        if (c[i] & 0x8000) return false;
        if (c[i] != c[i - 1]) distinct++;
    }
    return distinct >= 60;
}

int sprites_extract(const char *out)
{
    snprintf(dir, sizeof dir, "%s", out);
    make_dir(dir);
    char path[1100];
    snprintf(path, sizeof path, "%s/disk.txt", dir);
    FILE *idx = fopen(path, "w");
    if (!idx) { fprintf(stderr, "cannot write %s\n", path); return -1; }
    fprintf(idx, "# kind offset hash [width height origin_x origin_y glow]\n");
    // a window of the image, with room for a sprite running past its end
    enum { WIN = 8 << 20, OVER = MAX_SPRITE };
    uint8_t *buf = malloc(WIN + OVER);
    uint64_t size = ide_image_size(), next = 0;
    int nspr = 0, npal = 0;
    for (uint64_t base = 0; base < size; base += WIN) {
        size_t n = size - base < (uint64_t)WIN + OVER ? (size_t)(size - base) : (size_t)WIN + OVER;
        ide_read_image(base, buf, n);
        size_t lim = size - base < WIN ? (size_t)(size - base) : WIN, o;
        for (o = next > base ? (size_t)(next - base) : 0; o < lim; o += 4) {
            if (!(o & 255) && o + 256 <= n && is_palette(buf + o)) {
                uint64_t h = sprite_hash(buf + o, 256);
                save("pal", h, buf + o, 256);
                fprintf(idx, "pal %llx %016llx\n", (unsigned long long)(base + o), (unsigned long long)h);
                npal++;
                o += 252;
                continue;
            }
            bool glow;
            uint32_t len = sprite_check(buf + o, n - o, &glow);
            if (!len) continue;
            uint64_t h = sprite_hash(buf + o, len);
            save("sprite", h, buf + o, len);
            fprintf(idx, "sprite %llx %016llx %d %d %d %d %d\n", (unsigned long long)(base + o),
                    (unsigned long long)h, rd16(buf + o + 4), rd16(buf + o + 6), rd16(buf + o), rd16(buf + o + 2), glow);
            nspr++;
            o += (len + 3) / 4 * 4 - 4;
        }
        next = base + o;            // past lim if a sprite ran over the window's end
        fprintf(stderr, "\rextract: %3d%%  %d sprites, %d palettes", (int)((base + lim) * 100 / size), nspr, npal);
    }
    fprintf(stderr, "\n");
    free(buf);
    fclose(idx);
    return nspr;
}
