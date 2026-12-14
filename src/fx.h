// Lighting and effects over the game's picture, each an option, off by
// default (the arcade's look):
// - glow: a soft bloom round what the game draws glowing (sprites it adds
//   to what is under them: fireballs, Cinder's flames, Glacius's ice, hit
//   flashes, the stages' lamps and fires);
// - lighting: those glows light the stage and the fighters round them,
//   in their colour, more on the edges that face them;
// - soft shadows: the fighters' shadows on the floor with soft edges.
//
// Read only, like the HD renderer (hd.h), whose draw lists they come from:
// which draw is a glow, a shadow or a fighter (a sprite that casts a
// shadow), and the framebuffer before and after each. The emulation never
// sees any of it. They work over the original picture and over HD art.
#pragma once
#include <stdbool.h>
#include <stdint.h>

#define FX_LIGHTS 8

typedef struct {
    float x, y;                 // where, in picture pixels (320x240)
    float radius;               // how far it reaches, picture pixels
    float r, g, b;              // its colour, times how strong (0..1)
} fx_light_t;

// What the picture being presented says, for the GL side (320x240 each).
typedef struct {
    uint8_t glow[320 * 240][3];     // light the glows added, RGB
    uint8_t mask[320 * 240][4];     // R: the stage shows (lit and shadowed by
                                    // the effects), G: a fighter shows
    uint8_t dark[320 * 240];        // how much shadows darken (255 = black)
    fx_light_t light[FX_LIGHTS];
    int nlight;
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
// ground (shadows and light on the stage) after the picture and the HD
// layers, over (light on the fighters and glow) after the HD sprites.
bool fx_gl_init(void);
bool fx_gl_prepare(uint32_t *picture);
void fx_gl_ground(void);
void fx_gl_over(void);
// Tests: the current picture with HD art (if on) and the effects at w x h,
// offscreen, to a PNG (KI2_HD_SHOT in headless runs).
bool fx_gl_shot(const char *path, int w, int h);
