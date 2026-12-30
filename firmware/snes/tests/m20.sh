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
d="$SNES_WORK/m20"
build_variant() {
    local dir="$d/$1"
    cmake -GNinja -S "$p" -B "$dir" -DCMAKE_BUILD_TYPE=MinSizeRel \
        -DSNES_SOURCE_DIR="$SNES_WORK/candidate" -DSNES_ROM="$rom" \
        -DSNES_CART=ON -DSNES_HOLD_BUS=ON -DSNES_DISPLAY_DIAG=ON \
        -DSNES_CART_TEST=OFF -DSNES_BOARD_TEST=OFF -DSNES_PROFILE= \
        -DSNES_METRICS="$2" -DSNES_FAST=ON -DSNES_WIDE=ON -DSNES_STRIDE=3
    cmake --build "$dir" --target snes_core_probe
    python3 -B "$p/check_layout.py" "$dir/snes_core_probe.elf"
    arm-none-eabi-objcopy -O binary "$dir/snes_core_probe.elf" "$dir/cart.bin"
    shasum -a 256 "$dir/cart.bin"
}
build_variant metrics ON
build_variant control OFF
cmp "$d/control/cart.bin" "$SNES_WORK/m19/wide/cart.bin"
unset SNES_DELAY_ACK SNES_CAPTURE_FIRST
export SNES_CHECK_METRICS=1
dir="$d/metrics"
SNES_CAPTURE_FIRST=48 python3 -B "$p/check_run.py" "$dir/snes_core_probe.elf" "$rom" 240 | tee "$dir/run.log"
SNES_DELAY_ACK=1 python3 -B "$p/check_run.py" "$dir/snes_core_probe.elf" "$rom" 32
run=$(sed -n '3p' "$dir/run.log")
python3 -B "$p/../receiver/test_display.py" "$dir/display.gba" "$run/windows.bin" --cart --diag --metrics
clang -std=c11 -Wall -Wextra -Werror -fsanitize=address,undefined \
    "$p/../tests/check_metrics.c" -o "$d/check_metrics"
"$d/check_metrics"
