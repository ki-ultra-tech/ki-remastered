// Stage life (life.h): what life.c works out for each presented frame, for
// life_gl.c to draw.
#pragma once
#include "game.h"
#include <stdbool.h>
#include <stdint.h>

// A corner of a particle's quad: where (picture pixels), which corner
// (-1 or 1 each way), its colour and how soft its edge is (higher: a
// softer, rounder fall-off).
typedef struct { float x, y, u, v, r, g, b, a, sharp; } life_vertex_t;

#define LIFE_MAX_VERTICES (6 * 2400)

// The particle lists: behind the fighters (blended, added), in front of them.
enum { BACK_ALPHA, BACK_ADD, FRONT_ALPHA, FRONT_ADD };

typedef struct {
    const stage_life_t *s;
    float level;                // 0 .. 1: fading in and out
    double t;                   // seconds, from the frame number
    float cam;                  // the camera across, picture pixels
    float air_cam;              // what the mist, haze and heat shimmer move by (life.c says why)
    float flash;                // lightning, 0 .. 1
    float dim;                  // the room's lights flickering: how far they dip, 0 .. 1
    float x0, x1;               // the picture's columns that aren't a black border
    life_vertex_t v[4][LIFE_MAX_VERTICES];
    int n[4];
} life_frame_t;

bool life_prepare(life_frame_t *f);
