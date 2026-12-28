#!/bin/sh
set -eu
here=$(cd "$(dirname "$0")" && pwd)
out=${1:-build/voice}
mkdir -p "$out"
arm-none-eabi-gcc -std=c11 -mcpu=arm7tdmi -mthumb -mthumb-interwork -O2 -Wall -Wextra \
    -ffreestanding -fno-tree-loop-distribute-patterns -nostdlib -I"$here/../../awa" -Wl,-T,"$here/gba.ld" \
    "$here/../crt0.s" "$here/main.c" -lgcc -o "$out/weact-voice.elf"
arm-none-eabi-objcopy -O binary "$out/weact-voice.elf" "$out/weact-voice.gba"
python3 "$here/../../header.py" "$out/weact-voice.gba" --no-data --title WEACTVOICE --code VOCJ
test "$(wc -c < "$out/weact-voice.gba")" -lt $((0x4000))
