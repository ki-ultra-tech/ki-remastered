// Stage life, the side that reads the game (see life.h): which stage is
// being fought on, where the camera is, and every particle where it is now.
#include "life.h"
#include "life_frame.h"
#include "config.h"
#include "fx.h"
#include "game.h"
#include "machine.h"
#include "mem.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define FPS 59.94                   // the frame number's seconds: near enough for the air
#define PI 3.14159265358979

bool life_wanted(void) { return cfg.stage_life > 0; }

static uint32_t word(uint32_t at)
{
    const uint8_t *r = &ram2[at];
    return r[0] | r[1] << 8 | (uint32_t)r[2] << 16 | (uint32_t)r[3] << 24;
}

// Where the game's camera is across the stage, in picture pixels, growing
// as the view moves right (so a point on the stage is at its x - camera).
static float camera(void)
{
    float c = (float)((int32_t)word(game.camera_x) / 256.0);
    return game.camera_reversed ? -c : c;
}

// The game's number for the stage it last loaded.
static int stage_number(void)
{
    int n = ram2[game.stage];
    if (game.stage_alt && n == game.stage_alt_of && ram2[game.stage_alt]) n = game.stage_alt_is;
    return n;
}

// The stage being fought on, if the profile knows it and says what it gets.
static const stage_life_t *stage_now(void)
{
    if (!game.stage || !game.camera_x || !game.fighter_p1 || !game.stage_life) return NULL;
    // a fight is on: the fighters' blocks say so (game.h); the game clears
    // them after it, and the stage byte keeps the last one
    if (!(ram2[game.fighter_p1 + 1] & 0x80) && !(ram2[game.fighter_p1 + game.health_step + 1] & 0x80)) return NULL;
    int n = stage_number();
    for (int i = 0; i < game.stage_life_n; i++)
        if (game.stage_life[i].stage == n) return &game.stage_life[i];
    return NULL;
}

/* ---------------------------------------------------------------- */

// Numbers from 0 to 1 that stay the same for a particle (n) and a use (k).
static uint32_t mix32(uint32_t x)
{
    x ^= x >> 16; x *= 0x7feb352du;
    x ^= x >> 15; x *= 0x846ca68bu;
    return x ^ x >> 16;
}
static double rnd(uint32_t n, uint32_t k) { return mix32(n * 0x9e3779b9u ^ mix32(k + 0x632be5abu)) / 4294967296.0; }

static double wrap(double v, double span) { return v - span * floor(v / span); }

static life_frame_t *F;

// A quad: centre c, half its length along a, half its width along b.
static void quad(int list, double cx, double cy, double ax, double ay, double bx, double by,
                 float r, float g, float b, float a, float sharp)
{
    if (F->n[list] + 6 > LIFE_MAX_VERTICES || a <= 0.004f) return;
    life_vertex_t *v = &F->v[list][F->n[list]];
    static const int corner[6][2] = { { -1, -1 }, { 1, -1 }, { -1, 1 }, { 1, -1 }, { 1, 1 }, { -1, 1 } };
    for (int i = 0; i < 6; i++) {
        double s = corner[i][0], t = corner[i][1];
        v[i] = (life_vertex_t){ (float)(cx + s * ax + t * bx), (float)(cy + s * ay + t * by), (float)s, (float)t,
                                r, g, b, a, sharp };
    }
    F->n[list] += 6;
}

/* Every particle of a kind, from its numbers and the time: nothing is kept.
   Depth z: 1 is the fighters, more is further off; it moves across by 1/z
   of the camera's move (parallax), and looks 1/z as big and as fast. Those
   in front of the fighters (z < 1) are drawn after them, larger and
   softer, as if out of focus. They wrap round a span a little wider than
   the picture as the camera moves. */
typedef struct { int count; double front; double zfar; } kind_t;
static const kind_t kinds[] = {
    [LIFE_SNOW] = { 700, 0.12, 3.0 },
    [LIFE_RAIN] = { 900, 0.15, 5.0 },
    [LIFE_EMBERS] = { 300, 0.15, 2.5 },
    [LIFE_DUST] = { 300, 0.08, 2.2 },
    [LIFE_ASH] = { 260, 0.12, 2.5 },
    [LIFE_SPARKS] = { 160, 0.10, 2.0 },
    [LIFE_PETALS] = { 200, 0.15, 2.2 },
    [LIFE_FIREFLIES] = { 60, 0.10, 2.5 },
};

static void particles(const stage_life_t *s, int kind, int amount, uint32_t seed)
{
    const kind_t *K = &kinds[kind];
    int n = K->count * amount / 100;
    if (cfg.stage_life == 1) n /= 2;
    const double t = F->t, cam = F->cam, wind = s->wind, mx = 48, my = 24, W = 320 + 2 * mx, H = 240 + 2 * my;
    for (int i = 0; i < n; i++) {
        uint32_t id = seed + (uint32_t)i;
        bool front = rnd(id, 1) < K->front;
        double z = front ? 0.45 + 0.5 * rnd(id, 2) : 1.0 + (K->zfar - 1.0) * pow(rnd(id, 2), 1.5);
        double k = 1.0 / z;
        // far ones are dimmer, in the haze; near ones softer
        float fade = front ? 0.75f : (float)(0.45 + 0.55 * k);
        int list = front ? FRONT_ALPHA : BACK_ALPHA;
        double x0 = rnd(id, 3) * W, y0 = rnd(id, 4) * H, ph = rnd(id, 5) * 2 * PI, u = rnd(id, 6);
        double x, y;
        switch (kind) {
        case LIFE_SNOW: {
            double vy = (14 + 14 * u) * k, sway = 3 * k * sin((0.6 + 0.8 * rnd(id, 7)) * t + ph);
            x = wrap(x0 + wind * k * t + sway - cam * k, W) - mx;
            y = wrap(y0 + vy * t, H) - my;
            double r = (0.8 + 0.6 * rnd(id, 8)) * k * (front ? 1.8 : 1.0);
            quad(list, x, y, r, 0, 0, r, 0.93f, 0.95f, 1.0f, 0.9f * fade, front ? 0.9f : 1.6f);
            break;
        }
        case LIFE_RAIN: {
            double vy = (260 + 80 * u) * k, vx = wind * 1.5 * k, len = (front ? 18 : 12) * k, w = (front ? 0.5 : 0.3) * k;
            x = wrap(x0 + vx * t - cam * k, W) - mx;
            y = wrap(y0 + vy * t, H) - my;
            double d = sqrt(vx * vx + vy * vy), dx = vx / d, dy = vy / d;
            quad(list, x, y, dx * len / 2, dy * len / 2, -dy * w, dx * w, 0.78f, 0.82f, 0.9f,
                 (float)(0.4 + 0.25 * k) * fade * (front ? 0.6f : 1.0f), 0.6f);
            break;
        }
        case LIFE_EMBERS: {
            // rising from below, burning out as they go
            double vy = (18 + 25 * u) * k, sway = 6 * k * sin((1.0 + rnd(id, 7)) * t + ph);
            x = wrap(x0 + wind * k * t + sway - cam * k, W) - mx;
            y = H - my - wrap(H - y0 + vy * t, H);
            double life = (y + my) / H, flicker = 0.6 + 0.4 * sin((7 + 6 * rnd(id, 8)) * t + ph);
            double r = (0.45 + 0.35 * rnd(id, 9)) * k * (front ? 1.5 : 1.0);
            float a = (float)(fade * flicker * fmin(1.0, life * 2.2) * fmin(1.0, (1 - life) * 8));
            quad(front ? FRONT_ADD : BACK_ADD, x, y, r * 2.5, 0, 0, r * 2.5, 1.0f, (float)(0.45 + 0.25 * u), 0.12f, a, 1.6f);
            break;
        }
        case LIFE_DUST: {
            // motes hanging in the air, drifting and turning in the light
            double w1 = 0.15 + 0.2 * rnd(id, 7), w2 = 0.1 + 0.2 * rnd(id, 8);
            x = wrap(x0 + wind * 0.4 * k * t + 10 * k * sin(w1 * t + ph) - cam * k, W) - mx;
            y = 30 + wrap(y0 + 6 * k * sin(w2 * t + 2 * ph) + 3 * t * (u - 0.5), 210);
            double r = (0.5 + 0.4 * rnd(id, 9)) * k * (front ? 2.0 : 1.0);
            float a = (float)(fade * (0.55 + 0.35 * sin((0.8 + u) * t + 3 * ph)) * (front ? 0.5 : 1.0));
            quad(front ? FRONT_ADD : BACK_ADD, x, y, r * 2, 0, 0, r * 2, 1.0f, 0.88f, 0.7f, a, front ? 1.0f : 2.0f);
            break;
        }
        case LIFE_ASH: {
            // flakes falling slowly, turning over
            double vy = (8 + 9 * u) * k, sway = 7 * k * sin((0.5 + 0.6 * rnd(id, 7)) * t + ph);
            x = wrap(x0 + wind * k * t + sway - cam * k, W) - mx;
            y = wrap(y0 + vy * t, H) - my;
            double r = (0.8 + 0.5 * rnd(id, 8)) * k * (front ? 1.6 : 1.0), spin = (1 + 2 * rnd(id, 9)) * t + ph;
            double tilt = 0.25 + 0.75 * fabs(cos(1.3 * spin)), grey = 0.32 + 0.25 * rnd(id, 10);
            quad(list, x, y, r * cos(spin), r * sin(spin), -r * tilt * sin(spin) * 0.6, r * tilt * cos(spin) * 0.6,
                 (float)grey, (float)grey, (float)grey, 0.75f * fade, 3.0f);
            break;
        }
        case LIFE_SPARKS: {
            // bursts from somewhere overhead, falling and dying out: eight
            // to a burst, which comes back every few seconds
            uint32_t b = seed + (uint32_t)i / 8;
            double period = 2.5 + 3.5 * rnd(b, 11), at = wrap(t + rnd(b, 12) * period, period), lifespan = 0.9;
            if (at > lifespan) break;
            double bx = rnd(b, 13) * W, by = 25 + 70 * rnd(b, 14);
            double vx = (rnd(id, 7) - 0.5) * 70, vy0 = -20 + 30 * rnd(id, 8), g = 260;
            double px = bx + vx * at, py = by + vy0 * at + 0.5 * g * at * at;
            x = wrap(px - cam * k, W) - mx;
            y = py;
            double vyn = vy0 + g * at, d = sqrt(vx * vx + vyn * vyn) + 1e-6, len = 3.5 * k;
            float a = (float)(fade * (1 - at / lifespan));
            quad(front ? FRONT_ADD : BACK_ADD, x, y, vx / d * len, vyn / d * len, -vyn / d * 0.3 * k, vx / d * 0.3 * k,
                 1.0f, 0.82f, 0.5f, a, 1.2f);
            break;
        }
        case LIFE_PETALS: {
            double vy = (10 + 10 * u) * k, sway = 12 * k * sin((0.4 + 0.5 * rnd(id, 7)) * t + ph);
            x = wrap(x0 + wind * k * t + sway - cam * k, W) - mx;
            y = wrap(y0 + vy * t, H) - my;
            double r = (1.3 + 0.7 * rnd(id, 8)) * k * (front ? 1.5 : 1.0), spin = (0.8 + 1.5 * rnd(id, 9)) * t + ph;
            double tilt = 0.3 + 0.7 * fabs(sin(0.9 * spin + ph));
            quad(list, x, y, r * cos(spin), r * sin(spin), -r * 0.55 * tilt * sin(spin), r * 0.55 * tilt * cos(spin),
                 1.0f, (float)(0.72 + 0.1 * u), 0.82f, 0.9f * fade, 3.0f);
            break;
        }
        case LIFE_FIREFLIES: {
            // low over the ground, wandering, glowing on and off
            double w1 = 0.2 + 0.3 * rnd(id, 7), w2 = 0.3 + 0.4 * rnd(id, 8);
            x = wrap(x0 + 18 * k * sin(w1 * t + ph) - cam * k, W) - mx;
            y = 110 + wrap(y0, 110) + 10 * k * sin(w2 * t + 2 * ph);
            double on = sin((0.5 + 0.5 * u) * t + 3 * ph), r = 0.6 * k * (front ? 1.4 : 1.0);
            float a = (float)(fade * (on > 0.55 ? (on - 0.55) / 0.45 : 0.0));
            quad(front ? FRONT_ADD : BACK_ADD, x, y, r * 3, 0, 0, r * 3, 0.75f, 1.0f, 0.4f, a, 1.2f);
            break;
        }
        }
    }
}

// Lightning: now and then, in a few seconds' slot, a flash and a flicker.
static float lightning(double t)
{
    const double slot = 5.0;
    long k = (long)floor(t / slot);
    float f = 0;
    for (long s = k - 1; s <= k; s++) {
        if (rnd((uint32_t)s, 21) > 0.55) continue;
        double at = t - (s * slot + 0.5 + 3.5 * rnd((uint32_t)s, 22));
        if (at < 0 || at > 1.2) continue;
        double e = exp(-at / 0.07) + (at > 0.16 ? 0.7 * exp(-(at - 0.16) / 0.1) : 0) + (at > 0.45 ? 0.35 * exp(-(at - 0.45) / 0.15) : 0);
        f = (float)fmax(f, e * (0.6 + 0.4 * rnd((uint32_t)s, 23)));
    }
    return f > 1 ? 1 : f;
}

// A strip light on the blink: now and then, in a few seconds' slot, a
// burst of dips a few frames each, now and then going right off.
static float flicker(double t)
{
    const double slot = 4.0;
    long k = (long)floor(t / slot);
    if (rnd((uint32_t)k, 31) > 0.6) return 0;
    double at = t - (k * slot + 0.3 + 2.8 * rnd((uint32_t)k, 32));
    if (at < 0 || at > 0.35 + 0.5 * rnd((uint32_t)k, 33)) return 0;
    uint32_t cell = (uint32_t)k * 64u + (uint32_t)(at * 20);
    if (at * 20 >= 1 && rnd(cell, 34) > 0.5) return 0;
    return (float)(0.5 + 0.5 * rnd(cell, 35));
}

/* ---------------------------------------------------------------- */
// Dust kicked up where a fighter lands, from a jump or knocked down. A
// landing is seen as it happens (a fighter off the floor is on it again)
// and kept by its frame number, where on the stage, how hard and the
// floor's colour there; the puff is then a function of the time since,
// like the rest. A rewind before one, or a state loaded, forgets it.

typedef struct { uint64_t frame; float x, y, power, r, g, b; } landing_t;
static landing_t landings[8];
static bool watching;
#define LANDING_SECONDS 1.3

// The floor round where it landed: the stage's own pixels (fx's mask, so
// not the fighters) in the rows under its feet, lightened, as dust is.
static void floor_colour(landing_t *l, int x, int y, const stage_life_t *s)
{
    const uint16_t *fb = video_base();
    const fx_frame_t *fx = fx_gl_frame();
    double sum[3] = { 0, 0, 0 };
    int n = 0;
    for (int yy = y + 1; yy < y + 9 && yy < 240; yy++)
        for (int xx = x - 40; xx <= x + 40; xx += 2) {
            if (xx < 0 || xx >= 320 || yy < 0 || !fx->stage[yy * 320 + xx]) continue;
            uint16_t p = fb[yy * 320 + xx];
            sum[0] += p & 31; sum[1] += p >> 5 & 31; sum[2] += p >> 10 & 31;
            n++;
        }
    float c[3] = { (s->mist >> 16 & 255) / 255.0f, (s->mist >> 8 & 255) / 255.0f, (s->mist & 255) / 255.0f };
    if (n) for (int k = 0; k < 3; k++) c[k] = (float)(sum[k] / n / 31);
    float w = s->p[0].kind == LIFE_SNOW ? 0.55f : 0.3f;
    l->r = c[0] + (1 - c[0]) * w;
    l->g = c[1] + (1 - c[1]) * w;
    l->b = c[2] + (1 - c[2]) * w;
}

static void watch_landings(const stage_life_t *s, uint64_t fr, bool jump, int step)
{
    static int32_t air[2], fall[2];
    for (int i = 0; i < 8; i++)
        if (jump || landings[i].frame > fr || (double)(fr - landings[i].frame) / FPS > LANDING_SECONDS)
            landings[i].power = 0;
    if (!game.fighter_air) return;
    for (int p = 0; p < 2; p++) {
        uint32_t b = game.fighter_p1 + (uint32_t)p * game.health_step;
        int32_t h = (int32_t)word(b + game.fighter_air);      // 8.8 off the floor
        if (jump || !watching) {
            air[p] = h;
            fall[p] = 0;
            continue;
        }
        if (step <= 0) continue;
        if (h > 0) {
            fall[p] = (air[p] - h) / step;                      // + while coming down
        } else if (air[p] > 0) {
            double v = fmax(fall[p], air[p] / step) / 256.0;    // pixels a frame as it landed
            if (v >= 2.5) {
                landing_t *l = &landings[0];
                for (int i = 1; i < 8; i++)
                    if (landings[i].power == 0 || (l->power > 0 && landings[i].frame < l->frame)) l = &landings[i];
                int x = (int16_t)(ram2[b + game.fighter_x] | ram2[b + game.fighter_x + 1] << 8);
                int y = (int16_t)(ram2[b + game.fighter_y] | ram2[b + game.fighter_y + 1] << 8);
                l->frame = fr;
                l->x = (float)x + camera();
                l->y = (float)y;
                l->power = (float)fmin(1.5, fmax(0.3, (v - 2) / 7));
                floor_colour(l, x, y, s);
                if (getenv("KI2_LIFE_DEBUG"))
                    fprintf(stderr, "life: frame %llu fighter %d landed at %d,%d, %.1f pixels a frame\n",
                            (unsigned long long)fr, p + 1, x, y, v);
            }
            fall[p] = 0;
        }
        air[p] = h;
    }
    watching = true;
}

// Each landing's puff: dust (or snow) blown out from the feet, rising a
// little, spreading and thinning; on a wet stage, drops thrown up and out,
// and in snow, flakes with the powder. Some in front of the fighters, some
// behind.
static void puffs(const stage_life_t *s)
{
    int kind = s->p[0].kind == LIFE_RAIN ? LIFE_RAIN : s->p[0].kind == LIFE_SNOW ? LIFE_SNOW : LIFE_DUST;
    for (int k = 0; k < 8; k++) {
        const landing_t *l = &landings[k];
        double a = F->t - l->frame / FPS;
        if (l->power <= 0 || a < 0 || a > LANDING_SECONDS) continue;
        double x0 = l->x - F->cam, y0 = l->y;
        uint32_t seed = (uint32_t)l->frame * 131u + (uint32_t)k * 0x1000u;
        int n = (int)((kind == LIFE_RAIN ? 14 : 36) + 34 * l->power);
        if (cfg.stage_life == 1) n = n * 2 / 3;
        for (int i = 0; i < n; i++) {
            uint32_t id = seed + (uint32_t)i;
            double side = rnd(id, 41) < 0.5 ? -1 : 1, u = rnd(id, 42), v = rnd(id, 43);
            bool front = rnd(id, 44) < 0.45;
            int list = front ? FRONT_ALPHA : BACK_ALPHA;
            if (kind == LIFE_RAIN || (kind == LIFE_SNOW && (i & 1))) {
                const double g = kind == LIFE_RAIN ? 420 : 300;
                double vx = side * (25 + 75 * u) * l->power;
                double vy = (kind == LIFE_RAIN ? 70 + 90 * v : 40 + 70 * v) * (0.6 + 0.4 * l->power);
                double life = 2 * vy / g;                       // back on the floor
                if (a > life) continue;
                double x = x0 + side * (2 + 8 * rnd(id, 45)) + vx * a, y = y0 - 1 - (vy * a - g / 2 * a * a);
                if (kind == LIFE_SNOW) {
                    double r = 0.6 + 0.5 * rnd(id, 48);
                    quad(list, x, y, r, 0, 0, r, 0.95f, 0.97f, 1.0f, (float)(0.9 * sqrt(1 - a / life)), 1.0f);
                    continue;
                }
                double dx = vx, dy = -(vy - g * a), d = sqrt(dx * dx + dy * dy) + 1e-6;
                dx /= d;
                dy /= d;
                quad(list, x, y, dx * 2.2, dy * 2.2, -dy * 0.35, dx * 0.35, 0.82f, 0.86f, 0.95f,
                     (float)(0.75 * (1 - a / life)), 0.6f);
            } else {
                double life = (0.6 + 0.6 * rnd(id, 46)) * (kind == LIFE_SNOW ? 0.8 : 1.0);
                if (a > life) continue;
                // out to both sides; the middle billows up higher
                const double tau = 0.22;
                double s = side * u, vx = s * 200 * l->power, rise = (3 + 24 * (1 - u) * v) * l->power;
                double x = x0 + s * 10 + vx * tau * (1 - exp(-a / tau));
                double y = y0 - 1 - rise * (1 - exp(-a / 0.3)) + 4 * rnd(id, 47);
                double r = (1.2 + 4.0 * rnd(id, 48)) * (1 + 3.5 * a / life) * (0.7 + 0.3 * l->power);
                double f = 1 - a / life;
                float al = (float)((kind == LIFE_SNOW ? 0.85 : 0.7) * (0.45 + 0.55 * rnd(id, 49)) * pow(f, 1.5) *
                                   fmin(1.0, a * 20)) * (front ? 0.85f : 1.0f);
                quad(list, x, y, r * 1.3, 0, 0, r, l->r, l->g, l->b, al, 1.8f);
            }
        }
    }
}

// A column of the picture that is black all the way down: KI1 leaves its
// last few so, and nothing is drawn over them.
static bool blank(const uint16_t *fb, int x)
{
    for (int y = game.hud_rows; y < 240; y += 3)
        if (fb[y * 320 + x] & 0x7fff) return false;
    return true;
}

bool life_prepare(life_frame_t *f)
{
    static const stage_life_t *last;
    static float level;
    static uint64_t last_frame;
    const stage_life_t *s = cfg.stage_life ? stage_now() : NULL;
    uint64_t fr = machine_frame();
    // fade in and out over a third of a second, as frames go by; after a
    // jump (a state loaded, a headless shot), straight to where it would be
    bool jump = fr > last_frame + 30 || fr + 30 < last_frame;
    int step = fr > last_frame ? (int)(fr - last_frame > 4 ? 4 : fr - last_frame) : 0;
    last_frame = fr;
    if (s && s != last) level = 0;
    if (s) last = s;
    level += (s ? 1 : -1) * step / 20.0f;
    if (jump) level = s ? 1 : 0;
    level = level < 0 ? 0 : level > 1 ? 1 : level;
    static int debug = -1;              // KI2_LIFE_DEBUG: print what it sees every second
    if (debug < 0) debug = getenv("KI2_LIFE_DEBUG") != NULL;
    if (debug && fr % 60 == 0 && game.stage && game.fighter_p1)
        fprintf(stderr, "life: frame %llu stage %d fight %d%d camera %.1f level %.2f%s\n",
                (unsigned long long)fr, stage_number(), ram2[game.fighter_p1 + 1] >> 7,
                ram2[game.fighter_p1 + game.health_step + 1] >> 7, camera(), level, s ? "" : " (not in the table)");
    if (s) watch_landings(s, fr, jump, step);
    else watching = false;
    if (!last || level <= 0) return false;
    s = last;
    F = f;
    f->s = s;
    f->level = level;
    f->t = (double)fr / FPS;
    f->cam = camera();
    // The mist, haze and heat shimmer move by the camera word as the game
    // keeps it, which on KI1 runs the other way from the view: on KI1's
    // stages (pre-rendered views that turn as they pan) that looked better
    // in play testing than moving them with the floor.
    f->air_cam = game.camera_reversed ? -f->cam : f->cam;
    f->flash = s->lights == LIFE_LIGHTNING ? lightning(f->t) : 0;
    f->dim = s->lights == LIFE_FLICKER ? flicker(f->t) : 0;
    const uint16_t *fb = video_base();
    int x0 = 0, x1 = 320;
    while (x1 > 280 && blank(fb, x1 - 1)) x1--;
    while (x0 < 40 && blank(fb, x0)) x0++;
    f->x0 = (float)x0;
    f->x1 = (float)x1;
    for (int l = 0; l < 4; l++) f->n[l] = 0;
    for (int k = 0; k < 2; k++)
        if (s->p[k].kind > LIFE_NONE && s->p[k].kind <= LIFE_FIREFLIES)
            particles(s, s->p[k].kind, s->p[k].amount, (uint32_t)(k + 1) * 0x10000u);
    puffs(s);
    return true;
}
