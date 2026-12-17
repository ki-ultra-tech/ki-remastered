// HD sprites and backdrops, the OpenGL side: loading the art and drawing it (see hd.h).
#include "hd.h"
#include "game.h"
#include "gl_funcs.h"
#include "mem.h"
#include "png.h"
#include "third_party/stb_image.h"
#include "words.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SLOTS 32768                 // every sprite seen this session
#define MAX_ITEMS 250
#define QN 1024
#define UPLOADS_PER_FRAME 6         // more wait for the next frame
#define ROW_COLS 6                  // a floor piece's values a row (upload_rows)

enum { A_NONE, A_LOADING, A_DECODED, A_READY, A_MISSING };

typedef struct {
    uint64_t hash;
    bool backdrop;                  // bg_<hash>.png, no palette or colour indices
    bool tiled;                     // a floor's texture: repeats both ways
    int state, w, h;
    int iw, ih;                     // its colour indices: the sprite's own size
    uint8_t *rgba;                  // decoded, not yet uploaded
    uint16_t *ref;                  // the palette the art was made with
    GLuint art, idx;
    uint64_t used;                  // the frame it was last drawn
    size_t bytes;
} art_t;

static art_t *arts;
static SDL_mutex *mu;
static SDL_cond *cv;
static int queue[QN], qhead, qtail;
static bool ready_gl, wait_load, stats, layer_shadows = true;
static size_t budget, resident;
static uint64_t frame;
static int uploads;

static GLuint prog, prog_bd, prog_floor, prog_flat, prog_shade, prog_add, prog_copy, prog_text, prog_screen, prog_fade;
static GLuint tex_cover, tex_pal, tex_pic, tex_mask, tex_src, tex_rows, tex_ramp, tex_dark;
// The picture last drawn, for billboards that show the fight (HD_SCREEN):
// its size, whether it is the HD frame (else the game's own picture, the
// right way up) and when it was taken; used: this frame has such a billboard.
static GLuint tex_screen;
static int screen_w, screen_h;
static bool screen_hd, screen_used;
static uint64_t screen_at;
// The last HD frame drawn that wasn't frozen, for a frozen one (HD_FROZEN),
// kept where the game may freeze the picture: its size, and which picture it
// is (hd_keep_seq); keep: this frame's, to take.
static GLuint tex_last;
static int last_w, last_h;
static uint64_t last_seq, keep;
static bool aniso;
static uint8_t cover[320 * 240], bd_mask[320 * 240], bd_dark[320 * 240];
static hd_item_t items[MAX_ITEMS];
static int nitems;
static hd_backdrop_t bds[HD_MAX_LAYERS];
static int nbd;
static bool bd_ready[HD_MAX_LAYERS];
static uint8_t *why;                // hd_gl_native: why each pixel shows as the game drew it

static art_t *slot(uint64_t hash)
{
    uint32_t i = (uint32_t)(hash >> 49) & (SLOTS - 1);
    while (arts[i].hash && arts[i].hash != hash) i = (i + 1) & (SLOTS - 1);
    return &arts[i];
}

/* A backdrop's alpha: clear in each column down to its first lit pixel,
   as a layered stage's rim leaves the sky there (fs_bd, keyed), and partly
   clear at the edge, so it falls between the art's pixels. Where the first
   lit pixel is is the middle of the columns' round it, so a dark crack
   doesn't let a thin line of sky through. Rock in deep shadow is dark but
   not black: a column is solid from a few pixels below its first one that
   isn't black, even where nothing in it is lit. */
static int lit(const uint8_t *p) { int m = p[0] > p[1] ? p[0] : p[1]; return p[2] > m ? p[2] : m; }

static void key_columns(uint8_t *rgba, int w, int h)
{
    enum { R = 4, EDGE = 4 };
    int *top = malloc(sizeof *top * (size_t)w);
    if (!top) return;
    for (int x = 0; x < w; x++) {
        int y = 0, dark = h;
        for (; y < h; y++) {
            int m = lit(rgba + 4 * ((size_t)y * w + x));
            if (m >= 16 && dark == h) dark = y;
            if (m >= 48 || y >= dark + EDGE) break;
        }
        top[x] = y;
    }
    for (int x = 0; x < w; x++) {
        int near[2 * R + 1], n = 0;
        for (int k = x - R; k <= x + R; k++)
            if (k >= 0 && k < w) {
                int i = n++;
                for (; i > 0 && near[i - 1] > top[k]; i--) near[i] = near[i - 1];
                near[i] = top[k];
            }
        for (int y = 0; y < near[n / 2]; y++) {
            uint8_t *p = rgba + 4 * ((size_t)y * w + x);
            int m = lit(p);
            p[3] = (uint8_t)(m <= 16 ? 0 : m >= 48 ? 255 : (m - 16) * 255 / 32);
        }
    }
    free(top);
}

// The art and its palette from the pack; false if missing.
static bool load(uint64_t hash, bool backdrop, uint8_t **rgba, uint16_t **ref, int *w, int *h)
{
    // a combo's name: made from its pixels (words.h)
    int made = backdrop ? -1 : words_art(hash, rgba, ref, w, h);
    if (made >= 0) return made;
    char path[1200];
    snprintf(path, sizeof path, "%s/%s%016llx.png", hd_pack_dir(), backdrop ? "bg_" : "", (unsigned long long)hash);
    int n;
    *rgba = stbi_load(path, w, h, &n, 4);
    *ref = NULL;
    if (backdrop) {
        if (*rgba) key_columns(*rgba, *w, *h);
        return *rgba != NULL;
    }
    snprintf(path, sizeof path, "%s/%016llx.pal", hd_pack_dir(), (unsigned long long)hash);
    *ref = malloc(256);
    FILE *f = fopen(path, "rb");
    if (!f || fread(*ref, 1, 256, f) != 256) { free(*ref); *ref = NULL; }
    if (f) fclose(f);
    return *rgba && *ref;
}

static int worker(void *u)
{
    (void)u;
    for (;;) {
        SDL_LockMutex(mu);
        while (qhead == qtail) SDL_CondWait(cv, mu);
        art_t *a = &arts[queue[qhead++ % QN]];
        uint64_t hash = a->hash;
        bool backdrop = a->backdrop;
        SDL_UnlockMutex(mu);
        uint8_t *px; uint16_t *ref; int w = 0, h = 0;
        bool ok = load(hash, backdrop, &px, &ref, &w, &h);
        SDL_LockMutex(mu);
        a->rgba = px; a->ref = ref; a->w = w; a->h = h;
        a->state = ok ? A_DECODED : A_MISSING;
        if (a->state == A_MISSING) { stbi_image_free(px); free(ref); a->rgba = NULL; a->ref = NULL; }
        SDL_UnlockMutex(mu);
    }
    return 0;
}

static GLuint texture(GLint filter)
{
    GLuint t;
    p_glGenTextures(1, &t);
    p_glBindTexture(GL_TEXTURE_2D, t);
    p_glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    p_glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    p_glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, filter);
    p_glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, filter == GL_NEAREST ? GL_NEAREST : GL_LINEAR);
    return t;
}

static void upload(art_t *a, const uint8_t *index, int w, int h)
{
    p_glActiveTexture(GL_TEXTURE0);
    // a backdrop: no mipmaps, since where its pixels come from jumps about
    // (a stage video's blocks), which would pick tiny ones along the joins;
    // a floor's texture needs them, seen far off and at a slant
    bool mip = !a->backdrop || a->tiled;
    a->art = texture(mip ? GL_LINEAR_MIPMAP_LINEAR : GL_LINEAR);
    if (a->backdrop) p_glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);   // it wraps round
    if (a->tiled) {
        p_glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
        if (aniso) p_glTexParameteri(GL_TEXTURE_2D, 0x84FE, 8);    // GL_TEXTURE_MAX_ANISOTROPY_EXT
    }
    p_glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, a->w, a->h, 0, GL_RGBA, GL_UNSIGNED_BYTE, a->rgba);
    if (mip) p_glGenerateMipmap(GL_TEXTURE_2D);
    a->bytes = (size_t)a->w * a->h * 4 * (mip ? 4 : 3) / 3;    // with mipmaps
    if (index) {
        a->idx = texture(GL_NEAREST);
        a->iw = w;
        a->ih = h;
        p_glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
        p_glTexImage2D(GL_TEXTURE_2D, 0, GL_LUMINANCE, w, h, 0, GL_LUMINANCE, GL_UNSIGNED_BYTE, index);
        p_glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
        a->bytes += (size_t)w * h;
    }
    resident += a->bytes;
    stbi_image_free(a->rgba);
    a->rgba = NULL;
    a->state = A_READY;
    uploads++;
}

// Is this art ready to draw? Starts loading it if not. A sprite's colour
// indices (w x h) go with it; a backdrop (index NULL) is w x h pixels.
static bool ready_art(uint64_t hash, const uint8_t *index, int w, int h, bool tiled)
{
    SDL_LockMutex(mu);
    art_t *a = slot(hash);
    if (!a->hash) { a->hash = hash; a->state = A_NONE; a->backdrop = !index; a->tiled = tiled; }
    int st = a->state;
    if (st == A_NONE && !wait_load) {
        if (qtail - qhead < QN) { a->state = A_LOADING; queue[qtail++ % QN] = (int)(a - arts); SDL_CondSignal(cv); }
        st = A_LOADING;
    }
    SDL_UnlockMutex(mu);
    if (st == A_NONE) {             // wait_load: here and now
        if (!load(hash, a->backdrop, &a->rgba, &a->ref, &a->w, &a->h)) {
            stbi_image_free(a->rgba); free(a->ref); a->rgba = NULL; a->ref = NULL; a->state = A_MISSING;
            return false;
        }
        st = a->state = A_DECODED;
    }
    if (st == A_DECODED && (wait_load || uploads < UPLOADS_PER_FRAME)) {
        // the art must have the sprite's shape, or it's from another pack
        if ((long)a->w * h != (long)a->h * w || a->w < w) {
            fprintf(stderr, "hd: art %016llx is %dx%d, the original %dx%d: not used\n", (unsigned long long)hash, a->w, a->h, w, h);
            stbi_image_free(a->rgba); a->rgba = NULL;
            a->state = A_MISSING;
            return false;
        }
        upload(a, index, w, h);
        st = A_READY;
    }
    if (st != A_READY) return false;
    a->used = frame;
    return true;
}

static bool ready(uint64_t hash, const uint8_t *index, int w, int h) { return ready_art(hash, index, w, h, false); }

// Over the budget: let go of the art drawn longest ago (not this frame's).
static void evict(void)
{
    while (resident > budget) {
        art_t *old = NULL;
        for (int i = 0; i < SLOTS; i++)
            if (arts[i].state == A_READY && arts[i].used < frame && (!old || arts[i].used < old->used)) old = &arts[i];
        if (!old) return;
        p_glDeleteTextures(1, &old->art);
        if (old->idx) p_glDeleteTextures(1, &old->idx);
        old->idx = 0;
        free(old->ref);
        old->ref = NULL;
        resident -= old->bytes;
        old->state = A_NONE;
    }
}

/* ---------------------------------------------------------------- */

static const char *vs_hd =
    "#version 120\n"
    "attribute vec2 pos;\n"
    "attribute vec2 tc_in;\n"
    "varying vec2 tc, pic;\n"
    "void main() { tc = tc_in; pic = pos; gl_Position = vec4(pos.x / 160.0 - 1.0, 1.0 - pos.y / 120.0, 0.0, 1.0); }\n";

// The art, recoloured by how far the game's palette is from the one it was
// made with, colour by colour (the sprite's own colour indices say which);
// hidden outside the clip and where something drawn later covers it. A
// glow's art is grey, dark to bright, made from its colour numbers: its
// colours (absolute in its palette row) are looked up by how bright it is.
// A picture in its own colours (own) is drawn as it is.
static const char *fs_hd =
    "#version 120\n"
    "uniform sampler2D art, idx, cover, pal;\n"
    "uniform float order, row, opacity, glow, own;\n"
    "uniform vec2 isz;\n"
    "uniform vec4 clip;\n"
    "varying vec2 tc, pic;\n"
    "vec4 recolour(vec2 p) {\n"
    "    float i = texture2D(idx, p).r * 255.0;\n"
    "    if (i > 127.5) return vec4(0.0);\n"
    "    return vec4(texture2D(pal, vec2((floor(i + 0.5) + 0.5) / 128.0, row)).rgb * 2.0 - 1.0, 1.0);\n"
    "}\n"
    "void main() {\n"
    "    if (pic.x < clip.x || pic.x >= clip.z || pic.y < clip.y || pic.y >= clip.w) discard;\n"
    "    if (texture2D(cover, pic / vec2(320.0, 240.0)).r * 255.0 > order + 0.5) discard;\n"
    "    vec4 c = texture2D(art, tc);\n"
    "    if (glow > 0.5) {\n"
    "        float s = clamp(dot(c.rgb, vec3(1.0 / 3.0)) * 31.0, 0.0, 31.0), i = min(floor(s), 30.0);\n"
    "        c.rgb = mix(texture2D(pal, vec2((i + 0.5) / 128.0, row)).rgb, texture2D(pal, vec2((i + 1.5) / 128.0, row)).rgb, s - i);\n"
    "    } else if (own < 0.5) {\n"
    "        vec2 q = tc * isz - 0.5, f = fract(q), b = (q - f + 0.5) / isz, e = 1.0 / isz;\n"
    "        vec4 d = recolour(b) * (1.0 - f.x) * (1.0 - f.y) + recolour(b + vec2(e.x, 0.0)) * f.x * (1.0 - f.y) +\n"
    "                 recolour(b + vec2(0.0, e.y)) * (1.0 - f.x) * f.y + recolour(b + e) * f.x * f.y;\n"
    "        if (d.w > 0.0) c.rgb += d.rgb / d.w;\n"
    "    }\n"
    "    gl_FragColor = vec4(clamp(c.rgb, 0.0, 1.0), c.a * opacity);\n"
    "}\n";

// A backdrop, or a picture a stage video is made of, where the picture still
// shows it: each pixel from where the source map says it came from (x in
// half pixels), and within it as far across as this point is.
// Shadows darken every layer, by as much as the nearest pixels say: the
// shape smoothed (a cubic B-spline, four filtered reads), then given an
// edge again, about half a pixel wide; before that, the colour the game
// took from the whole picture after drawing it (sub: the danger flash).
#define DARK \
    "uniform sampler2D dark;\n" \
    "uniform vec3 sub;\n" \
    "vec3 less(vec3 c) { return max(c - sub, 0.0); }\n" \
    "float dk(vec2 p) { return texture2D(dark, p / vec2(320.0, 240.0)).r; }\n" \
    "vec4 bw(float v) {\n" \
    "    vec4 n = vec4(1.0, 2.0, 3.0, 4.0) - v, s = n * n * n;\n" \
    "    float x = s.x, y = s.y - 4.0 * s.x, z = s.z - 4.0 * s.y + 6.0 * s.x;\n" \
    "    return vec4(x, y, z, 6.0 - x - y - z) / 6.0;\n" \
    "}\n" \
    "vec3 shadowed(vec3 c) {\n" \
    "    vec2 q = pic - 0.5, f = fract(q), n = q - f + 0.5;\n" \
    "    float m = max(max(dk(n), dk(n + vec2(1.0, 0.0))), max(dk(n + vec2(0.0, 1.0)), dk(n + vec2(1.0, 1.0))));\n" \
    "    if (m <= 0.0) return c;\n" \
    "    vec4 wx = bw(f.x), wy = bw(f.y);\n" \
    "    vec2 sx = vec2(wx.x + wx.y, wx.z + wx.w), sy = vec2(wy.x + wy.y, wy.z + wy.w);\n" \
    "    vec2 ox = n.x + vec2(-1.0 + wx.y / sx.x, 1.0 + wx.w / sx.y), oy = n.y + vec2(-1.0 + wy.y / sy.x, 1.0 + wy.w / sy.y);\n" \
    "    float b = sy.x * (sx.x * dk(vec2(ox.x, oy.x)) + sx.y * dk(vec2(ox.y, oy.x))) +\n" \
    "              sy.y * (sx.x * dk(vec2(ox.x, oy.y)) + sx.y * dk(vec2(ox.y, oy.y)));\n" \
    "    return c * (1.0 - m * smoothstep(0.3, 0.7, b / m));\n" \
    "}\n"
// A layered stage's rim (rows rim.x to rim.y): the layer is drawn over the
// other layer's pixels there too, from pic + rim.zw, and the one keyed only
// where its art isn't clear, so the skyline is the art's, not the game's.
static const char *fs_bd =
    "#version 120\n"
    "uniform sampler2D art, mask, src;\n"
    "uniform float layer, other, keyed;\n"
    "uniform vec4 rim;\n"
    "uniform vec2 size;\n"
    "varying vec2 tc, pic;\n"
    DARK
    "void main() {\n"
    "    vec2 n = floor(pic), at = (n + 0.5) / vec2(320.0, 240.0);\n"
    "    float m = texture2D(mask, at).r * 255.0;\n"
    "    bool edge = n.y >= rim.x && n.y < rim.y && (abs(m - layer) < 0.5 || abs(m - other) < 0.5);\n"
    "    vec2 from;\n"
    "    if (edge) from = pic + rim.zw;\n"
    "    else {\n"
    "        if (abs(m - layer) > 0.5) discard;\n"
    "        vec4 s = floor(texture2D(src, at) * 255.0 + 0.5);\n"
    "        from = vec2((s.r + s.g * 256.0) * 0.5, s.b + s.a * 256.0) + pic - n;\n"
    "    }\n"
    "    vec4 c = texture2D(art, from / size);\n"
    "    if (edge && keyed > 0.5 && c.a < 0.5) discard;\n"
    "    gl_FragColor = vec4(shadowed(less(c.rgb)), 1.0);\n"
    "}\n";

// A picture added to what is under it (blended by adding), where an HD layer
// shows (one drawn before it, below: a cloud isn't over what the game drew
// after it): elsewhere the picture has it already. Only on the picture (a
// cloud may hang over its edges). A colour taken from the picture after it
// (sub) is taken from it too, as near as adding allows.
static const char *fs_add =
    "#version 120\n"
    "uniform sampler2D art, mask;\n"
    "uniform vec4 rect;\n"
    "uniform vec3 sub;\n"
    "uniform float below;\n"
    "varying vec2 tc, pic;\n"
    "void main() {\n"
    "    if (any(lessThan(pic, vec2(0.0))) || any(greaterThanEqual(pic, vec2(320.0, 240.0)))) discard;\n"
    "    float m = texture2D(mask, (floor(pic) + 0.5) / vec2(320.0, 240.0)).r * 255.0;\n"
    "    if (m < 0.5 || m > below - 0.5) discard;\n"
    "    gl_FragColor = vec4(max(texture2D(art, (pic - rect.xy) / rect.zw).rgb - sub, 0.0), 1.0);\n"
    "}\n";

// A letter of text: its art is grey, how much of its colour each pixel has
// (level / 8), less its fade; as the game does, its colour over what is
// there, or (shadow) a darkening 3 pixels right and 2 down: by half where
// it is solid (black: all of it), half as much at its edges.
static const char *fs_text =
    "#version 120\n"
    "uniform sampler2D art, cover;\n"
    "uniform float order, fade, shadow, black;\n"
    "uniform vec3 colour;\n"
    "uniform vec4 clip;\n"
    "varying vec2 tc, pic;\n"
    "void main() {\n"
    "    if (pic.x < clip.x || pic.x >= clip.z || pic.y < clip.y || pic.y >= clip.w) discard;\n"
    "    if (texture2D(cover, pic / vec2(320.0, 240.0)).r * 255.0 > order + 0.5) discard;\n"
    "    float a = clamp((texture2D(art, tc).r - fade / 8.0 - 0.06) / 0.88, 0.0, 1.0);\n"
    "    if (shadow > 0.5) {\n"
    "        float s = smoothstep(0.02, 0.2, a) * (0.5 + 0.5 * smoothstep(0.75, 0.95, a));\n"
    "        gl_FragColor = vec4(0.0, 0.0, 0.0, s * mix(0.5, 1.0, black));\n"
    "    } else gl_FragColor = vec4(colour, a);\n"
    "}\n";

// A piece of the floor, in two passes: first in the pixels it drew, where
// the mask still holds its layer; then with its own straight edges (the
// rows texture holds where they cross the middle of each row: between rows,
// the mean), wherever the mask holds any layer, which gives the pieces drawn
// over it theirs, and covers the backdrop's pixels it only partly covered.
// The rows texture: 16.16 values, a 32-bit value to a pixel, 6 of them a
// row; this piece's are at column base.
#define FLOOR_COMMON \
    "uniform sampler2D mask, rows;\n" \
    "uniform float layer, edges, base, width;\n" \
    "uniform vec4 clip;\n" \
    "varying vec2 tc, pic;\n" \
    "float at(float c, float r) {\n" \
    "    vec4 s = floor(texture2D(rows, vec2((base + c + 0.5) / width, (r + 0.5) / 240.0)) * 255.0 + 0.5);\n" \
    "    float hi = s.b + s.a * 256.0;\n" \
    "    if (hi >= 32768.0) hi -= 65536.0;\n" \
    "    return hi + (s.r + s.g * 256.0) / 65536.0;\n" \
    "}\n" \
    "float y = pic.y - 0.5, r0 = clamp(floor(y), clip.y, clip.w - 1.0), r1 = min(r0 + 1.0, clip.w - 1.0), t = clamp(y - r0, 0.0, 1.0);\n" \
    "bool hidden() {\n" \
    "    if (pic.y < clip.y || pic.y >= clip.w) return true;\n" \
    "    float m = texture2D(mask, (floor(pic) + 0.5) / vec2(320.0, 240.0)).r * 255.0;\n" \
    "    if (edges < 0.5) return abs(m - layer) > 0.5;\n" \
    "    return m < 0.5 || pic.x < mix(at(4.0, r0), at(4.0, r1), t) || pic.x >= mix(at(5.0, r0), at(5.0, r1), t);\n" \
    "}\n" \
    DARK

// Its texture: row y shows it from (u + x * du, v + x * dv). The game draws
// each pixel from where its left edge is, so its middle is half a step on.
static const char *fs_floor =
    "#version 120\n"
    "uniform sampler2D art;\n"
    "uniform vec2 size;\n"
    FLOOR_COMMON
    "vec2 row(float r, float x) { return vec2(at(0.0, r) + at(1.0, r) * x, at(2.0, r) + at(3.0, r) * x); }\n"
    "void main() {\n"
    "    if (hidden()) discard;\n"
    "    vec2 uv = mix(row(r0, pic.x - 0.5), row(r1, pic.x - 0.5), t);\n"
    "    gl_FragColor = vec4(shadowed(less(texture2D(art, uv / size).rgb)), 1.0);\n"
    "}\n";

// Or its colour.
static const char *fs_flat =
    "#version 120\n"
    "uniform vec3 colour;\n"
    FLOOR_COMMON
    "void main() {\n"
    "    if (hidden()) discard;\n"
    "    gl_FragColor = vec4(shadowed(less(colour)), 1.0);\n"
    "}\n";

// Or shaded: the colour of its shade there, from between the two nearest
// colours of its ramp (texture row ramprow), which the game draws as steps.
static const char *fs_shade =
    "#version 120\n"
    "uniform sampler2D ramp;\n"
    "uniform vec3 plane;\n"
    "uniform float rampn, ramprow;\n"
    FLOOR_COMMON
    "void main() {\n"
    "    if (hidden()) discard;\n"
    "    float s = clamp(plane.x + plane.y * pic.x + plane.z * pic.y, 0.5, rampn - 0.5);\n"
    "    gl_FragColor = vec4(shadowed(less(texture2D(ramp, vec2(s / 256.0, ramprow)).rgb)), 1.0);\n"
    "}\n";

// A billboard showing the fight: the picture last drawn, made smaller as
// the game does, each pixel the mean of what it covers (3 x 3 filtered
// reads, as far apart as a pixel here covers there). Or a frozen frame: the
// HD frame kept, the same size, darker.
static const char *fs_screen =
    "#version 120\n"
    "uniform sampler2D art, mask, src;\n"
    "uniform float layer, flip, darker;\n"
    "uniform vec3 sub;\n"
    "uniform vec4 screen;\n"
    "varying vec2 tc, pic;\n"
    "void main() {\n"
    "    vec2 n = floor(pic), at = (n + 0.5) / vec2(320.0, 240.0);\n"
    "    if (abs(texture2D(mask, at).r * 255.0 - layer) > 0.5) discard;\n"
    "    vec4 s = floor(texture2D(src, at) * 255.0 + 0.5);\n"
    "    vec2 from = vec2((s.r + s.g * 256.0) * 0.5, s.b + s.a * 256.0) + pic - n;\n"
    "    vec2 g = screen.xy + (from - 0.5) * screen.zw, d = screen.zw * abs(vec2(dFdx(pic.x), dFdy(pic.y))) / 3.0;\n"
    "    vec3 c = vec3(0.0);\n"
    "    for (int i = -1; i <= 1; i++)\n"
    "        for (int j = -1; j <= 1; j++) {\n"
    "            vec2 q = (g + vec2(i, j) * d) / vec2(320.0, 240.0);\n"
    "            c += texture2D(art, vec2(q.x, mix(q.y, 1.0 - q.y, flip))).rgb;\n"
    "        }\n"
    "    gl_FragColor = vec4(max(c / 9.0 - sub, 0.0) * (1.0 - darker), 1.0);\n"
    "}\n";

// The HD frame a movie's first frames fade in from, kept like a frozen
// one: over the layers wherever one shows, as much as the game takes of it.
static const char *fs_fade =
    "#version 120\n"
    "uniform sampler2D art, mask;\n"
    "uniform float share;\n"
    "varying vec2 tc, pic;\n"
    "void main() {\n"
    "    if (texture2D(mask, (floor(pic) + 0.5) / vec2(320.0, 240.0)).r * 255.0 < 0.5) discard;\n"
    "    vec2 q = pic / vec2(320.0, 240.0);\n"
    "    gl_FragColor = vec4(texture2D(art, vec2(q.x, 1.0 - q.y)).rgb, share);\n"
    "}\n";

static const char *vs_copy =
    "#version 120\n"
    "attribute vec2 pos;\n"
    "varying vec2 uv;\n"
    "void main() { uv = vec2(pos.x * 0.5 + 0.5, 0.5 - pos.y * 0.5); gl_Position = vec4(pos, 0.0, 1.0); }\n";
static const char *fs_copy =
    "#version 120\n"
    "uniform sampler2D tex;\n"
    "varying vec2 uv;\n"
    "void main() { gl_FragColor = texture2D(tex, uv); }\n";

static GLuint shader(GLenum type, const char *src)
{
    GLuint s = p_glCreateShader(type);
    p_glShaderSource(s, 1, &src, NULL);
    p_glCompileShader(s);
    GLint ok;
    p_glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[2048];
        p_glGetShaderInfoLog(s, sizeof log, NULL, log);
        fprintf(stderr, "hd: shader error:\n%s\n", log);
        return 0;
    }
    return s;
}

static GLuint program(const char *vs, const char *fs)
{
    GLuint v = shader(GL_VERTEX_SHADER, vs), f = shader(GL_FRAGMENT_SHADER, fs);
    if (!v || !f) return 0;
    GLuint p = p_glCreateProgram();
    p_glAttachShader(p, v);
    p_glAttachShader(p, f);
    p_glBindAttribLocation(p, 0, "pos");
    p_glBindAttribLocation(p, 1, "tc_in");
    p_glLinkProgram(p);
    p_glDeleteShader(v);
    p_glDeleteShader(f);
    GLint ok;
    p_glGetProgramiv(p, GL_LINK_STATUS, &ok);
    return ok ? p : 0;
}

bool hd_gl_init(void)
{
    if (ready_gl) return true;
    if (!hd_enabled()) return false;
    if (!(prog = program(vs_hd, fs_hd)) || !(prog_bd = program(vs_hd, fs_bd)) || !(prog_floor = program(vs_hd, fs_floor)) ||
        !(prog_flat = program(vs_hd, fs_flat)) || !(prog_shade = program(vs_hd, fs_shade)) || !(prog_add = program(vs_hd, fs_add)) ||
        !(prog_copy = program(vs_copy, fs_copy)) || !(prog_text = program(vs_hd, fs_text)) ||
        !(prog_screen = program(vs_hd, fs_screen)) || !(prog_fade = program(vs_hd, fs_fade))) return false;
    p_glUseProgram(prog_fade);
    p_glUniform1i(p_glGetUniformLocation(prog_fade, "art"), 0);
    p_glUniform1i(p_glGetUniformLocation(prog_fade, "mask"), 2);
    p_glUseProgram(prog_screen);
    p_glUniform1i(p_glGetUniformLocation(prog_screen, "art"), 0);
    p_glUniform1i(p_glGetUniformLocation(prog_screen, "src"), 1);
    p_glUniform1i(p_glGetUniformLocation(prog_screen, "mask"), 2);
    p_glUseProgram(prog_text);
    p_glUniform1i(p_glGetUniformLocation(prog_text, "art"), 0);
    p_glUniform1i(p_glGetUniformLocation(prog_text, "cover"), 2);
    p_glUseProgram(prog_shade);
    p_glUniform1i(p_glGetUniformLocation(prog_shade, "ramp"), 0);
    p_glUniform1i(p_glGetUniformLocation(prog_shade, "rows"), 1);
    p_glUniform1i(p_glGetUniformLocation(prog_shade, "mask"), 2);
    GLuint layers[4] = { prog_bd, prog_floor, prog_flat, prog_shade };
    for (int i = 0; i < 4; i++) {
        p_glUseProgram(layers[i]);
        p_glUniform1i(p_glGetUniformLocation(layers[i], "dark"), 3);
    }
    p_glUseProgram(prog_flat);
    p_glUniform1i(p_glGetUniformLocation(prog_flat, "rows"), 1);
    p_glUniform1i(p_glGetUniformLocation(prog_flat, "mask"), 2);
    p_glUseProgram(prog_floor);
    p_glUniform1i(p_glGetUniformLocation(prog_floor, "art"), 0);
    p_glUniform1i(p_glGetUniformLocation(prog_floor, "rows"), 1);
    p_glUniform1i(p_glGetUniformLocation(prog_floor, "mask"), 2);
    const char *ext = (const char *)p_glGetString(GL_EXTENSIONS);
    aniso = ext && strstr(ext, "GL_EXT_texture_filter_anisotropic");
    p_glUseProgram(prog_add);
    p_glUniform1i(p_glGetUniformLocation(prog_add, "art"), 0);
    p_glUniform1i(p_glGetUniformLocation(prog_add, "mask"), 2);
    p_glUseProgram(prog_bd);
    p_glUniform1i(p_glGetUniformLocation(prog_bd, "art"), 0);
    p_glUniform1i(p_glGetUniformLocation(prog_bd, "mask"), 2);
    p_glUniform1i(p_glGetUniformLocation(prog_bd, "src"), 1);
    p_glUseProgram(prog);
    p_glUniform1i(p_glGetUniformLocation(prog, "art"), 0);
    p_glUniform1i(p_glGetUniformLocation(prog, "idx"), 1);
    p_glUniform1i(p_glGetUniformLocation(prog, "cover"), 2);
    p_glUniform1i(p_glGetUniformLocation(prog, "pal"), 3);
    p_glUseProgram(prog_copy);
    p_glUniform1i(p_glGetUniformLocation(prog_copy, "tex"), 0);
    tex_cover = texture(GL_NEAREST);
    p_glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    p_glTexImage2D(GL_TEXTURE_2D, 0, GL_LUMINANCE, 320, 240, 0, GL_LUMINANCE, GL_UNSIGNED_BYTE, NULL);
    p_glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    tex_mask = texture(GL_NEAREST);
    p_glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    p_glTexImage2D(GL_TEXTURE_2D, 0, GL_LUMINANCE, 320, 240, 0, GL_LUMINANCE, GL_UNSIGNED_BYTE, NULL);
    p_glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    tex_src = texture(GL_NEAREST);
    p_glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 320, 240, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    tex_rows = texture(GL_NEAREST);
    p_glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, ROW_COLS * HD_MAX_LAYERS, 240, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    tex_pal = texture(GL_NEAREST);
    p_glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 128, 256, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    tex_dark = texture(GL_LINEAR);
    p_glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    p_glTexImage2D(GL_TEXTURE_2D, 0, GL_LUMINANCE, 320, 240, 0, GL_LUMINANCE, GL_UNSIGNED_BYTE, NULL);
    p_glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    tex_ramp = texture(GL_LINEAR);
    p_glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 256, HD_MAX_LAYERS, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    tex_pic = texture(GL_NEAREST);
    p_glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 320, 240, 0, GL_BGRA, GL_UNSIGNED_BYTE, NULL);
    tex_screen = texture(GL_LINEAR);
    tex_last = texture(GL_LINEAR);
    arts = calloc(SLOTS, sizeof *arts);
    mu = SDL_CreateMutex();
    cv = SDL_CreateCond();
    wait_load = getenv("KI2_HD_WAIT") != NULL;
    stats = getenv("KI2_HD_STATS") != NULL;
    budget = (size_t)(getenv("KI2_HD_BUDGET_MB") ? atoi(getenv("KI2_HD_BUDGET_MB")) : 1024) << 20;
    for (int i = 0; i < 4; i++) {   // several: a movie's frames are big and come quickly
        SDL_Thread *t = SDL_CreateThread(worker, "hd art", NULL);
        if (t) SDL_DetachThread(t);
    }
    ready_gl = true;
    return true;
}

static bool is_floor(int kind) { return kind == HD_FLOOR || kind == HD_FLAT || kind == HD_SHADE; }

// The picture for this frame's billboards that show the fight: the last
// HD frame if it was taken lately, else the game's own picture.
static bool screen_ready(void)
{
    if (screen_hd && screen_at + 2 >= frame) return true;
    static uint32_t px[320 * 240];
    const uint16_t *f = video_base();
    for (int p = 0; p < 320 * 240; p++) {
        uint32_t r = f[p] & 31, g = f[p] >> 5 & 31, b = f[p] >> 10 & 31;
        px[p] = (r * 255 / 31) << 16 | (g * 255 / 31) << 8 | b * 255 / 31;
    }
    p_glActiveTexture(GL_TEXTURE0);
    p_glBindTexture(GL_TEXTURE_2D, tex_screen);
    p_glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 320, 240, 0, GL_BGRA, GL_UNSIGNED_BYTE, px);
    screen_w = 320; screen_h = 240;
    screen_hd = false;
    return true;
}

/* A shaded floor's ramp, smoother: the game's colours have 5 bits, so a
   gentle ramp repeats each value for a few shades, then steps, and the
   floor shows bands. Each step goes evenly from one value to the next over
   RAMP_SOFT of the shorter run either side (at least a shade, as the
   texture's filtering gave), leaving the middle of each run as it was: at
   1 a steady ramp would be a straight line, at 0 the game's steps. A ramp
   ends where a colour jumps (the table goes on with other colours). */
#ifndef RAMP_SOFT
#define RAMP_SOFT 0.5f
#endif
static float ramp_soft = RAMP_SOFT;

static float step_half(int a, int b)
{
    float h = ramp_soft * (float)(a < b ? a : b) * 0.5f;
    return h > 0.5f ? h : 0.5f;
}

static void smooth_ramp(const uint16_t *c, int n, uint8_t (*out)[4])
{
    for (int s = 0, e; s < n; s = e) {
        for (e = s + 1; e < n; e++) {
            bool jump = false;
            for (int ch = 0; ch < 3; ch++) jump |= abs((c[e] >> 5 * ch & 31) - (c[e - 1] >> 5 * ch & 31)) > 2;
            if (jump) break;
        }
        for (int ch = 0; ch < 3; ch++) {
            int start[256], len[256], nr = 0;
            float val[256];
            for (int k = s, r; k < e; k = r) {
                int v = c[k] >> 5 * ch & 31;
                r = k + 1;
                while (r < e && (c[r] >> 5 * ch & 31) == v) r++;
                start[nr] = k; len[nr] = r - k; val[nr++] = v * 255.0f / 31;
            }
            for (int i = 0; i < nr; i++)
                for (int k = start[i]; k < start[i] + len[i]; k++) {
                    float v = val[i];
                    if (i > 0) {                    // the step into this run
                        float b = start[i] - 0.5f, h = step_half(len[i - 1], len[i]);
                        if (k < b + h) v = val[i - 1] + (val[i] - val[i - 1]) * (k - (b - h)) / (2 * h);
                    }
                    if (i + 1 < nr) {               // and out of it
                        float b = start[i + 1] - 0.5f, h = step_half(len[i], len[i + 1]);
                        if (k > b - h) v = val[i] + (val[i + 1] - val[i]) * (k - (b - h)) / (2 * h);
                    }
                    out[k][ch] = (uint8_t)(v + 0.5f);
                }
        }
        for (int k = s; k < e; k++) out[k][3] = 255;
    }
}

// The floor pieces' rows, 6 columns a layer: where each is in the texture,
// and its edges. Rows a piece doesn't have take the nearest that it does,
// for the mean between rows at its top and bottom.
static void upload_rows(void)
{
    static uint8_t px[240][ROW_COLS * HD_MAX_LAYERS][4];
    for (int i = 0; i < nbd; i++) {
        if (!bd_ready[i] || !is_floor(bds[i].kind)) continue;
        const int32_t *r = bds[i].rows_at;
        for (int part = 0; part < 2; part++) {      // columns 0-3 (the texture), 4-5 (the edges)
            int c0 = part ? 4 : 0, c1 = part ? 6 : 4, last = -1;
            for (int y = 0; y < 240; y++) {
                int from = r[ROW_COLS * y + c0] != INT32_MIN ? y : last;
                if (from < 0)
                    for (int k = y + 1; k < 240 && from < 0; k++) if (r[ROW_COLS * k + c0] != INT32_MIN) from = k;
                if (from < 0) break;
                if (r[ROW_COLS * y + c0] != INT32_MIN) last = y;
                for (int c = c0; c < c1; c++) {
                    uint32_t v = (uint32_t)r[ROW_COLS * from + c];
                    for (int b = 0; b < 4; b++) px[y][ROW_COLS * i + c][b] = (uint8_t)(v >> (8 * b));
                }
            }
        }
    }
    p_glBindTexture(GL_TEXTURE_2D, tex_rows);
    p_glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, ROW_COLS * HD_MAX_LAYERS, 240, GL_RGBA, GL_UNSIGNED_BYTE, px);
    // and the shaded ones' colours, a row a layer
    static uint8_t ramps[HD_MAX_LAYERS][256][4];
    bool any = false;
    for (int i = 0; i < nbd; i++) {
        if (!bd_ready[i] || bds[i].kind != HD_SHADE) continue;
        smooth_ramp(bds[i].ramp_at, bds[i].ramp_n, ramps[i]);
        any = true;
    }
    if (any) {
        p_glBindTexture(GL_TEXTURE_2D, tex_ramp);
        p_glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 256, nbd, GL_RGBA, GL_UNSIGNED_BYTE, ramps);
    }
}

static int clamp255(int v) { return v < 0 ? 0 : v > 255 ? 255 : v; }

bool hd_gl_prepare(uint32_t *picture)
{
    if (!ready_gl) return false;
    frame++;
    uploads = 0;
    static int16_t bd_src[320 * 240 * 2];
    nitems = hd_prepare(picture, cover, items, MAX_ITEMS, ready, bd_mask, bd_src, bd_dark, bds, &nbd);
    int nready = 0;
    bool floors = false;
    screen_used = false;
    for (int i = 0; i < nbd; i++) {
        // a frozen frame or a fade: from the HD frame of the picture it was
        // made from
        bool kept = bds[i].kind == HD_FROZEN || bds[i].kind == HD_FADE;
        bd_ready[i] = bds[i].kind == HD_FLAT || bds[i].kind == HD_SHADE ||
                      (kept ? last_w && last_seq == bds[i].hash :
                       bds[i].kind == HD_SCREEN ? screen_used || (screen_used = screen_ready()) :
                       ready_art(bds[i].hash, NULL, bds[i].width, bds[i].rows, bds[i].kind == HD_FLOOR));
        nready += bd_ready[i];
        floors |= bd_ready[i] && is_floor(bds[i].kind);
    }
    keep = (game.fbcopy || game.fade) && nready ? hd_keep_seq() : 0;
    if (!wait_load) {               // the next frames of a movie, ahead (after this
                                    // frame's, which come first)
        uint64_t next[48];
        int nw[48], nh[48], n = hd_upcoming(next, nw, nh, 48);
        for (int i = 0; i < n; i++) ready_art(next[i], NULL, nw[i], nh[i], false);
    }
    if (stats && frame % 120 == 0)
        fprintf(stderr, "hd: frame %llu, %d sprites and %d backdrops drawn in HD, %zu MB of art on the GPU\n",
                (unsigned long long)frame, nitems, nready, resident >> 20);
    // a layer whose art isn't there yet shows as the game drew it: nothing
    // else draws over it either; nor does any under a fade without its frame
    bool lost = false;
    for (int i = 0; i < nbd; i++) lost |= bds[i].kind == HD_FADE && !bd_ready[i];
    for (int p = 0; p < 320 * 240 && nready < nbd; p++)
        if (bd_mask[p] && (lost || !bd_ready[bd_mask[p] - 1])) {
            if (why) why[p] = HD_WHY_LAYER_NO_ART;
            bd_mask[p] = 0;
        }
    if (nready) {
        p_glActiveTexture(GL_TEXTURE0);
        p_glBindTexture(GL_TEXTURE_2D, tex_mask);
        p_glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
        p_glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 320, 240, GL_LUMINANCE, GL_UNSIGNED_BYTE, bd_mask);
        p_glBindTexture(GL_TEXTURE_2D, tex_dark);
        if (!layer_shadows) memset(bd_dark, 0, sizeof bd_dark);    // the effects darken them
        p_glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 320, 240, GL_LUMINANCE, GL_UNSIGNED_BYTE, bd_dark);
        p_glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
        static uint8_t src[320 * 240][4];
        for (int p = 0; p < 320 * 240; p++) {
            uint16_t x = (uint16_t)bd_src[2 * p], y = (uint16_t)bd_src[2 * p + 1];
            src[p][0] = (uint8_t)x; src[p][1] = (uint8_t)(x >> 8); src[p][2] = (uint8_t)y; src[p][3] = (uint8_t)(y >> 8);
        }
        p_glBindTexture(GL_TEXTURE_2D, tex_src);
        p_glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 320, 240, GL_RGBA, GL_UNSIGNED_BYTE, src);
        if (floors) upload_rows();
    } else nbd = 0;
    if (!nitems) { evict(); return nbd > 0; }
    static uint8_t pal[256][128][4];
    for (int k = 0; k < nitems; k++) {
        const art_t *a = slot(items[k].hash);
        if (items[k].text || items[k].pic) continue;    // no palette
        for (int c = 0; c < 128 && items[k].glow; c++) {
            uint16_t v = items[k].palette[c];
            for (int ch = 0; ch < 3; ch++) pal[k][c][ch] = (uint8_t)(((v >> 5 * ch & 31) * 255 + 15) / 31);
            pal[k][c][3] = 255;
        }
        for (int c = 0; c < 128 && !items[k].glow; c++) {
            uint16_t v = items[k].palette[c], r = a->ref[c];
            int d[3] = { (v & 31) - (r & 31), (v >> 5 & 31) - (r >> 5 & 31), (v >> 10 & 31) - (r >> 10 & 31) };
            for (int ch = 0; ch < 3; ch++) pal[k][c][ch] = (uint8_t)clamp255((int)(127.5 + d[ch] * 127.5 / 31.0));
            pal[k][c][3] = 255;
        }
    }
    p_glActiveTexture(GL_TEXTURE0);
    p_glBindTexture(GL_TEXTURE_2D, tex_pal);
    p_glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 128, nitems, GL_RGBA, GL_UNSIGNED_BYTE, pal);
    p_glBindTexture(GL_TEXTURE_2D, tex_cover);
    p_glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    p_glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 320, 240, GL_LUMINANCE, GL_UNSIGNED_BYTE, cover);
    p_glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    evict();
    return true;
}

// A billboard showing the fight.
// A billboard showing the fight, or a frozen frame.
static void draw_screen(const hd_backdrop_t *b)
{
    bool fz = b->kind == HD_FROZEN;
    p_glUseProgram(prog_screen);
    p_glUniform1f(p_glGetUniformLocation(prog_screen, "layer"), (GLfloat)b->layer);
    p_glUniform1f(p_glGetUniformLocation(prog_screen, "flip"), fz || screen_hd ? 1.0f : 0.0f);
    p_glUniform1f(p_glGetUniformLocation(prog_screen, "darker"), b->darker);
    p_glUniform3f(p_glGetUniformLocation(prog_screen, "sub"), b->sub[0] / 31.0f, b->sub[1] / 31.0f, b->sub[2] / 31.0f);
    p_glUniform4f(p_glGetUniformLocation(prog_screen, "screen"), b->screen[0], b->screen[1], b->screen[2], b->screen[3]);
    p_glActiveTexture(GL_TEXTURE1);
    p_glBindTexture(GL_TEXTURE_2D, tex_src);
    p_glActiveTexture(GL_TEXTURE0);
    p_glBindTexture(GL_TEXTURE_2D, fz ? tex_last : tex_screen);
    const GLfloat pos[8] = { (GLfloat)b->x0, (GLfloat)b->y1, (GLfloat)b->x1, (GLfloat)b->y1, (GLfloat)b->x0, (GLfloat)b->y0, (GLfloat)b->x1, (GLfloat)b->y0 };
    p_glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, pos);
    p_glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
}

static void draw_layer(int i, bool edges)
{
    const hd_backdrop_t *b = &bds[i];
    if (b->kind == HD_SCREEN || b->kind == HD_FROZEN) { draw_screen(b); return; }
    GLuint pr = b->kind == HD_FLOOR ? prog_floor : b->kind == HD_FLAT ? prog_flat : b->kind == HD_SHADE ? prog_shade : prog_bd;
    p_glUseProgram(pr);
    p_glUniform1f(p_glGetUniformLocation(pr, "layer"), (GLfloat)b->layer);
    p_glUniform3f(p_glGetUniformLocation(pr, "sub"), b->sub[0] / 31.0f, b->sub[1] / 31.0f, b->sub[2] / 31.0f);
    p_glActiveTexture(GL_TEXTURE1);
    p_glBindTexture(GL_TEXTURE_2D, b->kind == HD_PICTURE ? tex_src : tex_rows);
    if (b->kind == HD_SHADE) {
        p_glActiveTexture(GL_TEXTURE0);
        p_glBindTexture(GL_TEXTURE_2D, tex_ramp);
        p_glUniform3f(p_glGetUniformLocation(pr, "plane"), b->plane[0], b->plane[1], b->plane[2]);
        p_glUniform1f(p_glGetUniformLocation(pr, "rampn"), (GLfloat)b->ramp_n);
        p_glUniform1f(p_glGetUniformLocation(pr, "ramprow"), (i + 0.5f) / HD_MAX_LAYERS);
    } else if (b->kind != HD_FLAT) {
        p_glActiveTexture(GL_TEXTURE0);
        p_glBindTexture(GL_TEXTURE_2D, slot(b->hash)->art);
        p_glUniform2f(p_glGetUniformLocation(pr, "size"), (GLfloat)b->width, (GLfloat)b->rows);
    }
    if (pr == prog_bd) {
        bool rim = b->rim_y1 > b->rim_y0;
        p_glUniform4f(p_glGetUniformLocation(pr, "rim"), (GLfloat)b->rim_y0, (GLfloat)b->rim_y1, b->rim_at[0], b->rim_at[1]);
        p_glUniform1f(p_glGetUniformLocation(pr, "other"), rim ? (GLfloat)b->rim_with : -1.0f);
        p_glUniform1f(p_glGetUniformLocation(pr, "keyed"), rim && b->keyed ? 1.0f : 0.0f);
    }
    GLfloat x0 = (GLfloat)b->x0, x1 = (GLfloat)b->x1;
    if (b->kind != HD_PICTURE) {
        p_glUniform1f(p_glGetUniformLocation(pr, "edges"), edges ? 1.0f : 0.0f);
        p_glUniform1f(p_glGetUniformLocation(pr, "base"), (GLfloat)(ROW_COLS * i));
        p_glUniform1f(p_glGetUniformLocation(pr, "width"), (GLfloat)(ROW_COLS * HD_MAX_LAYERS));
        p_glUniform4f(p_glGetUniformLocation(pr, "clip"), x0, (GLfloat)b->y0, x1, (GLfloat)b->y1);
        if (edges) { x0 -= 1; x1 += 1; }            // its edges may be a little outside its pixels
    }
    if (b->kind == HD_FLAT) {
        uint16_t c = b->colour;
        p_glUniform3f(p_glGetUniformLocation(pr, "colour"), (c & 31) / 31.0f, (c >> 5 & 31) / 31.0f, (c >> 10 & 31) / 31.0f);
    }
    const GLfloat pos[8] = { x0, (GLfloat)b->y1, x1, (GLfloat)b->y1, x0, (GLfloat)b->y0, x1, (GLfloat)b->y0 };
    p_glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, pos);
    p_glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
}

static void draw_added(const hd_backdrop_t *b)
{
    p_glUseProgram(prog_add);
    p_glEnable(GL_BLEND);
    p_glBlendFunc(GL_ONE, GL_ONE);
    p_glActiveTexture(GL_TEXTURE0);
    p_glBindTexture(GL_TEXTURE_2D, slot(b->hash)->art);
    p_glUniform4f(p_glGetUniformLocation(prog_add, "rect"), (GLfloat)b->x0, (GLfloat)b->y0, (GLfloat)b->width, (GLfloat)b->rows);
    p_glUniform1f(p_glGetUniformLocation(prog_add, "below"), b->before ? (GLfloat)b->layer : 256.0f);
    p_glUniform3f(p_glGetUniformLocation(prog_add, "sub"), b->sub[0] / 31.0f, b->sub[1] / 31.0f, b->sub[2] / 31.0f);
    const GLfloat pos[8] = { (GLfloat)b->x0, (GLfloat)b->y1, (GLfloat)b->x1, (GLfloat)b->y1, (GLfloat)b->x0, (GLfloat)b->y0, (GLfloat)b->x1, (GLfloat)b->y0 };
    p_glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, pos);
    p_glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    p_glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
}

static void draw_fade(const hd_backdrop_t *b)
{
    p_glUseProgram(prog_fade);
    p_glEnable(GL_BLEND);
    p_glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    p_glActiveTexture(GL_TEXTURE0);
    p_glBindTexture(GL_TEXTURE_2D, tex_last);
    p_glUniform1f(p_glGetUniformLocation(prog_fade, "share"), b->share);
    static const GLfloat pos[8] = { 0, 240, 320, 240, 0, 0, 320, 0 };
    p_glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, pos);
    p_glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
}

static void draw_backdrops(void)
{
    p_glActiveTexture(GL_TEXTURE3);
    p_glBindTexture(GL_TEXTURE_2D, tex_dark);
    p_glActiveTexture(GL_TEXTURE2);
    p_glBindTexture(GL_TEXTURE_2D, tex_mask);
    p_glDisable(GL_BLEND);
    p_glEnableVertexAttribArray(0);
    p_glDisableVertexAttribArray(1);
    p_glVertexAttrib4f(1, 0, 0, 0, 1);
    for (int i = 0; i < nbd; i++)
        if (bd_ready[i] && bds[i].kind != HD_ADD && bds[i].kind != HD_FADE) draw_layer(i, false);
    for (int i = 0; i < nbd; i++)                   // the floor's straight edges
        if (bd_ready[i] && is_floor(bds[i].kind)) draw_layer(i, true);
    for (int i = 0; i < nbd; i++)                   // pictures added over them
        if (bd_ready[i] && bds[i].kind == HD_ADD) draw_added(&bds[i]);
    for (int i = 0; i < nbd; i++)                   // the picture they fade in from
        if (bd_ready[i] && bds[i].kind == HD_FADE) draw_fade(&bds[i]);
    p_glDisable(GL_BLEND);
    p_glActiveTexture(GL_TEXTURE0);
}

static void draw_text(const hd_item_t *it, const art_t *a)
{
    p_glUseProgram(prog_text);
    p_glActiveTexture(GL_TEXTURE0);
    p_glBindTexture(GL_TEXTURE_2D, a->art);
    p_glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    uint16_t c = it->palette[0];
    p_glUniform3f(p_glGetUniformLocation(prog_text, "colour"), (c & 31) / 31.0f, (c >> 5 & 31) / 31.0f, (c >> 10 & 31) / 31.0f);
    p_glUniform1f(p_glGetUniformLocation(prog_text, "order"), (GLfloat)it->order);
    p_glUniform1f(p_glGetUniformLocation(prog_text, "fade"), (GLfloat)it->palette[1]);
    p_glUniform1f(p_glGetUniformLocation(prog_text, "black"), it->palette[2] ? 1.0f : 0.0f);
    p_glUniform4f(p_glGetUniformLocation(prog_text, "clip"), (GLfloat)it->clip_x0, (GLfloat)it->clip_y0, (GLfloat)it->clip_x1, (GLfloat)it->clip_y1);
    static const GLfloat tc[8] = { 0, 1, 1, 1, 0, 0, 1, 0 };
    p_glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 0, tc);
    for (int s = 1; s >= 0; s--) {                  // its shadow, then it
        GLfloat dx = s ? 3.0f : 0.0f, dy = s ? 2.0f : 0.0f;
        const GLfloat pos[8] = { it->x0 + dx, it->y1 + dy, it->x1 + dx, it->y1 + dy, it->x0 + dx, it->y0 + dy, it->x1 + dx, it->y0 + dy };
        p_glUniform1f(p_glGetUniformLocation(prog_text, "shadow"), (GLfloat)s);
        p_glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, pos);
        p_glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    }
}

void hd_gl_draw_layers(void)
{
    if (ready_gl && nbd) draw_backdrops();
}

void hd_gl_draw_sprites(void)
{
    if (!ready_gl || !nitems) return;
    p_glUseProgram(prog);
    p_glActiveTexture(GL_TEXTURE2);
    p_glBindTexture(GL_TEXTURE_2D, tex_cover);
    p_glActiveTexture(GL_TEXTURE3);
    p_glBindTexture(GL_TEXTURE_2D, tex_pal);
    p_glEnable(GL_BLEND);
    p_glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    GLint u_order = p_glGetUniformLocation(prog, "order"), u_row = p_glGetUniformLocation(prog, "row");
    GLint u_clip = p_glGetUniformLocation(prog, "clip"), u_opacity = p_glGetUniformLocation(prog, "opacity");
    GLint u_glow = p_glGetUniformLocation(prog, "glow"), u_isz = p_glGetUniformLocation(prog, "isz");
    GLint u_own = p_glGetUniformLocation(prog, "own");
    p_glEnableVertexAttribArray(0);
    p_glEnableVertexAttribArray(1);
    for (int k = 0; k < nitems; k++) {
        const hd_item_t *it = &items[k];
        const art_t *a = slot(it->hash);
        if (it->text) {
            draw_text(it, a);
            p_glUseProgram(prog);
            continue;
        }
        p_glActiveTexture(GL_TEXTURE0);
        p_glBindTexture(GL_TEXTURE_2D, a->art);
        p_glActiveTexture(GL_TEXTURE1);
        p_glBindTexture(GL_TEXTURE_2D, a->idx ? a->idx : a->art);    // a picture has none: any texture, unread
        p_glUniform1f(u_order, (GLfloat)it->order);
        p_glUniform1f(u_opacity, it->translucent ? 0.5f : 1.0f);
        p_glUniform1f(u_glow, it->glow ? 1.0f : 0.0f);
        p_glUniform1f(u_own, it->pic ? 1.0f : 0.0f);
        p_glUniform2f(u_isz, (GLfloat)(a->iw > 0 ? a->iw : 1), (GLfloat)(a->ih > 0 ? a->ih : 1));
        p_glBlendFunc(GL_SRC_ALPHA, it->glow ? GL_ONE : GL_ONE_MINUS_SRC_ALPHA);
        p_glUniform1f(u_row, (k + 0.5f) / 256.0f);
        p_glUniform4f(u_clip, (GLfloat)it->clip_x0, (GLfloat)it->clip_y0, (GLfloat)it->clip_x1, (GLfloat)it->clip_y1);
        const GLfloat pos[8] = { it->x0, it->y1, it->x1, it->y1, it->x0, it->y0, it->x1, it->y0 };
        GLfloat l = it->mirrored ? 1.0f : 0.0f, r = 1.0f - l, t = 0.0f, b = 1.0f;
        if (it->pic) {                              // its art wraps round as a backdrop's: not at its edges
            l = 0.5f / (GLfloat)a->w; r = 1.0f - l; t = 0.5f / (GLfloat)a->h; b = 1.0f - t;
        }
        const GLfloat tc[8] = { l, b, r, b, l, t, r, t };
        p_glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, pos);
        p_glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 0, tc);
        p_glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    }
    p_glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    p_glDisableVertexAttribArray(1);
    p_glActiveTexture(GL_TEXTURE0);
}

void hd_gl_draw(void)
{
    hd_gl_draw_layers();
    hd_gl_draw_sprites();
}

bool hd_gl_capture(void)
{
    if (!ready_gl) return false;
    GLint vp[4];
    p_glGetIntegerv(GL_VIEWPORT, vp);
    p_glActiveTexture(GL_TEXTURE0);
    if (keep) {                     // what the game may freeze next
        p_glBindTexture(GL_TEXTURE_2D, tex_last);
        if (last_w != vp[2] || last_h != vp[3]) {
            p_glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, vp[2], vp[3], 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
            last_w = vp[2]; last_h = vp[3];
        }
        p_glCopyTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, vp[0], vp[1], vp[2], vp[3]);
        last_seq = keep;
    }
    if (!screen_used) return false;
    p_glBindTexture(GL_TEXTURE_2D, tex_screen);
    if (screen_w != vp[2] || screen_h != vp[3]) {
        p_glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, vp[2], vp[3], 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
        screen_w = vp[2]; screen_h = vp[3];
    }
    p_glCopyTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, vp[0], vp[1], vp[2], vp[3]);
    bool again = !screen_hd;
    screen_hd = true;
    screen_at = frame;
    return again;
}

void hd_gl_layer_shadows(bool on) { layer_shadows = on; }

// An offscreen framebuffer of w x h to draw into, bound (false: none).
static bool offscreen(GLuint *fbo, GLuint *tex, int w, int h)
{
    *tex = texture(GL_NEAREST);
    p_glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    p_glGenFramebuffers(1, fbo);
    p_glBindFramebuffer(GL_FRAMEBUFFER, *fbo);
    p_glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, *tex, 0);
    return p_glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
}

static void offscreen_end(GLuint fbo, GLuint tex)
{
    p_glBindFramebuffer(GL_FRAMEBUFFER, 0);
    p_glDeleteFramebuffers(1, &fbo);
    p_glDeleteTextures(1, &tex);
}

// The picture (xrgb 320x240) with the HD art over it, 4:3 in the middle of
// the bound w x h framebuffer, read into px (bottom row first).
static void render(const uint32_t *pic, int w, int h, uint32_t *px)
{
    int vh = h, vw = h * 4 / 3;
    if (vw > w) { vw = w; vh = w * 3 / 4; }
    p_glViewport(0, 0, w, h);
    p_glClearColor(0, 0, 0, 1);
    p_glClear(GL_COLOR_BUFFER_BIT);
    p_glViewport((w - vw) / 2, (h - vh) / 2, vw, vh);
    static const GLfloat quad[] = { -1, -1, 1, -1, -1, 1, 1, 1 };
    p_glActiveTexture(GL_TEXTURE0);
    p_glBindTexture(GL_TEXTURE_2D, tex_pic);
    p_glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 320, 240, GL_BGRA, GL_UNSIGNED_BYTE, pic);
    p_glUseProgram(prog_copy);
    p_glDisable(GL_BLEND);
    p_glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, quad);
    p_glEnableVertexAttribArray(0);
    p_glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    hd_gl_draw();
    if (hd_gl_capture()) {          // billboards that show the fight: from this frame, in HD
        p_glUseProgram(prog_copy);
        p_glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, quad);
        p_glEnableVertexAttribArray(0);
        p_glDisableVertexAttribArray(1);
        p_glActiveTexture(GL_TEXTURE0);
        p_glBindTexture(GL_TEXTURE_2D, tex_pic);
        p_glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
        hd_gl_draw();
    }
    p_glReadPixels(0, 0, w, h, GL_BGRA, GL_UNSIGNED_BYTE, px);
}

bool hd_gl_shot(const char *path, int w, int h)
{
    static uint32_t pic[320 * 240];
    if (!hd_gl_init()) return false;
    wait_load = true;               // every sprite's art, now
    hd_gl_prepare(pic);
    GLuint fbo, tex;
    bool ok = offscreen(&fbo, &tex, w, h);
    if (ok) {
        uint32_t *px = malloc((size_t)w * h * 4), *flip = malloc((size_t)w * h * 4);
        render(pic, w, h, px);
        for (int y = 0; y < h; y++) memcpy(&flip[(size_t)y * w], &px[(size_t)(h - 1 - y) * w], (size_t)w * 4);
        ok = png_write(path, flip, w, h);
        free(px);
        free(flip);
    }
    offscreen_end(fbo, tex);
    return ok;
}

bool hd_gl_native(const char *path, int *count)
{
    static const uint32_t colour[HD_WHY_N] = {
        0, 0xff0000, 0x0078ff, 0x00dcff, 0x00ff00, 0x8080ff, 0xff8000, 0xffdc00, 0xff00ff, 0xffffff,
    };
    static const uint32_t key[2] = { 0x01fe03, 0xfd0bf9 };     // far apart in every colour
    static uint32_t pic[320 * 240], flat[320 * 240], px[2][640 * 480], out[640 * 480];
    static uint8_t w[320 * 240];
    memset(count, 0, sizeof(int) * HD_WHY_N);
    if (!hd_gl_init()) return false;
    wait_load = true;
    why = w;
    hd_explain(w);
    hd_gl_prepare(pic);
    hd_explain(why = NULL);
    GLuint fbo, tex;
    bool ok = offscreen(&fbo, &tex, 640, 480);
    for (int s = 0; ok && s < 2; s++) {
        for (int p = 0; p < 320 * 240; p++) flat[p] = key[s];
        render(flat, 640, 480, px[s]);
    }
    offscreen_end(fbo, tex);
    if (!ok) return false;
    const uint16_t *f = video_base();
    for (int y = 0; y < 240; y++)
        for (int x = 0; x < 320; x++) {
            int p = y * 320 + x, d = 0, span = 0;
            uint32_t a = px[0][(479 - 2 * y) * 640 + 2 * x + 1], b = px[1][(479 - 2 * y) * 640 + 2 * x + 1];
            for (int c = 0; c < 24; c += 8) {
                d += abs((int)(a >> c & 255) - (int)(b >> c & 255));
                span += abs((int)(key[0] >> c & 255) - (int)(key[1] >> c & 255));
            }
            // more than half the game's pixel shows, and isn't black
            bool native = 2 * d > span && ((pic[p] >> 16 & 255) > 24 || (pic[p] >> 8 & 255) > 24 || (pic[p] & 255) > 24);
            uint16_t v = f[p];
            uint32_t rgb[3] = { (v & 31) * 255u / 31, (v >> 5 & 31) * 255u / 31, (v >> 10 & 31) * 255u / 31 }, o = 0;
            for (int c = 0; c < 3; c++) {
                uint32_t k = colour[w[p]] >> (16 - 8 * c) & 255;
                o |= (native ? (rgb[c] + 2 * k) / 3 : rgb[c] * 2 / 5) << (16 - 8 * c);
            }
            if (native) count[w[p]]++;
            out[2 * y * 640 + 2 * x] = out[2 * y * 640 + 2 * x + 1] = o;
            out[(2 * y + 1) * 640 + 2 * x] = out[(2 * y + 1) * 640 + 2 * x + 1] = o;
        }
    return png_write(path, out, 640, 480);
}
