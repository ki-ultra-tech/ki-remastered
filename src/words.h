// Combo names on screen. Where the announcer voice pack says another name
// than the game would (announcer.h: the 2013 game's names past 15 hits),
// the game's picture of its own name is drawn as the name said instead, in
// the game's lettering: its own picture of that name if it has one, else
// the name spelt from letters cut from its pictures of names (profile
// combo_letters). Only what is shown changes: the HD renderer (hd.c)
// erases the game's picture and draws the name in its place, or at the
// game's resolution without HD art. In HD every name, the game's own too,
// is drawn in chrome made from its pixels (chrome.h), not from the pack, and
// so are the game's other chrome pictures (profile chrome_sprites).
// See docs/announcer-voice-pack.md and docs/hd-art.md.
#pragma once
#include "sprites.h"
#include <stdbool.h>
#include <stdint.h>

typedef struct {
    uint64_t hash;              // its HD art's (words_art)
    int ox, oy, w, h;           // as a sprite's header
    const uint8_t *px;          // w x h colour indices (palette offset / 2), 255 transparent
    bool same;                  // the game's own name, only drawn better
} word_t;

// Is the voice pack on, saying names the game doesn't, in a game whose
// pictures of names are known? Then the HD renderer watches the draws.
bool words_wanted(void);
void words_init(void);          // after the pack or the settings change

// The name (or chrome picture) to draw in place of this draw of the
// blitter's, or NULL.
const word_t *words_instead(const sprite_draw_t *s);

// A name's HD art (RGBA, malloc'd) and the palette it was made with
// (hd_gl.c's loader, on its own thread). 1: made; 0: out of memory; -1:
// the hash isn't a name's.
int words_art(uint64_t hash, uint8_t **rgba, uint16_t **ref, int *w, int *h);
