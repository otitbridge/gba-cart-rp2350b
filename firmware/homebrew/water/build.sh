#!/bin/sh
# Build the water demo with the same toolchain as the other homebrew ROMs.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
out=${1:-build/water}
mkdir -p "$out"
out=$(cd "$out" && pwd)
python3 "$here/art.py" "$out"
arm-none-eabi-gcc -mcpu=arm7tdmi -mthumb -mthumb-interwork -O2 -Wall -Wextra \
    -ffreestanding -nostdlib -I"$here/../.." -Wa,-I"$out" -Wl,-T,"$here/../gba.ld" \
    "$here/../crt0.s" "$here/art.S" "$here/main.c" -lgcc -o "$out/water.elf"
arm-none-eabi-objcopy -O binary "$out/water.elf" "$out/water.gba"
python3 "$here/../../header.py" "$out/water.gba" --no-data --title WEACTWATER --code WTRJ
test "$(wc -c < "$out/water.gba")" -lt $((0x3f000))
