#!/bin/bash
# Usage: replay.sh [ROM]. Rebuild and test every stage in a new folder under build/snes-core.
# With a local game dump the Arm build that embeds it is made too. Never stage that folder.
set -euo pipefail
rom="${1:-}"
if [ -n "$rom" ]; then
    [ -f "$rom" ] || { echo "no such ROM: $rom" >&2; exit 1; }
    rom="$(cd "$(dirname "$rom")" && pwd)/$(basename "$rom")"
fi
cd "$(dirname "$0")/../../.."
base="$PWD/build/snes-core"
export SNES_WORK="$(mktemp -d "$base/replay.XXXXXX")"
echo "$SNES_WORK"
export M2_TESTS="$PWD/firmware/snes/tests" PYTHONDONTWRITEBYTECODE=1
rev=359b4d1ba12aaa0519aec9fe3ce1be48c1cbd179
ref="$SNES_WORK/reference"
dev="$SNES_WORK/candidate"
mkdir "$ref" "$dev"
git -C "$base/reference" archive "$rev" snes9x tools/host-harness | tar -x -C "$ref"
apply_stage() {
    local file
    for file in "$PWD"/firmware/snes/patches/"$1"-*.patch; do
        (cd "$2" && patch -s -p1 < "$file")
    done
}
apply_stage 01 "$ref"
apply_stage 02 "$ref"
cp -R "$ref/." "$dev/"
build=tools/host-harness/build.sh
bash "$ref/$build"
cp "$ref/tools/host-harness/fb1_nolut" "$dev/tools/host-harness/"
test_stage() { python3 "$M2_TESTS/check_m$1.py" "${@:2}"; }
both() {
    M2_BIN=fb1_asan M2_FLAGS="-O1 -fsanitize=address -fno-omit-frame-pointer" bash "$dev/$build" &
    local pid=$!
    bash "$dev/$build"
    wait "$pid"
}
test_stage 1
apply_stage 03 "$dev"
both
test_stage 2
apply_stage 04 "$dev"
both
bash "$M2_TESTS/check_m3.sh"
apply_stage 05 "$dev"
both
test_stage 4
apply_stage 06 "$dev"
bash "$dev/$build"
test_stage 1
apply_stage 07 "$dev"
both
test_stage 5
apply_stage 08 "$dev"
bash "$dev/$build"
test_stage 6 a
apply_stage 09 "$dev"
bash "$dev/$build"
test_stage 6 b
apply_stage 10 "$dev"
both
test_stage 6 c
apply_stage 11 "$dev"
apply_stage 12 "$dev"
apply_stage 13 "$dev"
export GUARD_POISON=1
both
test_stage 1
test_stage 6 c
arm() {
    cmake -S firmware/snes/rp -B "$SNES_WORK/$1" -G Ninja \
        -DSNES_SOURCE_DIR="$dev" -DCMAKE_BUILD_TYPE=MinSizeRel -DSNES_ROM="$2"
    cmake --build "$SNES_WORK/$1" --target snes_core_probe
    echo "ELF: $SNES_WORK/$1/snes_core_probe.elf"
    python3 firmware/snes/rp/check_layout.py "$SNES_WORK/$1/snes_core_probe.elf"
}
arm rp ""
python3 firmware/snes/rp/check_elf.py "$SNES_WORK/rp/snes_core_probe.elf"
python3 firmware/snes/rp/check_run.py "$SNES_WORK/rp/snes_core_probe.elf" "$SNES_WORK/rp/probe.sfc" 600 1
if [ -n "$rom" ]; then
    arm rp-game "$rom"
    python3 firmware/snes/rp/check_run.py "$SNES_WORK/rp-game/snes_core_probe.elf" "$rom" 480 4
fi
