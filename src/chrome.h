// Chrome lettering in HD (words.c: the combo names and the game's other
// chrome pictures): a picture made CHROME_SCALE times as big, from
// scratch. Its facets (the bands of its brightness: the dark extrusion,
// shaded faces, faces, highlights) keep the game's shapes, made big with a
// pixel-art scaler (xBR level 2) and rounded off; each is filled with chrome
// colours (the profile's combo_chrome, or the picture's own), with a small
// lit bevel round the light ones and a thin dark line round it all.
#pragma once
#include "game.h"
#include <stdint.h>

#define CHROME_SCALE 8

// rgba: w x h, straight alpha, 0 or 255, in the game's colours. stops:
// each band's colours down the faces, or NULL for the picture's own.
// Returns RGBA with straight alpha (malloc'd), or NULL if out of memory.
uint8_t *chrome_lettering(const uint8_t *rgba, int w, int h, const chrome_stop_t stops[CHROME_BANDS][CHROME_STOPS]);
