// The sprites the games draw: watching the blitter, capture and extraction
// (see sprites.h).
#include "sprites.h"
#include "game.h"
#include "hooks.h"
#include "ide.h"
#include "machine.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <direct.h>
#define make_dir(p) _mkdir(p)
#else
#include <sys/stat.h>
#define make_dir(p) mkdir(p, 0755)
#endif

#define MAX_SPRITE (256 * 1024)     // far above the largest seen (~6 KB)
#define MAX_WATCH 4

static sprite_watch_fn watchers[MAX_WATCH];
static int nwatch;
static bool hooked, checked, off;

uint64_t sprite_hash(const void *p, size_t n)
{
    uint64_t h = 0xcbf29ce484222325ull;
    for (size_t i = 0; i < n; i++) h = (h ^ ((const uint8_t *)p)[i]) * 0x100000001b3ull;
    return h | 1;                   // never 0: 0 marks a free slot
}

bool sprite_is_glow_mode(int mode) { return (mode & 0xff0) >= 0x60 && (mode & 0xff0) <= 0x80; }

static int16_t rd16(const uint8_t *p) { return (int16_t)(p[0] | p[1] << 8); }

// One row of either kind, data[0..len): true if it parses exactly and stays
// within the width.
static bool row_plain(const uint8_t *r, int len, int w)
{
    int p = 0, x = 0;
    while (p < len) {
        if (p + 3 > len) return false;
        int skip = r[p + 1], count = r[p + 2];
        if (r[p] & 0xc9) return false;          // no other flag bits are used
        p += 3;
        if (p + count > len) return false;
        for (int i = 0; i < count; i++) if (r[p + i] & 1) return false;
        x += skip + count;
        if (x > w) return false;
        p += count;
    }
    return true;
}

static bool row_glow(const uint8_t *r, int len, int w)
{
    int p = 0, x = 0;
    while (p < len) {
        x += r[p++];
        while (p < len && r[p]) { x += (r[p] & 7) + 1; p++; }
        if (p < len) p++;                       // the zero before the next skip
        if (x > w) return false;
    }
    return true;
}

uint32_t sprite_check(const uint8_t *d, size_t n, bool *glow)
{
    if (n < 9) return 0;
    int ox = rd16(d), oy = rd16(d + 2), w = rd16(d + 4), h = rd16(d + 6);
    if (w <= 0 || w > 512 || h <= 0 || h > 512 || ox < -1024 || ox > 1024 || oy < -1024 || oy > 1024) return 0;
    bool plain = true, gl = true, any = false;
    size_t p = 8;
    for (int y = 0; y < h; y++) {
        if (p >= n) return 0;
        int len = d[p];
        if (!len || p + len > n) return 0;
        if (len > 1) any = true;
        if (plain) plain = row_plain(d + p + 1, len - 1, w);
        if (gl) gl = row_glow(d + p + 1, len - 1, w);
        if (!plain && !gl) return 0;
        p += len;
    }
    if (!any) return 0;
    if (glow) *glow = !plain;
    return (uint32_t)p;
}

/* ---------------------------------------------------------------- */
/* Watching the blitter                                             */
/* ---------------------------------------------------------------- */

// The framebuffer the game is drawing into (profile blit_dest): 0 or 1.
static int draw_buffer(void)
{
    uint32_t dest = 0;
    if (game.blit_dest_ptr) hook_peek(0x88000000u + game.blit_dest, &dest, 4);
    else { uint8_t b = 0; hook_peek(0x88000000u + game.blit_dest, &b, 1); dest = (b & 1) ? 0x58000 : 0x30000; }
    return (dest & 0xfffff) == 0x58000;
}

static void on_blit(uint32_t pc, bool link, const cpu_t *c, void *user)
{
    (void)pc; (void)link; (void)user;
    if (off) return;
    if (!checked) {                 // the code is loaded from disk after boot
        uint32_t op;
        if (!hook_peek(game.blit, &op, 4)) return;
        if (op != game.blit_op) {
            fprintf(stderr, "sprites: no blitter at %08x in this version (%08x)\n", game.blit, op);
            off = true;
            return;
        }
        checked = true;
    }
    static uint8_t buf[MAX_SPRITE];
    static sprite_draw_t d;
    uint32_t va = (uint32_t)c->r[3];
    if (va < 0x88000000u || va >= 0x88800000u || (va & 1)) return;   // the blitter ignores these too
    if (!hook_peek(va, buf, 8)) return;
    int16_t h = rd16(buf + 6);
    if (h <= 0) return;
    size_t n = 8;
    for (int y = 0; y < h; y++) {   // walk the rows by their length bytes
        uint8_t len;
        if (!hook_peek(va + (uint32_t)n, &len, 1) || !len) return;
        n += len;
        if (n > MAX_SPRITE) return;
    }
    if (!hook_peek(va, buf, n)) return;
    if (!hook_peek(0x88000000u + game.blit_palette, d.palette, sizeof d.palette)) return;
    d.mode = (int32_t)c->r[22];
    if (sprite_is_glow_mode(d.mode)) {
        // its colours: table select[0], starting (select[1] & 0x3e) / 2
        // colours before it (the blitter clears select[1] after)
        uint8_t sel[2];
        uint32_t t = 0;
        memset(d.palette, 0, sizeof d.palette);
        if (game.glow_tables && hook_peek(game.glow_select, sel, 2) &&
            hook_peek(game.glow_tables + 4u * sel[0], &t, 4) && t >= 0x88000000u && t < 0x88800000u)
            hook_peek(t - (sel[1] & 0x3eu), d.palette, 64);
    }
    d.va = va;
    d.data = buf;
    d.size = (uint32_t)n;
    d.hash = sprite_hash(buf, n);
    d.ox = rd16(buf); d.oy = rd16(buf + 2); d.w = rd16(buf + 4); d.h = h;
    d.x = (int32_t)c->r[23] * 16;
    d.y = (int32_t)c->r[24] * 16;
    d.sx = (int32_t)c->r[9];
    d.sy = (int32_t)c->r[11];
    d.y_adjust = (int32_t)c->r[4];
    d.mirrored = (int32_t)c->r[12] < 0;
    d.upside_down = (int32_t)c->r[18] < 0;
    d.clip_x0 = (int32_t)c->r[26]; d.clip_x1 = (int32_t)c->r[27];
    d.clip_y0 = (int32_t)c->r[28]; d.clip_y1 = (int32_t)c->r[30];
    d.buffer = draw_buffer();
    for (int i = 0; i < nwatch; i++) watchers[i](&d);
}

bool sprites_watch(sprite_watch_fn fn)
{
    if (!game.blit || nwatch == MAX_WATCH) return false;
    watchers[nwatch++] = fn;
    if (!hooked) hooked = hook_add(game.blit, on_blit, NULL);
    return hooked;
}

/* ---------------------------------------------------------------- */
/* Watching the backdrop blitter                                    */
/* ---------------------------------------------------------------- */

static backdrop_watch_fn bd_watchers[MAX_WATCH];
static int nbd;
static bool bd_hooked, bd_checked, bd_off;

bool backdrop_check(const uint8_t *p, size_t n, int *width, int *rows)
{
    int stride = (uint16_t)rd16(p), r = (uint16_t)rd16(p + 2);
    if (rd16(p + 4) || rd16(p + 6) || stride < 324 || stride > 4100 || r < 16 || r > 512) return false;
    size_t px = (size_t)stride * r;
    if (px * 2 > n) return false;
    // 15-bit colours, and a picture: neighbours, beside and below, much
    // closer than pixels apart (a picture of another width read with this
    // one's, as can happen to look like a header, is far from smooth below)
    uint64_t side = 0, below = 0, far = 0;
    for (size_t i = 4; i < px; i++) {
        uint16_t v = (uint16_t)rd16(p + i * 2);
        if (v & 0x8000) return false;
        if (i % 7 || i + stride >= px) continue;
        uint16_t a = (uint16_t)rd16(p + i * 2 + 2), b = (uint16_t)rd16(p + (i + stride) * 2);
        uint16_t f = (uint16_t)rd16(p + (i + stride / 2) * 2);
        for (int sh = 0; sh < 15; sh += 5) {
            int c = v >> sh & 31;
            side += (uint64_t)abs(c - (a >> sh & 31));
            below += (uint64_t)abs(c - (b >> sh & 31));
            far += (uint64_t)abs(c - (f >> sh & 31));
        }
    }
    if (side * 3 > far || below * 2 > far) return false;
    *width = stride - 4;
    *rows = r;
    return true;
}

// Reads a picture's pixels as the game does (width of every stride, after
// the header's 4 words).
static bool read_backdrop(uint32_t va, int width, int rows, uint16_t *px)
{
    for (int y = 0; y < rows; y++)
        if (!hook_peek(va + 8 + (uint32_t)(y * (width + 4) * 2), px + y * width, (size_t)width * 2)) return false;
    return true;
}

/* The billboards the game redraws inside a picture (profile insets), as
   their list said when its routine last ran: x, y as the list has them,
   and the picture's header then; age: backdrops drawn since. */
typedef struct { int x, y, w, h; bool live; } inset_t;
static inset_t ins[MAX_INSETS];
static int nins, ins_age;
static uint32_t ins_pic, ins_head;
static bool ins_hooked;
static uint16_t ins_px[MAX_INSETS][128 * 128];

static void on_insets(uint32_t pc, bool link, const cpu_t *c, void *user)
{
    (void)pc; (void)link; (void)c; (void)user;
    uint32_t op, list, pic, n;
    nins = 0;
    if (!hook_peek(game.insets + 16, &op, 4) || op != game.insets_op || !hook_peek(game.insets_list, &list, 4) ||
        !hook_peek(game.insets_pic, &pic, 4) || !hook_peek(pic, &pic, 4) || !hook_peek(pic, &ins_head, 4) ||
        !hook_peek(list, &n, 4)) return;
    for (uint32_t i = 0; i < n && i < 16 && nins < MAX_INSETS; i++) {
        uint32_t at;
        int32_t o[5];
        if (!hook_peek(list + 4 + 4 * i, &at, 4) || !hook_peek(at, o, sizeof o) || (o[0] != 0 && o[0] != 1)) continue;
        inset_t *s = &ins[nins++];
        s->live = o[0] == 0;
        s->x = o[1]; s->y = o[2];
        s->w = s->live ? game.inset_copy[0] : o[3];
        s->h = s->live ? game.inset_copy[1] : o[4];
    }
    ins_pic = pic;
    ins_age = 0;
}

// The insets of the picture at hdr (width x rows), in its pixels; none if
// their routine hasn't run lately (another stage) or they're for another.
static int insets_of(uint32_t hdr, int width, int rows, inset_t *out)
{
    uint32_t head, stride = (uint32_t)(width + 4) * 2;
    if (!nins || hdr != ins_pic || ++ins_age > 60 || !hook_peek(hdr, &head, 4) || head != ins_head) return 0;
    int n = 0;
    for (int i = 0; i < nins; i++) {
        int64_t at = (int64_t)ins[i].y * stride + 2 * (int64_t)ins[i].x - 8;
        inset_t s = ins[i];
        if (at < 0 || s.w <= 0 || s.h <= 0 || s.w > 128 || s.h > 128) continue;
        s.y = (int)(at / stride);
        s.x = (int)(at % stride / 2);
        if (s.x + s.w <= width && s.y + s.h <= rows) out[n++] = s;
    }
    return n;
}

// The pictures don't change during a fight but for their insets: a sample
// of rows (without them) says if it's the one read last time, without
// reading it all every frame.
static uint64_t sample_hash(uint32_t va, int width, int rows, const inset_t *in, int nin)
{
    uint64_t h = sprite_hash(&va, 4) ^ (uint64_t)width << 32 ^ (uint64_t)rows << 48;
    static uint16_t line[4100];
    for (int y = 0; y < rows; y += 15) {
        if (!hook_peek(va + 8 + (uint32_t)(y * (width + 4) * 2), line, (size_t)width * 2)) return 0;
        for (int i = 0; i < nin; i++)
            if (y >= in[i].y && y < in[i].y + in[i].h) memset(line + in[i].x, 0, (size_t)in[i].w * 2);
        h = h * 31 + sprite_hash(line, (size_t)width * 2);
    }
    return h | 1;
}

// Two versions of a picture the same but for its insets?
static bool same_outside(const uint16_t *a, const uint16_t *b, int width, int rows, const inset_t *in, int nin)
{
    for (int y = 0; y < rows; y++)
        for (int x = 0; x < width; x++) {
            bool inside = false;
            for (int i = 0; i < nin && !inside; i++)
                inside = x >= in[i].x && x < in[i].x + in[i].w && y >= in[i].y && y < in[i].y + in[i].h;
            if (!inside && a[y * width + x] != b[y * width + x]) return false;
        }
    return true;
}

// The pictures seen lately, with their pixels.
typedef struct { uint32_t va; int width, rows; uint64_t sample, hash; uint16_t *px; } known_t;

static void on_backdrop(uint32_t pc, bool link, const cpu_t *c, void *user)
{
    (void)pc; (void)link; (void)user;
    if (bd_off) return;
    if (!bd_checked) {
        uint32_t op;
        if (!hook_peek(game.backdrop + 16, &op, 4)) return;
        if (op != game.backdrop_op) { bd_off = true; return; }
        bd_checked = true;
    }
    // v0 the screen row, a1 rows below it, v1 the first row to draw, a0
    // the column it starts at, a2 the width, a3 the rows
    uint32_t dest = (uint32_t)c->r[2] & 0x1fffffff, va = (uint32_t)c->r[3];
    int width = (int32_t)c->r[6], rows = (int32_t)c->r[7];
    if (width < 320 || width > 4096 || rows <= 0 || rows > 512 || va < 0x88000000u || va >= 0x88800000u) return;
    if (dest < 0x30000 || dest >= 0x58000 + 240 * 640) return;
    // the picture it's in: its header is a whole number of rows back (or
    // none found: just the rows drawn)
    uint32_t stride = (uint32_t)(width + 4) * 2, hdr = va;
    int src_row = 0, all = rows;
    for (int k = 0; k <= 512 - rows; k++) {
        uint32_t at = va - stride * (uint32_t)k;
        uint16_t h[4];
        if (at < 0x88000000u || at > va || !hook_peek(at, h, 8)) break;
        if (h[0] == width + 4 && h[1] >= k + rows && h[1] <= 512 && !h[2] && !h[3]) { hdr = at; src_row = k; all = h[1]; break; }
    }
    inset_t in[MAX_INSETS];
    int nin = insets_of(hdr, width, all, in);
    static known_t known[4];
    static int next;
    uint64_t sh = sample_hash(hdr, width, all, in, nin);
    if (!sh) return;
    known_t *k = NULL, *same = NULL;
    for (int i = 0; i < 4; i++)
        if (known[i].va == hdr && known[i].width == width && known[i].rows == all) {
            if (known[i].sample == sh) k = &known[i];
            else same = &known[i];
        }
    if (!k) {
        uint16_t *px = malloc((size_t)width * all * 2);
        if (!px || !read_backdrop(hdr, width, all, px)) { free(px); return; }
        if (same && nin && same_outside(same->px, px, width, all, in, nin)) {
            k = same;                       // still the picture it was, before its insets changed
            k->sample = sh;
            free(px);
        } else {
            k = &known[next++ & 3];
            free(k->px);
            *k = (known_t){ hdr, width, all, sh, sprite_hash(px, (size_t)width * all * 2), px };
        }
    }
    backdrop_draw_t d = { hdr, k->hash, k->px, width, all, src_row, rows, 0, 0, dest >= 0x58000, 0, { { 0 } } };
    d.row = (int)((dest - (d.buffer ? 0x58000 : 0x30000)) / 640) + (int32_t)c->r[5];
    int s = (int32_t)c->r[4] % width;
    d.scroll = s < 0 ? s + width : s;
    // the insets as they are now
    for (int i = 0; i < nin; i++) {
        backdrop_inset_t *o = &d.inset[d.ninsets];
        uint16_t *px = ins_px[d.ninsets];
        bool ok = true;
        for (int y = 0; y < in[i].h && ok; y++)
            ok = hook_peek(hdr + 8 + (uint32_t)((in[i].y + y) * (width + 4) + in[i].x) * 2, px + y * in[i].w, (size_t)in[i].w * 2);
        if (!ok) continue;
        *o = (backdrop_inset_t){ in[i].x, in[i].y, in[i].w, in[i].h, in[i].live, 0, px, 0, 0, 0, 0 };
        if (in[i].live) {
            const int *cp = game.inset_copy;
            o->from_x = cp[2] + 1.5f; o->from_y = cp[3] + 0.5f; o->step_x = (float)cp[4]; o->step_y = (float)cp[5];
        } else o->hash = sprite_hash(px, (size_t)in[i].w * in[i].h * 2);
        d.ninsets++;
    }
    for (int i = 0; i < nbd; i++) bd_watchers[i](&d);
}

/* ---------------------------------------------------------------- */
/* Watching the background video decoder                            */
/* ---------------------------------------------------------------- */

static bgframe_watch_fn vf_watchers[MAX_WATCH];
static int nvf;
static bool vf_hooked, vf_checked, vf_off;
static int vf_buffer = -1;          // where the decoder is drawing, -1 none
static int32_t vf_shake;            // and how far from the top: the screen shakes (pixels)
static uint32_t vf_reg[32];         // its registers when it was called

// The pictures of the video in use, read again when the video changes
static uint16_t *vf_px[BGFRAME_PICS];
static bg_picture_t vf_pics[BGFRAME_PICS];
static int vf_npics;
static uint64_t vf_key;
static int16_t vf_rowlen[BGFRAME_PICS][256];   // KI2's views: pixels in each row

// Where each pixel of the frame came from
static uint8_t vf_pic_of[320 * 240];
static int16_t vf_src[320 * 240 * 2];

static uint32_t be32(const uint8_t *p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }
static uint32_t le32(const uint8_t *p) { return (uint32_t)p[3] << 24 | (uint32_t)p[2] << 16 | (uint32_t)p[1] << 8 | p[0]; }
static uint32_t peek32(uint32_t va) { uint8_t b[4] = { 0 }; hook_peek(va, b, 4); return le32(b); }
static int floor_shr(int v, int n) { return v >= 0 ? v >> n : -((-v + (1 << n) - 1) >> n); }

// The decoders' mean of two pixels side by side, rounded
static uint16_t mean555(uint16_t a, uint16_t b) { return (uint16_t)((((a + 0x0421) & 0x7bde) + (b & 0x7bde)) >> 1); }

static bool read_picture(int k, uint32_t va, int width, int rows)
{
    size_t n = (size_t)width * rows * 2;
    uint16_t *px = realloc(vf_px[k], n);
    if (!px) return false;
    vf_px[k] = px;
    if (!hook_peek(va, px, n)) return false;
    vf_pics[k] = (bg_picture_t){ sprite_hash(px, n), px, width, rows, false };
    return true;
}

// One pixel of the frame: where it came from ({ picture, x, y }), if the
// picture there gives what the frame shows. b: the pixel to its right for a
// mean, or NULL.
static int put_pixel(int p, const uint16_t *out, const int16_t *a, const int16_t *b)
{
    if (a[0] < 0 || (b && b[0] < 0)) return 0;
    const bg_picture_t *A = &vf_pics[a[0]], *B = b ? &vf_pics[b[0]] : NULL;
    uint16_t va = A->pixels[a[2] * A->width + a[1]];
    uint16_t v = b ? mean555(va, B->pixels[b[2] * B->width + b[1]]) : va;
    if (v != out[p]) return 0;
    vf_pic_of[p] = (uint8_t)(a[0] + 1);
    // a mean of neighbours sits between them; of two places, at the first
    vf_src[2 * p] = (int16_t)(2 * a[1] + (b && b[0] == a[0] && b[1] == a[1] + 1 && b[2] == a[2]));
    vf_src[2 * p + 1] = a[2];
    return 1;
}

/* KI1's videos (BGVIDEO_BLOCKS). The decoder's variables: the address of
   the pictures (320x240 each, one after another), of the video's header,
   then of each frame. The header (big-endian): at 8 the number of frames,
   at 12 + 4i where frame i's shifts are, from the header. A frame: int16
   kind (negative: the picture as it is), int16 picture, then for each 4x4
   block, left to right and down, where it comes from: 18 bits each, a pixel
   number in that picture and the ones after it, the first bit the top one
   of a 32-bit word.
   Between frame i and the next, k1 % 8 = p eighths on, each 8x8 tile moves
   sideways by (shift * p >> 3) half pixels: a signed byte per tile. */
static int blocks_frame(const uint16_t *out, uint32_t hdr, const uint8_t *h, int pos);
static int vf_most, vf_limit;           // the pictures the frames name; those there are
static uint32_t vf_base;

// A frame's blocks may come from the pictures after the last one any frame
// names (the castle): those are read when needed, fresh each frame.
static bool more_pictures(int k)
{
    while (vf_npics <= k && vf_npics < vf_limit)
        if (read_picture(vf_npics, vf_base + (uint32_t)vf_npics * 320 * 240 * 2, 320, 240)) vf_npics++;
        else vf_limit = vf_npics;
    return k < vf_npics;
}

// The video's header, where its pictures are and a little of each: some
// stages load others in as the camera moves (the castle)
static uint64_t blocks_key(const uint8_t *h, uint32_t base, int npics)
{
    uint64_t key = sprite_hash(h, 256) ^ base;
    for (int k = 0; k < npics; k++)
        for (int y = 8; y < 240; y += 40) {
            uint8_t sample[640];
            if (hook_peek(base + (uint32_t)(k * 240 + y) * 640, sample, sizeof sample))
                key ^= sprite_hash(sample, sizeof sample) * (uint64_t)(k * 8 + y / 40 + 1);
        }
    return key;
}

static int blocks_map(const uint16_t *out, int pos)
{
    uint32_t vars = game.bgvideo_vars[0], hdr = vf_reg[23];  // s7
    uint8_t h[256];
    if (!hook_peek(hdr, h, sizeof h)) return -1;
    int count = (int)be32(h + 8);
    if (count < 1 || count > 1000) return -1;
    uint32_t base = peek32(vars);
    uint64_t key = blocks_key(h, base, vf_most);
    if (key != vf_key) {            // a new video, or new pictures: read them
        vf_key = 0;
        int most = 0;
        for (int i = 0; i < count; i++) {
            uint8_t f[4];
            if (!hook_peek(peek32(vars + 8 + 4 * (uint32_t)i), f, 4)) return -1;
            int pic = (int16_t)(f[2] | f[3] << 8);
            if (pic < 0 || pic >= BGFRAME_PICS) return -1;
            if (pic >= most) most = pic + 1;
        }
        for (int k = 0; k < most; k++)
            if (!read_picture(k, base + (uint32_t)k * 320 * 240 * 2, 320, 240)) return -1;
        vf_npics = vf_most = most;
        vf_key = blocks_key(h, base, most);
    }
    vf_npics = vf_most;
    vf_base = base;
    vf_limit = BGFRAME_PICS;
    // past the end: held at the last frame, or on one stage round again;
    // whichever the pixels match
    int good = blocks_frame(out, hdr, h, pos < count * 8 ? pos : count * 8);
    if (pos > count * 8 && good < 320 * 240 / 2) {
        memset(vf_pic_of, 0, sizeof vf_pic_of);
        good = blocks_frame(out, hdr, h, pos % (count * 8));
    }
    return good;
}

static int blocks_frame(const uint16_t *out, uint32_t hdr, const uint8_t *h, int pos)
{
    uint32_t vars = game.bgvideo_vars[0];
    int i = pos >> 3, p = pos & 7;
    if (i >= (int)be32(h + 8)) return -1;
    uint32_t f = peek32(vars + 8 + 4 * (uint32_t)i);
    uint8_t fh[4], mv[40 * 30], o[4];
    static uint8_t bits[80 * 60 * 18 / 8 + 8];
    if (!hook_peek(f, fh, 4) || !hook_peek(hdr + 12 + 4 * (uint32_t)(p ? i : 0), o, 4) || !hook_peek(hdr + be32(o), mv, sizeof mv))
        return -1;
    int kind = (int16_t)(fh[0] | fh[1] << 8), pic = (int16_t)(fh[2] | fh[3] << 8);
    if (pic < 0 || pic >= vf_npics || (kind >= 0 && !hook_peek(f + 4, bits, sizeof bits))) return -1;
    static int16_t stage[320 * 8][3];   // a row of tiles before they move: from where
    int word = 0, bit = 0, good = 0;
    for (int ty = 0; ty < 30; ty++) {
        for (int r = 0; r < 8; r++)
            for (int x = 0; x < 320; x++) {
                int16_t *st = stage[r * 320 + x];
                st[0] = kind < 0 ? (int16_t)pic : -1; st[1] = (int16_t)x; st[2] = (int16_t)(ty * 8 + r);
            }
        for (int br = 0; kind >= 0 && br < 2; br++)
            for (int bx = 0; bx < 80; bx++) {
                uint32_t v = (le32(bits + 4 * word) << bit) >> 14;
                if (bit >= 15) v |= le32(bits + 4 * word + 4) >> (46 - bit);
                if ((bit += 18) >= 32) { bit &= 31; word++; }
                for (int dy = 0; dy < 4; dy++)
                    for (int dx = 0; dx < 4; dx++) {
                        uint32_t o = v + (uint32_t)(dy * 320 + dx), k = (uint32_t)pic + o / (320 * 240);
                        int16_t *st = stage[(br * 4 + dy) * 320 + bx * 4 + dx];
                        o %= 320 * 240;
                        if (k < (uint32_t)vf_npics || (k < BGFRAME_PICS && more_pictures((int)k))) {
                            st[0] = (int16_t)k; st[1] = (int16_t)(o % 320); st[2] = (int16_t)(o / 320);
                        }
                    }
            }
        for (int tx = 0; tx < 40; tx++) {
            int sh = floor_shr((int8_t)mv[ty * 40 + tx] * p, 3), half = sh & 1;
            sh = floor_shr(sh, 1);
            for (int r = 0; r < 8; r++)
                for (int c = 0; c < 8; c++) {
                    int x = tx * 8 + c, xs = x + sh, px = (ty * 8 + r) * 320 + x;
                    if (xs < 0 || xs + half >= 320) continue;
                    good += put_pixel(px, out, stage[r * 320 + xs], half ? stage[r * 320 + xs + 1] : NULL);
                }
        }
    }
    return good;
}

/* KI2's videos (BGVIDEO_RUNS). The variables: [0] tables: at 0 where each
   frame's runs are, at 0x200 its shifts, at 0x400 the pictures (camera
   views, then a sky); [1] the decoder's own (at 4 a count of frames, which
   scrolls the sky); [2] bytes: the first frame of each view. A view: 240
   rows, each an int16 (bytes to the next row) and its pixels, up to 320
   from the left. The sky: 8 bytes, then 320 pixels a row. Frame i, between
   view A and the next, B: each two rows share a line of runs, left to
   right, a byte b and, if b & 0x40, a second byte c:
     c < 0, b < 0: move the place in A (b & 0x20: in B) on by
        (b & 15) << 7 | c & 127 pixels (b & 0x10: back);
     c < 0, b >= 0: c & 127 | (b & 3) << 7 pixels of sky, scrolled sideways
        by count * 16 / (110 + row) and smoothed into what is either side;
     else c pixels (4 without c) from A at b & 63 past the place in it, or
        (b < 0) from B at (b & 63) - 64; both places move on with the row.
   Then k1 % 8 = p eighths on, the runs of a line of shifts (a byte of how
   much, one of how many pixels) take each pixel from max(much * p - 2, 0)
   >> 2 half pixels to its right, for the first 312; the last 8 are black. */
static bool runs_pictures(uint32_t tables)
{
    uint8_t t[0x440];
    if (!hook_peek(tables, t, sizeof t)) return false;
    uint64_t key = sprite_hash(t, sizeof t);
    for (int k = 0; k < 8; k++) {           // the tables can be alike from stage to stage
        uint8_t sample[1024];
        if (hook_peek(le32(t + 0x400 + 4 * k) + 64 * 640, sample, sizeof sample)) key ^= sprite_hash(sample, sizeof sample) * (k + 1);
    }
    if (key == vf_key) return true;
    vf_key = 0;
    vf_npics = 0;
    for (int k = 0; k < 8; k++) {           // the views: rows from the left, the rest of each row as its last pixel
        uint32_t q = le32(t + 0x400 + 4 * k);
        uint16_t *px = realloc(vf_px[k], 320 * 240 * 2);
        if (!px) return false;
        vf_px[k] = px;
        for (int y = 0; y < 240; y++) {
            uint8_t h[2];
            int16_t len;
            if (!hook_peek(q, h, 2) || (len = (int16_t)(h[0] | h[1] << 8)) < 2 || len > 642) break;
            int n = (len - 2) / 2;
            if (n && !hook_peek(q + 2, px + y * 320, (size_t)n * 2)) break;
            for (int x = n; x < 320; x++) px[y * 320 + x] = n ? px[y * 320 + n - 1] : 0;
            vf_rowlen[k][y] = (int16_t)n;
            q += (uint32_t)len;
            if (y == 239) vf_npics = k + 1;
        }
        if (vf_npics != k + 1) break;
        vf_pics[k] = (bg_picture_t){ sprite_hash(px, 320 * 240 * 2), px, 320, 240, false };
    }
    if (vf_npics < 2) return false;
    // the sky, a row more for the end of the last row's scroll; it can be
    // the last thing in memory, with fewer rows
    for (int rows = 241; vf_npics == 8 && rows >= 16; rows -= 8)
        if (read_picture(8, le32(t + 0x420) + 8, 320, rows)) vf_npics = 9;
    vf_key = key;
    return true;
}

static int runs_map(const uint16_t *out, int pos)
{
    uint32_t tables = game.bgvideo_vars[0], own = game.bgvideo_vars[1];
    if (!runs_pictures(tables)) return -1;
    if (pos > 784) pos = 784;
    int i = pos >> 3, p = pos & 7, seg = 0;
    uint8_t first[8];
    if (!hook_peek(game.bgvideo_vars[2], first, sizeof first)) return -1;
    while (seg < 7 && first[seg + 1] <= i) seg++;
    int A = seg, B = seg + 1;
    if (B >= vf_npics || B > 7) return -1;
    static uint8_t runs[65536], shifts[16384];
    uint32_t r0 = peek32(tables + 4 * (uint32_t)i), s0 = peek32(tables + 0x200 + 4 * (uint32_t)i);
    size_t nr = sizeof runs, ns = sizeof shifts;
    while (nr > 1024 && !hook_peek(r0, runs, nr)) nr /= 2;
    while (ns > 1024 && !hook_peek(s0, shifts, ns)) ns /= 2;
    int sky_count = (int)peek32(own + 4);
    uint8_t much[16];
    for (int a = 0; a < 16; a++) {
        int v = a * p - 2;
        much[a] = (uint8_t)((v < 0 ? 0 : v) >> 2);
    }
    static int16_t stage[328][3];
    size_t ri = 0, si = 0, r_line = 0, s_line = 0;
    int good = 0;
    for (int y = 0; y < 240; y++) {
        if (y & 1) { ri = r_line; si = s_line; } else { r_line = ri; s_line = si; }
        for (int x = 0; x < 328; x++) stage[x][0] = -1;
        int x = 0, ca = 0, cb = 0;
        while (x < 320) {
            if (ri + 2 > nr) return -1;
            int b = (int8_t)runs[ri++], n = 4;
            if (b & 0x40) {
                int c = (int8_t)runs[ri++];
                if (c < 0 && b < 0) {           // move a place
                    int d = (b & 15) << 7 | (c & 127);
                    if (b & 0x10) d = -d;
                    if (b & 0x20) cb += d; else ca += d;
                    continue;
                }
                if (c < 0) {                    // sky
                    n = (c & 127) | (b & 3) << 7;
                    int scroll = (int)((uint32_t)sky_count << 4) / (110 + y) % 320;
                    for (int j = 0; j < n && x + j < 328; j++) {
                        int o = y * 320 + x + j + scroll;
                        if (vf_npics == 9 && o >= 0 && o < 320 * vf_pics[8].rows) {
                            stage[x + j][0] = 8; stage[x + j][1] = (int16_t)(o % 320); stage[x + j][2] = (int16_t)(o / 320);
                        }
                    }
                    // smoothed where it joins: left always, right on some rows
                    for (int j = x - 2; j < x; j++) if (j >= 0) stage[j][0] = -1;
                    int s3 = y & 1 ? 2 : 1, e = x + (n & ~3) + 4;
                    if ((b >> 4) & s3)
                        for (int j = e - 1; j <= e; j++) if (j >= 0 && j < 328) stage[j][0] = -1;
                    x += n; ca += n; cb += n;
                    continue;
                }
                n = c;
            }
            int k = b < 0 ? B : A, col = b < 0 ? cb + (b & 63) - 64 : ca + (b & 63);
            for (int j = 0; j < n && x + j < 328; j++) {
                int16_t *st = stage[x + j];
                if (col + j >= 0 && col + j < vf_rowlen[k][y]) { st[0] = (int16_t)k; st[1] = (int16_t)(col + j); st[2] = (int16_t)y; }
                else st[0] = -1;
            }
            x += n; ca += n; cb += n;
        }
        // the shifts
        for (int xo = 0, left = 312; left > 0;) {
            if (si + 2 > ns) return -1;
            int a = shifts[si], n = shifts[si + 1];
            si += 2;
            left -= n;
            int t = a < 16 ? much[a] : -1, sh = t >> 1, half = t & 1;
            for (int j = 0; j < n && xo + j < 312; j++) {
                int X = xo + j, xs = X + sh;
                if (t < 0 || xs + half >= 320) continue;
                good += put_pixel(y * 320 + X, out, stage[xs], half ? stage[xs + 1] : NULL);
            }
            xo += n;
        }
    }
    return good;
}

static void on_bgvideo(uint32_t pc, bool link, const cpu_t *c, void *user)
{
    (void)link; (void)user;
    if (vf_off) return;
    if (!vf_checked) {
        uint32_t op;
        if (!hook_peek(game.bgvideo + 16, &op, 4)) return;
        if (op != game.bgvideo_op) { vf_off = true; return; }
        vf_checked = true;
    }
    if (pc == game.bgvideo) {       // called: k0 is the framebuffer, k1 the position
        uint32_t dest = (uint32_t)c->r[26] & 0x1fffffff;
        vf_buffer = -1;
        for (int b = 0; b < 2; b++) {           // a heavy hit shakes it up and down a row or two
            int32_t o = (int32_t)dest - (b ? 0x58000 : 0x30000);
            if (o >= -16 * 640 && o <= 16 * 640 && !(o & 1)) { vf_buffer = b; vf_shake = o / 2; }
        }
        for (int i = 0; i < 32; i++) vf_reg[i] = (uint32_t)c->r[i];
        return;
    }
    if (vf_buffer < 0) return;      // returned: the frame is there
    static uint16_t px[320 * 240], at[320 * 240];
    static uint8_t pic_of[320 * 240];
    static int16_t src[320 * 240 * 2];
    bgframe_draw_t d = { px, vf_buffer, 0, { { 0 } }, vf_pic_of, vf_src, false, false, 0, 0, 0, 0, { { 0 } } };
    int32_t shake = vf_shake;
    vf_buffer = -1;
    if (!hook_peek((d.buffer ? 0x80058000u : 0x80030000u) + (uint32_t)(shake * 2), px, sizeof px)) return;
    memset(vf_pic_of, 0, sizeof vf_pic_of);
    int pos = (int)vf_reg[27];
    if (pos < 0) pos = 0;
    int n = game.bgvideo_format == BGVIDEO_BLOCKS ? blocks_map(px, pos) : game.bgvideo_format == BGVIDEO_RUNS ? runs_map(px, pos) : -1;
    if (n < 0) { memset(vf_pic_of, 0, sizeof vf_pic_of); vf_npics = 0; vf_key = 0; }
    d.npics = vf_npics;
    memcpy(d.pic, vf_pics, sizeof d.pic);
    if (shake) {                    // where on the screen each pixel went
        for (int q = 0; q < 320 * 240; q++) {
            int p = q - shake;
            bool in = p >= 0 && p < 320 * 240;
            at[q] = in ? px[p] : 0;
            pic_of[q] = in ? vf_pic_of[p] : 0;
            src[2 * q] = in ? vf_src[2 * p] : 0;
            src[2 * q + 1] = in ? vf_src[2 * p + 1] : 0;
        }
        d.pixels = at; d.pic_of = pic_of; d.src = src;
    }
    for (int i = 0; i < nvf; i++) vf_watchers[i](&d);
}

/* The movies (profile movie): the character intros, the fighters on the VS
   screen and the like, coded much as JPEG is, a frame at a time straight
   into a framebuffer, in 16x16 blocks, k1 of them across. Two can play at
   once (the VS screen), each with its own routine, movie[0] and movie[1],
   called with k0 = where the frame goes: the second draws mirrored, from
   k1 blocks to the right. Both end the frame by calling movie_done from
   movie_back[i], with k0 a row of blocks (10240 bytes) past the last. Each
   frame is new, so it's passed on as a video frame made of one picture:
   the frame as it is on the screen. The code is swapped in and out, so the
   instruction 16 bytes in (movie_op) is checked at every frame. */
static uint32_t mv_start[2];
static bool mv_in[2];

static void on_movie(uint32_t pc, bool link, const cpu_t *c, void *user)
{
    (void)link; (void)user;
    for (int i = 0; i < 2; i++)
        if (pc == game.movie[i]) {
            uint32_t op;
            mv_in[i] = hook_peek(pc + 16, &op, 4) && op == game.movie_op[i];
            mv_start[i] = (uint32_t)c->r[26] & 0x1fffffff;
            return;
        }
    int i = (uint32_t)c->r[31] == game.movie_back[0] ? 0 : (uint32_t)c->r[31] == game.movie_back[1] ? 1 : -1;
    if (i < 0 || !mv_in[i]) return;
    mv_in[i] = false;
    uint32_t start = mv_start[i], end = (uint32_t)c->r[26] & 0x1fffffff, base = start >= 0x58000 ? 0x58000 : 0x30000;
    int w = (int)(c->r[27] & 0x1f) * 16, rows = end > start ? (int)((end - start) / 10240) * 16 : 0;
    int at = (int)(start - base) / 2, x0 = at % 320, y0 = at / 320;
    if (start < 0x30000 || w <= 0 || rows <= 0 || x0 + w > 320 || y0 + rows > 240) return;
    static uint16_t px[320 * 240], pic[320 * 240];
    static uint8_t pic_of[320 * 240];
    static int16_t src[320 * 240 * 2];
    if (!hook_peek(0x80000000u | base, px, sizeof px)) return;
    memset(pic_of, 0, sizeof pic_of);
    for (int y = 0; y < rows; y++)
        for (int x = 0; x < w; x++) {
            int p = (y0 + y) * 320 + x0 + x;
            pic[y * w + x] = px[p];
            pic_of[p] = 1;
            src[2 * p] = (int16_t)(2 * x);
            src[2 * p + 1] = (int16_t)y;
        }
    bgframe_draw_t d = { px, base == 0x58000, 1, { { 0 } }, pic_of, src, true, false, x0, y0, 0, 0, { { 0 } } };
    d.pic[0] = (bg_picture_t){ sprite_hash(pic, (size_t)w * rows * 2), pic, w, rows, false };
    for (int k = 0; k < nvf; k++) vf_watchers[k](&d);
}

/* A 15-bit picture added to the framebuffer (profile addpic), each colour
   up to its brightest: the Rare logo over the movies. Reached by a jump with
   v1 = the picture, a2 x a3 its size, t0, t1 where; the framebuffer's
   address is at addpic_fb. Passed on with the framebuffer as it will be
   once added, worked out as the routine does it. */
static uint16_t add555(uint16_t a, uint16_t b)
{
    uint32_t s = (uint32_t)a + b, carry = (a ^ b ^ s) & 0x8420;
    return (uint16_t)((s - carry) | (carry - (carry >> 5)));
}

static void on_addpic(uint32_t pc, bool link, const cpu_t *c, void *user)
{
    (void)pc; (void)link; (void)user;
    uint32_t op, fb;
    if (!hook_peek(game.addpic + 16, &op, 4) || op != game.addpic_op) return;
    int w = (int)c->r[6], h = (int)c->r[7], x0 = (int)c->r[8], y0 = (int)c->r[9];
    if (w <= 0 || h <= 0 || x0 < 0 || y0 < 0 || x0 + w > 320 || y0 + h > 240 || !hook_peek(game.addpic_fb, &fb, 4)) return;
    fb &= 0x1fffffff;
    if (fb != 0x30000 && fb != 0x58000) return;
    static uint16_t px[320 * 240], pic[320 * 240];
    if (!hook_peek(0x80000000u | fb, px, sizeof px) || !hook_peek((uint32_t)c->r[3], pic, (size_t)w * h * 2)) return;
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++)
            if (pic[y * w + x]) px[(y0 + y) * 320 + x0 + x] = add555(px[(y0 + y) * 320 + x0 + x], pic[y * w + x]);
    bgframe_draw_t d = { px, fb == 0x58000, 1, { { 0 } }, NULL, NULL, true, true, x0, y0, 0, 0, { { 0 } } };
    d.pic[0] = (bg_picture_t){ sprite_hash(pic, (size_t)w * h * 2), pic, w, h, false };
    for (int k = 0; k < nvf; k++) vf_watchers[k](&d);
}

/* A whole picture copied into the framebuffer (profile piccopy) from
   piccopy_src, before a movie's frame is drawn over it: the intros' clouds.
   It copies when the int16s at piccopy_vars[0] and [1] differ and the byte
   at [2] is 0 (else it clears the framebuffer, or does nothing). Passed on
   as a movie's frame. The framebuffer is at addpic_fb, as for addpic. */
static void on_piccopy(uint32_t pc, bool link, const cpu_t *c, void *user)
{
    (void)pc; (void)link; (void)c; (void)user;
    uint32_t op, fb;
    int16_t a, b;
    uint8_t clear;
    if (!hook_peek(game.piccopy + 16, &op, 4) || op != game.piccopy_op) return;
    if (!hook_peek(game.piccopy_vars[0], &a, 2) || !hook_peek(game.piccopy_vars[1], &b, 2) ||
        !hook_peek(game.piccopy_vars[2], &clear, 1) || a == b || clear) return;
    if (!hook_peek(game.addpic_fb, &fb, 4)) return;
    fb &= 0x1fffffff;
    if (fb != 0x30000 && fb != 0x58000) return;
    static uint16_t px[320 * 240];
    static uint8_t pic_of[320 * 240];
    static int16_t src[320 * 240 * 2];
    if (!hook_peek(game.piccopy_src, px, sizeof px)) return;
    for (int p = 0; p < 320 * 240; p++) {
        pic_of[p] = 1;
        src[2 * p] = (int16_t)(2 * (p % 320));
        src[2 * p + 1] = (int16_t)(p / 320);
    }
    bgframe_draw_t d = { px, fb == 0x58000, 1, { { 0 } }, pic_of, src, true, false, 0, 0, 0, 0, { { 0 } } };
    d.pic[0] = (bg_picture_t){ sprite_hash(px, sizeof px), px, 320, 240, false };
    for (int k = 0; k < nvf; k++) vf_watchers[k](&d);
}

/* A whole picture drawn from a run-length code (profile rlepic): the title
   screen. Entered with v0 = where (+ 0x28000, the framebuffer at 0x58000,
   when the byte at rlepic_flip isn't 0), the code at *(v1 + a1) + 4, s0 = the
   bytes from a row's first pixel to its last and t7 the step between
   pixels: 240 rows, made of runs, each a count c and a big-endian colour
   for c + 1 pixels, a run going on from the end of one row into the next.
   Whole rows of 320 pixels into a framebuffer are passed on as a movie's
   frame, worked out on the way in. */
static void on_rlepic(uint32_t pc, bool link, const cpu_t *c, void *user)
{
    (void)pc; (void)link; (void)user;
    uint32_t op;
    uint8_t other;
    if (!hook_peek(game.rlepic + 16, &op, 4) || op != game.rlepic_op || (int32_t)c->r[16] != 638 || c->r[15] != 2) return;
    if (!game.rlepic_flip) other = 0;
    else if (!hook_peek(game.rlepic_flip, &other, 1)) return;
    uint32_t fb = ((uint32_t)c->r[2] + (other ? 0x28000u : 0)) & 0x1fffffff;
    if (fb != 0x30000 && fb != 0x58000) return;
    uint32_t at = peek32((uint32_t)c->r[3] + (uint32_t)c->r[5]) + 4;
    if (at < 0x88000000u || at >= 0x88800000u) return;
    static uint16_t px[320 * 240];
    static uint8_t pic_of[320 * 240], code[3 * 1024];
    static int16_t src[320 * 240 * 2];
    for (int n = 0; n < 320 * 240;) {               // read on a little at a time
        int runs = 1024;
        while (runs > 1 && !hook_peek(at, code, 3 * (size_t)runs)) runs /= 2;
        if (!hook_peek(at, code, 3 * (size_t)runs)) return;
        for (int i = 0; i < runs && n < 320 * 240; i++) {
            uint16_t v = (uint16_t)(code[3 * i + 1] << 8 | code[3 * i + 2]);
            for (int k = 0; k <= code[3 * i] && n < 320 * 240; k++) px[n++] = v;
        }
        at += 3u * (uint32_t)runs;
    }
    for (int p = 0; p < 320 * 240; p++) {
        pic_of[p] = 1;
        src[2 * p] = (int16_t)(2 * (p % 320));
        src[2 * p + 1] = (int16_t)(p / 320);
    }
    bgframe_draw_t d = { px, fb == 0x58000, 1, { { 0 } }, pic_of, src, true, false, 0, 0, 0, 0, { { 0 } } };
    d.pic[0] = (bg_picture_t){ sprite_hash(px, sizeof px), px, 320, 240, false };
    for (int k = 0; k < nvf; k++) vf_watchers[k](&d);
}

// A whole screen copied into framebuffer fb, passed on as a movie's frame.
static void pass_screen(const uint16_t *px, uint32_t fb, uint64_t hash)
{
    static uint8_t pic_of[320 * 240];
    static int16_t src[320 * 240 * 2];
    for (int p = 0; p < 320 * 240; p++) {
        pic_of[p] = 1;
        src[2 * p] = (int16_t)(2 * (p % 320));
        src[2 * p + 1] = (int16_t)(p / 320);
    }
    bgframe_draw_t d = { px, fb == 0x58000, 1, { { 0 } }, pic_of, src, true, false, 0, 0, 0, 0, { { 0 } } };
    d.pic[0] = (bg_picture_t){ hash, px, 320, 240, false };
    for (int k = 0; k < nvf; k++) vf_watchers[k](&d);
}

/* A whole picture copied in from those decoded into RAM earlier (profile
   picbank): the high scores' background, a movie's frames decoded at once.
   a0: which, at picbank_src + a0 x 320 x 240 x 2; into the framebuffer at
   *picbank_fb. */
static void on_picbank(uint32_t pc, bool link, const cpu_t *c, void *user)
{
    (void)pc; (void)link; (void)user;
    uint32_t op, fb, n = (uint32_t)c->r[4];
    if (!hook_peek(game.picbank + 16, &op, 4) || op != game.picbank_op || n >= 64) return;
    if (!hook_peek(game.picbank_fb, &fb, 4)) return;
    fb &= 0x1fffffff;
    if (fb != 0x30000 && fb != 0x58000) return;
    static uint16_t px[320 * 240];
    if (!hook_peek(game.picbank_src + n * (uint32_t)sizeof px, px, sizeof px)) return;
    pass_screen(px, fb, sprite_hash(px, sizeof px));
}

/* A whole screen copied (profile screencopy), v0 = from, v1 = to: KI2
   keeps a still screen (the Midway and warning screens, the high scores)
   in RAM and copies it into the framebuffer each frame before drawing over
   it. One from RAM is passed on once it's been copied in unchanged, or if
   it was copied there from a framebuffer (into the other one): a fade
   copies in a new one each frame, too many to upscale. */
static void on_screencopy(uint32_t pc, bool link, const cpu_t *c, void *user)
{
    (void)pc; (void)link; (void)user;
    enum { SEEN = 4 };
    static struct { uint32_t from; uint64_t hash; } seen[SEEN];
    static int next;
    uint32_t op, from = (uint32_t)c->r[2], to = (uint32_t)c->r[3], f = from & 0x1fffffff, t = to & 0x1fffffff;
    if (!hook_peek(game.screencopy + 16, &op, 4) || op != game.screencopy_op) return;
    bool from_fb = f == 0x30000 || f == 0x58000, to_fb = t == 0x30000 || t == 0x58000;
    if (from_fb == to_fb) return;
    static uint16_t px[320 * 240];
    if (!hook_peek(from, px, sizeof px)) return;
    uint64_t h = sprite_hash(px, sizeof px);
    uint32_t ram = from_fb ? to : from;
    int i = 0;
    while (i < SEEN && seen[i].from != ram) i++;
    if (i == SEEN) {
        i = next;
        next = (next + 1) % SEEN;
        seen[i].from = ram; seen[i].hash = h ^ 1;
    }
    if (to_fb && seen[i].hash == h) pass_screen(px, t, h);
    seen[i].hash = h;
}

/* A picture the game has just drawn into a fixed place (profile framepic):
   KI2's bios play a small animation in a box, 8-bit pixels through a
   palette, a frame each video frame. The routine called next (framepic,
   from framepic_back) is watched instead, and the box (framepic_rect: x,
   y, width, rows) read from the framebuffer then, passed on as a movie's
   frame. */
static void on_framepic(uint32_t pc, bool link, const cpu_t *c, void *user)
{
    (void)pc; (void)link; (void)user;
    uint32_t op, fb = draw_buffer() ? 0x58000 : 0x30000;
    if ((uint32_t)c->r[31] != game.framepic_back || !hook_peek(game.framepic + 16, &op, 4) || op != game.framepic_op) return;
    int x0 = game.framepic_rect[0], y0 = game.framepic_rect[1], w = game.framepic_rect[2], rows = game.framepic_rect[3];
    if (w <= 0 || rows <= 0 || x0 + w > 320 || y0 + rows > 240) return;
    static uint16_t px[320 * 240], pic[320 * 240];
    static uint8_t pic_of[320 * 240];
    static int16_t src[320 * 240 * 2];
    if (!hook_peek(0x80000000u | fb, px, sizeof px)) return;
    memset(pic_of, 0, sizeof pic_of);
    for (int y = 0; y < rows; y++)
        for (int x = 0; x < w; x++) {
            int p = (y0 + y) * 320 + x0 + x;
            pic[y * w + x] = px[p];
            pic_of[p] = 1;
            src[2 * p] = (int16_t)(2 * x);
            src[2 * p + 1] = (int16_t)y;
        }
    bgframe_draw_t d = { px, fb == 0x58000, 1, { { 0 } }, pic_of, src, true, false, x0, y0, 0, 0, { { 0 } } };
    d.pic[0] = (bg_picture_t){ sprite_hash(pic, (size_t)w * rows * 2), pic, w, rows, false };
    for (int k = 0; k < nvf; k++) vf_watchers[k](&d);
}

/* A picture drawn at twice its size (profile halfpic): KI2's animations
   behind its logo, 160 x 120 pixels of 8 bits from v1, each a colour in
   the palette at halfpic_pal (15-bit, by the pixel's value / 2), drawn
   over the whole framebuffer at v0: the colours at even columns, the two
   either side averaged between them (the last row's last with the next
   byte's), and each odd row the two either side averaged (the last a
   copy). Worked out on the way in and passed on as a movie's frame. */
static uint16_t avg555(uint16_t a, uint16_t b)
{
    return (uint16_t)((((a >> 1) & 0x3def) + ((b >> 1) & 0x3def)) | ((a ^ b) & 0x0421));
}

static void on_halfpic(uint32_t pc, bool link, const cpu_t *c, void *user)
{
    (void)pc; (void)link; (void)user;
    uint32_t op, fb = (uint32_t)c->r[2] & 0x1fffffff;
    if (!hook_peek(game.halfpic + 16, &op, 4) || op != game.halfpic_op || (fb != 0x30000 && fb != 0x58000)) return;
    static uint8_t in[160 * 120 + 1];
    static uint16_t pal[128], px[320 * 240];
    if (!hook_peek((uint32_t)c->r[3], in, sizeof in) || !hook_peek(game.halfpic_pal, pal, sizeof pal)) return;
    for (int y = 0; y < 120; y++)
        for (int x = 0; x < 160; x++) {
            uint16_t a = pal[in[y * 160 + x] >> 1], b = pal[in[y * 160 + x + 1] >> 1];
            px[y * 640 + 2 * x] = a;
            px[y * 640 + 2 * x + 1] = avg555(a, b);
        }
    for (int y = 1; y < 239; y += 2)
        for (int x = 0; x < 320; x++) px[y * 320 + x] = avg555(px[(y - 1) * 320 + x], px[(y + 1) * 320 + x]);
    memcpy(&px[239 * 320], &px[238 * 320], 320 * 2);
    pass_screen(px, fb, sprite_hash(px, sizeof px));
}

/* A letter of text (profile glyph), drawn at the routine's entry with a2 =
   the character, a0 = the row, v1 = the column. glyph_vars: the byte that
   makes the shadow black, the byte that turns off the characters' own
   offsets, the fade (int32, levels x 4), the characters' row offsets
   (int8), the fonts by size and the second font (pointers), the size
   (int32, 0 .. 3), the top and bottom rows drawn (int32), the colour, the
   framebuffer. A font: an int32 offset from it to each character's at 12 +
   4 x character, big-endian; a character: int16 width and rows, then each
   row: a level for one pixel (0: none), or -n and a level for n (-1: the
   row's end). */
static glyph_watch_fn gl_watchers[MAX_WATCH];
static int ngl;

static void on_glyph(uint32_t pc, bool link, const cpu_t *c, void *user)
{
    (void)pc; (void)link; (void)user;
    uint32_t op, fb, font;
    const uint32_t *v = game.glyph_vars;
    if (!hook_peek(game.glyph + 16, &op, 4) || op != game.glyph_op) return;
    int ch = (int)c->r[6], y = (int)c->r[4], x = (int)c->r[3];
    if (ch == 41) { ch = 36; y -= 11; }
    if (ch == 50) return;                           // a box, not a letter
    uint8_t black, own;
    int32_t fade, size, top, bottom, colour;
    int8_t dy = 0;
    if (!hook_peek(v[0], &black, 1) || !hook_peek(v[1], &own, 1) || !hook_peek(v[2], &fade, 4) ||
        !hook_peek(v[6], &size, 4) || !hook_peek(v[7], &top, 4) || !hook_peek(v[8], &bottom, 4) ||
        !hook_peek(v[9], &colour, 4) || !hook_peek(v[10], &fb, 4)) return;
    if (!own && (ch < 0 || ch > 255 || !hook_peek(v[3] + (uint32_t)ch, &dy, 1))) return;
    y += dy;
    uint32_t cell = v[4];
    if (!own || (ch != 36 && ch != 37)) cell += 4u * (uint32_t)(size < 0 ? 0 : size > 3 ? 3 : size);
    if (ch >= 42) { cell = v[5]; ch -= 42; }
    uint8_t be[4];
    int16_t wh[2];
    if (ch < 0 || !hook_peek(cell, &font, 4) || !hook_peek(font + 12 + 4u * (uint32_t)ch, be, 4)) return;
    uint32_t g = font + ((uint32_t)be[0] << 24 | (uint32_t)be[1] << 16 | (uint32_t)be[2] << 8 | be[3]);
    if (!hook_peek(g, wh, 4)) return;
    int w = wh[0], h = wh[1];
    if (w <= 0 || h <= 0 || w > 64 || h > 64) return;
    fb &= 0x1fffffff;
    if (fb != 0x30000 && fb != 0x58000) return;
    static uint8_t data[64 * 64 * 2 + 64], hashed[4 + 64 * 64];
    uint8_t *lv = hashed + 4;
    memset(lv, 0, (size_t)w * h);
    size_t n = 0, have = 0;
    for (int r = 0; r < h; r++)                     // decode it whole, whatever is clipped
        for (int px = 0;;) {
            if (n + 2 > have) {                     // read on, a little at a time
                size_t more = sizeof data - have < 64 ? sizeof data - have : 64;
                if (!more || !hook_peek(g + 4 + (uint32_t)have, data + have, more)) return;
                have += more;
            }
            int8_t b = (int8_t)data[n++];
            int count = 1, level = b;
            if (b == -1) break;
            if (b < 0) { count = -b; level = (int8_t)data[n++]; }
            for (int k = 0; k < count; k++, px++)
                if (px < w && level > 0) lv[r * w + px] = (uint8_t)(level > 8 ? 8 : level);
        }
    hashed[0] = (uint8_t)w; hashed[1] = (uint8_t)(w >> 8); hashed[2] = (uint8_t)h; hashed[3] = (uint8_t)(h >> 8);
    glyph_draw_t d = { fb == 0x58000, sprite_hash(hashed, 4 + (size_t)w * h), x, y, w, h,
                       top > y ? top - y : 0, bottom - y < h ? bottom - y : h, lv, fade >> 2, (uint16_t)colour, black != 0 };
    if (d.row1 <= d.row0) return;
    for (int k = 0; k < ngl; k++) gl_watchers[k](&d);
}

bool glyphs_watch(glyph_watch_fn fn)
{
    if (!game.glyph || ngl == MAX_WATCH) return false;
    gl_watchers[ngl++] = fn;
    return ngl > 1 || hook_add(game.glyph, on_glyph, NULL);
}

static darken_watch_fn dk_watchers[MAX_WATCH];
static int ndk;

static void on_darken(uint32_t pc, bool link, const cpu_t *c, void *user)
{
    (void)pc; (void)link; (void)user;
    uint32_t op, fb = (uint32_t)c->r[9] & 0x1fffffff;
    if (!hook_peek(game.darken + 16, &op, 4) || op != game.darken_op || (fb != 0x30000 && fb != 0x58000)) return;
    int x0 = (int)c->r[4], x1 = (int)c->r[5], y0 = (int)c->r[6], y1 = (int)c->r[7];
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > 320) x1 = 320;
    if (y1 > 240) y1 = 240;
    if (x1 <= x0 || y1 <= y0) return;
    for (int k = 0; k < ndk; k++) dk_watchers[k](fb == 0x58000, x0, y0, x1, y1);
}

bool darkens_watch(darken_watch_fn fn)
{
    if (!game.darken || ndk == MAX_WATCH) return false;
    dk_watchers[ndk++] = fn;
    return ndk > 1 || hook_add(game.darken, on_darken, NULL);
}

/* A colour taken from the whole framebuffer (profile fbsub): (a3 & 255) / 4
   in each channel, kept to the channels in the mask at fbsub_mask, taken
   from each pixel 4 at a time, each channel as far as 0; the framebuffer is
   bit 0 of the byte at fbsub_flip. */
static fbsub_watch_fn fs_watchers[MAX_WATCH];
static int nfs;

static void on_fbsub(uint32_t pc, bool link, const cpu_t *c, void *user)
{
    (void)pc; (void)link; (void)user;
    uint32_t op;
    uint16_t mask;
    uint8_t flip;
    if (!hook_peek(game.fbsub + 16, &op, 4) || op != game.fbsub_op || !hook_peek(game.fbsub_mask, &mask, 2) ||
        !hook_peek(game.fbsub_flip, &flip, 1)) return;
    uint32_t k = ((uint32_t)c->r[7] & 0xff) >> 2;
    uint16_t sub = (uint16_t)((k | k << 5 | k << 10) & mask);
    if (!sub || (sub & 0x8000)) return;     // nothing, or not three colours
    for (int i = 0; i < nfs; i++) fs_watchers[i](flip & 1, sub);
}

bool fbsubs_watch(fbsub_watch_fn fn)
{
    if (!game.fbsub || nfs == MAX_WATCH) return false;
    fs_watchers[nfs++] = fn;
    return nfs > 1 || hook_add(game.fbsub, on_fbsub, NULL);
}

/* A saved picture copied over the whole framebuffer (profile fbcopy), the
   framebuffer at *fbcopy_fb. */
static fbcopy_watch_fn fc_watchers[MAX_WATCH];
static int nfc;

static void on_fbcopy(uint32_t pc, bool link, const cpu_t *c, void *user)
{
    (void)pc; (void)link; (void)c; (void)user;
    uint32_t op, fb;
    static uint16_t px[320 * 240];
    if (!hook_peek(game.fbcopy + 16, &op, 4) || op != game.fbcopy_op || !hook_peek(game.fbcopy_fb, &fb, 4)) return;
    fb &= 0x1fffffff;
    if ((fb != 0x30000 && fb != 0x58000) || !hook_peek(game.fbcopy_src, px, sizeof px)) return;
    for (int i = 0; i < nfc; i++) fc_watchers[i](fb == 0x58000, px);
}

bool fbcopies_watch(fbcopy_watch_fn fn)
{
    if (!game.fbcopy || nfc == MAX_WATCH) return false;
    fc_watchers[nfc++] = fn;
    return nfc > 1 || hook_add(game.fbcopy, on_fbcopy, NULL);
}

/* A movie's frame faded in from a saved picture (profile fade), the
   framebuffer at *fade_fb: each colour c of it and s of the picture made
   (c >> 1) + (s >> 1) for a0 = 1, c - (c >> 2) + (s >> 2) for 2, else
   s - (s >> 2) + (c >> 2), the top bit 0, c's or s's. Passed on with the
   framebuffer as it will be, worked out as the routine does it. */
static fade_watch_fn fd_watchers[MAX_WATCH];
static int nfd;

static uint16_t fade555(uint16_t c, uint16_t s, int a0)
{
    uint16_t v = a0 == 1 ? 0 : a0 == 2 ? (c & 0x8000) : (s & 0x8000);
    for (int k = 0; k < 15; k += 5) {
        int x = c >> k & 31, y = s >> k & 31;
        int r = a0 == 1 ? (x >> 1) + (y >> 1) : a0 == 2 ? x - (x >> 2) + (y >> 2) : y - (y >> 2) + (x >> 2);
        v |= (uint16_t)(r << k);
    }
    return v;
}

static void on_fade(uint32_t pc, bool link, const cpu_t *c, void *user)
{
    (void)pc; (void)link; (void)user;
    uint32_t op, fb;
    if (!hook_peek(game.fade + 16, &op, 4) || op != game.fade_op || !hook_peek(game.fade_fb, &fb, 4)) return;
    fb &= 0x1fffffff;
    if (fb != 0x30000 && fb != 0x58000) return;
    static uint16_t from[320 * 240], after[320 * 240];
    if (!hook_peek(game.fade_src, from, sizeof from) || !hook_peek(0x80000000u | fb, after, sizeof after)) return;
    int a0 = (int)c->r[4];
    for (int p = 0; p < 320 * 240; p++) after[p] = fade555(after[p], from[p], a0);
    float share = a0 == 1 ? 0.5f : a0 == 2 ? 0.25f : 0.75f;
    for (int i = 0; i < nfd; i++) fd_watchers[i](fb == 0x58000, from, after, share);
}

bool fades_watch(fade_watch_fn fn)
{
    if (!game.fade || nfd == MAX_WATCH) return false;
    fd_watchers[nfd++] = fn;
    return nfd > 1 || hook_add(game.fade, on_fade, NULL);
}

/* The routines that soften the floor's edges once its polygons are drawn
   (profile edges): along a line from (a0, a1) to (a2, a3), in pixels, rows
   a1 to a3, each pixel blended with the one beside it, or above or below
   it, by how far the line is through it; v0 is the framebuffer. Reported
   as the rectangle they may change. */
static edge_watch_fn ed_watchers[MAX_WATCH];
static int ned;

static void on_edge(uint32_t pc, bool link, const cpu_t *c, void *user)
{
    (void)link; (void)user;
    uint32_t op, fb = (uint32_t)c->r[2] & 0xfffff;
    if (!hook_peek(pc + 12, &op, 4) || op != game.edges_op || (fb != 0x30000 && fb != 0x58000)) return;
    int32_t x0 = (int32_t)c->r[4], y0 = (int32_t)c->r[5], x1 = (int32_t)c->r[6], y1 = (int32_t)c->r[7];
    if (y1 <= y0 || y0 >= 240 || y1 < 0 || x0 < -4096 || x0 > 4096 || x1 < -4096 || x1 > 4096) return;
    int span = abs(x1 - x0) / (y1 - y0) + 2;    // a shallow line's pixels in a row, and more
    int xa = (x0 < x1 ? x0 : x1) - span, xb = (x0 > x1 ? x0 : x1) + span + 1, ya = y0 - 1, yb = y1 + 2;
    if (xa < 0) xa = 0;
    if (xb > 320) xb = 320;
    if (ya < 0) ya = 0;
    if (yb > 240) yb = 240;
    if (xa >= xb || ya >= yb) return;
    for (int i = 0; i < ned; i++) ed_watchers[i](fb == 0x58000, xa, ya, xb, yb);
}

bool edges_watch(edge_watch_fn fn)
{
    if (!game.edges[0] || ned == MAX_WATCH) return false;
    ed_watchers[ned++] = fn;
    return ned > 1 || (hook_add(game.edges[0], on_edge, NULL) && (!game.edges[1] || hook_add(game.edges[1], on_edge, NULL)));
}

/* A small picture (profile portrait), drawn at the routine's entry with a0 =
   which one in portrait_tab, a2 and a3 = where (its top left), and a1 = 0
   to put it half over what is there (the portraits not picked), else
   whole. The routine draws only the part on the picture. */
static portrait_watch_fn pt_watchers[MAX_WATCH];
static int npt;

static void on_portrait(uint32_t pc, bool link, const cpu_t *c, void *user)
{
    (void)pc; (void)link; (void)user;
    uint32_t op, fb, at;
    int n = (int)c->r[4], x = (int)c->r[6], y = (int)c->r[7];
    int16_t wh[2];
    if (!hook_peek(game.portrait + 16, &op, 4) || op != game.portrait_op || n < 0 || n > 255 ||
        !hook_peek(game.portrait_tab + 4u * (uint32_t)n, &at, 4) || !hook_peek(at, wh, 4) ||
        !hook_peek(game.portrait_fb, &fb, 4)) return;
    int w = wh[0], h = wh[1];
    fb &= 0x1fffffff;
    if (w <= 0 || h <= 0 || w > 64 || h > 64 || (fb != 0x30000 && fb != 0x58000)) return;
    if (x + w <= 0 || x >= 320 || y + h <= 0 || y >= 240) return;
    static uint16_t px[64 * 64];
    if (!hook_peek(at + 8, px, (size_t)w * h * 2)) return;
    portrait_draw_t d = { fb == 0x58000, sprite_hash(px, (size_t)w * h * 2), px, x, y, w, h, c->r[5] == 0 };
    for (int k = 0; k < npt; k++) pt_watchers[k](&d);
}

/* A cloud (profile clouds): the routine has worked out where; it adds the
   version of its picture shifted right by mid % 4 at left & ~3 (left: the
   middle less half the width), whole rows of 8 bytes, unless it would go
   below row 239. Passed on as its unshifted picture where that puts it.
   A stage that jumps into the adding loop (clouds_at) has the table and the
   framebuffer in registers, and the place in whole pixels. */
static cloud_watch_fn cl_watchers[MAX_WATCH];
static int ncl;

static void on_cloud(uint32_t pc, bool link, const cpu_t *c, void *user)
{
    (void)link; (void)user;
    uint32_t op, tab, pic, fb, obj = (uint32_t)c->r[5];
    int32_t wh[2];
    int16_t hdr[4];
    int mid, y;
    if (pc == game.clouds_at) {
        if (!hook_peek(game.clouds_at, &op, 4) || op != game.clouds_at_op) return;
        tab = (uint32_t)c->r[3]; fb = (uint32_t)c->r[2];
        mid = (int32_t)c->r[23]; y = (int32_t)c->r[24];
    } else {
        if (!hook_peek(game.clouds + 16, &op, 4) || op != game.clouds_op ||
            !hook_peek(game.clouds_tab, &tab, 4) || !hook_peek(game.clouds_fb, &fb, 4)) return;
        mid = (int32_t)c->r[23] >> 8; y = (int32_t)c->r[24] >> 8;
    }
    if (!hook_peek(obj + 0x30, wh, 8) || !hook_peek(tab, &pic, 4) || !hook_peek(pic, hdr, 8)) return;
    int w = wh[0], h = wh[1], left = mid - (w >> 1);
    int x = (left & ~3) + (mid & 3);
    uint32_t spic;
    fb &= 0x1fffffff;
    if (w <= 0 || h <= 0 || w > 640 || h > 240 || hdr[0] != w || hdr[1] != h || (fb != 0x30000 && fb != 0x58000)) return;
    if (y + h <= 0 || y > 239 - h || left >= 320 || left + w <= 0) return;
    static uint16_t px[640 * 240], shifted[640 * 240];
    if (!hook_peek(pic + 8, px, (size_t)w * h * 2) || !hook_peek(tab + 4 * (uint32_t)(mid & 3), &spic, 4) ||
        !hook_peek(spic + 8, shifted, (size_t)w * h * 2)) return;
    cloud_draw_t d = { fb == 0x58000, { sprite_hash(px, (size_t)w * h * 2), px, w, h, false }, x, y, shifted };
    for (int k = 0; k < ncl; k++) cl_watchers[k](&d);
}

bool clouds_watch(cloud_watch_fn fn)
{
    if (!game.clouds || ncl == MAX_WATCH) return false;
    cl_watchers[ncl++] = fn;
    return ncl > 1 || (hook_add(game.clouds, on_cloud, NULL) && (!game.clouds_at || hook_add(game.clouds_at, on_cloud, NULL)));
}

bool portraits_watch(portrait_watch_fn fn)
{
    if (!game.portrait || npt == MAX_WATCH) return false;
    pt_watchers[npt++] = fn;
    return npt > 1 || hook_add(game.portrait, on_portrait, NULL);
}

/* A picture copied smaller (profile shrink): a1 x a2 pixels of the
   piccopy_src picture from a0 on, each nearest one of every 65536 / t3
   (16.16) across and down, to t2 on: as many pixels across as a1 x t3 /
   65536 and as many rows as a2 x t3 / 65536, rounded down. Passed on as a
   frame of a video made of that picture. */
static void on_shrink(uint32_t pc, bool link, const cpu_t *c, void *user)
{
    (void)pc; (void)link; (void)user;
    uint32_t op, src = (uint32_t)c->r[4], to = (uint32_t)c->r[10] & 0x1fffffff;
    int64_t t3 = (int32_t)c->r[11];
    int sw = (int)c->r[5], sh = (int)c->r[6];
    if (!hook_peek(game.shrink + 16, &op, 4) || op != game.shrink_op || t3 <= 0) return;
    int64_t step = ((int64_t)1 << 32) / t3;
    uint32_t off = src - game.piccopy_src;
    if (step <= 0 || off >= 320 * 240 * 2 || (off & 1)) return;
    int sx0 = (int)(off / 2 % 320), sy0 = (int)(off / 640);
    int w = (int)(((int64_t)sw << 16) / step), h = (int)(((int64_t)sh << 16) / step);
    uint32_t fb = to >= 0x58000 ? 0x58000 : 0x30000, at = to - fb;
    if (w <= 0 || h <= 0 || (at & 1) || at >= 320 * 240 * 2) return;
    int dx0 = (int)(at / 2 % 320), dy0 = (int)(at / 640);
    if (dx0 + w > 320 || dy0 + h > 240 || sx0 + sw > 320 || sy0 + sh > 240) return;
    static uint16_t px[320 * 240], pic[320 * 240];
    static uint8_t pic_of[320 * 240];
    static int16_t map[320 * 240 * 2];
    if (!hook_peek(0x80000000u | fb, px, sizeof px) || !hook_peek(game.piccopy_src, pic, sizeof pic)) return;
    memset(pic_of, 0, sizeof pic_of);
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            int u = sx0 + (int)((x * step) >> 16), v = sy0 + (int)((y * step) >> 16), p = (dy0 + y) * 320 + dx0 + x;
            px[p] = pic[v * 320 + u];
            pic_of[p] = 1;
            map[2 * p] = (int16_t)(2 * u);
            map[2 * p + 1] = (int16_t)v;
        }
    bgframe_draw_t d = { px, fb == 0x58000, 1, { { 0 } }, pic_of, map, false, false, 0, 0, 0, 0, { { 0 } } };
    d.pic[0] = (bg_picture_t){ sprite_hash(pic, sizeof pic), pic, 320, 240, false };
    for (int k = 0; k < nvf; k++) vf_watchers[k](&d);
}

/* The framebuffer, if it holds the picture at piccheck_src (all but a few
   pixels; not a blank one): passed on as a movie's frame. */
static void on_piccheck(uint32_t pc, bool link, const cpu_t *c, void *user)
{
    (void)pc; (void)link; (void)c; (void)user;
    uint32_t op, fb;
    if (!hook_peek(game.piccheck + 16, &op, 4) || op != game.piccheck_op || !hook_peek(game.addpic_fb, &fb, 4)) return;
    fb &= 0x1fffffff;
    if (fb != 0x30000 && fb != 0x58000) return;
    static uint16_t px[320 * 240], cur[320 * 240];
    static uint8_t pic_of[320 * 240];
    static int16_t src[320 * 240 * 2];
    if (!hook_peek(game.piccheck_src, px, sizeof px) || !hook_peek(0x80000000u | fb, cur, sizeof cur)) return;
    int same = 0, lit = 0;
    for (int p = 0; p < 320 * 240; p++) { same += px[p] == cur[p]; lit += (px[p] & 0x7fff) != 0; }
    if (same < 320 * 240 * 99 / 100 || lit < 320 * 240 / 2) return;
    uint64_t h = sprite_hash(px, sizeof px);
    for (int p = 0; p < 320 * 240; p++) {
        pic_of[p] = 1;
        src[2 * p] = (int16_t)(2 * (p % 320));
        src[2 * p + 1] = (int16_t)(p / 320);
    }
    bgframe_draw_t d = { px, fb == 0x58000, 1, { { 0 } }, pic_of, src, true, false, 0, 0, 0, 0, { { 0 } } };
    d.pic[0] = (bg_picture_t){ h, px, 320, 240, false };
    for (int k = 0; k < nvf; k++) vf_watchers[k](&d);
}

/* A stage drawn in layers (profile layers): KI1's canyon and the like. Its
   description is at *layers_vars[0] (fp), int16s: at 4 the stride of the
   walls' picture; at 6, 8, 10 the walls' first row in it, row on the screen
   and rows; at 12, 14, 16 the same for the rim above them (rows < 0: drawn
   upwards), where each column is left alone down to its first pixel that
   isn't 0, which is blended with what's there, and copied from there on; at
   18, 20 the sky's row and rows, and at 30 whether the sky is stretched 8
   rows up and 10 down. The sky (an animated picture the game decodes into
   the framebuffer) is drawn first, returning to layers_sky; then the rim;
   then the walls, entered at layers with a0 = where the picture is scrolled
   to, v0 = the framebuffer, v1 = where the screen starts in it (when it
   shakes), returning to layers_ret. The picture: *layers_vars[1], int16
   width and rows, 4 bytes, then its pixels. The frame is passed on as a
   video frame of two pictures, the sky as drawn and the walls, where the
   framebuffer shows them. */
static uint16_t ly_sky[320 * 240], *ly_pic;
static uint64_t ly_sky_hash, ly_pic_hash;
static uint32_t ly_pic_at, ly_a0;
static int ly_sky_y0, ly_sky_rows, ly_sky_buffer = -1, ly_w, ly_rows;

static bool ly_desc(const cpu_t *c, int16_t *v, int *buffer, int *shake)
{
    uint32_t op, fp, fb = (uint32_t)c->r[2] & 0x1fffffff;
    if (!hook_peek(game.layers + 16, &op, 4) || op != game.layers_op) return false;
    if (!hook_peek(game.layers_vars[0], &fp, 4) || !hook_peek(fp, v, 16 * 2)) return false;
    if (fb != 0x30000 && fb != 0x58000) return false;
    int32_t d = (int32_t)(((uint32_t)c->r[3] & 0x1fffffff) - fb);
    if (d % 640) return false;
    *buffer = fb == 0x58000; *shake = d / 640;
    return true;
}

static void on_layers(uint32_t pc, bool link, const cpu_t *c, void *user)
{
    (void)link; (void)user;
    int16_t v[16];
    int buffer, shake;
    if (!ly_desc(c, v, &buffer, &shake)) return;
    if (pc == game.layers_sky) {                // the sky as drawn
        static uint16_t px[320 * 240];
        ly_sky_buffer = -1;
        int y0 = v[9] - (v[15] ? 8 : 0), rows = v[10] + (v[15] ? 18 : 0);
        if (rows <= 0 || y0 + shake < 0 || y0 + shake + rows > 240) return;
        if (!hook_peek(0x80000000u | (buffer ? 0x58000 : 0x30000), px, sizeof px)) return;
        memcpy(ly_sky, px + (y0 + shake) * 320, (size_t)rows * 640);
        ly_sky_y0 = y0; ly_sky_rows = rows; ly_sky_buffer = buffer;
        ly_sky_hash = sprite_hash(ly_sky, (size_t)rows * 640);
        return;
    }
    if (pc == game.layers) { ly_a0 = (uint32_t)c->r[4]; return; }
    // returned: the walls are there
    uint32_t at = peek32(game.layers_vars[1]);
    int16_t hd[2];
    if (!hook_peek(at, hd, 4) || hd[0] < 320 || hd[0] > 1024 || hd[1] <= 0 || hd[1] > 512 || v[2] != hd[0] * 2) return;
    int w = hd[0], rows = hd[1];
    int32_t off = (int32_t)(ly_a0 - (at + 8));
    if (off < 0 || off & 1 || off / 2 > w - 320) return;
    int scroll = off / 2;
    static uint16_t *now;
    size_t n = (size_t)w * rows;
    if (!ly_pic || at != ly_pic_at || w != ly_w || rows != ly_rows) {
        free(ly_pic); free(now);
        ly_pic = calloc(n, 2); now = malloc(n * 2);
        ly_pic_at = at; ly_w = w; ly_rows = rows; ly_pic_hash = 0;
        if (!ly_pic || !now) { free(ly_pic); free(now); ly_pic = now = NULL; return; }
    }
    if (!hook_peek(at + 8, now, n * 2)) return;
    if (!ly_pic_hash || memcmp(now, ly_pic, n * 2)) {
        memcpy(ly_pic, now, n * 2);
        ly_pic_hash = sprite_hash(ly_pic, n * 2);
    }
    static uint16_t px[320 * 240];
    static uint8_t pic_of[320 * 240];
    static int16_t src[320 * 240 * 2];
    if (!hook_peek(0x80000000u | (buffer ? 0x58000 : 0x30000), px, sizeof px)) return;
    memset(pic_of, 0, sizeof pic_of);
    bool sky = ly_sky_buffer == buffer;
    #define LY_PUT(p, k, sx, sy, val) do { if (px[p] == (val)) { pic_of[p] = (k); src[2 * (p)] = (int16_t)(2 * (sx)); src[2 * (p) + 1] = (int16_t)(sy); } } while (0)
    for (int y = 0; sky && y < ly_sky_rows; y++)
        for (int x = 0, Y = ly_sky_y0 + shake + y; x < 320; x++)
            LY_PUT(Y * 320 + x, 1, x, y, ly_sky[y * 320 + x]);
    // the rim, a column at a time as it's drawn
    int rn = v[8] < 0 ? -v[8] : v[8], dir = v[8] < 0 ? -1 : 1;
    for (int x = 0; x < 320; x++) {
        bool solid = false;
        for (int i = 0; i < rn; i++) {
            int Y = v[7] + dir * i + shake, sy = v[6] + dir * i;
            if (Y < 0 || Y >= 240 || sy < 0 || sy >= rows) continue;
            int p = Y * 320 + x;
            uint16_t c = ly_pic[sy * w + scroll + x];
            if (solid) LY_PUT(p, 2, scroll + x, sy, c);
            else if (c) {                       // blended: the sky's, so the HD art draws the skyline
                solid = true; pic_of[p] = 0;
                if (sky && Y - ly_sky_y0 - shake < ly_sky_rows) {
                    pic_of[p] = 1; src[2 * p] = (int16_t)(2 * x); src[2 * p + 1] = (int16_t)(Y - ly_sky_y0 - shake);
                }
            }
        }
    }
    for (int i = 0; i < v[5]; i++) {
        int Y = v[4] + i + shake, sy = v[3] + i;
        if (Y < 0 || Y >= 240 || sy < 0 || sy >= rows) continue;
        for (int x = 0; x < 320; x++) LY_PUT(Y * 320 + x, 2, scroll + x, sy, ly_pic[sy * w + scroll + x]);
    }
    #undef LY_PUT
    bgframe_draw_t d = { px, buffer, 2, { { 0 } }, pic_of, src, false, false, 0, 0, 0, 0, { { 0 } } };
    d.pic[0] = (bg_picture_t){ ly_sky_hash, ly_sky, 320, sky ? ly_sky_rows : 1, false };
    d.pic[1] = (bg_picture_t){ ly_pic_hash, ly_pic, w, rows, false };
    if (!sky) { d.pic[0] = d.pic[1]; d.npics = 1; for (int p = 0; p < 320 * 240; p++) if (pic_of[p]) pic_of[p] = 1; }
    else if (dir > 0) {                 // the rim's rows, where the sky is too
        int top = ly_sky_y0 + shake, y0 = v[7] + shake, y1 = y0 + rn;
        if (y0 < top) y0 = top;
        if (y0 < 0) y0 = 0;
        if (y1 > top + ly_sky_rows) y1 = top + ly_sky_rows;
        if (y1 > 240) y1 = 240;
        d.rim_y0 = y0; d.rim_y1 = y1;
        d.rim_at[0][1] = -top;
        d.rim_at[1][0] = scroll; d.rim_at[1][1] = v[6] - v[7] - shake;
    }
    for (int k = 0; k < nvf; k++) vf_watchers[k](&d);
    ly_sky_buffer = -1;
}

bool bgframes_watch(bgframe_watch_fn fn)
{
    if ((!game.bgvideo && !game.movie[0]) || nvf == MAX_WATCH) return false;
    vf_watchers[nvf++] = fn;
    if (!vf_hooked) {
        vf_hooked = true;
        if (game.bgvideo) vf_hooked = hook_add(game.bgvideo, on_bgvideo, NULL) && hook_add(game.bgvideo_ret, on_bgvideo, NULL);
        if (game.movie[0]) vf_hooked = vf_hooked && hook_add(game.movie[0], on_movie, NULL) &&
                                   hook_add(game.movie[1], on_movie, NULL) && hook_add(game.movie_done, on_movie, NULL);
        if (game.addpic) vf_hooked = vf_hooked && hook_add(game.addpic, on_addpic, NULL);
        if (game.piccopy) vf_hooked = vf_hooked && hook_add(game.piccopy, on_piccopy, NULL);
        if (game.rlepic) vf_hooked = vf_hooked && hook_add(game.rlepic, on_rlepic, NULL);
        if (game.picbank) vf_hooked = vf_hooked && hook_add(game.picbank, on_picbank, NULL);
        if (game.screencopy) vf_hooked = vf_hooked && hook_add(game.screencopy, on_screencopy, NULL);
        if (game.framepic) vf_hooked = vf_hooked && hook_add(game.framepic, on_framepic, NULL);
        if (game.halfpic) vf_hooked = vf_hooked && hook_add(game.halfpic, on_halfpic, NULL);
        if (game.shrink) vf_hooked = vf_hooked && hook_add(game.shrink, on_shrink, NULL);
        if (game.piccheck) vf_hooked = vf_hooked && hook_add(game.piccheck, on_piccheck, NULL);
        if (game.layers) vf_hooked = vf_hooked && hook_add(game.layers, on_layers, NULL) &&
                                   hook_add(game.layers_sky, on_layers, NULL) && hook_add(game.layers_ret, on_layers, NULL);
    }
    return vf_hooked;
}

/* The floor (profile floor): polygons of the ground, filled one at a time
   with a texture tiled over them in perspective (floor) or with a colour
   (floor_flat), both returning to floor_ret, with k1 = the polygon. The
   routines fill the rows of the spans at floor_vars[0] (int16: the first
   row, the last, then where each row starts) and + 0x400 (where they end),
   which the polygon's edges were drawn into. The colour is k1's int16 at
   2. The texture's routine is called with v0 = the texture: int16 L, then
   an int16 offset from v0 to each of its L levels of detail, level m being
   2^(L-1-m) pixels square; v1 = 20 bytes for each row from row
   floor_vars[2] down: u and v at x = 0 (shifted right 2) and their steps
   across, in 16.16 texels of level 0, and the level to draw it from; t5 =
   1: a quarter turn, 2: a half turn. k1's int16 at 8 and 10 are added to
   the camera's x and y (words at floor_vars[1] + 4 and + 0). */
static floor_watch_fn fl_watchers[MAX_WATCH];
static int nfl;
static bool fl_hooked, fl_checked, fl_off;
static int fl_buffer = -1, fl_kind;     // 1 textured, 2 flat
static uint32_t fl_reg[32];
static uint8_t *fl_tex;                 // the texture as in memory, from v0
static size_t fl_texlen;
static uint32_t fl_texva;
static uint64_t fl_texkey;
static uint16_t *fl_level0;
static bg_picture_t fl_pic;
static uint8_t fl_drawn[320 * 240];
static int32_t fl_rows[240][4];
static int fl_y0, fl_y1;                // the rows drawn (fl_drawn is clear elsewhere)

static uint64_t sample_key(uint32_t va, size_t n)
{
    uint8_t b[512];
    if (n > sizeof b) n = sizeof b;
    return hook_peek(va, b, n) ? sprite_hash(b, n) ^ va : 0;
}

static bool floor_texture(uint32_t va)
{
    uint8_t h[2 + 2 * 12];
    if (!hook_peek(va, h, 2)) return false;
    int levels = rd16(h);
    if (levels < 1 || levels > 12 || !hook_peek(va, h, 2 + 2 * (size_t)levels)) return false;
    size_t end = 0;
    for (int m = 0; m < levels; m++) {
        size_t sz = (size_t)1 << (levels - 1 - m), e = (uint16_t)rd16(h + 2 + 2 * m) + sz * sz * 2;
        if (e > end) end = e;
    }
    uint64_t key = sample_key(va, end) ^ sample_key(va + (uint32_t)end / 2, end / 2) * 3 ^ end;
    if (va == fl_texva && key == fl_texkey) return true;
    fl_texkey = 0;
    uint8_t *t = realloc(fl_tex, end);
    if (!t) return false;
    fl_tex = t;
    if (!hook_peek(va, t, end)) return false;
    int n = 1 << (levels - 1);
    uint16_t *px = realloc(fl_level0, (size_t)n * n * 2);
    if (!px) return false;
    fl_level0 = px;
    memcpy(px, t + (uint16_t)rd16(t + 2), (size_t)n * n * 2);
    fl_pic = (bg_picture_t){ sprite_hash(px, (size_t)n * n * 2), px, n, n, true };
    fl_texlen = end;
    fl_texva = va;
    fl_texkey = key;
    return true;
}

static int64_t floor_div(int64_t a, int64_t b) { return a >= 0 ? a / b : -((-a + b - 1) / b); }
static int32_t clamp32(int64_t v) { return v < -0x7fffffff ? -0x7fffffff : v > 0x7fffffff ? 0x7fffffff : (int32_t)v; }

// Where each row of the polygon is in the texture, and which pixels came
// out as the game's own sums say; the number that did, -1 if it can't tell.
static int floor_map(const uint16_t *out, const uint8_t *a, const uint8_t *b, int y0, int y1)
{
    uint32_t cam = game.floor_vars[1], obj = fl_reg[27];
    int first = (int)game.floor_vars[2];
    if (!floor_texture(fl_reg[2]) || y0 < first) return -1;
    int levels = rd16(fl_tex), flags = (int16_t)fl_reg[13];
    uint8_t o[4];
    if (!hook_peek(obj + 8, o, 4)) return -1;
    int64_t cx = (int32_t)(peek32(cam + 4) + (uint32_t)rd16(o)), cy = (int32_t)(peek32(cam) + (uint32_t)rd16(o + 2));
    static uint8_t tab[20 * 240];
    if (!hook_peek(fl_reg[3] + 20 * (uint32_t)(y0 - first), tab, 20 * (size_t)(y1 - y0 + 1))) return -1;
    int64_t origin_u = 0, origin_v = 0, tile = (int64_t)fl_pic.width << 16;
    int good = 0;
    for (int y = y1; y >= y0; y--) {    // from the bottom, where it's nearest
        const uint8_t *e = tab + 20 * (y - y0);
        int64_t u = ((int64_t)(int32_t)le32(e) << 2) - (cx << 16), v = ((int64_t)(int32_t)le32(e + 4) << 2) + (cy << 16);
        int64_t du = (int32_t)le32(e + 8), dv = (int32_t)le32(e + 12), t;
        if (flags & 1) { t = u; u = -v; v = t; t = du; du = -dv; dv = t; }
        if (flags & 2) { u = -u; v = -v; du = -du; dv = -dv; }
        if (y == y1) {                  // counted from a whole texture near the bottom row's middle
            origin_u = floor_div(u + 160 * du, tile) * tile;
            origin_v = floor_div(v + 160 * dv, tile) * tile;
        }
        int64_t ru = u - origin_u, rv = v - origin_v;
        if (ru != clamp32(ru) || rv != clamp32(rv)) continue;
        fl_rows[y][0] = (int32_t)ru; fl_rows[y][1] = clamp32(du);
        fl_rows[y][2] = (int32_t)rv; fl_rows[y][3] = clamp32(dv);
        uint32_t m = le32(e + 16);
        if (m >= (uint32_t)levels) m = (uint32_t)levels - 1;
        int sz = 1 << (levels - 1 - (int)m);
        const uint8_t *lv = fl_tex + (uint16_t)rd16(fl_tex + 2 + 2 * m);
        if (lv + 2 * (size_t)sz * sz > fl_tex + fl_texlen) return -1;
        int xl = rd16(a + 4 + 2 * y), xr = rd16(b + 4 + 2 * y);
        for (int x = xl < 0 ? 0 : xl; x <= xr && x < 320; x++) {
            int c = (int)((u + x * du) >> (m + 16)) & (sz - 1), r = (int)((v + x * dv) >> (m + 16)) & (sz - 1);
            const uint8_t *q = lv + 2 * (r * sz + c);
            if (out[y * 320 + x] == (uint16_t)(q[0] | q[1] << 8)) { fl_drawn[y * 320 + x] = 1; good++; }
        }
    }
    return good;
}

static int flat_map(const uint16_t *out, const uint8_t *a, const uint8_t *b, int y0, int y1, uint16_t colour)
{
    int good = 0;
    for (int y = y0; y <= y1; y++) {
        int xl = rd16(a + 4 + 2 * y), xr = rd16(b + 4 + 2 * y);
        for (int x = xl < 0 ? 0 : xl; x <= xr && x < 320; x++)
            if (out[y * 320 + x] == colour) { fl_drawn[y * 320 + x] = 1; good++; }
    }
    return good;
}

static void on_floor(uint32_t pc, bool link, const cpu_t *c, void *user)
{
    (void)link; (void)user;
    if (fl_off) return;
    if (!fl_checked) {
        uint32_t op;
        if (!hook_peek(game.floor + 16, &op, 4)) return;
        if (op != game.floor_op) { fl_off = true; return; }
        fl_checked = true;
    }
    if (pc == game.floor || pc == game.floor_flat) {
        fl_buffer = draw_buffer();
        fl_kind = pc == game.floor ? 1 : 2;
        for (int i = 0; i < 32; i++) fl_reg[i] = (uint32_t)c->r[i];
        return;
    }
    if (fl_buffer < 0) return;      // returned: the polygon is there
    static uint16_t px[320 * 240];
    floor_draw_t d;
    memset(&d, 0, sizeof d);
    d.pixels = px;
    d.buffer = fl_buffer;
    d.drawn = fl_drawn;
    fl_buffer = -1;
    memset(fl_drawn + fl_y0 * 320, 0, (size_t)(fl_y1 - fl_y0) * 320);
    fl_y0 = fl_y1 = 0;
    uint32_t spans = game.floor_vars[0], obj = fl_reg[27];
    static uint8_t a[4 + 2 * 240], b[4 + 2 * 240];
    if (!hook_peek(spans, a, sizeof a) || !hook_peek(spans + 0x400, b, sizeof b)) return;
    int y0 = rd16(a), y1 = rd16(a + 2);
    if (y0 != rd16(b) || y1 != rd16(b + 2) || y0 >= y1 || y0 < 0 || y0 >= 240) return;
    if (y1 > 239) y1 = 239;
    // only its rows of the picture: there are dozens of pieces a frame
    uint32_t fb = (d.buffer ? 0x80058000u : 0x80030000u) + 640 * (uint32_t)y0;
    if (!hook_peek(fb, px + 320 * y0, 640 * (size_t)(y1 - y0 + 1))) return;
    fl_y0 = y0; fl_y1 = y1 + 1;
    int good;
    if (fl_kind == 1) {
        for (int y = 0; y < 240; y++) fl_rows[y][0] = INT32_MIN;
        good = floor_map(px, a, b, y0, y1);
        d.textured = true;
        d.tex = fl_pic;
        d.rows = &fl_rows[0][0];
    } else {
        uint8_t col[2];
        if (!hook_peek(obj + 2, col, 2)) return;
        d.colour = (uint16_t)((col[0] | col[1] << 8) & 0x7fff);
        good = flat_map(px, a, b, y0, y1, d.colour);
    }
    if (good <= 0) return;
    d.y0 = fl_y0; d.y1 = fl_y1;
    d.x0 = 320; d.x1 = 0;
    static int16_t left[240], right[240];
    for (int y = y0; y <= y1; y++) {
        int xl = rd16(a + 4 + 2 * y), xr = rd16(b + 4 + 2 * y);
        left[y] = (int16_t)xl; right[y] = (int16_t)xr;
        if (xl > xr) continue;
        if (xl < d.x0) d.x0 = xl < 0 ? 0 : xl;
        if (xr + 1 > d.x1) d.x1 = xr + 1 > 320 ? 320 : xr + 1;
    }
    d.left = left; d.right = right;
    for (int i = 0; i < nfl; i++) fl_watchers[i](&d);
}

/* Or the floor's shaded triangles (profile shade), filled half a triangle
   at a time: rows a1 to a3, each from pixel a0 >> 16 to a2 >> 16 (16.16,
   stepping t0 and t1 a row), every pixel the colour table gp's entry
   s4 >> 20, s4 being s3 at the first pixel (stepping s1 a row) and stepping
   s2 a pixel across; v1 = where row a1 is in the framebuffer. shade_rev is
   the same drawn leftwards, from a0 on the right to a2. They are worked out
   in full on the way in. */
static bool sh_checked, sh_off;

static void on_shade(uint32_t pc, bool link, const cpu_t *c, void *user)
{
    (void)link; (void)user;
    if (sh_off) return;
    if (!sh_checked) {
        uint32_t op[2];
        if (!hook_peek(game.shade + 0x98, &op[0], 4) || !hook_peek(game.shade_rev + 0x98, &op[1], 4)) return;
        if (op[0] != game.shade_op || op[1] != game.shade_op) { sh_off = true; return; }
        sh_checked = true;
    }
    memset(fl_drawn + fl_y0 * 320, 0, (size_t)(fl_y1 - fl_y0) * 320);
    fl_y0 = fl_y1 = 0;
    bool rev = pc == game.shade_rev;
    int32_t a0 = (int32_t)c->r[4], a1 = (int32_t)c->r[5], a3 = (int32_t)c->r[7];
    int32_t t0 = (int32_t)c->r[8], t1 = (int32_t)c->r[9];
    int32_t s1 = (int32_t)c->r[17], s2 = (int32_t)c->r[18], s3 = (int32_t)c->r[19];
    uint32_t gp = (uint32_t)c->r[28], base = (uint32_t)c->r[3] - 640u * (uint32_t)a1;
    int last = a3 > 239 ? 239 : a3;
    if (a1 > last || last < 0 || a1 < -4096) return;
    if ((base & 0xfffff) != 0x30000 && (base & 0xfffff) != 0x58000) return;
    // each row: its pixels, and the shade at the first one it draws
    static int16_t left[240], right[240];
    static uint32_t first[240];
    int lo = INT32_MAX, hi = INT32_MIN, y0 = 240, y1 = -1;
    uint32_t e0 = (uint32_t)a0, e2 = (uint32_t)c->r[6], s = (uint32_t)s3;
    for (int y = a1; y <= last; y++, e0 += (uint32_t)t0, e2 += (uint32_t)t1, s += (uint32_t)s1) {
        if (y < 0) continue;
        int l = (int32_t)e0 >> 16, r = (int32_t)e2 >> 16;
        if (rev) { int t = l; l = r; r = t; }
        left[y] = 1; right[y] = 0;
        if (l >= 320 || r < 0) continue;
        uint32_t s4 = s;
        if (!rev && l < 0) { s4 += (uint32_t)-l * (uint32_t)s2; l = 0; }
        if (rev && r > 319) { s4 += (uint32_t)(r - 319) * (uint32_t)s2; r = 319; }
        if (l < 0) l = 0;
        if (r > 319) r = 319;
        if (l > r) continue;                // (the game never has l > r + 1)
        left[y] = (int16_t)l; right[y] = (int16_t)r; first[y] = s4;
        int ia = (int32_t)s4 >> 20, ib = (int32_t)(s4 + (uint32_t)(r - l) * (uint32_t)s2) >> 20;
        if (ia > ib) { int t = ia; ia = ib; ib = t; }
        if (ia < lo) lo = ia;
        if (ib > hi) hi = ib;
        if (y < y0) y0 = y;
        y1 = y;
    }
    // its colours, and up to 24 either side where they can be read, so
    // that the HD renderer sees whole steps of the ramp at its ends
    static uint8_t tab[2 * 256];
    static uint16_t ramp[256];
    if (y1 < 0 || hi - lo >= 256) return;
    int more = (255 - (hi - lo)) / 2, from = lo - (more > 24 ? 24 : more), n = hi - lo + 1 + 2 * (lo - from);
    if (!hook_peek(gp + 2u * (uint32_t)from, tab, 2 * (size_t)n)) {
        from = lo; n = hi - lo + 1;
        if (!hook_peek(gp + 2u * (uint32_t)lo, tab, 2 * (size_t)n)) return;
    }
    for (int k = 0; k < n; k++) ramp[k] = (uint16_t)(tab[2 * k] | tab[2 * k + 1] << 8);
    static uint16_t px[320 * 240];
    floor_draw_t d;
    memset(&d, 0, sizeof d);
    d.x0 = 320; d.x1 = 0;
    fl_y0 = y0; fl_y1 = y1 + 1;
    for (int y = y0; y <= y1; y++) {
        int l = left[y], r = right[y];
        for (int x = l; x <= r; x++) {
            uint32_t s4 = first[y] + (uint32_t)(rev ? r - x : x - l) * (uint32_t)s2;
            int k = ((int32_t)s4 >> 20) - lo;
            if (k < 0 || k > hi - lo) return;   // past the 32 bits
            px[y * 320 + x] = ramp[k + lo - from];
            fl_drawn[y * 320 + x] = 1;
        }
        if (l <= r && l < d.x0) d.x0 = l;
        if (l <= r && r + 1 > d.x1) d.x1 = r + 1;
    }
    d.pixels = px;
    d.buffer = (base & 0xfffff) == 0x58000;
    d.drawn = fl_drawn;
    d.y0 = y0; d.y1 = y1 + 1;
    d.left = left; d.right = right;
    d.shaded = true;
    d.ramp = ramp; d.ramp_n = n;
    // pixel x of row y is drawn from shade (first + (x - l) s2) / 2^20, l
    // the first pixel of the row, a0 >> 16 (or leftwards from it): as a
    // plane, with pixel x + 0.5 of row y + 0.5 being on average a0 across
    double dir = rev ? -1 : 1, k = 1.0 / (1 << 20), y = 0.5 + a1;
    d.plane[1] = dir * s2 * k;
    d.plane[2] = (s1 - dir * (double)t0 * s2 / 65536.0) * k;
    d.plane[0] = (s3 - y * s1 - dir * (a0 - y * t0) * (double)s2 / 65536.0) * k - from;
    for (int i = 0; i < nfl; i++) fl_watchers[i](&d);
}

/* Or textured triangles (profile tex), filled half a triangle at a time
   as the shaded ones are (rows a1 to a3, edges a0 and a2, stepping t0 and
   t1; v1 the framebuffer), each pixel from a 64x64 texture at gp, rows
   1 << fp bytes apart: texel (s6 >> 20, s7 >> 20) & 63, s6 and s7 being s4
   and s5 at the row's first pixel, less (or, leftwards, plus) a0's
   fraction of a pixel's step, stepping s2 and s3 a pixel and s0 and s1 a
   row. Worked out in full on the way in. */
static bool tx_checked, tx_off;
static uint16_t tx_px[64 * 64];
static uint32_t tx_va, tx_fp;
static uint64_t tx_key;
static bg_picture_t tx_pic;
static int32_t tx_rows[240][4];

static void on_tex(uint32_t pc, bool link, const cpu_t *c, void *user)
{
    (void)link; (void)user;
    if (tx_off) return;
    if (!tx_checked) {
        uint32_t op[2];
        if (!hook_peek(game.tex + 16, &op[0], 4) || !hook_peek(game.tex_rev + 16, &op[1], 4)) return;
        if (op[0] != game.tex_op || op[1] != game.tex_op) { tx_off = true; return; }
        tx_checked = true;
    }
    memset(fl_drawn + fl_y0 * 320, 0, (size_t)(fl_y1 - fl_y0) * 320);
    fl_y0 = fl_y1 = 0;
    bool rev = pc == game.tex_rev;
    int32_t a1 = (int32_t)c->r[5], a3 = (int32_t)c->r[7];
    uint32_t fp = (uint32_t)c->r[30], gp = (uint32_t)c->r[28], base = (uint32_t)c->r[3] - 640u * (uint32_t)a1;
    if (fp < 7 || fp > 12 || ((base & 0xfffff) != 0x30000 && (base & 0xfffff) != 0x58000)) return;
    int last = a3 > 239 ? 239 : a3;
    if (a1 > last || last < 0 || a1 < -4096) return;
    // the texture
    uint8_t smp[64];
    if (!hook_peek(gp, smp, 32) || !hook_peek(gp + (63u << fp), smp + 32, 32)) return;
    uint64_t key = sprite_hash(smp, sizeof smp);
    if (gp != tx_va || fp != tx_fp || key != tx_key) {
        tx_key = 0;
        for (int r = 0; r < 64; r++)
            if (!hook_peek(gp + ((uint32_t)r << fp), tx_px + r * 64, 128)) return;
        tx_va = gp; tx_fp = fp; tx_key = key;
        tx_pic = (bg_picture_t){ sprite_hash(tx_px, sizeof tx_px), tx_px, 64, 64, true };
    }
    static int16_t left[240], right[240];
    static uint16_t px[320 * 240];
    floor_draw_t d;
    memset(&d, 0, sizeof d);
    d.x0 = 320; d.x1 = 0;
    for (int y = 0; y < 240; y++) tx_rows[y][0] = INT32_MIN;
    uint32_t e0 = (uint32_t)c->r[4], e2 = (uint32_t)c->r[6], u = (uint32_t)c->r[20], v = (uint32_t)c->r[21];
    uint32_t s0 = (uint32_t)c->r[16], s1 = (uint32_t)c->r[17], s2 = (uint32_t)c->r[18], s3 = (uint32_t)c->r[19];
    int y0 = 240, y1 = -1;
    int64_t tile = (int64_t)64 << 16, ou = 0, ov = 0;
    bool origin = false;
    for (int y = a1; y <= last; y++, e0 += (uint32_t)c->r[8], e2 += (uint32_t)c->r[9], u += s0, v += s1) {
        if (y < 0) continue;
        int l = (int32_t)e0 >> 16, r = (int32_t)e2 >> 16;     // rev: l is the right end
        left[y] = 1; right[y] = 0;
        uint32_t su = u, sv = v;
        int from, to;
        if (!rev) {
            if (l >= 320 || r < 0) continue;
            if (l < 0) { su += (uint32_t)-l * s2; sv += (uint32_t)-l * s3; }
            from = l < 0 ? 0 : l; to = r > 319 ? 319 : r;
        } else {
            if (r >= 320 || l < 0) continue;
            if (l > 319) { su += (uint32_t)(l - 319) * s2; sv += (uint32_t)(l - 319) * s3; }
            from = l > 319 ? 319 : l; to = r < 0 ? 0 : r;
        }
        int64_t f = (int64_t)((e0 & 0xffff) << 4);
        int32_t fu = (int32_t)((f * (int32_t)s2) >> 20), fv = (int32_t)((f * (int32_t)s3) >> 20);
        su += rev ? (uint32_t)fu : (uint32_t)-fu; sv += rev ? (uint32_t)fv : (uint32_t)-fv;
        int n = rev ? from - to : to - from;
        if (n < 0) continue;
        int lo = rev ? to : from, hi = rev ? from : to;
        for (int k = 0; k <= n; k++, su += s2, sv += s3) {
            int x = rev ? from - k : from + k;
            px[y * 320 + x] = tx_px[(((int32_t)sv >> 20) & 63) * 64 + (((int32_t)su >> 20) & 63)];
            fl_drawn[y * 320 + x] = 1;
        }
        left[y] = (int16_t)lo; right[y] = (int16_t)hi;
        if (lo < d.x0) d.x0 = lo;
        if (hi + 1 > d.x1) d.x1 = hi + 1;
        if (y < y0) y0 = y;
        y1 = y;
        // where pixel x is: s4 + (x - a0 / 65536) s2 (leftwards: (a0 / 65536 - x) s2), 12.20
        double a0 = (int32_t)e0 / 65536.0, dir = rev ? -1 : 1;
        int64_t U = (int64_t)(((double)(int32_t)u - dir * a0 * (int32_t)s2) / 16), V = (int64_t)(((double)(int32_t)v - dir * a0 * (int32_t)s3) / 16);
        int64_t dU = (int64_t)(dir * (int32_t)s2 / 16), dV = (int64_t)(dir * (int32_t)s3 / 16);
        if (!origin) {
            ou = floor_div(U + 160 * dU, tile) * tile; ov = floor_div(V + 160 * dV, tile) * tile;
            origin = true;
        }
        tx_rows[y][0] = clamp32(U - ou); tx_rows[y][1] = clamp32(dU);
        tx_rows[y][2] = clamp32(V - ov); tx_rows[y][3] = clamp32(dV);
    }
    if (y1 < 0) return;
    fl_y0 = y0; fl_y1 = y1 + 1;
    d.pixels = px;
    d.buffer = (base & 0xfffff) == 0x58000;
    d.drawn = fl_drawn;
    d.y0 = y0; d.y1 = y1 + 1;
    d.left = left; d.right = right;
    d.textured = true;
    d.tex = tx_pic;
    d.rows = &tx_rows[0][0];
    for (int i = 0; i < nfl; i++) fl_watchers[i](&d);
}

bool floors_watch(floor_watch_fn fn)
{
    if ((!game.floor && !game.shade && !game.tex) || nfl == MAX_WATCH) return false;
    fl_watchers[nfl++] = fn;
    if (!fl_hooked) {
        fl_hooked = true;
        if (game.floor)
            fl_hooked = hook_add(game.floor, on_floor, NULL) && hook_add(game.floor_flat, on_floor, NULL) && hook_add(game.floor_ret, on_floor, NULL);
        if (game.shade)
            fl_hooked = fl_hooked && hook_add(game.shade, on_shade, NULL) && hook_add(game.shade_rev, on_shade, NULL);
        if (game.tex)
            fl_hooked = fl_hooked && hook_add(game.tex, on_tex, NULL) && hook_add(game.tex_rev, on_tex, NULL);
    }
    return fl_hooked;
}

bool backdrops_watch(backdrop_watch_fn fn)
{
    if (!game.backdrop || nbd == MAX_WATCH) return false;
    bd_watchers[nbd++] = fn;
    if (!bd_hooked) bd_hooked = hook_add(game.backdrop, on_backdrop, NULL);
    if (bd_hooked && game.insets && !ins_hooked) ins_hooked = hook_add(game.insets, on_insets, NULL);
    return bd_hooked;
}

/* ---------------------------------------------------------------- */
/* Capture and extraction                                           */
/* ---------------------------------------------------------------- */

#define SEEN_SLOTS (1 << 17)        // sprites and palettes already written

static FILE *draws;
static char dir[1024];
static uint64_t *seen;
static int nseen;

// True the first time a hash is seen.
static bool first_sight(uint64_t h)
{
    if (!seen) seen = calloc(SEEN_SLOTS, sizeof *seen);
    uint32_t i = (uint32_t)(h >> 47);
    while (seen[i] && seen[i] != h) i = (i + 1) & (SEEN_SLOTS - 1);
    if (seen[i] || nseen == SEEN_SLOTS * 3 / 4) return false;
    seen[i] = h;
    nseen++;
    return true;
}

static void save(const char *kind, uint64_t h, const void *p, size_t n)
{
    if (!first_sight(h)) return;
    char path[1100];
    snprintf(path, sizeof path, "%s/%s_%016llx.bin", dir, kind, (unsigned long long)h);
    FILE *f = fopen(path, "wb");
    if (f) { fwrite(p, 1, n, f); fclose(f); }
}

static void capture(const sprite_draw_t *d)
{
    uint64_t hp = sprite_hash(d->palette, sizeof d->palette);
    save("sprite", d->hash, d->data, d->size);
    save("pal", hp, d->palette, sizeof d->palette);
    // frame sprite palette x y scale_x scale_y mirrored upside_down mode buffer address
    fprintf(draws, "%llu %016llx %016llx %d %d %x %x %d %d %d %d %08x\n",
            (unsigned long long)machine_frame(), (unsigned long long)d->hash, (unsigned long long)hp,
            d->x, d->y, d->sx, d->sy, d->mirrored, d->upside_down, d->mode, d->buffer, d->va);
}

// backdrop_<hash>.bin (tile_ for a floor's texture): int16 width and rows,
// then the pixels
static void save_backdrop(uint64_t h, const uint16_t *px, int width, int rows, bool tiled)
{
    if (!first_sight(h)) return;
    char path[1100];
    snprintf(path, sizeof path, "%s/%s_%016llx.bin", dir, tiled ? "tile" : "backdrop", (unsigned long long)h);
    FILE *f = fopen(path, "wb");
    if (!f) return;
    int16_t hd[2] = { (int16_t)width, (int16_t)rows };
    fwrite(hd, 2, 2, f);
    fwrite(px, 2, (size_t)width * rows, f);
    fclose(f);
}

static void capture_backdrop(const backdrop_draw_t *d)
{
    save_backdrop(d->hash, d->pixels, d->width, d->rows, false);
    for (int i = 0; i < d->ninsets; i++)
        if (!d->inset[i].live) save_backdrop(d->inset[i].hash, d->inset[i].pixels, d->inset[i].w, d->inset[i].h, false);
}
static void capture_portrait(const portrait_draw_t *d) { save_backdrop(d->hash, d->pixels, d->w, d->h, false); }
static void capture_cloud(const cloud_draw_t *d) { save_backdrop(d->pic.hash, d->pic.pixels, d->pic.width, d->pic.rows, false); }
static void capture_bgframe(const bgframe_draw_t *d)
{
    for (int i = 0; i < d->npics; i++) save_backdrop(d->pic[i].hash, d->pic[i].pixels, d->pic[i].width, d->pic[i].rows, d->pic[i].tiled);
}

static void capture_floor(const floor_draw_t *d)
{
    if (d->textured) save_backdrop(d->tex.hash, d->tex.pixels, d->tex.width, d->tex.rows, true);
}

static void close_draws(void) { if (draws) fclose(draws); }

void sprites_debug_init(void)
{
    const char *d = getenv("KI2_SPRITES");
    if (!d || draws) return;
    if (!game.blit) { fprintf(stderr, "KI2_SPRITES: the blitter of %s is not known\n", game.title); return; }
    snprintf(dir, sizeof dir, "%s", d);
    char path[1100];
    snprintf(path, sizeof path, "%s/draws.txt", dir);
    if (!(draws = fopen(path, "w"))) { fprintf(stderr, "KI2_SPRITES: cannot write %s\n", path); return; }
    fprintf(draws, "# frame sprite palette x y scale_x scale_y mirrored upside_down mode buffer address\n");
    atexit(close_draws);
    sprites_watch(capture);
    backdrops_watch(capture_backdrop);
    bgframes_watch(capture_bgframe);
    floors_watch(capture_floor);
    portraits_watch(capture_portrait);
    clouds_watch(capture_cloud);
}

// A palette block on the disk: 256 bytes on a 256-byte boundary, colour 0
// black, 125 colours, 3 zero words of padding; colours are 15-bit.
static bool is_palette(const uint8_t *p)
{
    uint16_t c[128];
    memcpy(c, p, sizeof c);
    if (c[0] || c[125] || c[126] || c[127]) return false;
    int distinct = 0;
    for (int i = 1; i < 125; i++) {
        if (c[i] & 0x8000) return false;
        if (c[i] != c[i - 1]) distinct++;
    }
    return distinct >= 60;
}

int sprites_extract(const char *out)
{
    snprintf(dir, sizeof dir, "%s", out);
    make_dir(dir);
    char path[1100];
    snprintf(path, sizeof path, "%s/disk.txt", dir);
    FILE *idx = fopen(path, "w");
    if (!idx) { fprintf(stderr, "cannot write %s\n", path); return -1; }
    fprintf(idx, "# kind offset hash [width height origin_x origin_y glow]\n");
    // a window of the image, with room for a sprite or backdrop running past its end
    enum { WIN = 8 << 20, OVER = 4100 * 512 * 2 };
    uint8_t *buf = malloc(WIN + OVER);
    uint16_t *px = malloc(4096 * 512 * 2);
    uint64_t size = ide_image_size(), next = 0;
    int nspr = 0, npal = 0, nbd = 0;
    for (uint64_t base = 0; base < size; base += WIN) {
        size_t n = size - base < (uint64_t)WIN + OVER ? (size_t)(size - base) : (size_t)WIN + OVER;
        ide_read_image(base, buf, n);
        size_t lim = size - base < WIN ? (size_t)(size - base) : WIN, o;
        for (o = next > base ? (size_t)(next - base) : 0; o < lim; o += 2) {
            int w, r;
            if (backdrop_check(buf + o, n - o, &w, &r)) {
                for (int y = 0; y < r; y++)
                    for (int x = 0; x < w; x++) px[y * w + x] = (uint16_t)rd16(buf + o + ((size_t)y * (w + 4) + 4 + x) * 2);
                uint64_t h = sprite_hash(px, (size_t)w * r * 2);
                save_backdrop(h, px, w, r, false);
                fprintf(idx, "backdrop %llx %016llx %d %d\n", (unsigned long long)(base + o), (unsigned long long)h, w, r);
                nbd++;
                o += (size_t)(w + 4) * r * 2 - 2;
                continue;
            }
            if (o & 2) continue;            // sprites and palettes are word aligned
            if (!(o & 255) && o + 256 <= n && is_palette(buf + o)) {
                uint64_t h = sprite_hash(buf + o, 256);
                save("pal", h, buf + o, 256);
                fprintf(idx, "pal %llx %016llx\n", (unsigned long long)(base + o), (unsigned long long)h);
                npal++;
                o += 254;
                continue;
            }
            bool glow;
            uint32_t len = sprite_check(buf + o, n - o, &glow);
            if (!len) continue;
            uint64_t h = sprite_hash(buf + o, len);
            save("sprite", h, buf + o, len);
            fprintf(idx, "sprite %llx %016llx %d %d %d %d %d\n", (unsigned long long)(base + o),
                    (unsigned long long)h, rd16(buf + o + 4), rd16(buf + o + 6), rd16(buf + o), rd16(buf + o + 2), glow);
            nspr++;
            o += (len + 3) / 4 * 4 - 2;
        }
        next = base + o;            // past lim if a sprite ran over the window's end
        fprintf(stderr, "\rextract: %3d%%  %d sprites, %d palettes, %d backdrops", (int)((base + lim) * 100 / size), nspr, npal, nbd);
    }
    fprintf(stderr, "\n");
    free(px);
    free(buf);
    fclose(idx);
    return nspr;
}
