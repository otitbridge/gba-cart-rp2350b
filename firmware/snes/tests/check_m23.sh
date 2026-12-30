#!/bin/bash
# Mac only. Run m23.sh first.
set -euo pipefail
umask 077
cd "$(dirname "$0")/../../.."
export SNES_WORK="${SNES_WORK:-$PWD/build/snes-core}"
export PYTHONPATH="$SNES_WORK/verify-lib${PYTHONPATH:+:$PYTHONPATH}"
rom=${1:?pass absolute ROM path}
p="$PWD/firmware/snes"
dir="$SNES_WORK/m23/ON"
if [ "${2:-}" = m24 ]; then
    dir="$SNES_WORK/m24/play"
    clang -Wall -Wextra -Werror -fsanitize=address,undefined "$p/tests/check_m24_pace.c" -o "$dir/check_pace"
    "$dir/check_pace"
fi
unset SNES_DELAY_ACK SNES_CAPTURE_FIRST SNES_PAD_TEST
export SNES_CHECK_METRICS=1
run_arm() {
    python3 -B "$p/rp/check_run.py" "$dir/snes_core_probe.elf" "$rom" "$1"
}
run_arm 240 | tee "$dir/idle.log"
export SNES_PAD_TEST=1
SNES_DELAY_ACK=1 run_arm 240 | tee "$dir/delay.log"
run_arm 7200 | tee "$dir/pad.log"
run=$(sed -n '3p' "$dir/pad.log")
python3 -B "$p/receiver/test_display.py" "$dir/display.gba" "$run/windows.bin" --cart --diag --metrics --pad
# A matching idle run alone cannot prove that input affected the game.
python3 - "$dir" <<'PY'
import csv
from pathlib import Path
import sys

def trace(name):
    folder = Path((Path(sys.argv[1])/name).read_text().splitlines()[2])
    with (folder/'mac.csv').open() as f:
        return list(csv.DictReader(f))

idle, pad = trace('idle.log'), trace('pad.log')
assert any(a['wram'] != b['wram'] for a, b in zip(idle, pad)), 'no input effect'
print('PASS input changed emulated WRAM')
PY
