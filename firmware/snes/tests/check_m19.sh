#!/bin/bash
# Mac only, after m19.sh. No picotool, USB or device writes.
set -euo pipefail
umask 077
cd "$(dirname "$0")/../../.."
export SNES_WORK="${SNES_WORK:-$PWD/build/snes-core}"
export PYTHONPATH="$SNES_WORK/verify-lib${PYTHONPATH:+:$PYTHONPATH}"
rom=${1:?pass the same local dump as m19.sh}
p="$PWD/firmware/snes"
d="$SNES_WORK/m19"
unset SNES_DELAY_ACK SNES_CAPTURE_FIRST
for name in baseline wide; do
    flags=()
    opts=()
    if [ "$name" = wide ]; then flags=(-DSNES_WIDE); opts=(--wide); fi
    python3 -B "$p/link/test_address.py" "$d/$name/window.pio.h" ${opts[@]+"${opts[@]}"}
    for src in strip sender; do
        if [ "$src" = strip ]; then files=("$p/tests/check_strip.c")
        else files=("$p/link/sender.c" "$p/link/test_sender.c"); fi
        clang -O2 -Wall -Wextra -Werror -fsanitize=address,undefined ${flags[@]+"${flags[@]}"} \
            "${files[@]}" -o "$d/$name/check_$src"
        "$d/$name/check_$src"
    done
done
check_variant() {
    local dir="$d/$1" run
    SNES_CAPTURE_FIRST="$4" python3 -B "$p/rp/check_run.py" "$dir/snes_core_probe.elf" \
        "$2" "$3" | tee "$dir/run-$3.log"
    run=$(sed -n '3p' "$dir/run-$3.log")
    python3 -B "$p/receiver/test_display.py" "$dir/display.gba" "$run/windows.bin" --cart --diag
}
check_variant smoke "$d/smoke/probe.sfc" 12 1
for name in baseline fast balanced wide; do check_variant "$name" "$rom" 240 48; done
SNES_DELAY_ACK=1 python3 -B "$p/rp/check_run.py" "$d/wide/snes_core_probe.elf" "$rom" 32
if [ "${2:-}" != --quick ]; then check_variant wide "$rom" 7200 1023; fi
