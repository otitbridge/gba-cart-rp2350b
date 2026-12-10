#!/bin/sh
# Build SUNSET GLIDE: ./build.sh [output directory, default build/glide]
# Needs arm-none-eabi-gcc (the same Arm GNU Toolchain as the firmware) and Python 3.
# Shares crt0.s and gba.ld with the CATCH homebrew in the parent directory.
# assets.py takes a few minutes; it reruns only when it is newer than data.bin.
set -e
here=$(cd "$(dirname "$0")" && pwd)
out=${1:-build/glide}
mkdir -p "$out"
out=$(cd "$out" && pwd)
if [ ! -f "$out/data.bin" ] || [ "$here/assets.py" -nt "$out/data.bin" ]; then
    python3 -u "$here/assets.py" "$out"
fi
arm-none-eabi-gcc -mcpu=arm7tdmi -mthumb -mthumb-interwork -O2 -Wall -Wextra \
    -ffreestanding -nostdlib -I"$out" -Wl,-T,"$here/../gba.ld" \
    "$here/../crt0.s" "$here/main.c" -lgcc -o "$out/glide.elf"
arm-none-eabi-objcopy -O binary "$out/glide.elf" "$out/code.bin"
# The code must stay in the first 256 KiB (served from SRAM); the data follows.
python3 - "$out" <<'EOF'
import sys
from pathlib import Path
out = Path(sys.argv[1])
code = (out / "code.bin").read_bytes()
assert len(code) <= 0x40000, "code past 256 KiB"
rom = code + b"\xff" * (0x40000 - len(code)) + (out / "data.bin").read_bytes()
assert len(rom) % 2 == 0 and 0x800000 < len(rom) <= 0xEFF000, hex(len(rom))
(out / "glide.gba").write_bytes(rom)
EOF
python3 "$here/../../header.py" "$out/glide.gba" --no-data --title SUNSETGLIDE --code SGLD --maker 00
ls -l "$out/glide.gba"
