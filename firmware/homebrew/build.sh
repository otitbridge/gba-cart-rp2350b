#!/bin/sh
# Build the CATCH homebrew: ./build.sh [output directory, default build/homebrew]
# Needs arm-none-eabi-gcc (the same Arm GNU Toolchain as the firmware) and Python 3.
set -e
here=$(cd "$(dirname "$0")" && pwd)
out=${1:-build/homebrew}
mkdir -p "$out"
out=$(cd "$out" && pwd)
python3 "$here/art.py" "$out"
arm-none-eabi-gcc -mcpu=arm7tdmi -mthumb -mthumb-interwork -O2 -Wall -Wextra \
    -ffreestanding -nostdlib -I"$out" -Wa,-I"$out" -Wl,-T,"$here/gba.ld" \
    "$here/crt0.s" "$here/art.S" "$here/main.c" -lgcc -o "$out/catch.elf"
arm-none-eabi-objcopy -O binary "$out/catch.elf" "$out/catch.gba"
python3 "$here/../header.py" "$out/catch.gba" --no-data --title CATCHDEMO --code CTCH --maker 00
ls -l "$out/catch.gba"
