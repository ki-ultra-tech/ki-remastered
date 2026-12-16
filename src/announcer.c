// Announcer voice pack (announcer.h, docs/announcer-voice-pack.md).
#include "announcer.h"
#include "config.h"
#include "game.h"
#include "machine.h"
#include "mem.h"
#include "sound.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// The lines, by file name (<name>.wav). The arcade's names come first, in
// the order of the games' calls for 3 to 12+ hits; then the 2013 game's,
// and Holy Shit, for combos of 50 hits or more; Show no mercy, for a
// fighter in danger.
enum { L_TRIPLE, L_SUPER, L_HYPER, L_BRUTAL, L_MASTER, L_AWESOME, L_BLASTER, L_MONSTER, L_KING, L_KILLER,
       L_QUAD, L_SOLID, L_EXTREME, L_INSANE, L_BEASTLY, L_CRAZY, L_GODLIKE, L_HOLY,
       L_ULTRA, L_BREAKER, L_MERCY, NLINES };
static const char *const line_names[NLINES] = {
    "triple", "super", "hyper", "brutal", "master", "awesome", "blaster", "monster", "king", "killer",
    "quad", "solid", "extreme", "insane", "beastly", "crazy", "godlike", "holy-shit",
    "ultra", "combo-breaker", "show-no-mercy",
};

// Names by hit count, each from `hits` up to the next. The 2013 game's
// (its "Basic", 2 hits, is left out: the arcade games call nothing under 3),
// then Holy Shit from 50...
typedef struct { int hits, line; } tier_t;
static const tier_t tiers_2013[] = {
    { 3, L_TRIPLE }, { 4, L_QUAD }, { 5, L_SOLID }, { 6, L_HYPER }, { 7, L_BRUTAL },
    { 8, L_MASTER }, { 9, L_BLASTER }, { 10, L_EXTREME }, { 12, L_AWESOME }, { 14, L_MONSTER },
    { 16, L_INSANE }, { 18, L_BEASTLY }, { 21, L_KING }, { 24, L_CRAZY }, { 27, L_KILLER }, { 30, L_GODLIKE },
    { 50, L_HOLY }, { 0, 0 }
};
// ...and the arcade's up to 15 hits, then the 2013 game's new names, three
// hits each and none of the arcade's said again, then Holy Shit (`extended`).
static const tier_t tiers_extended[] = {
    { 16, L_INSANE }, { 19, L_BEASTLY }, { 22, L_CRAZY }, { 25, L_GODLIKE }, { 50, L_HOLY },
    { 0, 0 }
};

static struct { int16_t *pcm; uint32_t len, rate; } clips[NLINES];
static bool on;

/* ---------------------------------------------------------------- */
/* WAV files: PCM 8/16/24/32-bit or float, any rate, mixed to mono   */
/* ---------------------------------------------------------------- */

static uint32_t le(const uint8_t *p, int n)
{
    uint32_t v = 0;
    for (int i = n - 1; i >= 0; i--) v = v << 8 | p[i];
    return v;
}

static int sample_at(const uint8_t *p, int bits, bool fl)
{
    if (fl) { float f; memcpy(&f, p, 4); f = f > 1 ? 1 : f < -1 ? -1 : f; return (int)(f * 32767); }
    switch (bits) {
    case 8:  return (p[0] - 128) << 8;
    case 16: return (int16_t)le(p, 2);
    case 24: return (int32_t)(le(p, 3) << 8) >> 16;
    default: return (int32_t)le(p, 4) >> 16;
    }
}

static bool load_wav(const char *path, int16_t **pcm, uint32_t *len, uint32_t *rate)
{
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t *b = size > 44 && size < (64 << 20) ? malloc((size_t)size) : NULL;
    bool ok = b && fread(b, 1, (size_t)size, f) == (size_t)size;
    fclose(f);
    if (!ok || memcmp(b, "RIFF", 4) || memcmp(b + 8, "WAVE", 4)) { free(b); return false; }
    int fmt = 0, chans = 0, bits = 0;
    const uint8_t *data = NULL;
    uint32_t data_len = 0;
    for (long at = 12; at + 8 <= size; ) {
        uint32_t n = le(b + at + 4, 4);
        const uint8_t *c = b + at + 8;
        if (n > (uint32_t)(size - at - 8)) n = (uint32_t)(size - at - 8);
        if (!memcmp(b + at, "fmt ", 4) && n >= 16) {
            fmt = (int)le(c, 2); chans = (int)le(c + 2, 2); *rate = le(c + 4, 4); bits = (int)le(c + 14, 2);
            if (fmt == 0xfffe && n >= 26) fmt = (int)le(c + 24, 2);    // WAVE_FORMAT_EXTENSIBLE: its sub-format
        } else if (!memcmp(b + at, "data", 4)) { data = c; data_len = n; }
        at += 8 + n + (n & 1);
    }
    bool fl = fmt == 3 && bits == 32;
    int width = bits / 8;
    if (!data || chans < 1 || chans > 8 || *rate < 4000 || *rate > 192000 || !(fmt == 1 || fl) ||
        !(bits == 8 || bits == 16 || bits == 24 || bits == 32)) { free(b); return false; }
    *len = data_len / (uint32_t)(width * chans);
    *pcm = malloc((*len ? *len : 1) * sizeof **pcm);
    for (uint32_t i = 0; i < *len; i++) {
        int sum = 0;
        for (int ch = 0; ch < chans; ch++) sum += sample_at(data + ((size_t)i * chans + ch) * width, bits, fl);
        (*pcm)[i] = (int16_t)(sum / chans);
    }
    free(b);
    return *len > 0;
}

// Scale a line to the loudness of the game's own line for the same call
// (game.announcer_loudness): files extracted from other games are often
// mastered several times louder. Loudness as ITU-R BS.1770 measures it,
// close to how loud speech sounds: K-weighted (the highs count more and
// rumble not at all), in 400 ms blocks every 100 ms, with the quiet ones
// (reverb tails) left out. Levelled by the RMS of their loudest 20 ms
// stretches instead, the 2013 game's lines came out 1 to 2 dB quieter.
#define PI 3.14159265358979

// K-weighting at any sample rate: a high shelf (+4 dB above ~1.7 kHz),
// then a high pass at ~38 Hz; coefficients derived as in libebur128.
static void k_weight(double rate, double b[2][3], double a[2][3])
{
    double K = tan(PI * 1681.974450955533 / rate), Q = 0.7071752369554196;
    double vh = pow(10, 3.999843853973347 / 20), vb = pow(vh, 0.4996667741545416);
    double a0 = 1 + K / Q + K * K;
    b[0][0] = (vh + vb * K / Q + K * K) / a0;
    b[0][1] = 2 * (K * K - vh) / a0;
    b[0][2] = (vh - vb * K / Q + K * K) / a0;
    a[0][1] = 2 * (K * K - 1) / a0;
    a[0][2] = (1 - K / Q + K * K) / a0;
    K = tan(PI * 38.13547087602444 / rate);
    Q = 0.5003270373238773;
    a0 = 1 + K / Q + K * K;
    b[1][0] = 1; b[1][1] = -2; b[1][2] = 1;
    a[1][1] = 2 * (K * K - 1) / a0;
    a[1][2] = (1 - K / Q + K * K) / a0;
}

// Loudness in LUFS, full scale being a 16-bit sample's.
static double loudness(const int16_t *pcm, uint32_t len, uint32_t rate)
{
    double b[2][3], a[2][3], z[2][2] = { { 0 } };
    k_weight(rate, b, a);
    uint32_t step = rate / 10, n = len / step;      // 100 ms steps
    if (!n) { n = 1; step = len; }
    double *sq = calloc(n, sizeof *sq);             // each step's sum of squares
    for (uint32_t i = 0; i < n * step; i++) {
        double v = pcm[i] / 32768.0;
        for (int s = 0; s < 2; s++) {               // the two biquads, transposed direct form II
            double y = b[s][0] * v + z[s][0];
            z[s][0] = b[s][1] * v - a[s][1] * y + z[s][1];
            z[s][1] = b[s][2] * v - a[s][2] * y;
            v = y;
        }
        sq[i / step] += v * v;
    }
    // blocks of four steps (a shorter line: one block), gated at -70 LUFS,
    // then at 10 LU under the mean of those
    uint32_t span = n < 4 ? n : 4, blocks = n - span + 1;
    double *ms = malloc(blocks * sizeof *ms), gate = pow(10, (-70 + 0.691) / 10), sum = 0, out = -200;
    int count = 0;
    for (uint32_t k = 0; k < blocks; k++) {
        ms[k] = 0;
        for (uint32_t s = 0; s < span; s++) ms[k] += sq[k + s];
        ms[k] /= (double)span * step;
        if (ms[k] > gate) { sum += ms[k]; count++; }
    }
    if (count) {
        double rel = sum / count / 10;
        sum = 0; count = 0;
        for (uint32_t k = 0; k < blocks; k++)
            if (ms[k] > gate && ms[k] > rel) { sum += ms[k]; count++; }
        out = -0.691 + 10 * log10(sum / count);
    }
    free(ms);
    free(sq);
    return out;
}

// The game's call (as combo_sounds) a line is as loud as: its own, for the
// arcade's names; for the 2013 game's, the one said at about the same count.
static int call_of(int line)
{
    switch (line) {
    case L_QUAD:    return L_SUPER;             // 4 hits
    case L_SOLID:   return L_HYPER;             // 5
    case L_EXTREME: return L_MONSTER;           // 10
    case L_INSANE: case L_BEASTLY: case L_CRAZY: case L_GODLIKE: case L_HOLY:
        return L_KILLER;                        // past 15: said where the game says Killer
    case L_MERCY:   return L_KILLER;            // no call of the game's: as loud as its loudest name
    case L_ULTRA:   return 10;
    case L_BREAKER: return 11;
    default:        return line;                // Triple to Killer: calls 0-9
    }
}

static double target_loudness(int line)
{
    double l = game.announcer_loudness[call_of(line)], sum = 0;
    int n = 0;
    for (int k = 0; !l && k < 12; k++)
        if (game.announcer_loudness[k]) { sum += game.announcer_loudness[k]; n++; }
    return l ? l : n ? sum / n : 0;
}

static void level_clip(int line, int16_t *pcm, uint32_t len, uint32_t rate)
{
    int peak = 0;
    for (uint32_t i = 0; i < len; i++) peak = abs(pcm[i]) > peak ? abs(pcm[i]) : peak;
    double target = target_loudness(line);
    if (!target || !peak) return;
    // from the first sound to the last, so silence around the line doesn't
    // move the blocks
    uint32_t from = 0, to = len;
    while (from < to && abs(pcm[from]) * 50 <= peak) from++;
    while (to > from && abs(pcm[to - 1]) * 50 <= peak) to--;
    double l = loudness(pcm + from, to - from, rate);
    if (l < -100) return;
    double gain = pow(10, (target - l) / 20);
    if (peak * gain > 32767) gain = 32767.0 / peak;     // never clipped
    for (uint32_t i = 0; i < len; i++) {
        double v = pcm[i] * gain;
        pcm[i] = (int16_t)(v < 0 ? v - 0.5 : v + 0.5);
    }
}

/* ---------------------------------------------------------------- */

bool announcer_load(void)
{
    for (int i = 0; i < NLINES; i++) { free(clips[i].pcm); clips[i].pcm = NULL; }
    on = false;
    sound_watch_calls(false);
    if (!cfg.announcer_pack || !game.combo_sounds[11]) return false;
    char dir[1100], path[1200];
    if (*cfg.announcer_dir) snprintf(dir, sizeof dir, "%s", cfg.announcer_dir);
    else snprintf(dir, sizeof dir, "%sannouncer", data_dir());
    int found = 0;
    for (int i = 0; i < NLINES; i++) {
        snprintf(path, sizeof path, "%s/%s.wav", dir, line_names[i]);
        if (load_wav(path, &clips[i].pcm, &clips[i].len, &clips[i].rate)) {
            level_clip(i, clips[i].pcm, clips[i].len, clips[i].rate);
            found++;
        }
        else { free(clips[i].pcm); clips[i].pcm = NULL; }
    }
    fprintf(stderr, "announcer: %d of %d lines in %s\n", found, NLINES, dir);
    on = found > 0;
    sound_watch_calls(on);
    return on;
}

bool announcer_on(void) { return on; }

const int16_t *announcer_clip(int line, uint32_t *len, uint32_t *rate)
{
    if (line < 0 || line >= NLINES || !clips[line].pcm) return NULL;
    *len = clips[line].len;
    *rate = clips[line].rate;
    return clips[line].pcm;
}

int announcer_gain(void) { return cfg.announcer_volume < 0 ? 0 : cfg.announcer_volume > 400 ? 400 : cfg.announcer_volume; }

// The name a combo the game calls by its name index k (3-12+ hits), `hits`
// long (0: unknown), should get.
static int name_for(int k, int hits)
{
    const tier_t *t = cfg.announcer_names == 1 ? tiers_extended : cfg.announcer_names == 2 ? tiers_2013 : NULL;
    int line = k;
    for (; t && t->hits && hits >= 3; t++)
        if (hits >= t->hits) line = t->line;
    return line;
}

static int start(int line)
{
    return sound_voice_playing() == line ? ANNOUNCER_KEEP : line;
}

// How to say `line` where the game calls its line `own` (`recorded`: the
// game has a recording of it). The game's own line when it is the right
// one and the pack is only for new lines; else the pack's file; else the
// game's own name for the combo.
static int say(int line, int own, bool recorded)
{
    if (line == own && recorded && cfg.announcer_lines == 0) return -1;
    if (clips[line].pcm) return start(line);
    return line != own ? say(own, own, recorded) : -1;
}

int announcer_line(const char *name)
{
    for (int i = 0; name && i < NLINES; i++)
        if (!strcmp(line_names[i], name)) return i;
    return -1;
}

const char *announcer_line_name(int line) { return line >= 0 && line < NLINES ? line_names[line] : NULL; }

int announcer_says_instead(int own, int hits)
{
    if (!on || own < L_TRIPLE || own > L_KILLER) return -1;
    if (own < L_KILLER ? hits != own + 3 : hits < 12 || hits >= 99) return -1;
    int line = name_for(own, hits);
    return line != own && clips[line].pcm ? line : -1;     // without its file, the game's name
}

int announcer_call(uint16_t sound)
{
    if (!on || !sound) return -1;
    int k = 0;
    while (k < 12 && game.combo_sounds[k] != sound) k++;
    if (k == 12) return -1;
    if (k == 10) return say(L_ULTRA, L_ULTRA, true);
    if (k == 11) return say(L_BREAKER, L_BREAKER, true);
    // the hit count, if what RAM holds fits the call (other game versions
    // may keep it elsewhere): name k is for k+3 hits, the last for 12 or more
    int hits = game.combo_hits ? ram2[game.combo_hits] : 0;
    if (k < 9 ? hits != k + 3 : hits < 12 || hits >= 99) hits = 0;
    return say(name_for(k, hits), k, true);
}

static bool sound_muted(void)
{
    for (int i = 0; i < 2; i++)
        if (game.sound_mute[i] && ram2[game.sound_mute[i]]) return true;
    return false;
}

static bool game_muted(void) { return sound_muted() || (game.combo_quiet && ram2[game.combo_quiet]); }

// Show no mercy: said as a fighter goes into danger (profile `danger`),
// once the line the pack is saying, if any, has ended. The game keeps its
// combo calls quiet then (combo_quiet), so only its own sound muting
// counts.
static bool danger_was, mercy_due;

static bool in_danger(void) { return game.danger && ram2[game.danger]; }

void announcer_loaded(void) { danger_was = in_danger(); }

static void mercy(void)
{
    bool danger = in_danger();
    if (danger && !danger_was) mercy_due = clips[L_MERCY].pcm != NULL;
    danger_was = danger;
    if (!danger) mercy_due = false;
    if (!mercy_due) return;
    int playing = sound_voice_playing();
    if (playing == L_MERCY) mercy_due = false;              // a frame run again: already said
    else if (playing < 0) {
        mercy_due = false;
        if (!sound_muted()) sound_voice_start(L_MERCY);
    }
}

// The game calls a combo's name in the frame its countdown reaches
// combo_call_at; the ones it has no line for (sound 0) are spoken here.
void announcer_frame(void)
{
    if (!on) return;
    mercy();
    if (!game.combo_display) return;
    for (int p = 0; p < 2; p++) {
        const uint8_t *c = &ram2[game.combo_display + 2u * p];
        int hits = c[1];
        if (c[0] != game.combo_call_at || hits < 3 || hits >= 99) continue;
        int k = hits < 12 ? hits - 3 : 9;
        bool ultra = hits >= 13 && game.combo_ultra && (ram2[game.combo_ultra] | ram2[game.combo_ultra + 1]);
        if (ultra || game.combo_sounds[k] || game_muted()) continue;    // the game's own call, or none
        int line = say(name_for(k, hits), k, false);
        if (line >= 0) sound_voice_start(line);
    }
}
