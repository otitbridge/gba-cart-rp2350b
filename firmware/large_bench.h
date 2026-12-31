// Large-ROM bench (command 'L', cart_timing only). Needs a large.S test ROM
// (any size), written with tools/make_slot.py: reference values come from
// its data formula (see xb_ref). Sets up the large-ROM path as the
// firmware does on the DS: PIO1 answers the first 256 KiB from SRAM and
// leaves the rest to PIO2, which reads the flash in continuous mode; core1
// prefetches as usual. The generator moves to PIO0 SM2, since PIO2 now
// serves the flash part. Reads are checked against the slot in the flash.
// The flash is only read. Power-cycle or reboot afterwards: the other bench
// commands expect the normal setup. Command 'W' is the same with a flash
// window of one ROM instead of two, to show what the wider window avoids.

static uint lb_parts;  // 256 KiB parts in the ROM; part 0 is in SRAM

// 8-read bursts stay in a 128 KiB block and inside the ROM; the last,
// partial 256 KiB part of a ROM past 8 MiB is included.
static uint lb_index(bool flash) {
    uint part = flash ? 1 + xb_rand() % (lb_parts - 1) : 0;
    uint index = (part << 17 | (xb_rand() & 0x1ffff)) & ~7u;
    return MIN(index, (rom_bytes / 2 - XB_SEQ) & ~7u);
}

// Largest first-read time over `count` start addresses (ns), or 0 if one failed.
static uint lb_first(bool flash, bool busy, uint count) {
    uint worst = 0;
    for (uint i = 0; i < count; ++i) {
        int f = xb_search(lb_index(flash), false, busy);
        if (f < 0) return 0;
        worst = MAX(worst, (uint)f + 5);
    }
    return xb_ns(worst);
}

// First-read time (ns) of a burst that directly follows a one-read burst at
// halfword `a` (WS0 4/2 timing); the largest of `count`, or 0 if one failed.
// The read the cart issues after `a` continues the flash transfer only if
// the next halfword follows in the flash. The second burst starts where AD
// was left (A's data) in the same 128 KiB block as `a`.
static uint lb_after(uint a, uint count) {
    uint worst = 0;
    for (uint i = 0; i < count; ++i) {
        int f = xb_search(a, false, true);
        if (f < 0) return 0;
        worst = MAX(worst, (uint)f + 5);
    }
    return xb_ns(worst);
}

// At an edge: bursts of XB_SEQ that directly follow a one-read burst at
// halfword `a`, and bursts that start at halfword `start`, XB_BURSTS each,
// at the given wait states. Prints the worst first read after `a` and the
// wrong reads of both.
static void lb_edge(const char *name, uint a, uint start, uint first_waits, uint later_waits) {
    uint first = xb_window(first_waits) - 6, later = xb_window(later_waits) - 12, after = 0, at = 0;
    for (uint b = 0; b < XB_BURSTS; ++b) {
        xb_run(a, XB_SEQ, first, later, 0, &after, first);
        xb_run(start, XB_SEQ, first, later, 0, &at, 0);
    }
    printf("edge,%s,a=%06x,start=%06x,ws=%u/%u,first_after_a_max_ns=%u/64,errors_after_a=%u/%u,errors_at_start=%u/%u\n",
           name, a * 2, start * 2, first_waits, later_waits, lb_after(a, 64), after, XB_BURSTS * XB_SEQ,
           at, XB_BURSTS * XB_SEQ);
    stdio_flush();
}

// A one-read burst at halfword `a` in the flash part (WS2 8/8), then a burst
// in the SRAM part (WS0 3/1, see xb_switch_to_sram): the pattern that failed
// on the DS when the read after the ROM's last word wrapped. Prints the wrong
// reads of XB_BURSTS bursts at the GBA's timing. (A shortest-time search
// would mislead here: core1 presents the right first word early, and a late
// reply could still overwrite it after the search's sample.)
static void lb_sram_after(const char *name, uint a) {
    uint a_first = xb_window(8) - 6, first = xb_window(3) - 6, later = xb_window(1) - 12, bad = 0;
    xb_switch_to_sram = true;
    for (uint b = 0; b < XB_BURSTS; ++b) xb_run(a, XB_SEQ, first, later, 0, &bad, a_first);
    xb_switch_to_sram = false;
    printf("edge,%s,a=%06x,sram_burst_after_a,ws=3/1,errors=%u/%u\n", name, a * 2, bad, XB_BURSTS * XB_SEQ);
    stdio_flush();
}

// Wrong reads in XB_BURSTS bursts of XB_SEQ at the given wait states; with
// `busy` each burst directly follows a one-read burst at the same timing.
static uint lb_errors(bool flash, uint first_waits, uint later_waits, bool busy) {
    uint first = xb_window(first_waits) - 6, later = xb_window(later_waits) - 12, bad = 0;
    for (uint b = 0; b < XB_BURSTS; ++b)
        xb_run(lb_index(flash), XB_SEQ, first, later, 0, &bad, busy ? first : 0);
    return bad;
}

#ifdef DUAL_XIP_BENCH
#include "dual_xip_bench.h"
#endif

static void large_bench(uint window) {
    xb_safe_xip();  // the SRAM-only bench starts without XIP set up
#ifndef U7_CART
    uint pick = end_record_pick();
    rom_bytes = pick == PICK_BIG ? rom_bytes : pick == PICK_OLD_RULES ? large_size() : ROM_SIZE;
    rom_from_slot = rom_bytes > ROM_SIZE;
    large_window = window;
    printf("pick=%s\n", rom_pick);
    if (rom_bytes <= ROM_SIZE) {
        puts("no large ROM in the slot (write one with tools/make_slot.py)");
        puts("END large");
        return;
    }
#endif
    vreg_set_voltage(VREG_VOLTAGE_1_20);
    sleep_ms(2);
    hard_assert(set_sys_clock_khz(CART_SYS_KHZ, false));
    watchdog_enable(5000, true);

    // Replace the normal path (PIO1 SRAM program, PIO2 observer) with the
    // large-ROM one. The PIO1 DMA pair stays.
    multicore_reset_core1();
    pio_sm_set_enabled(pio1, 0, false);
    pio_sm_set_enabled(pio2, 0, false);
    pio_sm_set_enabled(pio2, 1, false);
    stop_trace();
    pio_clear_instruction_memory(pio1);
    pio_clear_instruction_memory(pio2);
#ifdef U7_CART
    select_u7();
    window = 1;
#endif
    memcpy(rom, LARGE_IMAGE, ROM_SIZE);
#ifndef U7_CART
    set_flash_continuous();
#endif
#ifdef DUAL_XIP_BENCH
    dual_map();
#else
    map_large_window();
#endif
    large_rom = true;
    load_address_program(true);
    init_flash_path();
    pio_sm_set_enabled(pio2, 0, true);
    pio_sm_set_enabled(pio1, 0, true);
    multicore_launch_core1(prefetch_idle);

    xb_pio = pio0;
    xb_sm = 2;
    // Stimulus and reference use the window's width past 8 MiB (23 bits), so
    // a dropped address bit cannot fold both onto the same half.
    xb_bits = large_layout == LAYOUT_BIG ? 23 : 30 - __builtin_clz(rom_bytes);
    xb_large = true;
    xb_limit = rom_bytes / 2;
    lb_parts = (rom_bytes + 0x3ffff) >> 18;
    pio_gpio_init(pio0, CS);
    pio_gpio_init(pio0, RD);
    pio0->input_sync_bypass |= 0x1ffffu << (AD - 1 - 16);  // as PIO2 had for the generator
#ifdef DUAL_XIP_BENCH
    xb_bits = 24;
    dual_bench();
    watchdog_disable();
    puts("END large");
    return;
#endif
    xb_load_generator();
    xb_timeouts = xb_stalls = 0;
    printf("large rom=%lu offset=%06lx window=%06lx x%u atrans=%03lx/%03lx/%03lx/%03lx title=%.12s qmi timing=%08lx rfmt=%08lx rcmd=%08lx\n",
           (unsigned long)rom_bytes, (unsigned long)large_phys, (unsigned long)large_virt, window,
           (unsigned long)(qmi_hw->atrans[0] & 0xfff), (unsigned long)(qmi_hw->atrans[1] & 0xfff),
           (unsigned long)(qmi_hw->atrans[2] & 0xfff), (unsigned long)(qmi_hw->atrans[3] & 0xfff),
           (const char *)rom + 0xa0,
           (unsigned long)qmi_hw->m[CART_CS_INDEX].timing, (unsigned long)qmi_hw->m[CART_CS_INDEX].rfmt,
           (unsigned long)qmi_hw->m[CART_CS_INDEX].rcmd);
    // The SRAM copy must match the image in the flash (read by physical
    // address, past the translation), and the image the formula.
    uint copy_bad = 0, formula_bad = 0;
    for (uint i = 0; i < ROM_SIZE / 2; ++i) copy_bad += ((const uint16_t *)rom)[i] != ((const uint16_t *)LARGE_IMAGE)[i];
    for (uint i = CODE_SIZE / 2; i < rom_bytes / 2; i += 4093) formula_bad += ((const uint16_t *)LARGE_IMAGE)[i] != xb_ref(i);
    printf("sram_copy_bad=%u image_formula_bad=%u (sampled)\n", copy_bad, formula_bad);
    printf("first_ns,sram=%u,flash=%u,flash_after_4_2_read=%u\n",
           lb_first(false, false, 16), lb_first(true, false, 16), lb_first(true, true, 16));
    // Edges: the end of the SRAM part, where an 8 MiB ROM crosses from one
    // 4 MiB translation window to the next, and the end of the ROM. Byte
    // offsets are printed; `a` is the halfword before the edge.
    lb_edge("sram_part_end", 0x1ffff, 0x1fff8, 3, 1);
    lb_edge("flash_part_start", 0x1ffff, 0x20000, 8, 8);
    for (uint e = 0x200000; (CART_CS_INDEX || large_layout != LAYOUT_IDENTITY) && e + XB_SEQ <= rom_bytes / 2; e += 0x200000)
        lb_edge("translation_window_edge", e - 1, e, 8, 8);
    lb_edge("rom_end", rom_bytes / 2 - 1, (rom_bytes / 2 - XB_SEQ) & ~7u, 8, 8);
    lb_sram_after("sram_after_rom_end", rom_bytes / 2 - 1);
    static const struct { const char *name; bool flash; uint8_t first, later; bool busy; } runs[] = {
        {"sram_ws0_3_1", false, 3, 1, false},
        {"sram_ws0_4_2", false, 4, 2, false},
        {"sram_ws0_3_1_back_to_back", false, 3, 1, true},
        {"flash_ws2_8_8", true, 8, 8, false},
        {"flash_ws2_8_8_back_to_back", true, 8, 8, true},
        {"flash_ws0_8_2_back_to_back", true, 8, 2, true},
        {"flash_ws0_4_2_back_to_back", true, 4, 2, true},
    };
    for (uint r = 0; r < count_of(runs); ++r) {
        uint bad = lb_errors(runs[r].flash, runs[r].first, runs[r].later, runs[r].busy);
        printf("errors,%s,%u/%u\n", runs[r].name, bad, XB_BURSTS * XB_SEQ);
        stdio_flush();
    }
    printf("timeouts=%u stalls=%u\n", xb_timeouts, xb_stalls);
    watchdog_disable();
    puts("END large");
}
