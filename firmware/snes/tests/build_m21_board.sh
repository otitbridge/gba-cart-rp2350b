#!/bin/bash
# Mac only. Requires the M19 wide build and reference tools.
set -euo pipefail
umask 077
cd "$(dirname "$0")/../../.."
export SNES_WORK="${SNES_WORK:-$PWD/build/snes-core}"
export PYTHONPATH="$SNES_WORK/verify-lib${PYTHONPATH:+:$PYTHONPATH}"
rom=${1:?pass an absolute path to the local game dump}
test -f "$rom"
p="$PWD/firmware/snes/rp"
d="$SNES_WORK/m21/board"
build_variant() {
    local dir="$d/$2"
    cmake -GNinja -S "$p" -B "$dir" -DCMAKE_BUILD_TYPE=MinSizeRel \
        -DSNES_SOURCE_DIR="$SNES_WORK/candidate" -DSNES_ROM="$rom" \
        -DSNES_CART=ON -DSNES_HOLD_BUS=ON -DSNES_DISPLAY_DIAG=ON \
        -DSNES_CART_TEST=OFF -DSNES_BOARD_TEST=OFF -DSNES_PROFILE= \
        -DSNES_METRICS=ON -DSNES_RUN_PAGE="$2" -DSNES_WIDE_PROFILE="$3" -DSNES_FAST=ON -DSNES_WIDE=ON -DSNES_STRIDE="$1"
    cmake --build "$dir" --target snes_core_probe
    python3 -B "$p/check_layout.py" "$dir/snes_core_probe.elf" --m21-board
    arm-none-eabi-objcopy -O binary "$dir/snes_core_probe.elf" "$dir/cart.bin"
    shasum -a 256 "$dir/cart.bin"
}
build_variant 3 0 ON
build_variant 0 1 ON
build_variant 4 2 ON
build_variant 5 3 ON
build_variant 6 4 ON
build_variant 3 5 OFF
