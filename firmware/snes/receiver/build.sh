#!/bin/sh
set -eu
here=$(cd "$(dirname "$0")" && pwd)
wide=${3:-OFF}
metrics=${4:-OFF}
pad=${5:-OFF}
out=${1:-build/snes-core/receiver}
mkdir -p "$out"
if [ "${2:-OFF}" = ON ]; then
    set -- -DSNES_DISPLAY_DIAG -Wa,--defsym,SNES_DISPLAY_DIAG=1
else
    set --
fi
if [ "$wide" = ON ]; then set -- "$@" -DSNES_WIDE; fi
if [ "$metrics" = ON ]; then set -- "$@" -DSNES_METRICS; fi
if [ "$pad" = ON ]; then set -- "$@" -DSNES_PAD; fi
arm-none-eabi-gcc "$@" -mcpu=arm7tdmi -mthumb -mthumb-interwork -Os -Wall -Wextra -Werror \
  -ffreestanding -nostdlib -Wl,-T,"$here/display.ld" "$here/../../homebrew/crt0.s" \
  "$here/display.c" -lgcc -o "$out/display.elf"
arm-none-eabi-objcopy -O binary "$out/display.elf" "$out/display.gba"
python3 "$here/../../header.py" "$out/display.gba" --no-data --title SNESDISPLAY --code SWDJ
test "$(wc -c < "$out/display.gba")" -le 3840
