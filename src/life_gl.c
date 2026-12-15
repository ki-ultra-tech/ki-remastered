// Stage life, the OpenGL side (see life.h): the haze, the mist and the
// particles over the picture, each layer moving with the camera as far as
// its depth says; heat shimmer and lightning where a stage has them.
#include "life.h"
#include "life_frame.h"
#include "config.h"
#include "fx.h"
#include "gl_funcs.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define NOISE 256                   // the noise texture's size; it tiles

static bool ready_gl, failed;
static GLuint prog_part, prog_mist, prog_flash, prog_dim, prog_heat;
static GLuint tex_noise, tex_scene;
static int scene_w, scene_h;
static life_frame_t fr;
static float ground = 214;          // the row the fighters stand on, smoothed

// In picture pixels, like the HD renderer's quads.
static const char *vs_pic =
    "#version 120\n"
    "attribute vec2 pos;\n"
    "varying vec2 pic;\n"
    "void main() { pic = pos; gl_Position = vec4(pos.x / 160.0 - 1.0, 1.0 - pos.y / 120.0, 0.0, 1.0); }\n";

static const char *vs_part =
    "#version 120\n"
    "attribute vec2 pos, corner;\n"
    "attribute vec4 colour;\n"
    "attribute float sharp;\n"
    "varying vec2 pic, c;\n"
    "varying vec4 col;\n"
    "varying float sh;\n"
    "void main() {\n"
    "    pic = pos; c = corner; col = colour; sh = sharp;\n"
    "    gl_Position = vec4(pos.x / 160.0 - 1.0, 1.0 - pos.y / 120.0, 0.0, 1.0);\n"
    "}\n";

// A particle: round (or long, as its quad is), its edge as soft as sharp
// says. Behind the fighters only where the stage shows; in front of them,
// not over the scoreboard.
static const char *fs_part =
    "#version 120\n"
    "uniform sampler2D stage;\n"
    "uniform float masked, level, hud;\n"
    "uniform vec2 cols;\n"
    "varying vec2 pic, c;\n"
    "varying vec4 col;\n"
    "varying float sh;\n"
    "void main() {\n"
    "    float r2 = dot(c, c);\n"
    "    if (r2 >= 1.0 || pic.x < cols.x || pic.x >= cols.y) discard;\n"
    "    float a = pow(1.0 - r2, sh) * col.a * level * smoothstep(hud, hud + 16.0, pic.y);\n"
    "    if (masked > 0.5) a *= texture2D(stage, pic / vec2(320.0, 240.0)).r;\n"
    "    gl_FragColor = vec4(col.rgb, a);\n"
    "}\n";

// The air: haze round the far ground, which hardly moves with the camera,
// and mist on the floor, which moves with it (and the wind), both from a
// tiling noise at two sizes, and on a misty stage fog, a bank of mist
// drifting slowly high over the stage, above the fighters' heads. Behind
// the fighters (front 0) where the stage shows; in front of them (front 1),
// only the floor mist round their feet, moving a little faster, nearer.
static const char *fs_mist =
    "#version 120\n"
    "uniform sampler2D noise, stage;\n"
    "uniform vec3 colour;\n"
    "uniform float t, cam, wind, haze, mist, fog, horizon, ground, front, level;\n"
    "uniform vec2 cols;\n"
    "varying vec2 pic;\n"
    "float n(vec2 q) { return texture2D(noise, q).r; }\n"
    "void main() {\n"
    "    if (pic.x < cols.x || pic.x >= cols.y) discard;\n"
    "    float a = 0.0;\n"
    "    if (front < 0.5) {\n"
    "        float band = exp(-pow((pic.y - horizon) / 38.0, 2.0));\n"
    "        float d = n(vec2((pic.x + cam * 0.25 + wind * t * 0.25) / 300.0, pic.y / 300.0 + t * 0.002));\n"
    "        a += 1.3 * haze * band * (0.45 + 0.9 * d);\n"
    "    }\n"
    "    float k = front > 0.5 ? 1.35 : 1.0;\n"
    "    float g = front > 0.5 ? smoothstep(ground - 14.0, ground + 8.0, pic.y) * 0.55\n"
    "                          : smoothstep(ground - 75.0, ground - 2.0, pic.y);\n"
    "    float m1 = n(vec2((pic.x + cam * k + wind * t * 0.8) / 170.0, pic.y / 55.0 - t * 0.012));\n"
    "    float m2 = n(vec2((pic.x + cam * k + wind * t * 1.4) / 70.0 + 0.37, pic.y / 28.0 + t * 0.021));\n"
    "    a += 1.3 * mist * g * smoothstep(0.3, 0.75, m1 * 0.65 + m2 * 0.45);\n"
    "    if (front < 0.5) {\n"
    "        float f1 = n(vec2((pic.x + cam * 0.35 + wind * t * 0.6) / 260.0, pic.y / 70.0 + t * 0.003));\n"
    "        float f2 = n(vec2((pic.x + cam * 0.35 + wind * t * 1.1) / 110.0 + 0.53, pic.y / 35.0 - t * 0.005));\n"
    "        float bank = smoothstep(20.0, 55.0, pic.y) * (1.0 - smoothstep(ground - 145.0, ground - 108.0, pic.y));\n"
    "        a += fog * bank * (0.3 + 0.9 * smoothstep(0.3, 0.8, f1 * 0.6 + f2 * 0.5));\n"
    "    }\n"
    "    a = min(a, 0.8) * level;\n"
    "    if (front < 0.5) a *= texture2D(stage, pic / vec2(320.0, 240.0)).r;\n"
    "    gl_FragColor = vec4(colour, a);\n"
    "}\n";

// Lightning: the sky and the stage brighten, most at the top (added), not
// the fighters or the scoreboard.
static const char *fs_flash =
    "#version 120\n"
    "uniform sampler2D stage;\n"
    "uniform float flash, ground, hud;\n"
    "uniform vec2 cols;\n"
    "varying vec2 pic;\n"
    "void main() {\n"
    "    if (pic.x < cols.x || pic.x >= cols.y || pic.y < hud) discard;\n"
    "    float a = flash * (1.0 - 0.75 * clamp(pic.y / ground, 0.0, 1.0)) * texture2D(stage, pic / vec2(320.0, 240.0)).r;\n"
    "    gl_FragColor = vec4(vec3(0.62, 0.68, 0.85) * a, 1.0);\n"
    "}\n";

// A strip light flickering: the stage darkens (not the fighters, nor the
// scoreboard).
static const char *fs_dim =
    "#version 120\n"
    "uniform sampler2D stage;\n"
    "uniform float dim, hud;\n"
    "uniform vec2 cols;\n"
    "varying vec2 pic;\n"
    "void main() {\n"
    "    if (pic.x < cols.x || pic.x >= cols.y || pic.y < hud) discard;\n"
    "    gl_FragColor = vec4(0.0, 0.0, 0.0, dim * texture2D(stage, pic / vec2(320.0, 240.0)).r);\n"
    "}\n";

// Heat shimmer: what is drawn so far (scene, rows bottom up), each point
// from a little to the side and up or down, rippling upwards; most between
// the far ground and the floor, only where the stage shows.
static const char *fs_heat =
    "#version 120\n"
    "uniform sampler2D scene, stage, noise;\n"
    "uniform float t, cam, top, bottom, amount;\n"
    "uniform vec2 cols;\n"
    "varying vec2 pic;\n"
    "void main() {\n"
    "    if (pic.x < cols.x + 2.0 || pic.x >= cols.y - 2.0) discard;\n"
    "    float w = smoothstep(top, top + 40.0, pic.y) * (1.0 - smoothstep(bottom - 12.0, bottom + 4.0, pic.y));\n"
    "    w *= texture2D(stage, pic / vec2(320.0, 240.0)).r;\n"
    "    if (w <= 0.0) discard;\n"
    "    vec2 q = vec2((pic.x + cam) / 45.0, pic.y / 16.0 + t * 0.7);\n"
    "    vec2 off = vec2(texture2D(noise, q).r - 0.5, texture2D(noise, q + vec2(0.31, 0.17)).r - 0.5) * amount * w;\n"
    "    vec2 at = pic + off;\n"
    "    gl_FragColor = vec4(texture2D(scene, vec2(at.x / 320.0, 1.0 - at.y / 240.0)).rgb, 1.0);\n"
    "}\n";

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
        fprintf(stderr, "life: shader error:\n%s\n", log);
        p_glDeleteShader(s);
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
    p_glBindAttribLocation(p, 1, "corner");
    p_glBindAttribLocation(p, 2, "colour");
    p_glBindAttribLocation(p, 3, "sharp");
    p_glLinkProgram(p);
    p_glDeleteShader(v);
    p_glDeleteShader(f);
    GLint ok;
    p_glGetProgramiv(p, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[2048];
        p_glGetProgramInfoLog(p, sizeof log, NULL, log);
        fprintf(stderr, "life: shader link error:\n%s\n", log);
        p_glDeleteProgram(p);
        return 0;
    }
    return p;
}

static void sampler(GLuint p, const char *name, int unit)
{
    p_glUseProgram(p);
    p_glUniform1i(p_glGetUniformLocation(p, name), unit);
}

/* Value noise that tiles, four octaves, stretched to fill 0 .. 1: the mist
   and the shimmer read it at a few sizes. */
static float lattice(int x, int y, int period, uint32_t seed)
{
    uint32_t h = (uint32_t)((x % period + period) % period) * 0x8da6b343u ^ (uint32_t)((y % period + period) % period) * 0xd8163841u ^ seed;
    h ^= h >> 13; h *= 0x5bd1e995u; h ^= h >> 15;
    return (h & 0xffffff) / 16777216.0f;
}

static float smooth(float a, float b, float f) { f = f * f * (3 - 2 * f); return a + (b - a) * f; }

static void make_noise(void)
{
    static float v[NOISE * NOISE];
    static uint8_t px[NOISE * NOISE];
    float lo = 1e9f, hi = -1e9f;
    for (int y = 0; y < NOISE; y++)
        for (int x = 0; x < NOISE; x++) {
            float s = 0, amp = 1;
            for (int o = 0, period = 8; o < 4; o++, period *= 2, amp *= 0.5f) {
                float fx = (float)x * period / NOISE, fy = (float)y * period / NOISE;
                int ix = (int)fx, iy = (int)fy;
                float tx = fx - ix, ty = fy - iy;
                uint32_t seed = 0x9e3779b9u * (uint32_t)(o + 1);
                float a = smooth(lattice(ix, iy, period, seed), lattice(ix + 1, iy, period, seed), tx);
                float b = smooth(lattice(ix, iy + 1, period, seed), lattice(ix + 1, iy + 1, period, seed), tx);
                s += amp * smooth(a, b, ty);
            }
            v[y * NOISE + x] = s;
            if (s < lo) lo = s;
            if (s > hi) hi = s;
        }
    for (int i = 0; i < NOISE * NOISE; i++) px[i] = (uint8_t)(255 * (v[i] - lo) / (hi - lo));
    p_glGenTextures(1, &tex_noise);
    p_glBindTexture(GL_TEXTURE_2D, tex_noise);
    p_glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    p_glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
    p_glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    p_glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    p_glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    p_glTexImage2D(GL_TEXTURE_2D, 0, GL_LUMINANCE, NOISE, NOISE, 0, GL_LUMINANCE, GL_UNSIGNED_BYTE, px);
    p_glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    p_glGenerateMipmap(GL_TEXTURE_2D);
}

static bool init_gl(void)
{
    if (ready_gl || failed) return ready_gl;
    failed = true;                  // until it works
    if (!(prog_part = program(vs_part, fs_part)) || !(prog_mist = program(vs_pic, fs_mist)) ||
        !(prog_flash = program(vs_pic, fs_flash)) || !(prog_dim = program(vs_pic, fs_dim)) ||
        !(prog_heat = program(vs_pic, fs_heat))) {
        fprintf(stderr, "life: no stage life (its shaders didn't build)\n");
        return false;
    }
    sampler(prog_part, "stage", 1);
    sampler(prog_mist, "noise", 0); sampler(prog_mist, "stage", 1);
    sampler(prog_flash, "stage", 1);
    sampler(prog_dim, "stage", 1);
    sampler(prog_heat, "scene", 0); sampler(prog_heat, "stage", 1); sampler(prog_heat, "noise", 2);
    make_noise();
    p_glUseProgram(0);
    failed = false;
    return ready_gl = true;
}

bool life_gl_prepare(void)
{
    if (!life_wanted() || !init_gl() || !life_prepare(&fr)) return false;
    float g = fx_gl_frame()->ground;
    g = g < 190 ? 190 : g > 228 ? 228 : g;
    ground += (g - ground) * 0.1f;
    return true;
}

static const GLfloat whole[8] = { 0, 240, 320, 240, 0, 0, 320, 0 };

static void draw_whole(void)
{
    p_glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, whole);
    p_glEnableVertexAttribArray(0);
    p_glDisableVertexAttribArray(1);
    p_glDisableVertexAttribArray(2);
    p_glDisableVertexAttribArray(3);
    p_glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
}

static float strength(void) { return cfg.stage_life == 1 ? 0.6f : 1.0f; }

// A program, with the picture's columns it may draw over.
static void use(GLuint p)
{
    p_glUseProgram(p);
    p_glUniform2f(p_glGetUniformLocation(p, "cols"), fr.x0, fr.x1);
}

static void bind_stage(void)
{
    p_glActiveTexture(GL_TEXTURE1);
    p_glBindTexture(GL_TEXTURE_2D, fx_gl_stage());
    p_glActiveTexture(GL_TEXTURE0);
}

static void mist(bool front)
{
    const stage_life_t *s = fr.s;
    if (!s->haze && !s->ground_mist && !s->fog) return;
    use(prog_mist);
    float k = strength() * fr.level;
    p_glUniform3f(p_glGetUniformLocation(prog_mist, "colour"), (s->mist >> 16 & 255) / 255.0f,
                  (s->mist >> 8 & 255) / 255.0f, (s->mist & 255) / 255.0f);
    p_glUniform1f(p_glGetUniformLocation(prog_mist, "t"), (GLfloat)fmod(fr.t, 10000.0));
    p_glUniform1f(p_glGetUniformLocation(prog_mist, "cam"), fr.air_cam);
    p_glUniform1f(p_glGetUniformLocation(prog_mist, "wind"), (GLfloat)s->wind);
    p_glUniform1f(p_glGetUniformLocation(prog_mist, "haze"), s->haze / 100.0f);
    p_glUniform1f(p_glGetUniformLocation(prog_mist, "mist"), s->ground_mist / 100.0f);
    p_glUniform1f(p_glGetUniformLocation(prog_mist, "fog"), s->fog / 100.0f);
    p_glUniform1f(p_glGetUniformLocation(prog_mist, "horizon"), (GLfloat)s->horizon);
    p_glUniform1f(p_glGetUniformLocation(prog_mist, "ground"), ground);
    p_glUniform1f(p_glGetUniformLocation(prog_mist, "front"), front ? 1.0f : 0.0f);
    p_glUniform1f(p_glGetUniformLocation(prog_mist, "level"), k);
    p_glActiveTexture(GL_TEXTURE0);
    p_glBindTexture(GL_TEXTURE_2D, tex_noise);
    p_glEnable(GL_BLEND);
    p_glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    draw_whole();
}

static void particles(int list, bool added, bool masked)
{
    if (!fr.n[list]) return;
    use(prog_part);
    p_glUniform1f(p_glGetUniformLocation(prog_part, "masked"), masked ? 1.0f : 0.0f);
    p_glUniform1f(p_glGetUniformLocation(prog_part, "level"), fr.level * strength());
    // in front: fading out over the scoreboard's rows
    p_glUniform1f(p_glGetUniformLocation(prog_part, "hud"), masked ? -100.0f : (GLfloat)game.hud_rows);
    const life_vertex_t *v = fr.v[list];
    GLsizei stride = sizeof *v;
    p_glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, stride, &v->x);
    p_glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, stride, &v->u);
    p_glVertexAttribPointer(2, 4, GL_FLOAT, GL_FALSE, stride, &v->r);
    p_glVertexAttribPointer(3, 1, GL_FLOAT, GL_FALSE, stride, &v->sharp);
    for (int i = 0; i < 4; i++) p_glEnableVertexAttribArray((GLuint)i);
    p_glEnable(GL_BLEND);
    p_glBlendFunc(GL_SRC_ALPHA, added ? GL_ONE : GL_ONE_MINUS_SRC_ALPHA);
    p_glDrawArrays(GL_TRIANGLES, 0, fr.n[list]);
    for (int i = 1; i < 4; i++) p_glDisableVertexAttribArray((GLuint)i);
}

// What is drawn so far, into a texture the viewport's size, for the shimmer.
static void heat(void)
{
    GLint vp[4];
    p_glGetIntegerv(GL_VIEWPORT, vp);
    p_glActiveTexture(GL_TEXTURE0);
    if (!tex_scene || vp[2] != scene_w || vp[3] != scene_h) {
        if (!tex_scene) p_glGenTextures(1, &tex_scene);
        p_glBindTexture(GL_TEXTURE_2D, tex_scene);
        p_glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        p_glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        p_glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        p_glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        p_glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB, vp[2], vp[3], 0, GL_RGB, GL_UNSIGNED_BYTE, NULL);
        scene_w = vp[2];
        scene_h = vp[3];
    }
    p_glBindTexture(GL_TEXTURE_2D, tex_scene);
    p_glCopyTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, vp[0], vp[1], vp[2], vp[3]);
    use(prog_heat);
    p_glUniform1f(p_glGetUniformLocation(prog_heat, "t"), (GLfloat)fmod(fr.t, 10000.0));
    p_glUniform1f(p_glGetUniformLocation(prog_heat, "cam"), fr.air_cam);
    p_glUniform1f(p_glGetUniformLocation(prog_heat, "top"), (GLfloat)fr.s->horizon - 50);
    p_glUniform1f(p_glGetUniformLocation(prog_heat, "bottom"), ground);
    p_glUniform1f(p_glGetUniformLocation(prog_heat, "amount"), 1.1f * strength() * fr.level);
    p_glActiveTexture(GL_TEXTURE2);
    p_glBindTexture(GL_TEXTURE_2D, tex_noise);
    p_glActiveTexture(GL_TEXTURE0);
    p_glDisable(GL_BLEND);
    draw_whole();
}

void life_gl_back(void)
{
    if (!ready_gl) return;
    bind_stage();
    if (fr.s->heat) heat();
    mist(false);
    particles(BACK_ALPHA, false, true);
    particles(BACK_ADD, true, true);
    if (fr.flash > 0) {
        use(prog_flash);
        p_glUniform1f(p_glGetUniformLocation(prog_flash, "flash"), 0.9f * fr.flash * fr.level * strength());
        p_glUniform1f(p_glGetUniformLocation(prog_flash, "ground"), ground);
        p_glUniform1f(p_glGetUniformLocation(prog_flash, "hud"), (GLfloat)game.hud_rows);
        p_glEnable(GL_BLEND);
        p_glBlendFunc(GL_ONE, GL_ONE);
        draw_whole();
    }
    if (fr.dim > 0) {
        use(prog_dim);
        p_glUniform1f(p_glGetUniformLocation(prog_dim, "dim"), 0.55f * fr.dim * fr.level * strength());
        p_glUniform1f(p_glGetUniformLocation(prog_dim, "hud"), (GLfloat)game.hud_rows);
        p_glEnable(GL_BLEND);
        p_glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        draw_whole();
    }
    p_glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    p_glDisable(GL_BLEND);
    p_glActiveTexture(GL_TEXTURE0);
}

void life_gl_front(void)
{
    if (!ready_gl) return;
    bind_stage();
    mist(true);
    particles(FRONT_ALPHA, false, false);
    particles(FRONT_ADD, true, false);
    p_glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    p_glDisable(GL_BLEND);
    p_glActiveTexture(GL_TEXTURE0);
    // the caller's quad again
    static const GLfloat quad[] = { -1, -1, 1, -1, -1, 1, 1, 1 };
    p_glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, quad);
    p_glEnableVertexAttribArray(0);
}
