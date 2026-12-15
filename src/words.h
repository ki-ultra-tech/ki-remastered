// Combo names on screen. Where the announcer voice pack says another name
// than the game would (announcer.h: the 2013 game's names past 15 hits),
// the game's picture of its own name is drawn as the name said instead, in
// the game's lettering: its own picture of that name if it has one, else
// the name spelt from letters cut from its pictures of names (profile
// combo_letters). Only what is shown changes: the HD renderer (hd.c)
// erases the game's picture and draws the name in its place, from the
// pack's art of the pictures the letters came from, or at the game's
// resolution without it. See docs/announcer-voice-pack.md.
#pragma once
#include "sprites.h"
#include <stdbool.h>
#include <stdint.h>

typedef struct {
    uint64_t hash;              // its art: the picture's (sprite_hash), or a spelt name's (words_art)
    int ox, oy, w, h;           // as a sprite's header
    const uint8_t *px;          // w x h colour indices (palette offset / 2), 255 transparent
} word_t;

// Is the voice pack on, saying names the game doesn't, in a game whose
// pictures of names are known? Then the HD renderer watches the draws.
bool words_wanted(void);
void words_init(void);          // after the pack or the settings change

// The name to draw in place of this draw of the blitter's, or NULL.
const word_t *words_instead(const sprite_draw_t *s);

// A spelt name's HD art (RGBA, malloc'd), pieced from the pack's art of
// the pictures its letters came from, and the palette that art was made
// with (hd_gl.c's loader, on its own thread). 1: made; 0: the pack lacks
// one of those pictures; -1: the hash isn't a spelt name's.
int words_art(uint64_t hash, const char *pack, uint8_t **rgba, uint16_t **ref, int *w, int *h);
