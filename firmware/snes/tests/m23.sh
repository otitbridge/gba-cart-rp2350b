#!/bin/bash
# M23 Mac build only. Requires M22 configuration 12.
set -euo pipefail
umask 077
cd "$(dirname "$0")/../../.."
export SNES_WORK="${SNES_WORK:-$PWD/build/snes-core}"
export PYTHONPATH="$SNES_WORK/verify-lib${PYTHONPATH:+:$PYTHONPATH}"
rom=${1:?pass an absolute path to the local game dump}
p="$PWD/firmware/snes"
d="$SNES_WORK/m23"
src="$d/source"
python3 "$p/tests/m22_source.py" "$SNES_WORK/candidate/snes9x/src" "$src/snes9x/src" 8 2
for pad in OFF ON; do
    dir="$d/$pad"
    cmake -GNinja -S "$p/rp" -B "$dir" -DCMAKE_BUILD_TYPE=MinSizeRel \
        -DSNES_SOURCE_DIR="$src" -DSNES_ROM="$rom" -DSNES_CART=ON -DSNES_HOLD_BUS=ON \
        -DSNES_DISPLAY_DIAG=ON -DSNES_METRICS=ON -DSNES_FAST=ON -DSNES_WIDE=ON -DSNES_STRIDE=3 \
        -DSNES_EIGHT_ROWS=ON -DSNES_CPU_O2=ON -DSNES_MIX_O2=ON -DSNES_PAD="$pad" \
        -DSNES_WIDE_PROFILE=OFF -DSNES_RUN_PAGE=
    cmake --build "$dir" --target snes_core_probe
    python3 -B "$p/rp/check_layout.py" "$dir/snes_core_probe.elf"
    arm-none-eabi-objcopy -O binary "$dir/snes_core_probe.elf" "$dir/cart.bin"
done
cmp "$d/OFF/cart.bin" "$SNES_WORK/m22/mac/12/cart.bin"
clang -DSNES_PAD -DSNES_WIDE -std=c11 -Wall -Wextra -Werror -fsanitize=address,undefined \
    "$p/tests/check_pad.c" "$p/link/sender.c" -o "$d/check_pad"
"$d/check_pad"
