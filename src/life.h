// Stage life: weather and air drawn over the stages, an option off by
// default (the arcade's look). Each stage the profile knows (game.h,
// stage_life_t) gets its own: snow, rain, embers, dust, ash, sparks,
// petals or fireflies, haze round the far ground, mist on the floor, heat
// shimmer or lightning.
//
// They are drawn in layers at depths in front of and behind the fighters,
// and each moves with the game's camera as far as its depth says
// (parallax): the far haze hardly at all, the mist on the floor with the
// fighters, flakes close to the screen faster than them. Behind the
// fighters, only where the stage shows (fx.h's stage mask).
//
// Read only: the stage number, the camera's position and whether a fight
// is on come from the game's RAM (profile stage, camera_x, fighter_p1),
// and every particle is a function of the frame number, so nothing is
// kept between frames and the emulation never sees any of it.
#pragma once
#include <stdbool.h>

// Is it chosen (cfg.stage_life)? It needs fx.h's watching of the draws.
bool life_wanted(void);

// The OpenGL side (life_gl.c), used by video.c after fx_gl_prepare, whose
// stage mask it draws through. prepare: false if there is nothing to draw
// (off, not in a fight, a stage it doesn't know). Then, into the viewport
// showing the picture: back after the stage and its soft shadows, before
// the sprites; front after everything else of the game's picture.
bool life_gl_prepare(void);
void life_gl_back(void);
void life_gl_front(void);
