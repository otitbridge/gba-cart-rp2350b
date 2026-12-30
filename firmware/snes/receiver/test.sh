#!/bin/sh
set -eu
here=$(cd "$(dirname "$0")" && pwd)
out=${1:-build/snes-core/receiver}
sh "$here/build.sh" "$out"
cc -std=c11 -Wall -Wextra -Werror "$here/fixture.c" "$here/../link/sender.c" -o "$out/fixture"
"$out/fixture" < "$out/display.gba" > "$out/windows.bin"
python3 -B "$here/test_display.py" "$out/display.gba" "$out/windows.bin"
