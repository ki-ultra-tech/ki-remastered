// Clean HD lettering from a small picture of a word: Hyllian's pixel-art
// scalers on the CPU (xbr.c). Used for the combo names (words.c), whose
// AI-upscaled art comes out lumpy at 13 pixels tall.
#pragma once
#include <stdint.h>

#define XBR_SCALE 8

// rgba: w x h, straight alpha, 0 or 255. Returns the picture XBR_SCALE
// times as wide and tall (malloc'd, straight alpha): its outline from xBR
// level 2 (straight edges, sharp corners), its shading from Super-xBR
// (smooth). NULL if out of memory.
uint8_t *xbr_lettering(const uint8_t *rgba, int w, int h);
