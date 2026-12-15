// Effects over the game's picture, each an option, off by default (the
// arcade's look):
// - glow: a soft bloom round what the game draws glowing (sprites it adds
//   to what is under them: fireballs, Cinder's flames, Glacius's ice, hit
//   flashes, the stages' lamps and fires);
// - soft shadows: the fighters' shadows on the floor with soft edges.
//
// Read only, like the HD renderer (hd.h), whose draw lists they come from:
// which draw is a glow or a shadow, and the framebuffer before and after
// each. The emulation never sees any of it. They work over the original
// picture and over HD art.
#pragma once
#include <stdbool.h>
#include <stdint.h>

// What the picture being presented says, for the GL side (320x240 each).
typedef struct {
    uint8_t glow[320 * 240][3];     // light the glows added, RGB
    uint8_t stage[320 * 240];       // 255: the stage shows (the soft shadows go there)
    uint8_t dark[320 * 240];        // how much shadows darken (255 = black)
    float ground;                   // the row the fighters stand on (their shadows' top)
    bool any_glow, any_dark;
} fx_frame_t;

// Is any effect chosen (cfg)? fx_init starts watching the game's draws if
// one is (hd_init("") when there is no HD art); call it again when the
// choice changes. fx_on: chosen and watching.
bool fx_wanted(void);
bool fx_init(void);
bool fx_on(void);

// For presentation: fill f from the shown picture's draws. With soft
// shadows, the game's own (hard) shadows are taken out of picture (xrgb
// 320x240: the game's picture, or the HD renderer's), to be drawn again.
void fx_prepare(uint32_t *picture, fx_frame_t *f);

// The OpenGL side (fx_gl.c), used by video.c. prepare: false if there is
// nothing to draw (picture unchanged); it renders offscreen, so call it
// before setting the viewport. Then, into the viewport showing the picture:
// ground (the soft shadows) after the picture and the HD layers, over (the
// glow) after the HD sprites.
bool fx_gl_init(void);
bool fx_gl_prepare(uint32_t *picture);
void fx_gl_ground(void);
void fx_gl_over(void);
// For stage life (life.h): this frame's, and its stage mask (a GL texture).
const fx_frame_t *fx_gl_frame(void);
unsigned fx_gl_stage(void);
// Tests: the current picture with HD art (if on) and the effects at w x h,
// offscreen, to a PNG (KI2_HD_SHOT in headless runs).
bool fx_gl_shot(const char *path, int w, int h);
