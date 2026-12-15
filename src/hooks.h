// Read-only hooks on the game's code: a callback whenever control arrives at
// a chosen address by a jump (J, JAL, JR, JALR), after the jump's delay slot
// has run, so a hooked function sees its arguments in a0-a3. Both the
// interpreter and translated code report jumps here (translated code at its
// jump sites, so a call that stays inside one translated function still
// counts), and both report the same arrivals in the same order. Branches and
// falling through do not count; neither does a jump whose delay slot raised
// an exception.
//
// This is what an HD renderer will build its display list from (the
// remaster research: hook the games' draw routines). Hooks must only read
// emulated state, never change it: netplay, rewind and the regression hash
// depend on that. With run-ahead or rollback, frames are emulated again, so
// a hook sees them again; a per-frame consumer starts its list afresh each
// frame.
#pragma once
#include "rec_abi.h"     // cpu_t

// link: the jump was a call (JAL/JALR). cpu is the CPU at the target.
typedef void (*hook_fn)(uint32_t pc, bool link, const cpu_t *cpu, void *user);

bool hook_add(uint32_t pc, hook_fn fn, void *user);   // false: table full
void hook_clear(void);
// Copy n bytes of guest memory at va without side effects (KSEG0/KSEG1 RAM
// and the boot ROM only). False if any of it is elsewhere.
bool hook_peek(uint32_t va, void *out, size_t n);

// Debugging aids for finding the routines to hook (main.c calls this):
// KI2_HOOK_LOG=ADDR,ADDR,...  print each arrival: frame, address, a0-a3, ra, sp
//                             (every register with KI2_HOOK_REGS=1)
// KI2_CALLS=FILE              count calls per target, written to FILE at exit
void hook_debug_init(void);

// Set while any hook or the call counter is active. The interpreter and
// translated code call rec_hook only then (through rec_host_t in modules).
extern bool rec_hooks_on;
void rec_hook(uint32_t pc, bool link);
