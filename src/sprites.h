// What the games' sprite blitter draws, captured through a read-only hook
// (hooks.h) on the profile's `blit` address. Every fighter, shadow, HUD piece
// and effect is one call to the blitter with one compressed sprite and a
// 128-colour palette; the HD renderer (hd.c) and the capture below watch
// those calls.
//
// Sprite format (the same in both games): an 8-byte header of four int16
// (x origin, y origin, width, height), then one record per row, stored from
// the bottom row up: a length byte that counts itself, then the row's data.
// Rows are skipped by their length bytes, so a sprite's size is known from
// its header and rows alone. Two kinds of row data:
// - plain (drawing modes 0x00-0x50 and 0x90-0xb0): runs of [flags][skip][count]
//   [count bytes], each byte a palette offset (an even number, colour =
//   palette[byte / 2]). Flags bits 1-2 and 4-5 blend the run's first and
//   last pixel with what is under them (1/4, 1/2, 3/4 of the sprite's
//   colour): edge smoothing.
// - glow (modes 0x60-0x80, added to what is under them): a skip byte, then
//   codes colour << 3 | (run length - 1) up to a zero byte, which is
//   followed by the next skip, or the end of the row. The 32 colours, dark
//   to bright, come from one of the game's tables (profile glow_tables).
// Sprites sit whole, 4-byte aligned, on the disk image, so they can be
// extracted from it (sprites_extract) as well as captured while playing.
//
// The blitter takes its arguments in registers: v1 the sprite, s7 and t8 the
// origin on screen (8.8 fixed point), t1 and t3 the horizontal and vertical
// scale (1.0 = 0x1000), a0 an adjustment of the y origin, t4 < 0 mirrored,
// s2 < 0 upside down (drawn downwards: the floor shadows), s6 the drawing
// mode, k0-k1 and gp-fp the visible columns and rows.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct {
    uint32_t va;                // where the sprite is in RAM
    uint64_t hash;              // of its bytes (sprite_hash)
    const uint8_t *data;        // its bytes, valid during the callback
    uint32_t size;
    int ox, oy, w, h;           // its header
    int32_t x, y;               // origin on screen, 20.12 fixed point
    int32_t sx, sy;             // scale, 1.0 = 0x1000
    int y_adjust;               // a0, subtracted from the y origin
    bool mirrored, upside_down;
    int mode;                   // the blitter's s6
    int clip_x0, clip_x1, clip_y0, clip_y1;   // drawn only in [x0, x1) x [y0, y1)
    int buffer;                 // the framebuffer it draws into: 0 at 0x30000, 1 at 0x58000
    uint16_t palette[128];      // the palette it draws with (BGR555, as the framebuffer);
                                // glow modes: the 32 colours it adds, the rest 0
} sprite_draw_t;

typedef void (*sprite_watch_fn)(const sprite_draw_t *d);

// A backdrop: one of the stage's wide 15-bit pictures, whose rows are
// copied to the screen scrolled sideways (wrapping round) for parallax. In
// memory and on the disk a picture starts with int16 stride (width + 4) and
// rows, and two zeros; row r column c is the pixel at stride * r + 4 + c
// (the blitter reads 8 bytes on from a row's start).
//
// A picture may have insets the game redraws every frame or so (profile
// insets: KI1's billboards on the night rooftop). The picture is then the
// one it was before they changed (hash, pixels), and each inset is given
// as it is now: a picture of its own, or (live) the framebuffer made
// smaller, the middle of inset pixel (u, v) showing the framebuffer round
// (from_x + u * step_x, from_y + v * step_y), in pixels (their middles at
// .5).
#define MAX_INSETS 4
typedef struct {
    int x, y, w, h;             // where in the picture
    bool live;
    uint64_t hash;              // of its pixels (not live)
    const uint16_t *pixels;     // w x h, BGR555, as the picture has them now
    float from_x, from_y, step_x, step_y;
} backdrop_inset_t;

typedef struct {
    uint32_t va;                // the picture (its header)
    uint64_t hash;              // of its pixels: width x rows, as read
    const uint16_t *pixels;     // width x rows, BGR555, valid during the callback
    int width, rows;
    int src_row, draw_rows;     // the rows drawn: src_row .. + draw_rows
    int scroll;                 // screen column 0 shows picture column scroll (0..width-1)
    int row;                    // the screen row src_row goes to (may be < 0)
    int buffer;                 // the framebuffer it draws into
    int ninsets;
    backdrop_inset_t inset[MAX_INSETS];
} backdrop_draw_t;

typedef void (*backdrop_watch_fn)(const backdrop_draw_t *d);
bool backdrops_watch(backdrop_watch_fn fn);

// A frame of a stage's background video, as the game's decoder left it: the
// whole framebuffer, drawn before anything else of the frame. The decoder
// pieces each frame together from a few full pictures of the stage (camera
// views; about 7 a stage), in blocks or runs moved about and shifted by
// half pixels as the camera pans: src says where each pixel came from.
#define BGFRAME_PICS 16

typedef struct {
    uint64_t hash;              // of its pixels (BGR555)
    const uint16_t *pixels;
    int width, rows;
    bool tiled;                 // a floor's texture, repeated both ways
} bg_picture_t;

typedef struct {
    const uint16_t *pixels;     // the frame: 320x240, BGR555, valid during the callback
    int buffer;
    int npics;                  // every picture of the video
    bg_picture_t pic[BGFRAME_PICS];
    const uint8_t *pic_of;      // 320x240: 1 + the picture each pixel came from, 0 unknown
    const int16_t *src;         // 320x240 x 2: where in it: x in half pixels (odd: the
                                // mean of two pixels side by side), y
    // A movie's frame: one picture, put at x0, y0 and shown for a few frames
    // with other things drawn over it; or (add) a picture added to what is
    // there, brightening it, colour by colour up to white (pixels: the
    // framebuffer after)
    bool still, add;
    int x0, y0;
    // A layered stage's rim (rim_y1 > rim_y0): rows rim_y0 .. rim_y1 - 1,
    // where the second picture's skyline is drawn over the first. In them
    // picture k is at the screen pixel + rim_at[k], whichever one shows.
    int rim_y0, rim_y1, rim_at[2][2];
} bgframe_draw_t;

typedef void (*bgframe_watch_fn)(const bgframe_draw_t *d);
bool bgframes_watch(bgframe_watch_fn fn);

// A piece of the floor, as its routine left it: a polygon of the ground,
// filled with a texture tiled over it in perspective, with one colour, or
// shaded from a ramp of colours.
typedef struct {
    const uint16_t *pixels;     // the framebuffer after it: 320x240, BGR555 (rows y0 .. y1 - 1)
    int buffer;
    const uint8_t *drawn;       // 320x240: 1 where it drew what it should have
    int x0, y0, x1, y1;         // around the pixels it drew (drawn is 0 elsewhere)
    const int16_t *left, *right;    // 240: the first and last pixel of each row
                                    // y0 .. y1 - 1 (none if left > right)
    bool textured;
    bg_picture_t tex;           // textured: the texture (the game draws smaller
                                // copies of it far off)
    const int32_t *rows;        // textured: where each row is in it, 240 x 4: u at
                                // x = 0 and its step across, v and its step, in
                                // 16.16 texels (counted from some whole number of
                                // textures); [0] INT32_MIN for rows not drawn.
                                // Pixel x of row y shows the texel at (u + x * du,
                                // v + x * dv).
    uint16_t colour;            // flat: BGR555
    bool shaded;
    const uint16_t *ramp;       // shaded: the colours it drew from, in order
    int ramp_n;                 // (at most 256)
    double plane[3];            // shaded: picture position (x, y) (pixel x
                                // spans x .. x + 1) has the colour of shade
                                // plane[0] + plane[1] x + plane[2] y: shade k
                                // .. k + 1 is ramp[k]
} floor_draw_t;

typedef void (*floor_watch_fn)(const floor_draw_t *d);
bool floors_watch(floor_watch_fn fn);

// A letter of text the game draws into the framebuffer itself (profile
// glyph), not with the blitter: levels of its colour over what is there,
// 8 = solid, the rest blended (level / 8 of the way to it), less fade; and
// what it drew over darkened 3 pixels right and 2 down, a shadow.
typedef struct {
    int buffer;
    uint64_t hash;              // of its size and levels
    int x, y, w, h;             // where, in picture pixels
    int row0, row1;             // the rows of it drawn (clipped)
    const uint8_t *level;       // w x h, 0 .. 8, valid during the callback
    int fade;                   // taken off each level
    uint16_t colour;            // BGR555
    bool black;                 // the shadow is black where it is solid, else half
} glyph_draw_t;

typedef void (*glyph_watch_fn)(const glyph_draw_t *d);
bool glyphs_watch(glyph_watch_fn fn);

// A small 15-bit picture the game copies into the framebuffer itself
// (profile portrait: KI1's character select portraits), whole, or each
// colour half its own and half what is there. It may be partly off the
// picture: the routine draws only what is on it.
typedef struct {
    int buffer;
    uint64_t hash;              // of its pixels
    const uint16_t *pixels;     // w x h, BGR555, valid during the callback
    int x, y, w, h;             // where, in picture pixels
    bool half;
} portrait_draw_t;

typedef void (*portrait_watch_fn)(const portrait_draw_t *d);
bool portraits_watch(portrait_watch_fn fn);

// A picture the game adds to what the framebuffer has, each colour as far
// as full (profile clouds: KI1's clouds drifting over the night rooftop),
// before it does. Its top left at (x, y), which may be off the screen. The
// game adds a copy of it shifted right x & 3 pixels (shifted: as wide and
// as many rows) at column x & ~3, in whole groups of 4 pixels on the
// screen.
typedef struct {
    int buffer;
    bg_picture_t pic;
    int x, y;
    const uint16_t *shifted;
} cloud_draw_t;

typedef void (*cloud_watch_fn)(const cloud_draw_t *d);
bool clouds_watch(cloud_watch_fn fn);

// A rectangle of the framebuffer darkened (profile darken), x0 .. x1 - 1,
// y0 .. y1 - 1, before it is.
typedef void (*darken_watch_fn)(int buffer, int x0, int y0, int x1, int y1);
bool darkens_watch(darken_watch_fn fn);

// A colour taken from every pixel of the framebuffer (profile fbsub), each
// channel as far as 0, before it is: sub, BGR555.
typedef void (*fbsub_watch_fn)(int buffer, uint16_t sub);
bool fbsubs_watch(fbsub_watch_fn fn);

// A saved picture (320x240) copied over the whole framebuffer (profile
// fbcopy), before it is.
typedef void (*fbcopy_watch_fn)(int buffer, const uint16_t *px);
bool fbcopies_watch(fbcopy_watch_fn fn);

// A movie's frame faded in from a saved picture (profile fade), before it
// is: the picture (320x240), the framebuffer as it will be, and how much of
// each colour comes from the picture (1/2, 1/4 or 3/4).
typedef void (*fade_watch_fn)(int buffer, const uint16_t *from, const uint16_t *after, float share);
bool fades_watch(fade_watch_fn fn);

// A line along a polygon's edge that the game softens once the floor is
// drawn (profile edges), blending each pixel with its neighbour: the
// rectangle it may change.
typedef void (*edge_watch_fn)(int buffer, int x0, int y0, int x1, int y1);
bool edges_watch(edge_watch_fn fn);

// Call fn at every call of the blitter, before it draws. False if the
// profile doesn't know the blitter. Watchers only read.
bool sprites_watch(sprite_watch_fn fn);

uint64_t sprite_hash(const void *data, size_t n);
// Its size if data (n bytes available) holds a valid sprite of either kind,
// else 0; *glow: it is of the glow kind.
uint32_t sprite_check(const uint8_t *data, size_t n, bool *glow);
bool sprite_is_glow_mode(int mode);

// KI2_SPRITES=DIR: write every draw (one line each) to DIR/draws.txt, and each
// sprite and palette seen to DIR/sprite_<hash>.bin and DIR/pal_<hash>.bin
// (tools/sprites.py turns them into PNGs), and each backdrop or picture of a
// background video to DIR/backdrop_<hash>.bin (int16 width and rows, then
// the pixels, width x rows; portraits too). These files are made from the game's data: keep them on this
// machine. Called by main.c at startup.
void sprites_debug_init(void);

// --extract-sprites DIR: find every sprite, palette and backdrop on the disk
// image (open) and write them to DIR as above, with DIR/disk.txt listing
// where each was found. Returns the number of sprites.
int sprites_extract(const char *dir);

// Is there a backdrop picture at p (n bytes)? Its width and rows if so.
bool backdrop_check(const uint8_t *p, size_t n, int *width, int *rows);
