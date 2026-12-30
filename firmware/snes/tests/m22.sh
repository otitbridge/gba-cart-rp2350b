#!/bin/bash
# Mac build only. Pages 6..12 are detached test images, never GBA cartridges.
set -euo pipefail
umask 077
cd "$(dirname "$0")/../../.."
export SNES_WORK="${SNES_WORK:-$PWD/build/snes-core}"
export PYTHONPATH="$SNES_WORK/verify-lib${PYTHONPATH:+:$PYTHONPATH}"
rom=${1:?pass an absolute path to the local game dump}
p="$PWD/firmware/snes"
d="$SNES_WORK/m22"
mkdir -p "$d"
for rows in 4 8; do
    clang -Wall -Wextra -Werror -fsanitize=address,undefined -DSNES_WIDE -DS9X_STRIP_ROWS=$rows \
        "$p/tests/check_strip.c" -o "$d/test$rows"
    "$d/test$rows"
done
variant() {
    local page="$1" rows="$2" prune="$3" cpu="$4" mix="$5" profile="$6" eight=OFF
    local src="$d/src-$rows-$prune" dir mode opt
    if [ "$rows" = 8 ]; then eight=ON; fi
    python3 "$p/tests/m22_source.py" "$SNES_WORK/candidate/snes9x/src" "$src/snes9x/src" "$rows" "$prune"
    for mode in mac board; do
        dir="$d/$mode/$page"
        opt=()
        if [ "$mode" = board ]; then opt=(--m21-board); fi
        cmake -GNinja -S "$p/rp" -B "$dir" -DCMAKE_BUILD_TYPE=MinSizeRel \
            -DSNES_SOURCE_DIR="$src" -DSNES_ROM="$rom" -DSNES_CART=ON -DSNES_HOLD_BUS=ON \
            -DSNES_DISPLAY_DIAG=ON -DSNES_METRICS=ON -DSNES_FAST=ON -DSNES_WIDE=ON -DSNES_STRIDE=3 \
            -DSNES_EIGHT_ROWS="$eight" -DSNES_CPU_O2="$cpu" -DSNES_MIX_O2="$mix" \
            -DSNES_WIDE_PROFILE="$profile" -DSNES_RUN_PAGE="$(if [ "$mode" = board ]; then echo "$page"; fi)"
        cmake --build "$dir" --target snes_core_probe
        python3 -B "$p/rp/check_layout.py" "$dir/snes_core_probe.elf" ${opt[@]+"${opt[@]}"}
        arm-none-eabi-objcopy -O binary "$dir/snes_core_probe.elf" "$dir/cart.bin"
    done
}
variant 6 8 0 OFF OFF ON
variant 7 8 1 OFF OFF ON
variant 8 8 1 ON OFF ON
variant 9 8 1 ON ON ON
variant 10 8 1 ON ON OFF
variant 11 8 2 ON ON ON
variant 12 8 2 ON ON OFF
python3 "$p/tests/check_m22_rows.py" "$d/src-8-2/snes9x/src/tile.c"
