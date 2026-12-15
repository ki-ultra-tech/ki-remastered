// Glow and soft shadows, the side that reads the game's draws (see fx.h).
#include "fx.h"
#include "config.h"
#include "game.h"
#include "hd.h"
#include "life.h"
#include "mem.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_DRAWS 256
#define OTHER 255                   // owner: something that isn't a sprite drew there last

bool fx_wanted(void) { return cfg.glow || cfg.soft_shadows || life_wanted(); }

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

// Over the scoreboard: its glows (KI2's clock) get no bloom.
static bool in_hud(const hd_draw_t *d) { return d->y1 <= game.hud_rows && d->ry + d->rh <= game.hud_rows + 3; }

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
        f->stage[p] = stage ? 255 : 0;
    }
    if (getenv("KI2_FX_DEBUG"))
        for (int i = 0; i < n; i++)
            if (dr[i].glow)
                fprintf(stderr, "fx: glow %016llx at %d,%d %dx%d%s\n", (unsigned long long)dr[i].hash, dr[i].rx, dr[i].ry,
                        dr[i].rw, dr[i].rh, in_hud(&dr[i]) ? " (scoreboard)" : "");
}
