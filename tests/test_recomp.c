/* Translator test without game files: hand-assembled MIPS code is run on the
 * interpreter, translated to C by recomp.c, and run again on the translated
 * code. Registers, RAM, cycles and hook reports (hooks.h) must all match.
 *
 *   test_recomp gen DIR        write the translated C for the test program
 *   test_recomp run [MODULE]   compare: linked-in code, or a module (.so) */
#include "cpu.h"
#include "mem.h"
#include "rec.h"
#include "hooks.h"
#include "recomp.h"
#include "adsprec.h"
#include "game.h"
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The emulator core links against these; the test touches no device. */
uint32_t ide_read(int reg) { (void)reg; return 0; }
void ide_write(int reg, uint32_t v) { (void)reg; (void)v; }
uint32_t ide_alt_status(void) { return 0; }
void ide_devctl(uint32_t v) { (void)v; }
void sound_data_w(uint16_t v) { (void)v; }
void sound_reset_w(bool v) { (void)v; }
bool sound_input_empty(void) { return true; }
void hd_vblank(int buffer) { (void)buffer; }
uint64_t machine_frame(void) { return 0; }

/* ---------------------------------------------------------------- */
/* A small assembler                                                */
/* ---------------------------------------------------------------- */

#define BASE    0x88000000u
#define RESULTS 0x80010000u   /* ram0: one doubleword per checked value */
#define COUNTS  0x80040000u   /* ram0: Count after each part (timing) */
#define DATA    0x80020000u   /* ram0: load/store scratch */
#define EXCS    0x80030000u   /* ram0: exception count, then causes */
#define STACK   0x80070000u

enum { ZERO, AT, V0, V1, A0, A1, A2, A3, T0, T1, T2, T3, T4, T5, T6, T7,
       S0, S1, S2, S3, S4, S5, S6, S7, T8, T9, K0, K1, GP, SP, FP, RA };
enum { FIX_B, FIX_J, FIX_HI, FIX_LO };

static struct {
    uint32_t w[16384];
    int n;
    uint32_t lab[512];
    int nlab;
    struct { int at, lab, kind; } fix[4096];
    int nfix;
} as;

static uint32_t here(void) { return BASE + 4u * (uint32_t)as.n; }
static void emit(uint32_t w) { as.w[as.n++] = w; }
static int label(void) { as.lab[as.nlab] = 0; return as.nlab++; }
static void bind(int l) { as.lab[l] = here(); }
static void fix(int l, int kind) { as.fix[as.nfix].at = as.n; as.fix[as.nfix].lab = l; as.fix[as.nfix++].kind = kind; }

static void R(unsigned f, unsigned rd, unsigned rs, unsigned rt, unsigned sa)
{
    emit((rs << 21) | (rt << 16) | (rd << 11) | (sa << 6) | f);
}
static void I(unsigned op, unsigned rt, unsigned rs, int imm) { emit((op << 26) | (rs << 21) | (rt << 16) | ((uint32_t)imm & 0xffff)); }
static void B(unsigned op, unsigned rs, unsigned rt, int l) { fix(l, FIX_B); I(op, rt, rs, 0); }
static void BZ(unsigned rt, unsigned rs, int l) { fix(l, FIX_B); I(1, rt, rs, 0); }   /* REGIMM */
static void Jl(unsigned op, int l) { fix(l, FIX_J); emit(op << 26); }
static void nop(void) { emit(0); }
static void la(unsigned r, int l) { fix(l, FIX_HI); I(0x0f, r, 0, 0); fix(l, FIX_LO); I(0x09, r, r, 0); }
static void li32(unsigned r, int32_t v)
{
    if (v >= -32768 && v < 32768) { I(0x09, r, 0, v); return; }
    I(0x0f, r, 0, (int)((uint32_t)v >> 16));
    if (v & 0xffff) I(0x0d, r, r, v & 0xffff);
}
static void li64(unsigned r, uint64_t v)
{
    I(0x0f, r, 0, (int)(v >> 48));
    I(0x0d, r, r, (int)(v >> 32) & 0xffff);
    R(0x38, r, 0, r, 16); I(0x0d, r, r, (int)(v >> 16) & 0xffff);
    R(0x38, r, 0, r, 16); I(0x0d, r, r, (int)v & 0xffff);
}
static void put(unsigned r) { I(0x3f, r, S7, 0); I(0x19, S7, S7, 8); }      /* sd r,0(s7) */
static void call(int l) { Jl(3, l); nop(); }
static void mfc0(unsigned rt, unsigned rd) { emit((0x10u << 26) | (rt << 16) | (rd << 11)); }
static void mtc0(unsigned rt, unsigned rd) { emit((0x10u << 26) | (4u << 21) | (rt << 16) | (rd << 11)); }

static void link_program(void)
{
    for (int i = 0; i < as.nfix; i++) {
        uint32_t at = BASE + 4u * (uint32_t)as.fix[i].at, t = as.lab[as.fix[i].lab], *w = &as.w[as.fix[i].at];
        switch (as.fix[i].kind) {
        case FIX_B:  *w |= ((t - at - 4) >> 2) & 0xffff; break;
        case FIX_J:  *w |= (t >> 2) & 0x3ffffff; break;
        case FIX_HI: *w |= ((t + 0x8000) >> 16) & 0xffff; break;
        case FIX_LO: *w |= t & 0xffff; break;
        }
    }
}

/* ---------------------------------------------------------------- */
/* The test program                                                 */
/* ---------------------------------------------------------------- */

static const uint64_t vals[] = {
    0x12345678, 0xfffffffffedcba98ull, 0x7fffffff, 0xffffffff80000000ull, 0, 1,
    0xffffffffffffffffull, 0x0123456789abcdefull, 0x8000000000000000ull,
};
#define NV (int)(sizeof vals / sizeof vals[0])
static const unsigned vreg[NV] = { S0, S1, S2, S3, S4, S5, T8, T9, GP };

static uint32_t halt_pc;
static int parts;
static int jump_l, jr_l;           /* hooked: a J target and a JR target */

static void load_vals(void) { for (int i = 0; i < NV; i++) li64(vreg[i], vals[i]); }

/* Count after each part: compared separately, as timing. */
static void sample(void) { mfc0(T0, CP0_COUNT); I(0x3f, T0, S6, 0); I(0x19, S6, S6, 8); li32(T0, 0); parts++; }

static void part_alu(void)
{
    static const unsigned rops[] = { 0x21, 0x23, 0x24, 0x25, 0x26, 0x27, 0x2a, 0x2b, 0x2d, 0x2f, 0x04, 0x06, 0x07, 0x14, 0x16, 0x17 };
    for (int a = 0; a < NV; a++)
        for (int b = 0; b < NV; b++)
            for (size_t k = 0; k < sizeof rops / sizeof rops[0]; k++) {
                unsigned f = rops[k];
                bool shift = f <= 0x07 || (f >= 0x14 && f <= 0x17);    /* rd = rt << rs */
                if (shift) R(f, T0, vreg[b], vreg[a], 0); else R(f, T0, vreg[a], vreg[b], 0);
                put(T0);
            }
    static const unsigned sops[] = { 0x00, 0x02, 0x03, 0x38, 0x3a, 0x3b, 0x3c, 0x3e, 0x3f };
    static const unsigned sas[] = { 0, 1, 15, 31 };
    for (int a = 0; a < NV; a++)
        for (size_t k = 0; k < sizeof sops / sizeof sops[0]; k++)
            for (size_t s = 0; s < 4; s++) { R(sops[k], T0, 0, vreg[a], sas[s]); put(T0); }
    static const unsigned iops[] = { 0x09, 0x0a, 0x0b, 0x0c, 0x0d, 0x0e, 0x19 };
    static const int imms[] = { 0, 1, -1, 0x7fff, -0x8000 };
    for (int a = 0; a < NV; a++)
        for (size_t k = 0; k < sizeof iops / sizeof iops[0]; k++)
            for (size_t s = 0; s < 5; s++) { I(iops[k], T0, vreg[a], imms[s]); put(T0); }
    for (size_t s = 0; s < 5; s++) { I(0x0f, T0, 0, imms[s]); put(T0); }
    /* hi/lo moves */
    R(0x11, 0, S0, 0, 0); R(0x13, 0, S1, 0, 0); R(0x10, T0, 0, 0, 0); put(T0); R(0x12, T0, 0, 0, 0); put(T0);
}

static void part_muldiv(void)
{
    for (unsigned f = 0x18; f <= 0x1f; f++)
        for (int a = 0; a < NV; a++)
            for (int b = 0; b < NV; b++) {
                R(f, 0, vreg[a], vreg[b], 0);
                R(0x10, T0, 0, 0, 0); put(T0);
                R(0x12, T0, 0, 0, 0); put(T0);
            }
}

static void part_loop(void)
{
    int top = label();
    li32(T0, 20000); li32(V0, 0);
    bind(top);
    R(0x21, V0, V0, T0, 0);
    I(0x09, T0, T0, -1);
    B(5, T0, ZERO, top); nop();
    put(V0);
}

static int fib_l;
static void fib_fn(void)
{
    int rec = label();
    bind(fib_l);
    I(0x0a, T0, A0, 2);
    B(4, T0, ZERO, rec); nop();
    R(0x08, 0, RA, 0, 0); R(0x21, V0, A0, ZERO, 0);           /* jr ra; move v0,a0 */
    bind(rec);
    I(0x09, SP, SP, -16); I(0x2b, RA, SP, 0); I(0x2b, A0, SP, 4);
    Jl(3, fib_l); I(0x09, A0, A0, -1);                         /* argument set in the delay slot */
    I(0x2b, V0, SP, 8); I(0x23, A0, SP, 4);
    Jl(3, fib_l); I(0x09, A0, A0, -2);
    I(0x23, T1, SP, 8); R(0x21, V0, V0, T1, 0);
    I(0x23, RA, SP, 0);
    R(0x08, 0, RA, 0, 0); I(0x09, SP, SP, 16);
}
static void part_calls(void)
{
    li32(A0, 18); call(fib_l); put(V0);
    /* jalr through a register */
    la(T5, fib_l); li32(A0, 10); R(0x09, RA, T5, 0, 0); nop(); put(V0);
}

static void part_branches(void)
{
    static const unsigned two[] = { 4, 5, 0x14, 0x15 };       /* beq bne beql bnel */
    static const unsigned one[] = { 6, 7, 0x16, 0x17 };       /* blez bgtz blezl bgtzl */
    static const unsigned rimm[] = { 0, 1, 2, 3, 0x10, 0x11, 0x12, 0x13 };
    for (size_t k = 0; k < 4; k++)
        for (int a = 0; a < 6; a++)
            for (int b = 0; b < 6; b++) {
                int t = label();
                li32(T6, 0);
                B(two[k], vreg[a], vreg[b], t); I(0x09, T6, T6, 1);
                I(0x09, T6, T6, 0x10);
                bind(t); put(T6);
            }
    for (int a = 0; a < 6; a++) {
        for (size_t k = 0; k < 4; k++) {
            int t = label();
            li32(T6, 0);
            B(one[k], vreg[a], 0, t); I(0x09, T6, T6, 1);
            I(0x09, T6, T6, 0x10);
            bind(t); put(T6);
        }
        for (size_t k = 0; k < 8; k++) {
            int t = label();
            li32(T6, 0); li32(RA, 0);
            BZ(rimm[k], vreg[a], t); I(0x09, T6, T6, 1);
            I(0x09, T6, T6, 0x10);
            bind(t); put(T6); put(RA);
        }
    }
}

/* A delay slot that is also a jump target, and the beq/bne pair. */
static void part_odd_flow(void)
{
    int a = label(), done = label();
    jump_l = label();
    li32(T0, 0); li32(T1, 0);
    B(4, ZERO, ZERO, a);
    bind(jump_l); I(0x09, T0, T0, 1);
    I(0x09, T0, T0, 0x100);
    bind(a); put(T0);
    B(5, T1, ZERO, done); nop();
    li32(T1, 1);
    Jl(2, jump_l); nop();                       /* a J that stays inside the function */
    bind(done);
    for (int k = 0; k < 2; k++) {
        int t = label();
        li32(T0, 0);
        B(4, S0, k ? S0 : S1, t);
        B(5, S0, k ? S0 : S1, t);
        I(0x09, T0, T0, 1);
        I(0x09, T0, T0, 0x10);
        bind(t); put(T0);
    }
}

/* jr into unrolled code at an offset worked out at run time */
static void part_jump_table(void)
{
    int top = label(), table = label();
    jr_l = label();
    li32(T3, 0);
    bind(top);
    la(T0, table); R(0x00, T1, 0, T3, 2); R(0x21, T0, T0, T1, 0);
    li32(V0, 0);
    R(0x08, 0, T0, 0, 0); nop();
    bind(table);
    for (int i = 0; i < 8; i++) {
        if (i == 3) bind(jr_l);
        I(0x09, V0, V0, 1);
    }
    put(V0);
    I(0x09, T3, T3, 1);
    I(0x0a, T1, T3, 9);
    B(5, T1, ZERO, top); nop();
}

static void part_memory(void)
{
    li32(T4, (int32_t)DATA);
    I(0x3f, vreg[7], T4, 0); I(0x3f, vreg[1], T4, 8); I(0x3f, vreg[3], T4, 16);
    for (int o = 0; o < 8; o++) {
        I(0x20, T0, T4, o); put(T0); I(0x24, T0, T4, o); put(T0);
        if (!(o & 1)) { I(0x21, T0, T4, o); put(T0); I(0x25, T0, T4, o); put(T0); }
        if (!(o & 3)) { I(0x23, T0, T4, o); put(T0); I(0x27, T0, T4, o); put(T0); }
        li64(T0, 0x5555aaaa5555aaaaull); I(0x22, T0, T4, o); put(T0);   /* lwl */
        li64(T0, 0x5555aaaa5555aaaaull); I(0x26, T0, T4, o); put(T0);   /* lwr */
        li64(T0, 0x5555aaaa5555aaaaull); I(0x1a, T0, T4, o); put(T0);   /* ldl */
        li64(T0, 0x5555aaaa5555aaaaull); I(0x1b, T0, T4, o); put(T0);   /* ldr */
    }
    I(0x37, T0, T4, 0); put(T0);
    static const unsigned st[] = { 0x28, 0x29, 0x2b, 0x3f, 0x2a, 0x2e, 0x2c, 0x2d };   /* sb sh sw sd swl swr sdl sdr */
    for (size_t k = 0; k < 8; k++)
        for (int o = 0; o < 8; o++) {
            int align = k == 1 ? 2 : k == 2 ? 4 : k == 3 ? 8 : 1;
            if (o % align) continue;
            I(0x3f, vreg[6], T4, 32); I(0x3f, vreg[6], T4, 40);
            I(st[k], vreg[7], T4, 32 + o);
            I(0x37, T0, T4, 32); put(T0); I(0x37, T0, T4, 40); put(T0);
        }
}

/* Exceptions taken in translated code: overflow traps and syscall. */
static void part_exceptions(void)
{
    li32(T2, 0x55);
    R(0x20, T2, S2, S5, 0); put(T2);            /* add: 0x7fffffff + 1 traps */
    I(0x08, T2, S2, 1); put(T2);                /* addi */
    R(0x22, T2, S3, S5, 0); put(T2);            /* sub: INT_MIN - 1 */
    R(0x20, T2, S0, S5, 0); put(T2);            /* no trap */
    R(0x2c, T2, vreg[7], vreg[7], 0); put(T2);  /* dadd: no trap */
    emit(0x0000000c);                           /* syscall */
    put(T2);
}

/* A function overwritten by a store must run as the new code. */
static int smc_l;
static void smc_fn(void) { bind(smc_l); I(0x09, V0, 0, 1); R(0x08, 0, RA, 0, 0); nop(); }
static void part_smc(void)
{
    call(smc_l); put(V0);
    li32(T0, (int32_t)((0x09u << 26) | (V0 << 16) | 2u));    /* addiu v0,zero,2 */
    la(T1, smc_l); I(0x2b, T0, T1, 0);
    call(smc_l); put(V0);
}

static int handler_l;
static void handler_fn(void)
{
    bind(handler_l);
    li32(K0, (int32_t)EXCS);
    I(0x23, K1, K0, 0); I(0x09, K1, K1, 1); I(0x2b, K1, K0, 0);
    R(0x00, K1, 0, K1, 2); R(0x21, K0, K0, K1, 0);
    mfc0(K1, CP0_CAUSE); I(0x0c, K1, K1, 0xff); I(0x2b, K1, K0, 0);
    mfc0(K0, CP0_EPC); I(0x09, K0, K0, 4); mtc0(K0, CP0_EPC); nop();
    emit(0x42000018);                           /* eret */
}

static void assemble(void)
{
    memset(&as, 0, sizeof as);
    fib_l = label(); smc_l = label(); handler_l = label();
    int halt = label();
    void (*const part[])(void) = { part_alu, part_muldiv, part_loop, part_calls, part_branches,
                                   part_odd_flow, part_jump_table, part_memory, part_smc,
                                   part_exceptions /* last: see compare_timing() */ };
    enum { NPARTS = sizeof part / sizeof part[0] };
    int pl[NPARTS];
    for (int i = 0; i < NPARTS; i++) pl[i] = label();
    /* main calls each part as a function, as game code would */
    li32(SP, (int32_t)STACK); li32(S7, (int32_t)RESULTS); li32(S6, (int32_t)COUNTS);
    for (int i = 0; i < NPARTS; i++) { load_vals(); call(pl[i]); sample(); }
    bind(halt);
    halt_pc = here();
    B(4, ZERO, ZERO, halt); nop();
    for (int i = 0; i < NPARTS; i++) {
        bind(pl[i]);
        I(0x09, SP, SP, -8); I(0x2b, RA, SP, 0);
        part[i]();
        I(0x23, RA, SP, 0);
        R(0x08, 0, RA, 0, 0); I(0x09, SP, SP, 8);
    }
    fib_fn(); smc_fn(); handler_fn();
    link_program();
}

/* ---------------------------------------------------------------- */
/* Hooks                                                            */
/* ---------------------------------------------------------------- */

typedef struct { uint32_t pc, a0, word; bool link; uint64_t cycles; } arrival_t;
#define MAX_ARRIVALS 65536
static arrival_t *arrivals;
static int narrivals;

static void on_hook(uint32_t pc, bool link, const cpu_t *c, void *user)
{
    (void)user;
    if (narrivals == MAX_ARRIVALS) return;
    arrival_t *a = &arrivals[narrivals++];
    memset(a, 0, sizeof *a);
    a->pc = pc; a->link = link; a->a0 = (uint32_t)c->r[A0]; a->cycles = c->cycles;
    if (!hook_peek(pc, &a->word, 4)) a->word = 0xdeadbeef;    /* the code it arrived at */
}

static void hooks_on(bool on)
{
    hook_clear();
    if (!on) return;
    int l[] = { fib_l, smc_l, handler_l, jump_l, jr_l };
    for (int i = 0; i < 5; i++) hook_add(as.lab[l[i]], on_hook, NULL);
}

/* ---------------------------------------------------------------- */
/* Running it                                                       */
/* ---------------------------------------------------------------- */

/* parity: start the clock one cycle in. Count ticks every second cycle,
 * so the two runs' Counts add up to the exact cycles at each sample. */
static void setup(int parity)
{
    memset(ram, 0, sizeof ram);
    memset(rom, 0, sizeof rom);
    memcpy(ram2, as.w, 4u * (uint32_t)as.n);
    uint32_t vec[2] = { (2u << 26) | ((as.lab[handler_l] >> 2) & 0x3ffffff), 0 };   /* j handler; nop */
    memcpy(ram0 + 0x180, vec, sizeof vec);
    cpu_reset();
    cpu.cp0[CP0_STATUS] = 0;                    /* kernel mode, no BEV, no interrupts */
    cpu.pc = BASE; cpu.npc = BASE + 4;
    cpu.cycles = (uint64_t)parity;
    rec_reset();
    narrivals = 0;
}

typedef struct { cpu_t cpu; uint8_t *ram; uint64_t at[32], interp; arrival_t *arr; int narr; } result_t;

static bool run(result_t *r)
{
    uint64_t n[2][32];
    uint32_t cnt = COUNTS & 0x1fffffffu;
    memset(r, 0, sizeof *r);
    for (int parity = 1; parity >= 0; parity--) {
        setup(parity);
        cpu_interp_count = 0;
        while (cpu.pc != halt_pc && cpu.pc != halt_pc + 4) {
            if (cpu.cycles > 200000000ull) return false;
            cpu_run(5000);
        }
        memcpy(n[parity], ram + cnt, 8u * (uint32_t)parts);
    }
    r->cpu = cpu;
    r->interp = cpu_interp_count;
    r->ram = malloc(sizeof ram);
    memcpy(r->ram, ram, sizeof ram);
    for (int p = 0; p < parts; p++) r->at[p] = n[0][p] + n[1][p];
    memset(r->ram + cnt, 0, 8u * (uint32_t)parts);
    r->narr = narrivals;
    r->arr = malloc(sizeof *arrivals * (size_t)(narrivals ? narrivals : 1));
    memcpy(r->arr, arrivals, sizeof *arrivals * (size_t)narrivals);
    return true;
}

static int failures;

static void check(bool ok, const char *what, const char *test)
{
    printf("%s: %s %s\n", what, test, ok ? "ok" : "FAIL");
    if (!ok) failures++;
}

static bool same_machine(const result_t *a, const result_t *b)
{
    int bad = 0;
    for (int i = 1; i < 32; i++)
        if (a->cpu.r[i] != b->cpu.r[i] && bad++ < 10)
            fprintf(stderr, "  r%d %016llx vs %016llx\n", i,
                    (unsigned long long)a->cpu.r[i], (unsigned long long)b->cpu.r[i]);
    if (a->cpu.hi != b->cpu.hi || a->cpu.lo != b->cpu.lo) { bad++; fprintf(stderr, "  hi/lo differ\n"); }
    for (uint32_t i = 0; i < sizeof ram; i += 8)
        if (memcmp(a->ram + i, b->ram + i, 8) && bad++ < 20) {
            uint64_t x, y;
            memcpy(&x, a->ram + i, 8); memcpy(&y, b->ram + i, 8);
            fprintf(stderr, "  ram %08x %016llx vs %016llx\n", i, (unsigned long long)x, (unsigned long long)y);
        }
    return !bad;
}

/* Cycles spent in each part must match the interpreter's. Two known
 * differences are printed, not failed:
 * - translated MFC0 Count reads the clock after counting its own cycle, the
 *   interpreter before, so every sample reads 1 cycle later (a constant
 *   offset, which the per-part comparison cancels);
 * - translated code counts a straight run of instructions as it enters it,
 *   so an exception part way through has already counted the rest (the
 *   exceptions part, last). */
static void compare_timing(const result_t *a, const result_t *b, const char *what)
{
    int late = 0;
    for (int p = 1; p < parts - 1; p++) {
        int64_t da = (int64_t)(a->at[p] - a->at[p - 1]), db = (int64_t)(b->at[p] - b->at[p - 1]);
        if (da != db && !late++)
            fprintf(stderr, "  part %d: %lld cycles interpreted, %lld translated\n", p, (long long)da, (long long)db);
    }
    check(!late, what, "cycles per part");
    long long off = (long long)(b->at[0] - a->at[0]);
    long long exc = (long long)(b->at[parts - 1] - a->at[parts - 1]) - (long long)(b->at[parts - 2] - a->at[parts - 2]);
    printf("%s: known differences: Count reads %+lld cycles, exceptions part %+lld cycles\n", what, off, exc);
}

/* The same arrivals in the same order, with the same arguments; at the same
 * cycle too, up to the exceptions part (see compare_timing). */
static bool same_arrivals(const result_t *a, const result_t *b)
{
    if (a->narr != b->narr) { fprintf(stderr, "  %d hook reports vs %d\n", a->narr, b->narr); return false; }
    uint64_t until = a->at[parts - 2];
    for (int i = 0; i < a->narr; i++) {
        const arrival_t *x = &a->arr[i], *y = &b->arr[i];
        if (x->pc != y->pc || x->link != y->link || x->a0 != y->a0 || x->word != y->word ||
            (x->cycles < until && x->cycles != y->cycles)) {
            fprintf(stderr, "  report %d: %08x %d a0=%x at %llu vs %08x %d a0=%x at %llu\n", i,
                    x->pc, x->link, x->a0, (unsigned long long)x->cycles, y->pc, y->link, y->a0, (unsigned long long)y->cycles);
            return false;
        }
    }
    return true;
}

static int count_at(const result_t *r, int l)
{
    int n = 0;
    for (int i = 0; i < r->narr; i++) n += r->arr[i].pc == as.lab[l];
    return n;
}

int main(int argc, char **argv)
{
    game = game_ki2;            /* modules record their game; any profile will do */
    assemble();
    arrivals = malloc(sizeof *arrivals * MAX_ARRIVALS);
    if (argc == 3 && !strcmp(argv[1], "gen")) {
        setup(0);
        char err[256] = "";
        recomp_info_t info;
        if (!recomp_generate(ram0, ram2, argv[2], &info, err, sizeof err) ||
            !adsprec_generate(NULL, 0, argv[2], err, sizeof err)) {
            fprintf(stderr, "gen: %s\n", err);
            return 1;
        }
        return 0;
    }
    if (argc < 2 || strcmp(argv[1], "run")) {
        fprintf(stderr, "usage: %s gen DIR | run [MODULE]\n", argv[0]);
        return 2;
    }

    /* the interpreter, without and with hooks */
    result_t ref, ref_h, got, got_h;
    hooks_on(false);
    if (!run(&ref)) { fprintf(stderr, "interpreter: the program never reached its end\n"); return 1; }
    uint32_t nexc; memcpy(&nexc, ram + (EXCS & 0x1fffffffu), 4);
    printf("interpreter: %llu cycles, %u exceptions, %d words of code\n",
           (unsigned long long)ref.at[parts - 1], nexc, as.n);
    hooks_on(true);
    if (!run(&ref_h)) return 1;
    check(same_machine(&ref, &ref_h) && !memcmp(ref.at, ref_h.at, sizeof ref.at), "interpreter", "hooks change nothing");
    /* fib(18) is 8361 calls and fib(10) 177; smc is called twice; 4
     * exceptions; the J target is jumped to once, the JR target once */
    const struct { int *l, n; } want[] = { { &fib_l, 8361 + 177 }, { &smc_l, 2 }, { &handler_l, 4 }, { &jump_l, 1 }, { &jr_l, 1 } };
    bool counts = true;
    for (int i = 0; i < 5; i++)
        if (count_at(&ref_h, *want[i].l) != want[i].n) {
            fprintf(stderr, "  hook %d: %d reports, expected %d\n", i, count_at(&ref_h, *want[i].l), want[i].n);
            counts = false;
        }
    check(counts, "interpreter", "hook report counts");

    const char *what = "linked-in";
    if (argc >= 3) {
        void *lib = dlopen(argv[2], RTLD_NOW | RTLD_LOCAL);
        rec_module_init_fn init = lib ? (rec_module_init_fn)dlsym(lib, REC_MODULE_INIT) : NULL;
        if (!init || !rec_use_module(init)) { fprintf(stderr, "%s: not a usable module\n", argv[2]); return 1; }
        what = argv[2];
    } else rec_init();
    if (!rec_enabled) { fprintf(stderr, "no translated code to test\n"); return 1; }

    hooks_on(false);
    if (!run(&got)) { fprintf(stderr, "translated: the program never reached its end\n"); return 1; }
    printf("%s: %llu of %llu instructions interpreted\n", what,
           (unsigned long long)got.interp, (unsigned long long)got.cpu.cycles);
    check(got.interp * 4 < got.cpu.cycles, what, "translated code ran");
    check(same_machine(&ref, &got), what, "registers and RAM");
    compare_timing(&ref, &got, what);
    hooks_on(true);
    if (!run(&got_h)) return 1;
    check(same_machine(&got, &got_h) && !memcmp(got.at, got_h.at, sizeof got.at), what, "hooks change nothing");
    check(same_arrivals(&ref_h, &got_h), what, "hook reports match the interpreter");
    return failures ? 1 : 0;
}
