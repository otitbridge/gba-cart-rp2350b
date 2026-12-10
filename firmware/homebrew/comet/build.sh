#!/bin/sh
# Build COMET RAIN: ./build.sh [output directory, default build/comet]
# Needs arm-none-eabi-gcc (the same Arm GNU Toolchain as the firmware) and Python 3.
# Shares crt0.s and gba.ld with the CATCH homebrew in the parent directory.
set -e
here=$(cd "$(dirname "$0")" && pwd)
out=${1:-build/comet}
mkdir -p "$out"
out=$(cd "$out" && pwd)
python3 "$here/assets.py" "$out"
arm-none-eabi-gcc -mcpu=arm7tdmi -mthumb -mthumb-interwork -O2 -Wall -Wextra \
    -ffreestanding -nostdlib -I"$out" -Wl,-T,"$here/../gba.ld" \
    "$here/../crt0.s" "$here/main.c" -lgcc -o "$out/comet.elf"
arm-none-eabi-objcopy -O binary "$out/comet.elf" "$out/comet.gba"
python3 "$here/../../header.py" "$out/comet.gba" --no-data --title COMETRAIN --code CMRN --maker 00
ls -l "$out/comet.gba"
