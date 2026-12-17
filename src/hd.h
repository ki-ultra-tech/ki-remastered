// HD sprites: the game's sprites drawn again from upscaled art, at the
// display's resolution, over a picture with the original sprites taken out.
// The stage's backdrops too, wherever the picture still shows them.
//
// The emulation is untouched: a read-only watcher on the sprite blitter
// (sprites.h) lists each framebuffer's draws, with the pixels under each one
// before it drew and after. When the picture is taken (vblank), the list of
// the buffer shown goes with it. At presentation, each sprite that has HD
// art (pack files PACK/<hash>.png, made on this machine by tools/upscale.py)
// is erased from the picture by putting back what was under it, and drawn
// again at full resolution in the same place, in the same order: anything
// the game drew over it afterwards still covers it. The game's palette at
// the time of the draw recolours the HD art (fades, flashes, costumes).
//
// Letters of text the game draws itself (sprites.h, glyph_draw_t) are
// handled the same way: their art is grey, how much of their colour each
// pixel has. So are the small pictures it copies in itself (portrait_draw_t),
// in their own colours.
#pragma once
#include <stdbool.h>
#include <stdint.h>

#define GLYPH_PAD 2

// One HD sprite to draw over the picture.
typedef struct {
    uint64_t hash;
    float x0, y0, x1, y1;       // where, in picture pixels (320x240)
    bool mirrored, translucent;     // translucent: half over what is under it
    bool glow;                  // added to what is under it; palette[0..31]: its colours
    bool text;                  // a letter (art: its levels, grey, with GLYPH_PAD
                                // pixels round it): palette[0] its colour,
                                // [1] its fade (levels), [2] 1 if its shadow is black
    bool pic;                   // a picture in its own colours (a portrait; art as a
                                // backdrop's, bg_<hash>.png): no palette
    int clip_x0, clip_y0, clip_x1, clip_y1;
    int order;                  // 1, 2, ...: hidden where the cover map is higher
    uint16_t palette[128];      // the game's palette for it (BGR555)
} hd_item_t;

// A picture to draw where the mask holds its layer, from the place the
// source map gives (backdrops, and the pictures stage videos are made of);
// or a piece of the floor, a texture from where its rows say, a colour or
// a shaded one, drawn there and then with straight edges where the mask
// holds any layer.
#define HD_MAX_LAYERS 255
// Or a picture added to what is under it (HD_ADD), over the other layers,
// where any of them shows. Or the HD picture itself, made smaller
// (HD_SCREEN: a billboard showing the fight, sprites.h's live insets): the
// last frame drawn, round screen[0] + x * screen[2], screen[1] + y *
// screen[3] for the middle of its pixel (x, y). Or the HD frame shown
// before the game froze the picture (HD_FROZEN: it copies that frame,
// darker, over the whole screen each frame and draws text over it), darker
// by darker. Or the HD frame shown before a movie's first frames faded in
// from it (HD_FADE: the attract mode's dissolves), over the other layers
// where any of them shows, as much as share.
enum { HD_PICTURE, HD_FLOOR, HD_FLAT, HD_SHADE, HD_ADD, HD_SCREEN, HD_FROZEN, HD_FADE };
typedef struct {
    uint64_t hash;              // the art (0 for HD_FLAT)
    int width, rows;
    int layer;                  // 1, 2, ...
    int x0, y0, x1, y1;         // around its pixels
    int kind;
    // floor: 240 x 6: where each row is in the texture (sprites.h,
    // floor_draw_t), then its edges at the middle of the row, in 16.16
    // picture pixels (none: [4] INT32_MIN)
    const int32_t *rows_at;
    uint16_t colour;            // HD_FLAT: BGR555
    // HD_SHADE: the shade at (x, y), plane[0] + plane[1] x + plane[2] y,
    // and the colours of shades 0 .. 1, 1 .. 2, ... (BGR555)
    float plane[3];
    int ramp_n;
    const uint16_t *ramp_at;
    float screen[4];
    bool before;                // HD_ADD: only over the layers drawn before it (a cloud)
    uint8_t sub[3];             // taken from each colour (0-31) after it was drawn (the danger flash)
    float darker;               // HD_FROZEN: 1 - how bright it is
    float share;                // HD_FADE: how much of each colour is its
    // A layered stage's rim (sprites.h, bgframe_draw_t): in rows rim_y0 ..
    // rim_y1 - 1 it is drawn over the layer rim_with's pixels too, from the
    // screen pixel + rim_at; keyed: only where its art isn't clear (alpha:
    // the sky above each column's first lit pixel)
    int rim_y0, rim_y1, rim_with;
    float rim_at[2];
    bool keyed;
} hd_backdrop_t;

// Start watching, with the art in pack_dir. False if the game's blitter
// isn't known.
// pack_dir "": watch the draws without art, for the effects (fx.h).
bool hd_init(const char *pack_dir);
bool hd_enabled(void);          // drawing art from a pack
bool hd_watching(void);         // the draws are watched (with or without art)
bool hd_frozen(void);           // the picture shown is a frozen frame (HD_FROZEN)
// The picture shown is one a frozen frame may be made from, or the next
// screen fade in from, as it was drawn (not changed since: the game may
// darken it where it is first): its number, which a frozen frame's or a
// fade's hash names; else 0.
uint64_t hd_keep_seq(void);
const char *hd_pack_dir(void);
void hd_vblank(int buffer);     // mem.c: the picture of this buffer was taken

// For presentation: the picture with every sprite that has art ready erased
// (xrgb, 320x240), a cover map (320x240: the order of the last thing that
// isn't HD drawn there; 255 = something else drew there last) and the HD
// sprites in drawing order. ready(hash) says if a sprite's art is loaded,
// loading it if it can. Returns the number of items. Also the backdrops
// drawn, a mask (320x240) of where the picture still shows each (its layer,
// 0 none), a source map (320x240 x 2) of where in it each pixel is from:
// x in half pixels (odd: between two), y; a floor's, from its rows; and how
// much shadows darken it (320x240, 255 = black).
int hd_prepare(uint32_t *picture, uint8_t *cover, hd_item_t *items, int max,
               bool (*ready)(uint64_t hash, const uint8_t *index, int w, int h),
               uint8_t *bd_mask, int16_t *bd_src, uint8_t *bd_dark, hd_backdrop_t *bds, int *nbd);

// Without art: the combo names drawn instead of the game's (words.h), at
// the game's resolution, into the picture being presented (xrgb 320x240).
void hd_words_native(uint32_t *picture);

// The blitter's draws in the picture being presented, in order, for the
// effects drawn over it (fx.h): what kind each is, where it went, and the
// framebuffer in its rectangle before and after it (rw x rh pixels).
typedef struct {
    uint64_t hash;              // of the sprite (0: a darkened rectangle)
    bool glow, darkens, translucent;
    float x0, y0, x1, y1;       // where it was put
    int rx, ry, rw, rh;
    const uint16_t *under, *after;
} hd_draw_t;
int hd_draws(hd_draw_t *out, int max);
// How much a shadow darkened a pixel from under to after (255 = black), or
// 0 if that isn't a shadow's darkening.
int hd_darkening(uint16_t under, uint16_t after);

// Why a pixel of the picture still shows as the game drew it in the HD
// frame: what still needs art or code (KI2_HD_NATIVE, docs/hd-coverage.md).
enum {
    HD_WHY_UNWATCHED = 1,       // nothing watched drew it: the game drew it some other way
    HD_WHY_SPRITE_UNKNOWN,      // a sprite or letter the pack's index doesn't have
    HD_WHY_SPRITE_NO_ART,       // a sprite or letter whose art isn't in the pack
    HD_WHY_SPRITE_MODE,         // a sprite drawn in a way that isn't redrawn in HD
    HD_WHY_SHADOW,              // a shadow that isn't over a backdrop
    HD_WHY_DRAWN_OVER,          // something unwatched drew over a sprite
    HD_WHY_LAYER_NO_ART,        // a backdrop or picture whose art isn't in the pack
    HD_WHY_LAYER_CHANGED,       // a backdrop's or picture's pixel changed after it was drawn
    HD_WHY_EDGE,                // the edge of HD art
    HD_WHY_N
};
const char *hd_why_name(int why);
// While why (320x240) is set, hd_prepare notes there why each pixel would
// show as the game drew it. NULL stops.
void hd_explain(uint8_t *why);

// The movies' frames likely to be shown next (their art: w x h), to load
// ahead: those drawn into either buffer and those that follow them. Returns
// how many.
int hd_upcoming(uint64_t *hash, int *w, int *h, int max);

// The OpenGL side (hd_gl.c), used by video.c once its context exists.
// Art is loaded on a worker thread; a sprite is drawn the old way until its
// art is in. KI2_HD_WAIT=1 loads it at once instead (tests and screenshots).
bool hd_gl_init(void);
// Erase the HD sprites from picture (xrgb 320x240) and get them ready to
// draw. False: none to draw, picture unchanged.
bool hd_gl_prepare(uint32_t *picture);
void hd_gl_draw(void);          // into the current viewport, which shows the 320x240 picture
// Or in two steps, so effects can go between: the backdrops and floor, then
// the sprites.
void hd_gl_draw_layers(void);
void hd_gl_draw_sprites(void);
// After the frame is drawn, with its viewport still set: keep it for the
// billboards that show the fight (HD_SCREEN) next frame, and for a frozen
// frame (HD_FROZEN) where the game may freeze one. True if this
// frame's were drawn from the game's own picture (there was no HD frame
// yet): drawing the frame again shows them in HD (screenshots).
bool hd_gl_capture(void);
// Shadows over the HD layers: drawn by the layers (true, the default), or
// left to the effects (fx.h: soft shadows).
void hd_gl_layer_shadows(bool on);
// Tests: draw the game's current picture with HD sprites at w x h, offscreen,
// to a PNG (needs a GL context: video_open_offscreen). Loads all art at once
// from then on (KI2_HD_SHOT=F1,F2,... in headless runs).
bool hd_gl_shot(const char *path, int w, int h);
// Tests: the pixels of the picture that still show as the game drew it in
// the HD frame (KI2_HD_NATIVE=F1,F2,... in headless runs). The frame is
// drawn twice more with the picture swapped for two flat colours, and a
// pixel that comes out different is the game's own. Writes path (a 640x480
// PNG: the picture dimmed, those pixels coloured by why) and counts them by
// why in count[HD_WHY_N].
bool hd_gl_native(const char *path, int *count);
