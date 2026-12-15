// Chrome lettering for the combo names in HD (words.c): the picture of a
// name made CHROME_SCALE times as big, from scratch. Its facets (the bands
// of its brightness: the dark extrusion, shaded faces, faces, highlights)
// keep the game's shapes, made big with a pixel-art scaler (xBR level 2)
// and rounded off; each is filled with the profile's chrome colours
// (combo_chrome), with a small lit bevel round the light ones and a thin
// dark line round it all.
#pragma once
#include "game.h"
#include <stdint.h>

#define CHROME_SCALE 8

// rgba: w x h, straight alpha, 0 or 255, in the game's colours. Returns
// RGBA with straight alpha (malloc'd), or NULL if out of memory.
uint8_t *chrome_lettering(const uint8_t *rgba, int w, int h, const chrome_stop_t stops[CHROME_BANDS][CHROME_STOPS]);
