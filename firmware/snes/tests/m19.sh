#!/bin/bash
# Build only. Use the patched candidate from M10, outside the tracked tree.
set -euo pipefail
umask 077
cd "$(dirname "$0")/../../.."
export SNES_WORK="${SNES_WORK:-$PWD/build/snes-core}"
export PYTHONPATH="$SNES_WORK/verify-lib${PYTHONPATH:+:$PYTHONPATH}"
rom=${1:?pass an absolute path to the local game dump}
test -f "$rom"
p="$PWD/firmware/snes/rp"
d="$SNES_WORK/m19"
bash "$p/build_reference.sh"
build_variant() {
    local dir="$d/$1"
    cmake -GNinja -S "$p" -B "$dir" -DCMAKE_BUILD_TYPE=MinSizeRel \
        -DSNES_SOURCE_DIR="$SNES_WORK/candidate" -DSNES_ROM="$2" \
        -DSNES_CART=ON -DSNES_HOLD_BUS=ON -DSNES_DISPLAY_DIAG=ON \
        -DSNES_CART_TEST=OFF -DSNES_BOARD_TEST=OFF -DSNES_PROFILE= \
        -DSNES_FAST="$3" -DSNES_WIDE="$4" -DSNES_STRIDE="$5"
    cmake --build "$dir" --target snes_core_probe
    python3 -B "$p/check_layout.py" "$dir/snes_core_probe.elf"
    arm-none-eabi-objcopy -O binary "$dir/snes_core_probe.elf" "$dir/cart.bin"
    shasum -a 256 "$dir/cart.bin"
}
build_variant baseline "$rom" OFF OFF 4
build_variant fast "$rom" ON OFF 4
build_variant balanced "$rom" ON ON 4
build_variant wide "$rom" ON ON 3
build_variant smoke "" ON ON 3
