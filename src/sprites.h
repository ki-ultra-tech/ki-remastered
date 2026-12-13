// What the games' sprite blitter draws, captured through a read-only hook
// (hooks.h) on the profile's `blit` address. This is the start of an HD
// renderer's display list: every fighter, shadow, HUD piece and effect is
// one call to the blitter with one compressed sprite and a 128-colour palette.
//
// Sprite format (the same in both games): an 8-byte header of four int16
// (x origin, y origin, width, height), then one record per row, stored from
// the bottom row up: a length byte that counts itself, then runs of
// [flags][skip][count][count bytes], each byte a palette offset (an even
// number, colour = palette[byte / 2]). The flags' low bits ask for the run's
// first and last pixels to be blended with what is under them (edge
// smoothing). Rows are skipped by their length bytes, so a sprite's size is
// known from its header and rows alone.
//
// The blitter takes its arguments in registers: v1 the sprite, s7 and t8 the
// position (12.4 fixed point, before the camera), t1 and t3 the horizontal
// and vertical scale (1.0 = 0x1000), t4 < 0 mirrored, s2 < 0 drawn upside
// down (the floor shadows), s6 the drawing mode (0 plain, 48 shadow, ...).
#pragma once

// KI2_SPRITES=DIR: write every draw (one line each) to DIR/draws.txt, and each
// sprite and palette seen to DIR/sprite_<hash>.bin and DIR/pal_<hash>.bin
// (tools/sprites.py turns them into PNGs). These files are made from the
// game's data: keep them on this machine. Called by main.c at startup.
void sprites_debug_init(void);
