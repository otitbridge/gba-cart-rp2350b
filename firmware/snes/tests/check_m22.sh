#!/bin/bash
# Mac only, after m22.sh. The board images must not be used on a console.
set -euo pipefail
umask 077
cd "$(dirname "$0")/../../.."
export SNES_WORK="${SNES_WORK:-$PWD/build/snes-core}"
export PYTHONPATH="$SNES_WORK/verify-lib${PYTHONPATH:+:$PYTHONPATH}"
export SNES_CHECK_METRICS=1
unset SNES_DELAY_ACK SNES_CAPTURE_FIRST
rom=${1:?pass the absolute path used for m22.sh}
p="$PWD/firmware/snes"
for page in 6 7 8 9 10 11 12; do
    dir="$SNES_WORK/m22/mac/$page"
    python3 -B "$p/rp/check_run.py" "$dir/snes_core_probe.elf" "$rom" 240 | tee "$dir/test.log"
done
for page in 10 12; do
    dir="$SNES_WORK/m22/mac/$page"
    run=$(sed -n '3p' "$dir/test.log")
    python3 -B "$p/receiver/test_display.py" "$dir/display.gba" "$run/windows.bin" --cart --diag --metrics
    SNES_DELAY_ACK=1 python3 -B "$p/rp/check_run.py" "$dir/snes_core_probe.elf" "$rom" 32
    if [ "${2:-}" != --quick ]; then
        python3 -B "$p/rp/check_run.py" "$dir/snes_core_probe.elf" "$rom" 7200 | tee "$dir/full.log"
    fi
done
