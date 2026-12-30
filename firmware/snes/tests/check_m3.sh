#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/../../.."
export M2_TESTS="$PWD/firmware/snes/tests"
for tree in reference candidate; do
    src="${SNES_WORK:-build/snes-core}"/$tree/snes9x/src
    exe="${SNES_WORK:-build/snes-core}"/tiles-$tree
    gcc -O1 -fsanitize=address -fno-strict-aliasing -DNO_ZERO_LUT \
        -DPICO_SNESPLUS_HSTX -DRENDER_TO_FB=1 -D"$tree" -I"$src" \
        -include stdint.h -include stddef.h "$M2_TESTS/check_tiles.c" \
        "$src/globals.c" -o "$exe"
    "$exe"
done
python3 "$M2_TESTS/check_m1.py"
python3 -B -c 'import sys; sys.path.insert(0, sys.argv[1]); import check_m2; check_m2.main("m3", 1200512-524288+64)' "$M2_TESTS"
