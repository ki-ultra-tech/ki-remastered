# Recompiler

The games' own MIPS code runs as native code: it is translated to C and
compiled on the player's machine the first time each game version is
played. The sound board's DSP program is translated the same way. The rest
of the board is emulated.

## Using it

- The first launch of each game and version shows "PREPARING THE GAME FOR
  THIS PC" for about a minute. The module is cached in `cache/` and built
  again when the game files, the translator or the module interface change.
- Compilers, first that works: bundled Zig (`tools/zig`), then a system
  `cc`, `gcc` or `clang`, then bundled TinyCC (`tools/tcc`, about half the
  speed), then the interpreter, with a warning. The build log is
  `cache/src-<key>/build.log`.
- `make recomp` is a developer build with Killer Instinct 2's translated
  code linked in. It contains game code: never share it.
- For testing: `KI2_NOREC=1` runs the interpreter only, `KI2_NOADSP=1` the
  sound DSP's interpreter, `KI2_BUILD=1 KI2_BUILD_WITH=zig|cc|tcc` builds the
  module headless with that compiler, and `KI2_LOAD_MODULE=path` loads a
  given module.

## How it works

- `rec_build.c` boots the player's files on the interpreter until the game
  has loaded its code, snapshots RAM, translates the code (`recomp.c` for
  MIPS, `adsprec.c` for the ADSP-2105) and compiles a module. The cache key
  covers the boot ROM, the disk, the DSP's code, `RECOMP_VERSION` and
  `REC_ABI_VERSION`.
- The module is compiled without the C library against `rec_abi.h`,
  `rec_gen.h` and `adsp_core.h`, which are embedded in the program.
- `rec.c` maps addresses to translated functions. The CPU calls into them
  whenever the pc reaches a label and falls back to the interpreter
  (`cpu.c`) otherwise. A function is used only while the code in RAM still
  matches the snapshot it was built from.
- Translated code stops only at the end of a block or loop, so it takes
  interrupts at block boundaries. Cycles it runs past a 256-cycle slice are
  taken off the next one (`m.cpu_over`), so its timing on screen matches the
  interpreter's.
- Translated sound code runs only where program memory still holds the
  words it came from (`code_ok` in `adsp.c`), and each instruction does
  exactly what one step of the DSP interpreter does.

## Limits

Translated and interpreted runs give different regression hashes, both
valid, because of where interrupts land. Every build of the same translated
code must give the same hash, whichever compiler built it and whether it is
linked in or built at first launch.

## Testing

Run `tools/regress.sh` for both games, translated and with `KI2_NOREC=1`,
and with each compiler (`KI2_BUILD_WITH`). CLAUDE.md, "Translated-code
modules", has the rules for changing the headers.
