// Combo names on screen (see words.h).
#include "words.h"
#include "announcer.h"
#include "config.h"
#include "game.h"
#include "hd.h"
#include "mem.h"
#include "chrome.h"
#include <ctype.h>
#include <stdlib.h>
#include <string.h>

#define MAX_PICS 16                 // as combo_word_names
#define MAX_WORDS 192               // names of each bank seen, the game's own included, and
                                    // the other chrome pictures (profile chrome_sprites)
#define MAX_PIECES 64

typedef struct { int pic, x0, y0, x1, y1, dx, dy; } piece_t;   // dx, dy: in the name

// A name to show, made once for each bank it is made from. Never freed:
// hd_gl.c's loader reads them.
typedef struct {
    int line;                       // the announcer's; -1 - picture: the game's own name;
                                    // CHROME: another chrome picture, bank its place in the list
    uint32_t bank;
    uint16_t pal[128];              // the colours it was first drawn in (its HD art's)
    bool none;                      // it can't be shown
    bool own;                       // in chrome of its own colours, not combo_chrome's
    word_t w;
    int npieces;
    piece_t piece[MAX_PIECES];
    // the pictures it is made from: their hash (their art's name), header
    // and colour indices
    uint64_t pic_hash[MAX_PICS];
    int pic_ox[MAX_PICS], pic_oy[MAX_PICS], pic_w[MAX_PICS], pic_h[MAX_PICS];
    uint8_t *pic_px[MAX_PICS];
} entry_t;

#define CHROME (-1000)

static entry_t cache[MAX_WORDS];
static int ncache;

bool words_wanted(void)
{
    return announcer_on() && cfg.announcer_names != 0 && game.combo_words && game.combo_display;
}

// Drawing art from a pack: then every name is drawn in HD in chrome made
// from its own pixels (chrome.h), the game's own too, not from the pack's
// art of it, which is lumpy at 13 pixels tall; so are the game's other
// chrome pictures (profile chrome_sprites).
static bool lettering(void)
{
    return hd_enabled() && (game.combo_words || game.chrome_sprites_n);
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

// Sprite d (size bytes) into picture i of e: its colour indices, as the
// blitter reads them (sprites.h), the right way up.
static bool decode(entry_t *e, int i, const uint8_t *d, uint32_t size)
{
    int w = (int16_t)(d[4] | d[5] << 8), h = (int16_t)(d[6] | d[7] << 8);
    if (w <= 0 || h <= 0) return false;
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

// Picture i of the bank into e.
static bool picture(entry_t *e, int i, const uint32_t *at)
{
    if (e->pic_px[i]) return true;
    const uint8_t *d = &ram2[at[i]];
    bool glow;
    uint32_t size = sprite_check(d, RAM2_SIZE - at[i], &glow);
    return size && !glow && decode(e, i, d, size);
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
        const combo_letter_t *l = letter(*c == '-' ? ' ' : (char)toupper((unsigned char)*c));   // holy-shit: two words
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
    e->w = (word_t){ sprite_hash(key, k), w / 2, e->pic_oy[e->piece[0].pic], w, h, px, false };
    return true;
}

static bool own(entry_t *e, int i, const uint32_t *at)
{
    if (!picture(e, i, at)) return false;
    e->w = (word_t){ e->pic_hash[i], e->pic_ox[i], e->pic_oy[i], e->pic_w[i], e->pic_h[i], e->pic_px[i], false };
    return true;
}

// The game's own picture of the name if it has one, else the name spelt.
// Its art's name is its own: the HD art is made from it (words_art).
static bool make(entry_t *e, const uint32_t *at, int n)
{
    bool ok = false;
    if (e->line == CHROME) {
        ok = own(e, 0, at);
        e->w.same = true;
    } else if (e->line < 0) {
        ok = own(e, -1 - e->line, at);
        e->w.same = true;
    } else {
        const char *name = announcer_line_name(e->line);
        int i = 0;
        while (name && i < n && strcmp(game.combo_word_names[i], name)) i++;
        ok = name && (i < n ? own(e, i, at) : spell(e, name, at, n));
    }
    if (!ok) return false;
    uint8_t key[16] = "lettered";
    memcpy(key + 8, &e->w.hash, 8);
    e->w.hash = sprite_hash(key, sizeof key);
    return true;
}

static entry_t *find(int line, uint32_t base)
{
    for (int i = 0; i < ncache; i++)
        if (cache[i].line == line && cache[i].bank == base) return &cache[i];
    return NULL;
}

static entry_t *add(int line, uint32_t base, const uint16_t *pal)
{
    if (ncache == MAX_WORDS) return NULL;
    entry_t *e = &cache[ncache++];
    memset(e, 0, sizeof *e);
    e->line = line;
    e->bank = base;
    memcpy(e->pal, pal, sizeof e->pal);
    return e;
}

static const entry_t *word_for(int line, uint32_t base, const uint32_t *at, int n, const uint16_t *pal)
{
    entry_t *e = find(line, base);
    if (e || !(e = add(line, base, pal))) return e;
    e->none = !make(e, at, n);
    return e;
}

// Another of the game's chrome pictures (profile chrome_sprites): drawn the
// same way as the names, in chrome made from its pixels.
static const word_t *chrome_picture(const sprite_draw_t *s)
{
    int i = 0;
    while (i < game.chrome_sprites_n && game.chrome_sprites[i].hash != s->hash) i++;
    if (i == game.chrome_sprites_n) return NULL;
    bool glow;
    if (!sprite_check(s->data, s->size, &glow) || glow) return NULL;   // glows are another format
    entry_t *e = find(CHROME, (uint32_t)i);
    if (!e && (e = add(CHROME, (uint32_t)i, s->palette))) {
        e->own = game.chrome_sprites[i].own;
        e->none = !decode(e, 0, s->data, s->size) || !make(e, NULL, 0);
    }
    return e && !e->none ? &e->w : NULL;
}

const word_t *words_instead(const sprite_draw_t *s)
{
    bool swap = words_wanted(), clean = lettering();
    if ((!swap && !clean) || s->mirrored || s->upside_down) return NULL;
    uint32_t base = 0, at[MAX_PICS];
    int n = game.combo_words ? bank(&base, at) : 0, pic = 0;
    while (pic < n && at[pic] != s->va - 0x88000000u) pic++;
    if (pic == n) return clean ? chrome_picture(s) : NULL;
    // whose combo it is: the display on that side of the screen
    int p = s->x < 160 * 4096 ? 0 : 1, hits = ram2[game.combo_display + 2u * p + 1], line = -1;
    // (past 12 hits with an Ultra, the voice says Ultra instead)
    if (swap && !(hits >= 13 && game.combo_ultra && (ram2[game.combo_ultra] | ram2[game.combo_ultra + 1])))
        line = announcer_says_instead(announcer_line(game.combo_word_names[pic]), hits);
    if (line < 0 && !clean) return NULL;
    if (line < 0) line = -1 - pic;              // the game's own name, only drawn better
    const entry_t *e = word_for(line, base, at, n, s->palette);
    return e && !e->none ? &e->w : NULL;
}

/* ---------------------------------------------------------------- */
/* HD art                                                            */
/* ---------------------------------------------------------------- */

int words_art(uint64_t hash, uint8_t **rgba, uint16_t **ref, int *w, int *h)
{
    const entry_t *e = NULL;
    for (int i = 0; i < ncache && !e; i++)
        if (!cache[i].none && cache[i].w.hash == hash) e = &cache[i];
    if (!e) return -1;
    // the name in the colours it was first drawn in, made big
    const word_t *wd = &e->w;
    uint8_t *small = calloc((size_t)wd->w * wd->h, 4);
    *rgba = NULL;
    *ref = NULL;
    if (!small) return 0;
    for (int i = 0; i < wd->w * wd->h; i++) {
        if (wd->px[i] == 255) continue;
        uint16_t v = e->pal[wd->px[i] & 127];
        int c[3] = { v & 31, v >> 5 & 31, v >> 10 & 31 };
        for (int k = 0; k < 3; k++) small[i * 4 + k] = (uint8_t)(c[k] << 3 | c[k] >> 2);
        small[i * 4 + 3] = 255;
    }
    *rgba = chrome_lettering(small, wd->w, wd->h, e->own ? NULL : game.combo_chrome);
    free(small);
    *ref = malloc(sizeof e->pal);
    if (!*rgba || !*ref) {
        free(*rgba); free(*ref);
        *rgba = NULL; *ref = NULL;
        return 0;
    }
    memcpy(*ref, e->pal, sizeof e->pal);
    *w = wd->w * CHROME_SCALE;
    *h = wd->h * CHROME_SCALE;
    return 1;
}
