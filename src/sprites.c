// Capture of the sprites the games draw (see sprites.h).
#include "sprites.h"
#include "game.h"
#include "hooks.h"
#include "machine.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_SPRITE (256 * 1024)     // far above the largest seen (~6 KB)
#define SEEN_SLOTS (1 << 16)        // sprites and palettes already written

static FILE *draws;
static char dir[1024];
static uint64_t *seen;
static int nseen;
static bool checked, off;

static uint64_t fnv(const void *p, size_t n)
{
    uint64_t h = 0xcbf29ce484222325ull;
    for (size_t i = 0; i < n; i++) h = (h ^ ((const uint8_t *)p)[i]) * 0x100000001b3ull;
    return h | 1;                   // never 0: 0 marks a free slot
}

// True the first time a hash is seen.
static bool first_sight(uint64_t h)
{
    uint32_t i = (uint32_t)(h >> 48);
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

// The sprite's bytes: header and rows, walked by their length bytes.
static size_t sprite_size(uint32_t va, const uint8_t *hdr)
{
    int16_t h;
    memcpy(&h, hdr + 6, 2);
    if (h <= 0) return 0;
    size_t n = 8;
    for (int y = 0; y < h; y++) {
        uint8_t len;
        if (!hook_peek(va + (uint32_t)n, &len, 1) || len == 0) return 0;
        n += len;
        if (n > MAX_SPRITE) return 0;
    }
    return n;
}

static void on_blit(uint32_t pc, bool link, const cpu_t *c, void *user)
{
    (void)pc; (void)link; (void)user;
    if (off) return;
    if (!checked) {                 // the code is loaded from disk after boot
        uint32_t op;
        if (!hook_peek(game.blit, &op, 4)) return;
        if (op != game.blit_op) {
            fprintf(stderr, "KI2_SPRITES: no blitter at %08x in this version (%08x)\n", game.blit, op);
            off = true;
            return;
        }
        checked = true;
    }
    uint32_t va = (uint32_t)c->r[3];
    if (va < 0x88000000u || va >= 0x88800000u || (va & 1)) return;   // the blitter ignores these too
    static uint8_t buf[MAX_SPRITE];
    if (!hook_peek(va, buf, 8)) return;
    size_t n = sprite_size(va, buf);
    if (!n || !hook_peek(va, buf, n)) return;
    uint8_t pal[256];
    if (!hook_peek(0x88000000u + game.blit_palette, pal, sizeof pal)) return;
    uint64_t hs = fnv(buf, n), hp = fnv(pal, sizeof pal);
    save("sprite", hs, buf, n);
    save("pal", hp, pal, sizeof pal);
    // frame sprite palette x y scale_x scale_y mirrored upside_down mode caller address
    fprintf(draws, "%llu %016llx %016llx %d %d %x %x %d %d %d %08x %08x\n",
            (unsigned long long)machine_frame(), (unsigned long long)hs, (unsigned long long)hp,
            (int32_t)c->r[23], (int32_t)c->r[24], (uint32_t)c->r[9], (uint32_t)c->r[11],
            (int32_t)c->r[12] < 0, (int32_t)c->r[18] < 0, (int32_t)c->r[22],
            (uint32_t)c->r[31], va);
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
    fprintf(draws, "# frame sprite palette x y scale_x scale_y mirrored upside_down mode caller address\n");
    seen = calloc(SEEN_SLOTS, sizeof *seen);
    atexit(close_draws);
    hook_add(game.blit, on_blit, NULL);
}
