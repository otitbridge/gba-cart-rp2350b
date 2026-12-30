#!/bin/bash
# Pages 12 and 13 are USB-only. Only play is a continuous cartridge.
set -euo pipefail
umask 077
cd "$(dirname "$0")/../../.."
export SNES_WORK="${SNES_WORK:-$PWD/build/snes-core}"
export PYTHONPATH="$SNES_WORK/verify-lib${PYTHONPATH:+:$PYTHONPATH}"
rom=${1:?pass an absolute path to the local game dump}
p="$PWD/firmware/snes"
d="$SNES_WORK/m24"
src="$d/source"
python3 "$p/tests/m22_source.py" "$SNES_WORK/candidate/snes9x/src" "$src/snes9x/src" 8 2
for page in 12 13 play; do
    slot=$page
    play=OFF
    layout=--m21-board
    if [ "$page" = play ]; then play=ON; slot=; layout=; fi
    oc=OFF
    if [ "$page" = 13 ]; then oc=ON; fi
    dir="$d/$page"
    cmake -GNinja -S "$p/rp" -B "$dir" -DCMAKE_BUILD_TYPE=MinSizeRel \
        -DSNES_SOURCE_DIR="$src" -DSNES_ROM="$rom" -DSNES_CART=ON -DSNES_HOLD_BUS=ON \
        -DSNES_DISPLAY_DIAG=ON -DSNES_METRICS=ON -DSNES_FAST=ON -DSNES_WIDE=ON -DSNES_STRIDE=3 \
        -DSNES_EIGHT_ROWS=ON -DSNES_CPU_O2=ON -DSNES_MIX_O2=ON -DSNES_M24_USB="$oc" \
        -DSNES_WIDE_PROFILE=OFF -DSNES_RUN_PAGE="$slot" -DSNES_PAD="$play" -DSNES_M24_PLAY="$play"
    cmake --build "$dir" --target snes_core_probe
    python3 -B "$p/rp/check_layout.py" "$dir/snes_core_probe.elf" $layout
    arm-none-eabi-objcopy -O binary "$dir/snes_core_probe.elf" "$dir/cart.bin"
done
