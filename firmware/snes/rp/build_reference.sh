#!/bin/bash
# Build a separate Mac reference without modifying the M17 candidate.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
work=${SNES_WORK:-"$here/../../../build/snes-core"}
src="$work/candidate/tools/host-harness"
mkdir -p "$work/m19"
tmp=$(mktemp -d "$work/m19/reference.XXXXXX")
mkdir -p "$tmp/tools/host-harness"
ln -s "$work/candidate/snes9x" "$tmp/snes9x"
cp "$src/harness_sdl.h" "$tmp/tools/host-harness/"
grep -q "index % 4" "$src/harness.c"
export M2_TESTS="$here/../tests"
for stride in 3 4; do
    sed "s/index % 4/index % $stride/" "$src/harness.c" > "$tmp/tools/host-harness/harness.c"
    cp "$src/build.sh" "$tmp/tools/host-harness/"
    for width in 96 120; do
        flags=""
        if [ "$width" = 120 ]; then flags=-DSNES_WIDE; fi
        M2_FLAGS="$flags" bash "$tmp/tools/host-harness/build.sh"
        cp "$tmp/tools/host-harness/fb1_nolut" "$work/m19/mac-$width-$stride"
    done
done
