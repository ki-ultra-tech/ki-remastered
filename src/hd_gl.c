// HD sprites, the OpenGL side: loading the art and drawing it (see hd.h).
#include "hd.h"
#include "gl_funcs.h"
#include "png.h"
#include "third_party/stb_image.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SLOTS 32768                 // every sprite seen this session
#define MAX_ITEMS 250
#define QN 1024
#define UPLOADS_PER_FRAME 6         // more wait for the next frame

enum { A_NONE, A_LOADING, A_DECODED, A_READY, A_MISSING };

typedef struct {
    uint64_t hash;
    int state, w, h;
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
static bool ready_gl, wait_load, stats;
static size_t budget, resident;
static uint64_t frame;
static int uploads;

static GLuint prog, prog_copy, tex_cover, tex_pal, tex_pic;
static uint8_t cover[320 * 240];
static hd_item_t items[MAX_ITEMS];
static int nitems;

static art_t *slot(uint64_t hash)
{
    uint32_t i = (uint32_t)(hash >> 49) & (SLOTS - 1);
    while (arts[i].hash && arts[i].hash != hash) i = (i + 1) & (SLOTS - 1);
    return &arts[i];
}

// The art and its palette from the pack; either NULL if missing.
static void load(uint64_t hash, uint8_t **rgba, uint16_t **ref, int *w, int *h)
{
    char path[1200];
    snprintf(path, sizeof path, "%s/%016llx.png", hd_pack_dir(), (unsigned long long)hash);
    int n;
    *rgba = stbi_load(path, w, h, &n, 4);
    snprintf(path, sizeof path, "%s/%016llx.pal", hd_pack_dir(), (unsigned long long)hash);
    *ref = malloc(256);
    FILE *f = fopen(path, "rb");
    if (!f || fread(*ref, 1, 256, f) != 256) { free(*ref); *ref = NULL; }
    if (f) fclose(f);
}

static int worker(void *u)
{
    (void)u;
    for (;;) {
        SDL_LockMutex(mu);
        while (qhead == qtail) SDL_CondWait(cv, mu);
        art_t *a = &arts[queue[qhead++ % QN]];
        uint64_t hash = a->hash;
        SDL_UnlockMutex(mu);
        uint8_t *px; uint16_t *ref; int w = 0, h = 0;
        load(hash, &px, &ref, &w, &h);
        SDL_LockMutex(mu);
        a->rgba = px; a->ref = ref; a->w = w; a->h = h;
        a->state = px && ref ? A_DECODED : A_MISSING;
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
    a->art = texture(GL_LINEAR_MIPMAP_LINEAR);
    p_glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, a->w, a->h, 0, GL_RGBA, GL_UNSIGNED_BYTE, a->rgba);
    p_glGenerateMipmap(GL_TEXTURE_2D);
    a->idx = texture(GL_NEAREST);
    p_glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    p_glTexImage2D(GL_TEXTURE_2D, 0, GL_LUMINANCE, w, h, 0, GL_LUMINANCE, GL_UNSIGNED_BYTE, index);
    p_glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    a->bytes = (size_t)a->w * a->h * 16 / 3 + (size_t)w * h;    // with mipmaps
    resident += a->bytes;
    stbi_image_free(a->rgba);
    a->rgba = NULL;
    a->state = A_READY;
    uploads++;
}

// hd_prepare asks: is this sprite's art ready to draw? Starts loading it if not.
static bool ready(uint64_t hash, const uint8_t *index, int w, int h)
{
    SDL_LockMutex(mu);
    art_t *a = slot(hash);
    if (!a->hash) { a->hash = hash; a->state = A_NONE; }
    int st = a->state;
    if (st == A_NONE && !wait_load) {
        if (qtail - qhead < QN) { a->state = A_LOADING; queue[qtail++ % QN] = (int)(a - arts); SDL_CondSignal(cv); }
        st = A_LOADING;
    }
    SDL_UnlockMutex(mu);
    if (st == A_NONE) {             // wait_load: here and now
        load(hash, &a->rgba, &a->ref, &a->w, &a->h);
        if (!a->rgba || !a->ref) { stbi_image_free(a->rgba); free(a->ref); a->rgba = NULL; a->ref = NULL; a->state = A_MISSING; return false; }
        st = a->state = A_DECODED;
    }
    if (st == A_DECODED && (wait_load || uploads < UPLOADS_PER_FRAME)) {
        // the art must have the sprite's shape, or it's from another pack
        if ((long)a->w * h != (long)a->h * w || a->w < w) {
            fprintf(stderr, "hd: %016llx.png is %dx%d, the sprite %dx%d: not used\n", (unsigned long long)hash, a->w, a->h, w, h);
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

// Over the budget: let go of the art drawn longest ago (not this frame's).
static void evict(void)
{
    while (resident > budget) {
        art_t *old = NULL;
        for (int i = 0; i < SLOTS; i++)
            if (arts[i].state == A_READY && arts[i].used < frame && (!old || arts[i].used < old->used)) old = &arts[i];
        if (!old) return;
        p_glDeleteTextures(1, &old->art);
        p_glDeleteTextures(1, &old->idx);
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
// hidden outside the clip and where something drawn later covers it.
static const char *fs_hd =
    "#version 120\n"
    "uniform sampler2D art, idx, cover, pal;\n"
    "uniform float order, row;\n"
    "uniform vec4 clip;\n"
    "varying vec2 tc, pic;\n"
    "void main() {\n"
    "    if (pic.x < clip.x || pic.x >= clip.z || pic.y < clip.y || pic.y >= clip.w) discard;\n"
    "    if (texture2D(cover, pic / vec2(320.0, 240.0)).r * 255.0 > order + 0.5) discard;\n"
    "    vec4 c = texture2D(art, tc);\n"
    "    float i = texture2D(idx, tc).r * 255.0;\n"
    "    if (i < 127.5) c.rgb += texture2D(pal, vec2((floor(i + 0.5) + 0.5) / 128.0, row)).rgb * 2.0 - 1.0;\n"
    "    gl_FragColor = vec4(clamp(c.rgb, 0.0, 1.0), c.a);\n"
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
    if (!(prog = program(vs_hd, fs_hd)) || !(prog_copy = program(vs_copy, fs_copy))) return false;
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
    tex_pal = texture(GL_NEAREST);
    p_glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 128, 256, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    tex_pic = texture(GL_NEAREST);
    p_glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 320, 240, 0, GL_BGRA, GL_UNSIGNED_BYTE, NULL);
    arts = calloc(SLOTS, sizeof *arts);
    mu = SDL_CreateMutex();
    cv = SDL_CreateCond();
    wait_load = getenv("KI2_HD_WAIT") != NULL;
    stats = getenv("KI2_HD_STATS") != NULL;
    budget = (size_t)(getenv("KI2_HD_BUDGET_MB") ? atoi(getenv("KI2_HD_BUDGET_MB")) : 1024) << 20;
    SDL_Thread *t = SDL_CreateThread(worker, "hd art", NULL);
    if (t) SDL_DetachThread(t);
    ready_gl = true;
    return true;
}

static int clamp255(int v) { return v < 0 ? 0 : v > 255 ? 255 : v; }

bool hd_gl_prepare(uint32_t *picture)
{
    if (!ready_gl) return false;
    frame++;
    uploads = 0;
    nitems = hd_prepare(picture, cover, items, MAX_ITEMS, ready);
    if (stats && frame % 120 == 0)
        fprintf(stderr, "hd: frame %llu, %d drawn in HD, %zu MB of art on the GPU\n", (unsigned long long)frame, nitems, resident >> 20);
    if (!nitems) return false;
    static uint8_t pal[256][128][4];
    for (int k = 0; k < nitems; k++) {
        const art_t *a = slot(items[k].hash);
        for (int c = 0; c < 128; c++) {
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

void hd_gl_draw(void)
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
    GLint u_clip = p_glGetUniformLocation(prog, "clip");
    p_glEnableVertexAttribArray(0);
    p_glEnableVertexAttribArray(1);
    for (int k = 0; k < nitems; k++) {
        const hd_item_t *it = &items[k];
        const art_t *a = slot(it->hash);
        p_glActiveTexture(GL_TEXTURE0);
        p_glBindTexture(GL_TEXTURE_2D, a->art);
        p_glActiveTexture(GL_TEXTURE1);
        p_glBindTexture(GL_TEXTURE_2D, a->idx);
        p_glUniform1f(u_order, (GLfloat)it->order);
        p_glUniform1f(u_row, (k + 0.5f) / 256.0f);
        p_glUniform4f(u_clip, (GLfloat)it->clip_x0, (GLfloat)it->clip_y0, (GLfloat)it->clip_x1, (GLfloat)it->clip_y1);
        const GLfloat pos[8] = { it->x0, it->y1, it->x1, it->y1, it->x0, it->y0, it->x1, it->y0 };
        GLfloat l = it->mirrored ? 1.0f : 0.0f, r = 1.0f - l;
        const GLfloat tc[8] = { l, 1, r, 1, l, 0, r, 0 };
        p_glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, pos);
        p_glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 0, tc);
        p_glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    }
    p_glDisableVertexAttribArray(1);
    p_glActiveTexture(GL_TEXTURE0);
}

bool hd_gl_shot(const char *path, int w, int h)
{
    static uint32_t pic[320 * 240];
    if (!hd_gl_init()) return false;
    wait_load = true;               // every sprite's art, now
    hd_gl_prepare(pic);
    GLuint fbo, tex = texture(GL_NEAREST);
    p_glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    p_glGenFramebuffers(1, &fbo);
    p_glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    p_glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex, 0);
    bool ok = p_glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
    if (ok) {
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
        uint32_t *px = malloc((size_t)w * h * 4), *flip = malloc((size_t)w * h * 4);
        p_glReadPixels(0, 0, w, h, GL_BGRA, GL_UNSIGNED_BYTE, px);
        for (int y = 0; y < h; y++) memcpy(&flip[(size_t)y * w], &px[(size_t)(h - 1 - y) * w], (size_t)w * 4);
        ok = png_write(path, flip, w, h);
        free(px);
        free(flip);
    }
    p_glBindFramebuffer(GL_FRAMEBUFFER, 0);
    p_glDeleteFramebuffers(1, &fbo);
    p_glDeleteTextures(1, &tex);
    return ok;
}
