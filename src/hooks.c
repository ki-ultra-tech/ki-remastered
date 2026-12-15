// Read-only hooks on the game's code (see hooks.h).
#include "hooks.h"
#include "cpu.h"
#include "mem.h"
#include "machine.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_HOOKS 64      // a few draw routines; searched in order

bool rec_hooks_on;

static struct { uint32_t pc; hook_fn fn; void *user; } hooks[MAX_HOOKS];
static int nhooks;

/* call counting (KI2_CALLS): open addressing on the target address */
#define CALL_SLOTS 65536
static struct { uint32_t pc; uint64_t n; } *calls;
static int ncalls;
static const char *calls_path;
static uint64_t calls_from = UINT64_MAX;   // frame of the first call counted (after --load, not 0)

static void update_on(void) { rec_hooks_on = nhooks > 0 || calls; }

bool hook_add(uint32_t pc, hook_fn fn, void *user)
{
    if (nhooks == MAX_HOOKS || !fn) return false;
    hooks[nhooks].pc = pc; hooks[nhooks].fn = fn; hooks[nhooks].user = user;
    nhooks++;
    update_on();
    return true;
}

void hook_clear(void) { nhooks = 0; update_on(); }

static void count_call(uint32_t pc)
{
    if (calls_from == UINT64_MAX) calls_from = machine_frame();
    uint32_t i = (pc >> 2) * 2654435761u >> 16;
    while (calls[i].n && calls[i].pc != pc) i = (i + 1) & (CALL_SLOTS - 1);
    if (!calls[i].n) {
        if (ncalls == CALL_SLOTS * 3 / 4) return;     // full: stop adding targets
        calls[i].pc = pc;
        ncalls++;
    }
    calls[i].n++;
}

void rec_hook(uint32_t pc, bool link)
{
    if (calls && link) count_call(pc);
    for (int i = 0; i < nhooks; i++)
        if (hooks[i].pc == pc) hooks[i].fn(pc, link, &cpu, hooks[i].user);
}

bool hook_peek(uint32_t va, void *out, size_t n)
{
    if ((va & 0xc0000000u) != 0x80000000u) return false;     // KSEG0/KSEG1 only: no TLB walk
    uint32_t pa = va & 0x1fffffffu;
    const uint8_t *p = mem_ptr(pa), *q = n ? mem_ptr(pa + (uint32_t)n - 1) : p;
    if (!p || !q || q - p != (ptrdiff_t)n - 1) return false;  // not one plain region
    memcpy(out, p, n);
    return true;
}

/* ---------------------------------------------------------------- */
/* Debugging aids                                                   */
/* ---------------------------------------------------------------- */

static bool log_all_regs;   // KI2_HOOK_REGS: the games' blitters take arguments in any register

static void log_hook(uint32_t pc, bool link, const cpu_t *c, void *user)
{
    (void)user;
    if (log_all_regs) {
        static const char *rn[32] = {
            "zero","at","v0","v1","a0","a1","a2","a3","t0","t1","t2","t3","t4","t5","t6","t7",
            "s0","s1","s2","s3","s4","s5","s6","s7","t8","t9","k0","k1","gp","sp","fp","ra" };
        fprintf(stderr, "hook %llu %08x %s", (unsigned long long)machine_frame(), pc, link ? "call" : "jump");
        for (int i = 1; i < 32; i++) fprintf(stderr, " %s=%08x", rn[i], (uint32_t)c->r[i]);
        fputc('\n', stderr);
        return;
    }
    fprintf(stderr, "hook %llu %08x %s a0=%08x a1=%08x a2=%08x a3=%08x ra=%08x sp=%08x\n",
            (unsigned long long)machine_frame(), pc, link ? "call" : "jump",
            (uint32_t)c->r[4], (uint32_t)c->r[5], (uint32_t)c->r[6], (uint32_t)c->r[7],
            (uint32_t)c->r[31], (uint32_t)c->r[29]);
}

static int by_count(const void *a, const void *b)
{
    uint64_t x = ((const uint64_t *)a)[1], y = ((const uint64_t *)b)[1];
    return x < y ? 1 : x > y ? -1 : 0;
}

static void write_calls(void)
{
    FILE *f = fopen(calls_path, "w");
    if (!f) { fprintf(stderr, "KI2_CALLS: cannot write %s\n", calls_path); return; }
    uint64_t (*list)[2] = malloc(sizeof *list * (size_t)(ncalls ? ncalls : 1));
    int n = 0;
    for (int i = 0; i < CALL_SLOTS; i++)
        if (calls[i].n) { list[n][0] = calls[i].pc; list[n][1] = calls[i].n; n++; }
    qsort(list, (size_t)n, sizeof *list, by_count);
    uint64_t frames = calls_from < machine_frame() ? machine_frame() - calls_from : 1;
    fprintf(f, "# target calls calls/frame (%llu frames)\n", (unsigned long long)frames);
    for (int i = 0; i < n; i++)
        fprintf(f, "%08x %llu %.1f\n", (uint32_t)list[i][0], (unsigned long long)list[i][1], (double)list[i][1] / (double)frames);
    free(list);
    fclose(f);
}

void hook_debug_init(void)
{
    const char *l = getenv("KI2_HOOK_LOG");
    log_all_regs = getenv("KI2_HOOK_REGS") != NULL;
    while (l && *l) {
        char *end;
        uint32_t pc = (uint32_t)strtoul(l, &end, 16);
        if (end == l) break;
        if (!hook_add(pc, log_hook, NULL)) fprintf(stderr, "KI2_HOOK_LOG: too many addresses\n");
        l = *end == ',' ? end + 1 : end;
    }
    if (getenv("KI2_CALLS") && !calls) {
        calls_path = getenv("KI2_CALLS");
        calls = calloc(CALL_SLOTS, sizeof *calls);
        atexit(write_calls);
        update_on();
    }
}
