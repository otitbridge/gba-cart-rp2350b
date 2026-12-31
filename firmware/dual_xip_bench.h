// Read-only, SRAM-resident fixture for a detached WeAct. Contents of the
// two flash chips are independent, not a preinstalled 30 MiB ROM.
static void dual_map(void) {
    configure_dual();
    map_large_window();
    printf("dual sys=%lu timing=%08lx rfmt=%08lx cmd=%02lx\n",
           (unsigned long)clock_get_hz(clk_sys), (unsigned long)qmi_hw->m[0].timing,
           (unsigned long)qmi_hw->m[0].rfmt, (unsigned long)qmi_hw->m[0].rcmd);
    static uint8_t block[4096];
    for (unsigned chip = 0; chip < 2; ++chip) {
        uint32_t mapped = ~0u, physical = ~0u;
        unsigned length = (chip ? 16 : 14) << 20;
        unsigned base = chip << 24;
        for (unsigned offset = 0; offset < length; offset += sizeof block) {
            watchdog_update();
            memcpy(block, (const void *)(XIP_NOCACHE_NOALLOC_BASE + base + offset), sizeof block);
            mapped = crc_step(mapped, block, sizeof block);
            memcpy(block, FLASH_PHYS((chip ? base : 0x100000) + offset), sizeof block);
            physical = crc_step(physical, block, sizeof block);
        }
        printf("U%u bytes=%u mapped=%08lx physical=%08lx\n", 6+chip, length,
               (unsigned long)~mapped, (unsigned long)~physical);
    }
}

// First access after a real WS2 8/8 burst, with B's address latched and
// checked independently. Repeat the timing search to capture variation.
static void dual_address(uint b) {
    hard_assert(!(b & 0xffff) || (b & 0xffff) == 0xffff);
    dual_target = b;
    xb_pio->instr_mem[xb_offset + 13] = (b & 0xffff) ?
        pio_encode_mov_not(pio_pins, pio_null) : pio_encode_mov(pio_pins, pio_null);
}

static void dual_edge(uint a, uint b, unsigned n) {
    dual_address(b);
    const unsigned prev = xb_window(8) - 6;
    const unsigned first = xb_window(b ? 8 : 3) - 6;
    const unsigned later = xb_window(b ? 8 : 1) - 11;
    unsigned worst = 0, errors = 0;
    dual_address_errors = dual_first_errors = 0;
    for (int test = 0; test < 32; ++test) {
        unsigned lo = 0, hi = 400;
        if (!xb_run(a, 1, hi, later, 0, NULL, prev)) {
            worst = 0;
            break;
        }
        while (lo < hi) {
            unsigned mid = (lo + hi) / 2;
            if (xb_run(a, 1, mid, later, 0, NULL, prev)) hi = mid;
            else lo = mid + 1;
        }
        worst = MAX(worst, hi + 5);
    }
    dual_checked = 0;
    for (unsigned i = 0; i < 1024; ++i)
        xb_run(a, n, first, later, 0, &errors, prev);
    if (dual_address_errors || dual_first_errors || dual_checked != n * 1024 || errors)
        worst = 0;
    printf("A=%07x B=%07x max_ns=%u latch_bad=%u A_bad=%u B_bad=%u/%u\n",
           a*2, b*2, xb_ns(worst), dual_address_errors, dual_first_errors, errors, dual_checked);
}

static void dual_bench(void) {
    xb_load_generator();
    xb_timeouts = xb_stalls = 0;
    dual_edge(DUAL_SPLIT-1, DUAL_SPLIT, 8);
    dual_edge(DUAL_SPLIT, DUAL_SPLIT-1, 1);
    dual_edge(DUAL_SPLIT-2, DUAL_SPLIT, 8);
    dual_edge(DUAL_SPLIT, DUAL_SPLIT-0x10000, 8);
    dual_edge(DUAL_END-1, DUAL_SPLIT, 8);
    dual_edge(DUAL_END-1, 0, 8);
    dual_edge(DUAL_SPLIT-1, 0, 8);
    dual_edge(DUAL_SPLIT, 0, 8);
    // Cover every 128 KiB flash block as B, alternating chips.
    unsigned errors = 0;
    dual_address_errors = dual_first_errors = dual_checked = 0;
    for (uint i = 0; i < 16384; ++i) {
        uint a = (i & 1) ? DUAL_SPLIT + xb_rand() % (DUAL_END - DUAL_SPLIT)
                         : 0x20000 + xb_rand() % (DUAL_SPLIT - 0x20000);
        uint block = (i & 1) ? 2 + (i / 2) % 126 : 128 + (i / 2) % 112;
        dual_address(block << 16);
        xb_run(a, 8, xb_window(8)-6, xb_window(8)-11, 0, &errors, xb_window(8)-6);
    }
    printf("sweep latch_bad=%u A_bad=%u B_bad=%u/%u\n",
           dual_address_errors, dual_first_errors, errors, dual_checked);
    printf("timeouts=%u stalls=%u\n", xb_timeouts, xb_stalls);
}
