#!/bin/sh
set -eu
here=$(cd "$(dirname "$0")" && pwd)
out=${1:-build/island}
name=island
title=WEACTISLAND
code=ISLJ
version=0
limit=$((0x30000))
case "${2:-}" in
--neon)
    name=neon-velocity
    title=NEONVELOCITY
    code=NVLJ
    limit=$((0x28000))
    set -- -DISLAND_PROFILE=1 -DISLAND_WIDE=1 -DISLAND_DIRECT=1 -DNEON_VELOCITY=1 "$here/wide_checksum.S"
    ;;
--load)
    name=island-load
    title=WEACTLOAD3D
    code=ILBJ
    set -- -DISLAND_LOAD_TEST=1
    ;;
--profile)
    name=island-profile
    title=WEACTPROFILE
    code=IPFJ
    set -- -DISLAND_PROFILE=1
    ;;
--wide|--direct|--dense|--texture|--boat|--metrics|--headroom|--sram|--dma|--combined|--sweep|--sram-sweep|--dma-sweep|--dma-diagnose|--dma-boundary|--draw-sweep|--draw-endurance|--stability|--clock-compare)
    title=WEACTWIDE3D
    code=IW3J
    limit=$((0x28000))
    if [ "$2" = "--wide" ]; then
        name=island-wide
        set -- -DISLAND_PROFILE=1 -DISLAND_WIDE=1 "$here/wide_checksum.S"
    elif [ "$2" = "--direct" ]; then
        name=island-direct
        version=1
        set -- -DISLAND_PROFILE=1 -DISLAND_WIDE=1 -DISLAND_DIRECT=1 "$here/wide_checksum.S"
    elif [ "$2" = "--dense" ]; then
        name=island-dense
        version=2
        set -- -DISLAND_PROFILE=1 -DISLAND_WIDE=1 -DISLAND_DIRECT=1 -DISLAND_DENSE_HUD=1 "$here/wide_checksum.S"
    elif [ "$2" = "--texture" ]; then
        name=island-texture
        version=3
        set -- -DISLAND_PROFILE=1 -DISLAND_WIDE=1 -DISLAND_DIRECT=1 -DISLAND_DENSE_HUD=1 -DISLAND_TEXTURE=1 "$here/wide_checksum.S"
    elif [ "$2" = "--boat" ]; then
        name=island-boat
        version=4
        set -- -DISLAND_PROFILE=1 -DISLAND_WIDE=1 -DISLAND_DIRECT=1 -DISLAND_BOAT_HUD=1 "$here/wide_checksum.S"
    elif [ "$2" = "--metrics" ]; then
        name=island-metrics
        version=5
        set -- -DISLAND_PROFILE=1 -DISLAND_WIDE=1 -DISLAND_DIRECT=1 -DISLAND_BOAT_HUD=1 -DISLAND_METRICS=1 "$here/wide_checksum.S"
    elif [ "$2" = "--headroom" ]; then
        name=island-headroom
        version=6
        set -- -DISLAND_PROFILE=1 -DISLAND_WIDE=1 -DISLAND_DIRECT=1 -DISLAND_BOAT_HUD=1 -DISLAND_METRICS=1 -DISLAND_HEADROOM=1 "$here/wide_checksum.S"
    elif [ "$2" = "--sram" ]; then
        name=island-sram
        version=7
        limit=$((0x20000))
        set -- -DISLAND_PROFILE=1 -DISLAND_WIDE=1 -DISLAND_DIRECT=1 -DISLAND_BOAT_HUD=1 -DISLAND_METRICS=1 -DISLAND_HEADROOM=1 -DISLAND_SRAM=1 "$here/wide_checksum.S"
    elif [ "$2" = "--dma" ]; then
        name=island-dma
        version=8
        limit=$((0x20000))
        set -- -DISLAND_PROFILE=1 -DISLAND_WIDE=1 -DISLAND_DIRECT=1 -DISLAND_BOAT_HUD=1 -DISLAND_METRICS=1 -DISLAND_HEADROOM=1 -DISLAND_DMA=1 "$here/wide_checksum.S"
    else
        name=island-combined
        version=9
        sweep_flag=
        if [ "$2" = "--clock-compare" ]; then
            name=island-clock-compare
            version=15
            sweep_flag="-DISLAND_SWEEP=1 -DISLAND_DRAW_SWEEP=1 -DISLAND_DRAW_ENDURANCE=1 -DISLAND_STABILITY=1 -DISLAND_CLOCK_COMPARE=1"
        elif [ "$2" = "--stability" ]; then
            name=island-stability
            version=15
            sweep_flag="-DISLAND_SWEEP=1 -DISLAND_DRAW_SWEEP=1 -DISLAND_DRAW_ENDURANCE=1 -DISLAND_STABILITY=1"
        elif [ "$2" = "--draw-endurance" ]; then
            name=island-draw-endurance
            version=14
            sweep_flag="-DISLAND_SWEEP=1 -DISLAND_DRAW_SWEEP=1 -DISLAND_DRAW_ENDURANCE=1"
        elif [ "$2" = "--draw-sweep" ]; then
            name=island-draw-sweep
            version=14
            sweep_flag="-DISLAND_SWEEP=1 -DISLAND_DRAW_SWEEP=1 -DISLAND_DMA_DIAGNOSE=1"
        elif [ "$2" = "--dma-boundary" ]; then
            name=island-dma-boundary
            version=13
            sweep_flag="-DISLAND_SWEEP=1 -DISLAND_DMA_SWEEP=1 -DISLAND_DMA_DIAGNOSE=1 -DISLAND_DMA_BOUNDARY=1"
        elif [ "$2" = "--dma-diagnose" ]; then
            name=island-dma-diagnose
            version=12
            sweep_flag="-DISLAND_SWEEP=1 -DISLAND_DMA_SWEEP=1 -DISLAND_DMA_DIAGNOSE=1"
        elif [ "$2" = "--dma-sweep" ]; then
            name=island-dma-sweep
            version=12
            sweep_flag="-DISLAND_SWEEP=1 -DISLAND_DMA_SWEEP=1"
        elif [ "$2" = "--sram-sweep" ]; then
            name=island-sram-sweep
            version=11
            sweep_flag="-DISLAND_SWEEP=1 -DISLAND_FIXED_DMA=1"
        elif [ "$2" = "--sweep" ]; then
            name=island-sweep
            sweep_flag=-DISLAND_SWEEP=1
        fi
        limit=$((0x1c000))
        set -- -DISLAND_PROFILE=1 -DISLAND_WIDE=1 -DISLAND_DIRECT=1 -DISLAND_BOAT_HUD=1 -DISLAND_METRICS=1 -DISLAND_HEADROOM=1 -DISLAND_DMA=1 -DISLAND_COMBINED=1 $sweep_flag "$here/wide_checksum.S"
    fi
    ;;
"")
    set --
    ;;
*)
    printf 'Usage: %s [output directory] [--neon|--load|--profile|--wide|--direct|--dense|--texture|--boat|--metrics|--headroom|--sram|--dma|--combined|--sweep|--sram-sweep|--dma-sweep|--dma-diagnose|--dma-boundary|--draw-sweep|--draw-endurance|--stability|--clock-compare]\n' "$0" >&2
    exit 2
    ;;
esac
mkdir -p "$out"
out=$(cd "$out" && pwd)
arm-none-eabi-gcc -mcpu=arm7tdmi -mthumb -mthumb-interwork -O2 -Wall -Wextra \
    -ffreestanding -nostdlib -I"$here/../.." -Wl,-T,"$here/../gba.ld" \
    "$@" "$here/../crt0.s" "$here/main.c" -lgcc -o "$out/$name.elf"
arm-none-eabi-objcopy -O binary "$out/$name.elf" "$out/$name.gba"
python3 "$here/../../header.py" "$out/$name.gba" --no-data --title "$title" --code "$code" --version "$version"
test "$(wc -c < "$out/$name.gba")" -lt "$limit"
