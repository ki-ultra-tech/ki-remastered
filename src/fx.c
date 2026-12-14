// Lighting and effects, the side that reads the game's draws (see fx.h).
#include "fx.h"
#include "config.h"
#include "game.h"
#include "hd.h"
#include "mem.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_DRAWS 256
#define OTHER 255                   // owner: something that isn't a sprite drew there last

bool fx_wanted(void) { return cfg.glow || cfg.lighting || cfg.soft_shadows; }

bool fx_init(void)
{
    if (fx_wanted() && !hd_watching()) hd_init("");
    return fx_on();
}

bool fx_on(void) { return fx_wanted() && hd_watching(); }

static uint32_t xrgb(uint16_t p)
{
    uint32_t r = (p & 31), g = (p >> 5) & 31, b = (p >> 10) & 31;
    return (r << 19 | (r >> 2) << 16) | (g << 11 | (g >> 2) << 8) | (b << 3 | b >> 2);
}

// Over the scoreboard: its glows (KI2's clock) neither glow nor light.
static bool in_hud(const hd_draw_t *d) { return d->y1 <= game.hud_rows && d->ry + d->rh <= game.hud_rows + 3; }

// A sprite that casts a shadow this frame is a fighter (or something else
// standing on the floor): the game draws the shadow from the same sprite.
static bool casts_shadow(const hd_draw_t *dr, int n, uint64_t hash)
{
    for (int i = 0; i < n; i++)
        if (dr[i].darkens && dr[i].hash == hash) return true;
    return false;
}

/* The glows as lights: each glow draw's light, added up (the colour it
   added, how much, and where its middle is), then those near each other
   taken as one (Cinder's flames, a fireball's parts), the strongest
   FX_LIGHTS kept. */
typedef struct { double w, x, y, r, g, b; } blob_t;

static void make_lights(const hd_draw_t *dr, int n, fx_frame_t *f)
{
    blob_t b[MAX_DRAWS];
    int nb = 0;
    for (int i = 0; i < n; i++) {
        const hd_draw_t *d = &dr[i];
        if (!d->glow || in_hud(d)) continue;
        blob_t s = { 0 };
        for (int y = 0; y < d->rh; y++)
            for (int x = 0; x < d->rw; x++) {
                int j = y * d->rw + x;
                uint16_t u = d->under[j], a = d->after[j];
                if (u == a) continue;
                int c[3];
                for (int ch = 0; ch < 3; ch++) c[ch] = (a >> 5 * ch & 31) - (u >> 5 * ch & 31);
                double l = ((c[0] > 0 ? c[0] : 0) + (c[1] > 0 ? c[1] : 0) + (c[2] > 0 ? c[2] : 0)) / 93.0;
                if (l <= 0) continue;
                s.w += l;
                s.x += l * (d->rx + x + 0.5);
                s.y += l * (d->ry + y + 0.5);
                s.r += c[0] > 0 ? c[0] : 0; s.g += c[1] > 0 ? c[1] : 0; s.b += c[2] > 0 ? c[2] : 0;
            }
        if (s.w < 4) continue;              // a speck
        s.x /= s.w; s.y /= s.w;
        int k = 0;                          // near another: one light
        while (k < nb && hypot(b[k].x - s.x, b[k].y - s.y) > 40) k++;
        if (k == nb) { b[nb++] = s; continue; }
        double w = b[k].w + s.w;
        b[k].x = (b[k].x * b[k].w + s.x * s.w) / w;
        b[k].y = (b[k].y * b[k].w + s.y * s.w) / w;
        b[k].w = w;
        b[k].r += s.r; b[k].g += s.g; b[k].b += s.b;
    }
    f->nlight = 0;
    while (f->nlight < FX_LIGHTS) {
        int best = -1;
        for (int k = 0; k < nb; k++)
            if (b[k].w > 0 && (best < 0 || b[k].w > b[best].w)) best = k;
        if (best < 0) break;
        blob_t *s = &b[best];
        // its colour at full brightness, then how strong: a fireball's
        // worth of light (a few hundred pixels at full) nearly all there is
        double m = fmax(s->r, fmax(s->g, s->b)), strength = 1 - exp(-s->w / 300.0);
        fx_light_t *l = &f->light[f->nlight++];
        l->x = (float)s->x; l->y = (float)s->y;
        l->radius = (float)fmin(150.0, 40.0 + 3.5 * sqrt(s->w));
        l->r = (float)(s->r / m * strength); l->g = (float)(s->g / m * strength); l->b = (float)(s->b / m * strength);
        s->w = 0;
    }
}

void fx_prepare(uint32_t *picture, fx_frame_t *f)
{
    static hd_draw_t dr[MAX_DRAWS];
    static uint8_t last[320 * 240], owner[320 * 240];   // 1 + the draw: the last to change a pixel, the last solid one
    static uint16_t add[320 * 240][3], clean[320 * 240];
    const uint16_t *fb = video_base();
    int n = hd_draws(dr, MAX_DRAWS);
    memset(last, 0, sizeof last);
    memset(owner, 0, sizeof owner);
    memset(add, 0, sizeof add);
    memset(f->dark, 0, sizeof f->dark);
    double ground = 0;
    int nground = 0;
    for (int i = 0; i < n; i++) {
        const hd_draw_t *d = &dr[i];
        bool hud = in_hud(d), shadow = d->darkens && d->hash;   // not the intros' darkened panels
        int top = -1;
        for (int y = 0; y < d->rh; y++)
            for (int x = 0; x < d->rw; x++) {
                int j = y * d->rw + x, p = (d->ry + y) * 320 + d->rx + x;
                uint16_t u = d->under[j], a = d->after[j];
                if (u == a) continue;
                last[p] = (uint8_t)(i + 1);
                if (d->glow) {                          // light added: not in front of anything
                    for (int ch = 0; !hud && ch < 3; ch++) {
                        int c = (a >> 5 * ch & 31) - (u >> 5 * ch & 31);
                        if (c > 0) add[p][ch] = (uint16_t)(add[p][ch] + c);
                    }
                } else if (d->darkens) {                // the floor still shows, darkened
                    int dk = shadow ? hd_darkening(u, a) : 0;
                    if (!dk) continue;
                    if (top < 0) top = d->ry + y;
                    if (!f->dark[p]) clean[p] = u;
                    f->dark[p] = (uint8_t)(255 - (255 - f->dark[p]) * (255 - dk) / 255);
                } else {                                // in front of the glows under it
                    owner[p] = (uint8_t)(i + 1);
                    for (int ch = 0; ch < 3; ch++) add[p][ch] = d->translucent ? add[p][ch] / 2 : 0;
                }
            }
        if (top >= 0) { ground += top; nground++; }
    }
    f->ground = nground ? (float)(ground / nground) : 210.0f;
    // shadow casters, by draw
    static bool fighter[MAX_DRAWS];
    for (int i = 0; i < n; i++)
        fighter[i] = dr[i].plain && !dr[i].glow && !dr[i].translucent && casts_shadow(dr, n, dr[i].hash);
    f->any_glow = f->any_dark = false;
    for (int p = 0; p < 320 * 240; p++) {
        int i = last[p] - 1;
        // something other than the blitter drew over the last draw: not ours
        if (i >= 0 && dr[i].after[(p / 320 - dr[i].ry) * dr[i].rw + p % 320 - dr[i].rx] != fb[p]) {
            owner[p] = OTHER;
            add[p][0] = add[p][1] = add[p][2] = 0;
            f->dark[p] = 0;
        }
        for (int ch = 0; ch < 3; ch++) {
            int v = add[p][ch] * 255 / 31;
            f->glow[p][ch] = (uint8_t)(v > 255 ? 255 : v);
        }
        f->any_glow |= add[p][0] || add[p][1] || add[p][2];
        // where the shadow still shows, the game's own comes out: the soft
        // one goes over the stage there
        bool shows = i >= 0 && dr[i].darkens && f->dark[p];
        if (shows && cfg.soft_shadows) picture[p] = xrgb(clean[p]);
        f->any_dark |= shows;
        // the stage: nothing solid drawn there, or the HD renderer took the
        // sprite out (it draws it again after the stage's effects)
        bool stage = !owner[p] || (owner[p] != OTHER && picture[p] != xrgb(fb[p]) && !shows);
        f->mask[p][0] = stage ? 255 : 0;
        f->mask[p][1] = owner[p] && owner[p] != OTHER && fighter[owner[p] - 1] ? 255 : 0;
        f->mask[p][2] = 0;
        f->mask[p][3] = 255;
    }
    if (cfg.lighting) make_lights(dr, n, f);
    else f->nlight = 0;
    const char *dbg = getenv("KI2_FX_DEBUG");
    if (dbg && *dbg == '2')
        for (int i = 0; i < n; i++)
            if (dr[i].glow)
                fprintf(stderr, "fx: glow %016llx at %d,%d %dx%d%s\n", (unsigned long long)dr[i].hash, dr[i].rx, dr[i].ry,
                        dr[i].rw, dr[i].rh, in_hud(&dr[i]) ? " (scoreboard)" : "");
    if (dbg)
        for (int i = 0; i < f->nlight; i++)
            fprintf(stderr, "fx: light %d at %.0f,%.0f radius %.0f colour %.2f %.2f %.2f\n", i, f->light[i].x, f->light[i].y,
                    f->light[i].radius, f->light[i].r, f->light[i].g, f->light[i].b);
}
