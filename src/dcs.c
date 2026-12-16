// Midway DCS (rev 1, "2K" external RAM) sound board: ADSP-2105 + 8 sound EPROMs.
#include "adsp.h"
#include "adsprec.h"
#include "announcer.h"
#include "sound.h"
#include "game.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define ROM_WORDS   0x800000u          // 16 MB 16-bit region, EPROMs on the low byte
#define BANK_WORDS  0x1000u
#define RING        65536

static uint16_t *rom;
static bool roms_ok;

static struct {                        // board state (saved in save states)
    uint32_t ext_pm[0x800];            // 2K x 24-bit, shared program/data RAM
    uint16_t bank;
    uint16_t input_data;
    bool     input_full;
    bool     held;                     // reset line asserted by the host
    double   rate;
} d;

// The DSP's time slices, run later in one go. The machine gives it a few
// cycles every 256 CPU cycles; running thousands of those back to back
// instead keeps its code and state in the caches (about 4% faster overall).
// Nothing sees the board in between except through the functions below, and
// each of them first runs what is queued, with the same slices in the same
// order: the result is exactly as if every slice had run on time.
static struct {
    uint16_t cycles[16384];             // a slice is ~26 cycles
    unsigned n;
} queued;

static void ran(int cycles);

static void catch_up(void)
{
    for (unsigned i = 0; i < queued.n; i++)
        if (!d.held) { adsp_run(queued.cycles[i]); ran(queued.cycles[i]); }
    queued.n = 0;
}

static struct {                        // output to the host's audio, not machine state
    int16_t  ring[RING];
    unsigned wpos, rpos;
    bool     log;
} output;

// The announcer voice pack (sound.h, announcer.c). A line it replaces can't
// be kept from the board without changing the emulation, so a stand-in, a
// copy of the board as it was just before the call, runs alongside without
// being sent it, and what is heard comes from the stand-in, with the pack's
// line, until the two sound alike again. The stand-in is swapped in for its
// own runs, which leaves the board the game sees exactly as it was. None of
// this is machine state: it follows rewind, run-ahead and rollback through
// copies kept with the checkpoints taken while it is busy (sound_state).
static size_t board_len;                // d and the DSP, as in sound_state
static uint8_t *swap;                   // the real board while the stand-in runs

static struct {                         // the commands, while the pack is on
    bool     on;
    int      last;                      // the last word sent, -1 none
    uint8_t *before;                    // the board just before it was sent
    unsigned before_at;                 // the output position then
    uint32_t cycles;                    // DSP cycles run since
} watch;

static struct {
    bool     on, running, replaying;
    uint8_t *board, *before;            // the stand-in, and as it was before the last word
    uint32_t pending;                   // DSP cycles it is behind the real board
    int16_t  ring[RING];                // its samples, at the same positions as output's
    unsigned from, wpos;                // it has [from, wpos)
    unsigned quiet_from;                // from here on its samples have none of the pack's line
    int      same, fade;                // while heard: samples alike in a row, fade-out left
} sb;

static struct {
    int    line;                        // the pack's line playing, -1 none
    double pos;                         // in its samples
} voice = { -1, 0 };

static void stand_in_sample(int16_t s);
static int16_t voice_mix(int16_t s);

static void boot(void)
{
    // ADSP-21xx boot format: 4 bytes per instruction (MSB first), page length in byte 3
    const uint16_t *src = &rom[(d.bank * BANK_WORDS) % ROM_WORDS];
    uint32_t *ipm = adsp_internal_pm();
    int words = ((src[3] & 0xff) + 1) * 8;
    for (int i = 0; i < words && i < 0x400; i++)
        ipm[i] = (uint32_t)(src[i * 4] & 0xff) << 16 | (uint32_t)(src[i * 4 + 1] & 0xff) << 8 | (src[i * 4 + 2] & 0xff);
    adsp_code_reload();
}

// The 2K external RAM appears at program addresses 0x0800-0x1fff (three
// times) and, by its upper 16 bits, at data addresses 0x0000-0x1fff.
static void ext_changed(uint16_t i)
{
    for (uint16_t pm = 0x0800; pm < 0x2000; pm += 0x0800) adsp_pm_changed(pm | (i & 0x7ff));
}

static void board_reset(void)
{
    d.bank = 0;
    d.input_full = false;
    adsp_reset();
    adsp_set_irq(ADSP_IRQ0, false);
    adsp_set_irq(ADSP_IRQ1, false);
    adsp_set_irq(ADSP_IRQ2, false);
    boot();
}

static uint32_t pm_read(uint16_t addr)
{
    if (addr >= 0x0800 && addr < 0x2000) return d.ext_pm[addr & 0x7ff];
    return 0;
}

static void pm_write(uint16_t addr, uint32_t v)
{
    if (addr >= 0x0800 && addr < 0x2000) { d.ext_pm[addr & 0x7ff] = v; ext_changed(addr); }
}

static uint16_t dm_read(uint16_t addr)
{
    if (addr < 0x2000) return (uint16_t)(d.ext_pm[addr & 0x7ff] >> 8);
    if (addr < 0x3000) return rom[((uint32_t)d.bank * BANK_WORDS + (addr - 0x2000)) % ROM_WORDS];
    if (addr >= 0x3400 && addr < 0x3800) {
        // reading the input latch acknowledges it
        d.input_full = false;
        adsp_set_irq(ADSP_IRQ2, false);
        return d.input_data;
    }
    return 0xffff;
}

static void dm_write(uint16_t addr, uint16_t v)
{
    if (addr < 0x2000) {
        uint32_t *p = &d.ext_pm[addr & 0x7ff];
        *p = ((uint32_t)v << 8) | (*p & 0xff);
        ext_changed(addr);
        return;
    }
    if (addr >= 0x3000 && addr < 0x3400) { d.bank = v & 0x7ff; return; }
    // 0x3400-0x37ff output latch: KI2 has no read-back path to the host
}

static void sample_out(int16_t s)
{
    if (sb.running) { stand_in_sample(s); return; }
    if (voice.line >= 0 && !sb.on) s = voice_mix(s);
    output.ring[output.wpos++ % RING] = s;
    if (output.wpos - output.rpos > RING) output.rpos = output.wpos - RING;
}

static void sample_rate(double hz)
{
    if (output.log && hz != d.rate) fprintf(stderr, "dcs: sample rate %.1f Hz\n", hz);
    d.rate = hz;
}

static void reboot(void)
{
    adsp_reset();
    boot();
}

static bool load_rom(const char *dir, const char *name, uint32_t word_offset)
{
    char path[4096];
    snprintf(path, sizeof path, "%s/%s", dir, name);
    FILE *f = fopen(path, "rb");
    if (!f) { perror(path); return false; }
    uint8_t *buf = malloc(0x80000);
    size_t n = fread(buf, 1, 0x80000, f);
    fclose(f);
    for (size_t i = 0; i < n; i++) rom[word_offset + i] = 0xff00 | buf[i];
    free(buf);
    return n == 0x80000;
}

bool sound_init(const char *rom_dir)
{
    const char *const *names = game.sound_roms;
    output.log = getenv("KI2_LOG_SOUND") != NULL;
    rom = malloc(ROM_WORDS * sizeof(uint16_t));
    for (uint32_t i = 0; i < ROM_WORDS; i++) rom[i] = 0xffff;
    bool ok = true;
    for (int i = 0; i < 8; i++)
        ok &= load_rom(rom_dir, names[i], (uint32_t)i * 0x100000u);
    if (!ok) fprintf(stderr, "dcs: sound ROMs missing, running silent\n");
    roms_ok = ok;

    sound_power_on();
    return ok;
}

/* ---------------------------------------------------------------- */
/* The announcer voice pack's stand-in (see the top of the file)     */
/* ---------------------------------------------------------------- */

#define CONVERGE 2048               // samples alike in a row: the board is heard again
#define LINGER   (31250 * 4)        // or, failing that, this long after the pack's line...
#define FADE     512                // ...with a fade
#define KEEP     8                  // checkpoints remembered while the pack is busy

static struct {
    bool     used, on;
    uint8_t *real, *board, *before; // the board as saved, and the stand-in then
    int      quiet;                 // its samples since the pack's line
    int      line;
    double   pos;
} kept[KEEP];
static unsigned kept_next;

static void board_save(uint8_t *buf)
{
    memcpy(buf, &d, sizeof d);
    adsp_state(buf + sizeof d, false);
}

static void board_load(uint8_t *buf)
{
    memcpy(&d, buf, sizeof d);
    adsp_state(buf + sizeof d, true);
    adsp_code_reload();
}

static void ran(int cycles)
{
    if (!watch.on) return;
    watch.cycles += (uint32_t)cycles;
    if (sb.on) sb.pending += (uint32_t)cycles;
}

static void deliver(uint16_t data)
{
    d.input_data = data;
    d.input_full = true;
    adsp_set_irq(ADSP_IRQ2, true);
}

// Bring the stand-in up to the board's time, then send it `word` (-1: none).
// Only after catch_up(): the board's queued slices aren't in the copies.
static void stand_in_step(int word)
{
    if (!sb.on || (!sb.pending && word < 0)) return;
    board_save(swap);
    board_load(sb.board);
    sb.running = true;
    if (sb.pending && !d.held) adsp_run((int)sb.pending);
    sb.running = false;
    sb.pending = 0;
    if (word >= 0) { board_save(sb.before); deliver((uint16_t)word); }
    board_save(sb.board);
    board_load(swap);
}

static void drop_stand_in(void)
{
    sb.on = false;
    sb.pending = 0;
    voice.line = -1;
    watch.last = -1;
    watch.cycles = 0;
}

// The pack's line, resampled to the board's rate: averaged over each step
// when the file's rate is higher, so it doesn't alias.
static int16_t voice_mix(int16_t s)
{
    uint32_t len, rate;
    const int16_t *pcm = voice.line >= 0 ? announcer_clip(voice.line, &len, &rate) : NULL;
    uint32_t i = (uint32_t)voice.pos;
    if (!pcm || i >= len || d.rate <= 0) { voice.line = -1; return s; }
    double step = rate / d.rate, next = voice.pos + step;
    int v;
    if (step > 1) {
        uint32_t end = (uint32_t)next < len ? (uint32_t)next : len;
        int sum = 0, n = 0;
        for (uint32_t k = i; k < end || !n; k++, n++) sum += pcm[k < len ? k : len - 1];
        v = sum / n;
    } else {
        int b = i + 1 < len ? pcm[i + 1] : 0;
        v = (int)(pcm[i] + (b - pcm[i]) * (voice.pos - i));
    }
    voice.pos = next;
    v = v * announcer_gain() / 100 + s;
    return (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
}

static void stand_in_sample(int16_t s)
{
    if (!sb.replaying && voice.line >= 0) { s = voice_mix(s); sb.quiet_from = sb.wpos + 1; }
    sb.ring[sb.wpos++ % RING] = s;
}

// What is heard at output position i, the board's sample being `real`.
static int16_t stand_in_pick(unsigned i, int16_t real)
{
    if ((int)(i - sb.from) < 0 || (int)(sb.wpos - i) <= 0) return real;
    int16_t t = sb.ring[i % RING];
    if (sb.fade) {
        int v = real + (t - real) * sb.fade / FADE;
        if (!--sb.fade) sb.on = false;
        return (int16_t)v;
    }
    if ((int)(i - sb.quiet_from) >= 0) {
        sb.same = t == real ? sb.same + 1 : 0;
        if (sb.same >= CONVERGE) sb.on = false;          // the game's line is over: no seam
        else if (i - sb.quiet_from > LINGER) sb.fade = FADE;
    }
    return t;
}

// A word for the board. Two in a row make a sound call; when the pack
// replaces that one, the stand-in goes back to before the first word and
// runs on without either.
static void watch_word(uint16_t w)
{
    stand_in_step(-1);
    int line = watch.last >= 0 && watch.last < 0x100 && w < 0x100 ? announcer_call((uint16_t)(watch.last << 8 | w)) : -1;
    if (line == -1) {
        board_save(watch.before);
        watch.before_at = output.wpos;
        watch.cycles = 0;
        watch.last = w;
        stand_in_step(w);
        return;
    }
    if (!sb.on) {
        memcpy(sb.board, watch.before, board_len);
        sb.on = true;
        sb.from = watch.before_at;
        sb.same = sb.fade = 0;
    } else memcpy(sb.board, sb.before, board_len);
    sb.wpos = sb.quiet_from = watch.before_at;
    sb.pending = watch.cycles;
    sb.replaying = true;
    stand_in_step(-1);
    sb.replaying = false;
    if (line >= 0) { voice.line = line; voice.pos = 0; }
    watch.last = -1;
}

// Checkpoints (sound_state): what the stand-in and the line were when the
// board was saved as `real`, so going back to it brings them back too.
static void keep_checkpoint(const uint8_t *real)
{
    if (!sb.on && voice.line < 0) return;
    unsigned i = kept_next++ % KEEP;
    memcpy(kept[i].real, real, board_len);
    if (sb.on) { memcpy(kept[i].board, sb.board, board_len); memcpy(kept[i].before, sb.before, board_len); }
    kept[i].used = true;
    kept[i].on = sb.on;
    kept[i].quiet = (int)(sb.wpos - sb.quiet_from);
    kept[i].line = voice.line;
    kept[i].pos = voice.pos;
}

static void resume_checkpoint(const uint8_t *real)
{
    drop_stand_in();            // also a call half sent: it belongs to the state left
    for (int i = 0; i < KEEP; i++) {
        if (!kept[i].used || memcmp(kept[i].real, real, board_len)) continue;
        if (kept[i].on) {
            memcpy(sb.board, kept[i].board, board_len);
            memcpy(sb.before, kept[i].before, board_len);
            sb.on = true;
            sb.from = sb.wpos = output.wpos;
            sb.quiet_from = output.wpos - (unsigned)kept[i].quiet;
            sb.same = sb.fade = 0;
        }
        voice.line = kept[i].line;
        voice.pos = kept[i].pos;
        return;
    }
}

void sound_watch_calls(bool on)
{
    catch_up();
    if (on && !swap) {
        board_len = sizeof d + adsp_core_size();
        uint8_t *mem = malloc(board_len * (4 + 3 * KEEP));
        if (!mem) on = false;
        else {
            swap = mem; watch.before = mem + board_len; sb.board = mem + 2 * board_len; sb.before = mem + 3 * board_len;
            for (int i = 0; i < KEEP; i++) {
                kept[i].real = mem + (4 + 3 * i) * board_len;
                kept[i].board = kept[i].real + board_len;
                kept[i].before = kept[i].real + 2 * board_len;
            }
        }
    }
    watch.on = on;
    drop_stand_in();
    for (int i = 0; i < KEEP; i++) kept[i].used = false;
}

int sound_voice_playing(void) { return voice.line; }

void sound_voice_start(int line)
{
    if (!watch.on) return;
    catch_up();
    stand_in_step(-1);
    voice.line = line;
    voice.pos = 0;
}

// Everything back to power-on, including the DSP's RAM (identical on every machine).
void sound_power_on(void)
{
    queued.n = 0;
    drop_stand_in();
    static const adsp_hooks_t h = {
        .pm_read = pm_read, .pm_write = pm_write,
        .dm_read = dm_read, .dm_write = dm_write,
        .sample_out = sample_out, .sample_rate = sample_rate,
        .sysctl_reboot = reboot,
    };
    adsp_init(&h);
    memset(&d, 0, sizeof d);
    d.rate = 31250;
    board_reset();
}

void sound_reset_w(bool state)
{
    catch_up();
    if (!state) {
        if (!d.held && output.log) fprintf(stderr, "dcs: reset asserted\n");
        d.held = true;
        board_reset();
        drop_stand_in();
    } else d.held = false;
}

void sound_data_w(uint16_t data)
{
    catch_up();
    if (output.log) fprintf(stderr, "dcs: cmd %04x\n", data);
    if (watch.on) watch_word(data);
    deliver(data);
}

bool sound_input_empty(void) { catch_up(); return !d.input_full; }

size_t sound_state(uint8_t *buf, bool load)
{
    if (buf && load) queued.n = 0;      // what was queued belongs to the state being left
    else if (buf) { catch_up(); stand_in_step(-1); }
    size_t n = sizeof d;
    if (buf && load) memcpy(&d, buf, sizeof d);
    else if (buf) memcpy(buf, &d, sizeof d);
    n += adsp_state(buf ? buf + n : NULL, load);
    if (buf && load) adsp_code_reload();
    if (buf && watch.on) { if (load) resume_checkpoint(buf); else keep_checkpoint(buf); }
    if (buf && load) announcer_loaded();        // RAM is in place by now (state.c)
    return n;
}

// The program images the profile names, read from U10 as the boot loader and
// the sound OS read them (4 bytes per word). None without the sound ROMs.
int sound_code_images(adsprec_image_t *out, int max)
{
    static uint32_t words[6][0x800];
    int n = 0;
    for (int i = 0; roms_ok && i < 6 && n < max && (game.sound_code[i].words || game.sound_code[i].boot); i++) {
        uint32_t at = game.sound_code[i].rom;
        int len = game.sound_code[i].boot ? ((rom[at + 3] & 0xff) + 1) * 8 : game.sound_code[i].words;
        if (game.sound_code[i].boot && len > 0x400) len = 0x400;
        if (len > 0x800) len = 0x800;
        for (int k = 0; k < len; k++) {
            const uint16_t *w = &rom[(at + 4 * (uint32_t)k) % ROM_WORDS];
            words[n][k] = (uint32_t)(w[0] & 0xff) << 16 | (uint32_t)(w[1] & 0xff) << 8 | (w[2] & 0xff);
        }
        out[n] = (adsprec_image_t){ game.sound_code[i].pm, (uint16_t)len, words[n] };
        n++;
    }
    return n;
}

void sound_run(int cycles)
{
    if (cycles <= 0) return;
    if (cycles > 0xffff || queued.n == sizeof queued.cycles / sizeof *queued.cycles) catch_up();
    if (cycles > 0xffff) { if (!d.held) { adsp_run(cycles); ran(cycles); } return; }
    queued.cycles[queued.n++] = (uint16_t)cycles;
}

double sound_rate(void) { catch_up(); return d.rate; }

int sound_fetch(int16_t *out, int max)
{
    catch_up();
    stand_in_step(-1);
    int n = 0;
    while (n < max && output.rpos != output.wpos) {
        unsigned i = output.rpos++;
        out[n++] = sb.on ? stand_in_pick(i, output.ring[i % RING]) : output.ring[i % RING];
    }
    return n;
}
