#!/bin/sh
set -eu
here=$(cd "$(dirname "$0")" && pwd)
out=${1:-build/island}
mkdir -p "$out"
out=$(cd "$out" && pwd)
arm-none-eabi-gcc -mcpu=arm7tdmi -mthumb -mthumb-interwork -O2 -Wall -Wextra \
    -ffreestanding -nostdlib -I"$here/../.." -Wl,-T,"$here/../gba.ld" \
    "$here/../crt0.s" "$here/main.c" -lgcc -o "$out/island.elf"
arm-none-eabi-objcopy -O binary "$out/island.elf" "$out/island.gba"
python3 "$here/../../header.py" "$out/island.gba" --no-data --title WEACTISLAND --code ISLJ
test "$(wc -c < "$out/island.gba")" -lt $((0x30000))
