#!/bin/sh
# Translator test (tests/test_recomp.c): needs no game files. Builds the
# test program, translates it, and checks the translated code against the
# interpreter, linked in and as a module from each compiler found
# (TEST_CCS="gcc clang tcc" by default; modules are built as rec_build.c
# does; the program uses TinyCC as libtcc, compiling in memory).
set -e
CC=${CC:-cc}
D=${1:-build/test-recomp}
CCS=${TEST_CCS:-gcc clang tcc}
CORE="src/hooks.c src/cpu.c src/disasm.c src/mem.c src/rec.c src/recomp.c src/adsprec.c src/adsp.c src/game.c src/game_ki1.c src/game_ki2.c"
FLAGS="-std=c11 -O2 -g -Wall -Wextra -Wno-unused-parameter -Wno-sign-compare -Isrc"

rm -rf "$D" && mkdir -p "$D/gen" "$D/core"
for f in $CORE src/rec_none.c; do       # the core's own warnings are known
    $CC $FLAGS -w -c "$f" -o "$D/core/$(basename "${f%.c}").o"
done
OBJ=$(for f in $CORE; do printf '%s ' "$D/core/$(basename "${f%.c}").o"; done)
$CC $FLAGS $OBJ "$D/core/rec_none.o" tests/test_recomp.c -o "$D/test_gen" -lm -ldl
"$D/test_gen" gen "$D/gen"

# linked in, as `make recomp` does
for f in "$D"/gen/*.c; do
    $CC -O1 -g0 -fno-strict-aliasing -Isrc -w -c "$f" -o "${f%.c}.o"
done
$CC $FLAGS $OBJ "$D"/gen/*.o tests/test_recomp.c -o "$D/test_linked" -lm -ldl
"$D/test_linked" run

# modules, as built on the player's machine at first launch
for cc in $CCS; do
    command -v "$cc" >/dev/null 2>&1 || { echo "($cc not found, skipped)"; continue; }
    m="$D/mod-$cc"
    mkdir -p "$m"
    flags="-fPIC -O1 -fvisibility=hidden -fno-stack-protector"
    [ "$cc" = tcc ] && flags="-fPIC"
    for f in "$D"/gen/*.c; do
        "$cc" $flags -DREC_MODULE -w -Isrc -c "$f" -o "$m/$(basename "${f%.c}").o"
    done
    "$cc" -shared -nostdlib -o "$m/module.so" "$m"/*.o
    echo "module built with $cc:"
    "$D/test_linked" run "$m/module.so"
done
