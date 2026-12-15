// Combo names on screen (see words.h).
#include "words.h"
#include "announcer.h"
#include "config.h"
#include "game.h"
#include "hd.h"
#include "mem.h"
#include "third_party/stb_image.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_PICS 16                 // as combo_word_names
#define MAX_WORDS 32
#define MAX_PIECES 64

typedef struct { int pic, x0, y0, x1, y1, dx, dy; } piece_t;   // dx, dy: in the name

// A name to show, made once for each bank it is made from. Never freed:
// hd_gl.c's loader reads them.
typedef struct {
    int line;
    uint32_t bank;
    bool none;                      // it can't be shown
    bool spelt;
    word_t w;
    int npieces;
    piece_t piece[MAX_PIECES];
    // the pictures it is made from: their hash (their art's name), header
    // and colour indices
    uint64_t pic_hash[MAX_PICS];
    int pic_ox[MAX_PICS], pic_oy[MAX_PICS], pic_w[MAX_PICS], pic_h[MAX_PICS];
    uint8_t *pic_px[MAX_PICS];
} entry_t;

static entry_t cache[MAX_WORDS];
static int ncache;

bool words_wanted(void)
{
    return announcer_on() && cfg.announcer_names != 0 && game.combo_words && game.combo_display;
}

void words_init(void)
{
    if (words_wanted() && !hd_watching()) hd_init("");
}

static uint32_t rd32(uint32_t at)
{
    const uint8_t *p = &ram2[at];
    return p[0] | p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

// The bank of pictures of names, if it is in RAM: where it starts and
// each picture's place (RAM offsets). Returns how many (0: not there).
static int bank(uint32_t *base, uint32_t *at)
{
    uint32_t b = rd32(game.combo_words) - 0x88000000u + game.combo_words_off;
    if (b > RAM2_SIZE - 8 - 4 * MAX_PICS || rd32(b) != game.combo_words_head) return 0;
    int n = 0;
    for (; n < MAX_PICS && game.combo_word_names[n]; n++)
        if ((at[n] = b + rd32(b + 8 + 4u * n)) > RAM2_SIZE - 8) return 0;
    *base = b;
    return n;
}

// Picture i of the bank into e: its colour indices, as the blitter reads
// them (sprites.h), the right way up.
static bool picture(entry_t *e, int i, const uint32_t *at)
{
    if (e->pic_px[i]) return true;
    const uint8_t *d = &ram2[at[i]];
    bool glow;
    uint32_t size = sprite_check(d, RAM2_SIZE - at[i], &glow);
    if (!size || glow) return false;
    int w = (int16_t)(d[4] | d[5] << 8), h = (int16_t)(d[6] | d[7] << 8);
    uint8_t *px = malloc((size_t)w * h);
    if (!px) return false;
    memset(px, 255, (size_t)w * h);
    const uint8_t *p = d + 8;
    for (int y = h - 1; y >= 0; y--) {      // rows are stored bottom first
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
    e->pic_hash[i] = sprite_hash(d, size);
    e->pic_ox[i] = (int16_t)(d[0] | d[1] << 8);
    e->pic_oy[i] = (int16_t)(d[2] | d[3] << 8);
    e->pic_w[i] = w;
    e->pic_h[i] = h;
    e->pic_px[i] = px;
    return true;
}

static const combo_letter_t *letter(char c)
{
    for (int i = 0; i < game.combo_letters_n; i++)
        if (game.combo_letters[i].c == c) return &game.combo_letters[i];
    return NULL;
}

// The name spelt from the letters: its pieces, then its colour indices.
static bool spell(entry_t *e, const char *name, const uint32_t *at, int n)
{
    int x = 0, w = 0, h = 0;
    for (const char *c = name; *c; c++) {
        const combo_letter_t *l = letter((char)toupper((unsigned char)*c));
        if (!l) return false;
        for (int k = 0; k < 6 && l->piece[k].x1; k++) {
            const letter_piece_t *q = &l->piece[k];
            if (q->picture >= n || !picture(e, q->picture, at) || e->npieces == MAX_PIECES ||
                q->x1 > e->pic_w[q->picture] || q->y1 > e->pic_h[q->picture] || q->x0 >= q->x1 || q->y0 >= q->y1) return false;
            piece_t *p = &e->piece[e->npieces++];
            *p = (piece_t){ q->picture, q->x0, q->y0, q->x1, q->y1, x + q->dx, q->dy };
            if (p->dx + p->x1 - p->x0 > w) w = p->dx + p->x1 - p->x0;
            if (p->dy + p->y1 - p->y0 > h) h = p->dy + p->y1 - p->y0;
        }
        x += l->advance;
    }
    if (!w || !h) return false;
    uint8_t *px = malloc((size_t)w * h);
    if (!px) return false;
    memset(px, 255, (size_t)w * h);
    for (int i = 0; i < e->npieces; i++) {
        const piece_t *p = &e->piece[i];
        const uint8_t *src = e->pic_px[p->pic];
        for (int y = p->y0; y < p->y1; y++)
            for (int sx = p->x0; sx < p->x1; sx++) {
                uint8_t v = src[y * e->pic_w[p->pic] + sx];
                if (v != 255) px[(p->dy + y - p->y0) * w + p->dx + sx - p->x0] = v;
            }
    }
    // its art's name: the name and what it is made of
    uint8_t key[16 + MAX_PIECES * 15];
    size_t k = strlen(name) < 15 ? strlen(name) : 15;
    memcpy(key, name, k);
    for (int i = 0; i < e->npieces; i++) {
        const piece_t *p = &e->piece[i];
        memcpy(key + k, &e->pic_hash[p->pic], 8);
        int v[6] = { p->x0, p->y0, p->x1, p->y1, p->dx, p->dy };
        for (int j = 0; j < 6; j++) key[k + 8 + (size_t)j] = (uint8_t)v[j];
        key[k + 14] = (uint8_t)(p->dx >> 8);
        k += 15;
    }
    e->w = (word_t){ sprite_hash(key, k), w / 2, e->pic_oy[e->piece[0].pic], w, h, px };
    e->spelt = true;
    return true;
}

// The game's own picture of the name if it has one, else the name spelt.
static bool make(entry_t *e, const uint32_t *at, int n)
{
    const char *name = announcer_line_name(e->line);
    if (!name) return false;
    for (int i = 0; i < n; i++)
        if (!strcmp(game.combo_word_names[i], name)) {
            if (!picture(e, i, at)) return false;
            e->w = (word_t){ e->pic_hash[i], e->pic_ox[i], e->pic_oy[i], e->pic_w[i], e->pic_h[i], e->pic_px[i] };
            return true;
        }
    return spell(e, name, at, n);
}

static const entry_t *word_for(int line, uint32_t base, const uint32_t *at, int n)
{
    for (int i = 0; i < ncache; i++)
        if (cache[i].line == line && cache[i].bank == base) return &cache[i];
    if (ncache == MAX_WORDS) return NULL;
    entry_t *e = &cache[ncache];
    memset(e, 0, sizeof *e);
    e->line = line;
    e->bank = base;
    e->none = !make(e, at, n);
    ncache++;
    return e;
}

const word_t *words_instead(const sprite_draw_t *s)
{
    if (!words_wanted() || s->mirrored || s->upside_down) return NULL;
    uint32_t base = 0, at[MAX_PICS];
    int n = bank(&base, at), pic = 0;
    while (pic < n && at[pic] != s->va - 0x88000000u) pic++;
    if (pic == n) return NULL;
    // whose combo it is: the display on that side of the screen
    int p = s->x < 160 * 4096 ? 0 : 1, hits = ram2[game.combo_display + 2u * p + 1];
    if (hits >= 13 && game.combo_ultra && (ram2[game.combo_ultra] | ram2[game.combo_ultra + 1]))
        return NULL;                // the voice says Ultra instead
    int line = announcer_says_instead(announcer_line(game.combo_word_names[pic]), hits);
    const entry_t *e = line >= 0 ? word_for(line, base, at, n) : NULL;
    return e && !e->none ? &e->w : NULL;
}

/* ---------------------------------------------------------------- */
/* HD art                                                            */
/* ---------------------------------------------------------------- */

// Does the piece have an opaque pixel at or next to (x, y)? Its art's soft
// edges belong to it there; past them, they belong to the next letter.
static bool own_edge(const entry_t *e, const piece_t *p, int x, int y)
{
    for (int dy = -1; dy <= 1; dy++)
        for (int dx = -1; dx <= 1; dx++) {
            int u = x + dx, v = y + dy;
            if (u >= p->x0 && u < p->x1 && v >= p->y0 && v < p->y1 && e->pic_px[p->pic][v * e->pic_w[p->pic] + u] != 255)
                return true;
        }
    return false;
}

// s over d, both RGBA with straight alpha.
static void over(uint8_t *d, const uint8_t *s)
{
    float sa = s[3] / 255.0f, da = d[3] / 255.0f * (1 - sa), a = sa + da;
    if (sa <= 0) return;
    for (int c = 0; c < 3; c++) d[c] = (uint8_t)((s[c] * sa + d[c] * da) / a + 0.5f);
    d[3] = (uint8_t)(a * 255 + 0.5f);
}

int words_art(uint64_t hash, const char *pack, uint8_t **rgba, uint16_t **ref, int *w, int *h)
{
    const entry_t *e = NULL;
    for (int i = 0; i < ncache && !e; i++)
        if (cache[i].spelt && cache[i].w.hash == hash) e = &cache[i];
    if (!e) return -1;
    *rgba = NULL;
    *ref = NULL;
    // the art of each picture it is made from, all upscaled the same
    uint8_t *art[MAX_PICS] = { 0 };
    int s = 0, ok = 1;
    for (int i = 0; i < e->npieces && ok; i++) {
        int pic = e->piece[i].pic, aw, ah, c;
        if (art[pic]) continue;
        char path[1200];
        snprintf(path, sizeof path, "%s/%016llx.png", pack, (unsigned long long)e->pic_hash[pic]);
        art[pic] = stbi_load(path, &aw, &ah, &c, 4);
        if (!art[pic] || aw % e->pic_w[pic] || aw / e->pic_w[pic] != ah / e->pic_h[pic] || ah % e->pic_h[pic] ||
            (s && aw / e->pic_w[pic] != s)) ok = 0;
        else s = aw / e->pic_w[pic];
        if (ok && !*ref) {          // the palette it was made with: the same for all of them
            snprintf(path, sizeof path, "%s/%016llx.pal", pack, (unsigned long long)e->pic_hash[pic]);
            FILE *f = fopen(path, "rb");
            *ref = malloc(256);
            if (!f || !*ref || fread(*ref, 1, 256, f) != 256) ok = 0;
            if (f) fclose(f);
        }
    }
    int W = e->w.w * s, H = e->w.h * s;
    if (ok && !(*rgba = calloc((size_t)W * H, 4))) ok = 0;
    for (int i = 0; i < e->npieces && ok; i++) {
        const piece_t *p = &e->piece[i];
        int aw = e->pic_w[p->pic] * s;
        for (int y = p->y0 * s; y < p->y1 * s; y++)
            for (int x = p->x0 * s; x < p->x1 * s; x++)
                if (own_edge(e, p, x / s, y / s))
                    over(*rgba + ((size_t)(p->dy * s + y - p->y0 * s) * W + (size_t)(p->dx * s + x - p->x0 * s)) * 4,
                         art[p->pic] + ((size_t)y * aw + x) * 4);
    }
    for (int i = 0; i < MAX_PICS; i++) stbi_image_free(art[i]);
    if (!ok) {
        free(*rgba); free(*ref);
        *rgba = NULL; *ref = NULL;
        return 0;
    }
    *w = W;
    *h = H;
    return 1;
}
