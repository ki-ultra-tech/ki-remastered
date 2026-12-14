// Lighting and effects, the OpenGL side (see fx.h): the glow blurred at
// three sizes offscreen and added over the picture; light from the glows
// and soft shadows blended into it.
#include "fx.h"
#include "config.h"
#include "gl_funcs.h"
#include "hd.h"
#include "mem.h"
#include "png.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { LEVELS = 3 };                // the glow's blurs: 320x240, 160x120, 80x60

static bool ready_gl, failed;
static GLuint prog_blur, prog_glow, prog_light, prog_shadow, prog_copy;
static GLuint tex_glow, tex_mask, tex_dark, tex_pic;
static GLuint fbo[LEVELS][2], tex_lv[LEVELS][2];    // [1]: the blur across, [0]: then down
static GLuint fbo_dark[2][2], tex_soft[2][2];     // shadows a little and a lot blurred
static fx_frame_t fr;
static bool do_glow, do_light, do_dark;

static const char *vs_quad =
    "#version 120\n"
    "attribute vec2 pos;\n"
    "varying vec2 uv;\n"
    "void main() { uv = vec2(pos.x * 0.5 + 0.5, 0.5 - pos.y * 0.5); gl_Position = vec4(pos, 0.0, 1.0); }\n";

// One way of a Gaussian blur, sigma in texels of the target, into a
// framebuffer: its rows count from the bottom, so the source's are read
// that way too, and every texture keeps the picture's top row first.
static const char *fs_blur =
    "#version 120\n"
    "uniform sampler2D tex;\n"
    "uniform vec2 dir;\n"
    "uniform float sigma;\n"
    "varying vec2 uv;\n"
    "void main() {\n"
    "    vec2 at = vec2(uv.x, 1.0 - uv.y);\n"
    "    vec4 s = vec4(0.0);\n"
    "    float w = 0.0;\n"
    "    for (int i = -6; i <= 6; i++) {\n"
    "        float k = exp(-float(i * i) / (2.0 * sigma * sigma));\n"
    "        s += texture2D(tex, at + dir * float(i)) * k;\n"
    "        w += k;\n"
    "    }\n"
    "    gl_FragColor = s / w;\n"
    "}\n";

// The glow: the three blurs, near and bright to wide and faint.
static const char *fs_glow =
    "#version 120\n"
    "uniform sampler2D b0, b1, b2;\n"
    "uniform vec3 weight;\n"
    "varying vec2 uv;\n"
    "void main() {\n"
    "    vec3 c = texture2D(b0, uv).rgb * weight.x + texture2D(b1, uv).rgb * weight.y + texture2D(b2, uv).rgb * weight.z;\n"
    "    gl_FragColor = vec4(c, 1.0);\n"
    "}\n";

// Light from the glows, multiplied in. On the fighters (kind 1), round
// each, more on the edges that face it. On the stage (kind 0): the floor
// as if seen from in front, the light ground - y above it where the
// fighters stand, a row of the floor deeper than it is high; and a little
// round each, on whatever is behind it.
static const char *fs_light =
    "#version 120\n"
    "uniform sampler2D mask, glow;\n"
    "uniform vec4 lp[8];\n"
    "uniform vec3 lc[8];\n"
    "uniform float kind, gain, ground;\n"
    "varying vec2 uv;\n"
    "float fall(float r) { r = clamp(1.0 - r * r, 0.0, 1.0); return r * r; }\n"
    "void main() {\n"
    "    vec2 p = uv * vec2(320.0, 240.0);\n"
    "    vec4 m = texture2D(mask, uv);\n"
    "    float on = kind < 0.5 ? m.r : m.g;\n"
    "    if (on <= 0.0) discard;\n"
    "    vec3 l = vec3(0.0);\n"
    "    for (int i = 0; i < 8; i++) {\n"
    "        vec2 d = p - lp[i].xy;\n"
    "        float a;\n"
    "        if (kind > 0.5) {\n"
    "            vec2 to = -d / max(length(d), 1.0);\n"
    "            float facing = 1.0 - texture2D(mask, (p + to * 3.0) / vec2(320.0, 240.0)).g;\n"
    "            a = fall(length(d) / lp[i].z) * (0.35 + 0.65 * facing);\n"
    "        } else {\n"
    "            float h = max(ground - lp[i].y, 0.0), z = (p.y - ground) * 2.5;\n"
    "            a = fall(length(vec3(d.x, h, z)) / lp[i].z) + 0.4 * fall(length(d) / (0.6 * lp[i].z));\n"
    "        }\n"
    "        l += lc[i] * a;\n"
    "    }\n"
    "    float e = dot(texture2D(glow, uv).rgb, vec3(1.0 / 3.0));\n"
    "    gl_FragColor = vec4(l * on * gain * (1.0 - e), 1.0);\n"
    "}\n";

// Soft shadows, where the stage shows: sharp where the fighters stand,
// softer further off (a shadow's far end is the top of the fighter, far
// from the floor): between a little and a lot of blur.
static const char *fs_shadow =
    "#version 120\n"
    "uniform sampler2D sharp, soft, mask;\n"
    "uniform float ground;\n"
    "varying vec2 uv;\n"
    "void main() {\n"
    "    float t = clamp((uv.y * 240.0 - ground) / 24.0, 0.0, 1.0);\n"
    "    float s = mix(texture2D(sharp, uv).r, texture2D(soft, uv).r, t) * texture2D(mask, uv).r;\n"
    "    gl_FragColor = vec4(vec3(s), 1.0);\n"
    "}\n";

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
        fprintf(stderr, "fx: shader error:\n%s\n", log);
        p_glDeleteShader(s);
        return 0;
    }
    return s;
}

static GLuint program(const char *fs)
{
    GLuint v = shader(GL_VERTEX_SHADER, vs_quad), f = shader(GL_FRAGMENT_SHADER, fs);
    if (!v || !f) return 0;
    GLuint p = p_glCreateProgram();
    p_glAttachShader(p, v);
    p_glAttachShader(p, f);
    p_glBindAttribLocation(p, 0, "pos");
    p_glLinkProgram(p);
    p_glDeleteShader(v);
    p_glDeleteShader(f);
    GLint ok;
    p_glGetProgramiv(p, GL_LINK_STATUS, &ok);
    return ok ? p : 0;
}

static GLuint texture(int w, int h, GLenum format, GLint filter)
{
    GLuint t;
    p_glGenTextures(1, &t);
    p_glBindTexture(GL_TEXTURE_2D, t);
    p_glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    p_glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    p_glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, filter);
    p_glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, filter);
    p_glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    p_glTexImage2D(GL_TEXTURE_2D, 0, format == GL_LUMINANCE ? GL_LUMINANCE : GL_RGBA, w, h, 0, format, GL_UNSIGNED_BYTE, NULL);
    p_glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    return t;
}

static bool target(GLuint *f, GLuint *t, int w, int h)
{
    *t = texture(w, h, GL_RGBA, GL_LINEAR);
    p_glGenFramebuffers(1, f);
    p_glBindFramebuffer(GL_FRAMEBUFFER, *f);
    p_glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, *t, 0);
    bool ok = p_glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
    p_glBindFramebuffer(GL_FRAMEBUFFER, 0);
    return ok;
}

static void sampler(GLuint p, const char *name, int unit)
{
    p_glUseProgram(p);
    p_glUniform1i(p_glGetUniformLocation(p, name), unit);
}

bool fx_gl_init(void)
{
    if (ready_gl || failed) return ready_gl;
    failed = true;                  // until it works
    if (!(prog_blur = program(fs_blur)) || !(prog_glow = program(fs_glow)) || !(prog_light = program(fs_light)) ||
        !(prog_shadow = program(fs_shadow)) || !(prog_copy = program(fs_copy))) return false;
    sampler(prog_blur, "tex", 0);
    sampler(prog_glow, "b0", 0); sampler(prog_glow, "b1", 1); sampler(prog_glow, "b2", 2);
    sampler(prog_light, "mask", 0); sampler(prog_light, "glow", 1);
    sampler(prog_shadow, "sharp", 0); sampler(prog_shadow, "soft", 1); sampler(prog_shadow, "mask", 2);
    sampler(prog_copy, "tex", 0);
    tex_glow = texture(320, 240, GL_RGB, GL_LINEAR);
    tex_mask = texture(320, 240, GL_RGBA, GL_LINEAR);
    tex_dark = texture(320, 240, GL_LUMINANCE, GL_LINEAR);
    tex_pic = texture(320, 240, GL_BGRA, GL_NEAREST);
    for (int k = 0; k < LEVELS; k++)
        for (int i = 0; i < 2; i++)
            if (!target(&fbo[k][i], &tex_lv[k][i], 320 >> k, 240 >> k)) return false;
    for (int k = 0; k < 2; k++)
        for (int i = 0; i < 2; i++)
            if (!target(&fbo_dark[k][i], &tex_soft[k][i], 320, 240)) return false;
    p_glUseProgram(0);
    failed = false;
    return ready_gl = true;
}

static const GLfloat quad[] = { -1, -1, 1, -1, -1, 1, 1, 1 };

// Blur src into f[0] (w x h) through f[1].
static void blur(GLuint src, GLuint *f, GLuint *t, int w, int h, float sigma)
{
    p_glUseProgram(prog_blur);
    p_glUniform1f(p_glGetUniformLocation(prog_blur, "sigma"), sigma);
    p_glViewport(0, 0, w, h);
    p_glActiveTexture(GL_TEXTURE0);
    // across, from the source (at its own size: a bigger one is averaged
    // by the filtering), into [1]: right way up
    p_glBindFramebuffer(GL_FRAMEBUFFER, f[1]);
    p_glBindTexture(GL_TEXTURE_2D, src);
    p_glUniform2f(p_glGetUniformLocation(prog_blur, "dir"), 1.0f / (float)w, 0.0f);
    p_glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    // then down, into [0]
    p_glBindFramebuffer(GL_FRAMEBUFFER, f[0]);
    p_glBindTexture(GL_TEXTURE_2D, t[1]);
    p_glUniform2f(p_glGetUniformLocation(prog_blur, "dir"), 0.0f, 1.0f / (float)h);
    p_glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
}

static void upload(GLuint t, GLenum format, const void *px)
{
    p_glBindTexture(GL_TEXTURE_2D, t);
    p_glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    p_glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 320, 240, format, GL_UNSIGNED_BYTE, px);
    p_glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
}

bool fx_gl_prepare(uint32_t *picture)
{
    if (!fx_gl_init() || !fx_on()) return false;
    fx_prepare(picture, &fr);
    do_glow = cfg.glow && fr.any_glow;
    do_light = cfg.lighting && fr.nlight;
    do_dark = cfg.soft_shadows && fr.any_dark;
    if (!do_glow && !do_light && !do_dark) return cfg.soft_shadows;    // shadows may have been taken out
    p_glActiveTexture(GL_TEXTURE0);
    upload(tex_mask, GL_RGBA, fr.mask);
    if (do_glow || do_light) upload(tex_glow, GL_RGB, fr.glow);
    if (do_dark) upload(tex_dark, GL_LUMINANCE, fr.dark);
    p_glDisable(GL_BLEND);
    p_glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, quad);
    p_glEnableVertexAttribArray(0);
    p_glDisableVertexAttribArray(1);
    if (do_glow) {
        static const float sigma[LEVELS] = { 1.2f, 2.0f, 2.5f };
        blur(tex_glow, fbo[0], tex_lv[0], 320, 240, sigma[0]);
        for (int k = 1; k < LEVELS; k++) blur(tex_lv[k - 1][0], fbo[k], tex_lv[k], 320 >> k, 240 >> k, sigma[k]);
    }
    if (do_dark) {
        blur(tex_dark, fbo_dark[0], tex_soft[0], 320, 240, 0.7f);
        blur(tex_dark, fbo_dark[1], tex_soft[1], 320, 240, 2.2f);
    }
    p_glBindFramebuffer(GL_FRAMEBUFFER, 0);
    p_glUseProgram(0);
    return true;
}

static void draw_quad(void)
{
    p_glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, quad);
    p_glEnableVertexAttribArray(0);
    p_glDisableVertexAttribArray(1);
    p_glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
}

static void draw_light(float kind)
{
    static const float gain[3] = { 0.0f, 0.6f, 1.2f };
    GLfloat lp[FX_LIGHTS][4] = { { 0 } }, lc[FX_LIGHTS][3] = { { 0 } };
    for (int i = 0; i < fr.nlight; i++) {
        const fx_light_t *l = &fr.light[i];
        lp[i][0] = l->x; lp[i][1] = l->y; lp[i][2] = l->radius; lp[i][3] = 0;
        lc[i][0] = l->r; lc[i][1] = l->g; lc[i][2] = l->b;
    }
    for (int i = fr.nlight; i < FX_LIGHTS; i++) lp[i][2] = 1;
    p_glUseProgram(prog_light);
    // GL 2.1 has no glUniform4fv in our table: one at a time
    char name[16];
    for (int i = 0; i < FX_LIGHTS; i++) {
        snprintf(name, sizeof name, "lp[%d]", i);
        p_glUniform4f(p_glGetUniformLocation(prog_light, name), lp[i][0], lp[i][1], lp[i][2], lp[i][3]);
        snprintf(name, sizeof name, "lc[%d]", i);
        p_glUniform3f(p_glGetUniformLocation(prog_light, name), lc[i][0], lc[i][1], lc[i][2]);
    }
    p_glUniform1f(p_glGetUniformLocation(prog_light, "kind"), kind);
    p_glUniform1f(p_glGetUniformLocation(prog_light, "ground"), fr.ground);
    p_glUniform1f(p_glGetUniformLocation(prog_light, "gain"), gain[cfg.lighting < 0 || cfg.lighting > 2 ? 1 : cfg.lighting] * (kind > 0.5f ? 1.0f : 0.7f));
    p_glActiveTexture(GL_TEXTURE1);
    p_glBindTexture(GL_TEXTURE_2D, tex_glow);
    p_glActiveTexture(GL_TEXTURE0);
    p_glBindTexture(GL_TEXTURE_2D, tex_mask);
    p_glEnable(GL_BLEND);
    p_glBlendFunc(GL_DST_COLOR, GL_ONE);        // what is there, times 1 + the light
    draw_quad();
}

void fx_gl_ground(void)
{
    if (!ready_gl) return;
    if (do_dark) {
        p_glUseProgram(prog_shadow);
        p_glUniform1f(p_glGetUniformLocation(prog_shadow, "ground"), fr.ground);
        p_glActiveTexture(GL_TEXTURE2);
        p_glBindTexture(GL_TEXTURE_2D, tex_mask);
        p_glActiveTexture(GL_TEXTURE1);
        p_glBindTexture(GL_TEXTURE_2D, tex_soft[1][0]);
        p_glActiveTexture(GL_TEXTURE0);
        p_glBindTexture(GL_TEXTURE_2D, tex_soft[0][0]);
        p_glEnable(GL_BLEND);
        p_glBlendFunc(GL_ZERO, GL_ONE_MINUS_SRC_COLOR);     // what is there, times 1 - the darkness
        draw_quad();
    }
    if (do_light) draw_light(0.0f);
    p_glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    p_glDisable(GL_BLEND);
}

void fx_gl_over(void)
{
    if (!ready_gl) return;
    if (do_light) draw_light(1.0f);
    if (do_glow) {
        static const float strength[3] = { 0.0f, 0.6f, 1.1f };
        float s = strength[cfg.glow < 0 || cfg.glow > 2 ? 1 : cfg.glow];
        p_glUseProgram(prog_glow);
        p_glUniform3f(p_glGetUniformLocation(prog_glow, "weight"), 0.25f * s, 0.5f * s, 0.7f * s);
        for (int k = LEVELS - 1; k >= 0; k--) {
            p_glActiveTexture(GL_TEXTURE0 + k);
            p_glBindTexture(GL_TEXTURE_2D, tex_lv[k][0]);
        }
        p_glEnable(GL_BLEND);
        p_glBlendFunc(GL_ONE_MINUS_DST_COLOR, GL_ONE);     // screen: bright parts don't burn out to white
        draw_quad();
    }
    p_glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    p_glDisable(GL_BLEND);
    p_glActiveTexture(GL_TEXTURE0);
}

static uint32_t xrgb(uint16_t p)
{
    uint32_t r = (p & 31), g = (p >> 5) & 31, b = (p >> 10) & 31;
    return (r << 19 | (r >> 2) << 16) | (g << 11 | (g >> 2) << 8) | (b << 3 | b >> 2);
}

bool fx_gl_shot(const char *path, int w, int h)
{
    static uint32_t pic[320 * 240];
    bool hd = hd_enabled() && hd_gl_init();
    hd_gl_layer_shadows(!(fx_on() && cfg.soft_shadows));
    if (!(hd && hd_gl_prepare(pic))) {
        hd = false;
        const uint16_t *f = video_base();
        for (int p = 0; p < 320 * 240; p++) pic[p] = xrgb(f[p]);
    }
    bool fx = fx_gl_prepare(pic);
    GLuint f, t = texture(w, h, GL_RGBA, GL_NEAREST);
    p_glGenFramebuffers(1, &f);
    p_glBindFramebuffer(GL_FRAMEBUFFER, f);
    p_glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, t, 0);
    bool ok = fx_gl_init() && p_glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
    if (ok) {
        int vh = h, vw = h * 4 / 3;
        if (vw > w) { vw = w; vh = w * 3 / 4; }
        p_glViewport(0, 0, w, h);
        p_glClearColor(0, 0, 0, 1);
        p_glClear(GL_COLOR_BUFFER_BIT);
        p_glViewport((w - vw) / 2, (h - vh) / 2, vw, vh);
        p_glActiveTexture(GL_TEXTURE0);
        upload(tex_pic, GL_BGRA, pic);
        p_glUseProgram(prog_copy);
        p_glDisable(GL_BLEND);
        draw_quad();
        if (hd) hd_gl_draw_layers();
        if (fx) fx_gl_ground();
        if (hd) hd_gl_draw_sprites();
        if (fx) fx_gl_over();
        uint32_t *px = malloc((size_t)w * h * 4), *flip = malloc((size_t)w * h * 4);
        p_glReadPixels(0, 0, w, h, GL_BGRA, GL_UNSIGNED_BYTE, px);
        for (int y = 0; y < h; y++) memcpy(&flip[(size_t)y * w], &px[(size_t)(h - 1 - y) * w], (size_t)w * 4);
        ok = png_write(path, flip, w, h);
        free(px);
        free(flip);
    }
    p_glBindFramebuffer(GL_FRAMEBUFFER, 0);
    p_glDeleteFramebuffers(1, &f);
    p_glDeleteTextures(1, &t);
    return ok;
}
