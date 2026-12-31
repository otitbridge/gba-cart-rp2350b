// XIP bench (command 'x', cart_timing only). Points the cart read path at the
// QSPI flash instead of SRAM and measures when each halfword is valid on AD.
// PIO2 SM1 drives /CS and /RD like a GBA and samples AD one cycle before /RD
// rises, as the GBA latches data on that edge. The bench image runs from SRAM,
// so no code fetch competes with the DMA for the flash. The flash is only
// read: its first 256 KiB (the firmware image) is the test data, compared with
// a copy read at the boot ROM's slow, safe setting.
#include "hardware/structs/systick.h"
#include "hardware/structs/pads_qspi.h"
#include "hardware/xip_cache.h"
#include "pico/bootrom.h"
#include "hardware/watchdog.h"

enum { XM_03H, XM_EBH, XM_CONT };
static const char *const xm_name[] = {"03h", "EBh", "EBh-cont"};
enum { XB_MASK = ROM_SIZE / 2 - 1, XB_SEQ = 8, XB_ADDRS = 64, XB_BURSTS = 1024 };
// The generator runs on PIO2 SM1; the large-ROM bench moves it to PIO0 SM2.
// Halfword addresses have xb_bits bits (pulls on A0 upwards). Reference
// data: `rom` (SRAM). For a large ROM (large.S, checked against the flash
// at setup) the code part comes from `rom` and the data part from the same
// formula as header.py, so no reference read touches the flash or depends on
// the window the DMA reads through.
static PIO xb_pio = pio2;
static uint xb_sm = 1, xb_bits = ROM_BITS - 1;
static bool xb_large;
// Large ROM: halfwords from xb_limit on lie past the ROM and are not checked.
static uint xb_limit = UINT32_MAX;
// With a first burst A (prev > 0), force A17-A23 low once A has started, so
// that the second burst B is in the SRAM part: a code fetch right after a
// flash read. Input overrides change what every PIO sees, not the pads.
static bool xb_switch_to_sram;
#ifdef DUAL_XIP_BENCH
enum { DUAL_SPLIT = 0x800000, DUAL_END = 0xf00000 }; // halfword offsets
static uint dual_target = UINT32_MAX;
static uint dual_address_errors, dual_first_errors, dual_checked;
#endif
static uint16_t xb_ref(uint index) {
#ifdef DUAL_XIP_BENCH
    if (xb_large && index >= DUAL_SPLIT)
        return *(const volatile uint16_t *)FLASH_PHYS(0x100000 + 2 * (index - DUAL_SPLIT));
#endif
    index &= (1u << xb_bits) - 1;
    if (!xb_large || index < CODE_SIZE / 2) return ((const uint16_t *)rom)[index];
    uint32_t v = (index >> 1) * 0x9e3779b1u;
    v ^= v >> 16;
    return (uint16_t)(index & 1 ? v >> 16 : v);
}
static uint xb_offset;
#ifdef DUAL_XIP_BENCH
static uint16_t xb_code[15];
#else
static uint16_t xb_code[14];
#endif
static const struct pio_program xb_program = {.instructions = xb_code, .length = count_of(xb_code), .origin = -1};
static pio_sm_config xb_cfg;
static bool xb_cached;
static uint xb_timeouts, xb_stalls;  // samples that never arrived; RX FIFO full
// Breadcrumb in a watchdog scratch register, which survives the watchdog
// reboot: config << 16 | phase << 8 | detail. Printed by the next run.
static uint xb_config;
#define XB_STEP(phase, detail) (watchdog_hw->scratch[0] = xb_config << 16 | (phase) << 8 | (detail))

static void xb_safe_xip(void) {
    uint32_t irq = save_and_disable_interrupts();
    rom_connect_internal_flash();
    rom_flash_exit_xip();  // also leaves continuous-read mode; 03h at CLKDIV 12
    rom_flash_flush_cache();
    restore_interrupts(irq);
}

// A serial flash command (the SDK's flash_do_cmd is not built for no_flash
// images). Leaves the flash in 03h XIP at the boot ROM's slow setting.
static void xb_cmd(const uint8_t *tx, uint8_t *rx, uint count) {
    uint32_t irq = save_and_disable_interrupts();
    rom_connect_internal_flash();
    rom_flash_exit_xip();
    hw_set_bits(&qmi_hw->direct_csr, QMI_DIRECT_CSR_EN_BITS | QMI_DIRECT_CSR_ASSERT_CS0N_BITS);
    for (uint put = 0, got = 0; put < count || got < count;) {
        uint32_t flags = qmi_hw->direct_csr;
        if (!(flags & QMI_DIRECT_CSR_TXFULL_BITS) && put < count) qmi_hw->direct_tx = tx[put++];
        if (!(flags & QMI_DIRECT_CSR_RXEMPTY_BITS) && got < count) rx[got++] = (uint8_t)qmi_hw->direct_rx;
    }
    hw_clear_bits(&qmi_hw->direct_csr, QMI_DIRECT_CSR_EN_BITS | QMI_DIRECT_CSR_ASSERT_CS0N_BITS);
    rom_flash_flush_cache();
    restore_interrupts(irq);
}

// nobreak clears PAGEBREAK, which the boot ROM's read-mode setup leaves at
// 1 KiB: the QMI would end a sequential transfer at every 1 KiB boundary.
static void xip_mode(uint mode, uint clkdiv, uint rxdelay, uint cooldown, bool nobreak) {
    uint32_t irq = save_and_disable_interrupts();
    rom_connect_internal_flash();
    rom_flash_exit_xip();
    rom_flash_flush_cache();
    rom_flash_select_xip_read_mode(mode == XM_03H ? BOOTROM_XIP_MODE_03H_SERIAL : BOOTROM_XIP_MODE_EBH_QUAD,
                                   clkdiv);
    // Pads as in the SDK's W25Q080 XIP setup: SCLK 8 mA fast slew, SDx without Schmitt.
    pads_qspi_hw->io[0] = 2u << PADS_QSPI_GPIO_QSPI_SCLK_DRIVE_LSB | PADS_QSPI_GPIO_QSPI_SCLK_SLEWFAST_BITS;
    for (uint i = 1; i <= 4; ++i) hw_clear_bits(&pads_qspi_hw->io[i], PADS_QSPI_GPIO_QSPI_SD0_SCHMITT_BITS);
    uint32_t t = qmi_hw->m[0].timing & ~(QMI_M0_TIMING_CLKDIV_BITS | QMI_M0_TIMING_RXDELAY_BITS |
                                         QMI_M0_TIMING_COOLDOWN_BITS |
                                         (nobreak ? QMI_M0_TIMING_PAGEBREAK_BITS : 0));
    qmi_hw->m[0].timing = t | clkdiv << QMI_M0_TIMING_CLKDIV_LSB | rxdelay << QMI_M0_TIMING_RXDELAY_LSB |
                          cooldown << QMI_M0_TIMING_COOLDOWN_LSB;
    if (mode == XM_CONT) {
        // As the SDK's W25Q080 setup: one EBh with mode bits A0h, then reads
        // carry only address, mode bits and dummy cycles (no command).
        uint32_t f = QMI_M0_RFMT_PREFIX_WIDTH_VALUE_S << QMI_M0_RFMT_PREFIX_WIDTH_LSB |
                     QMI_M0_RFMT_ADDR_WIDTH_VALUE_Q << QMI_M0_RFMT_ADDR_WIDTH_LSB |
                     QMI_M0_RFMT_SUFFIX_WIDTH_VALUE_Q << QMI_M0_RFMT_SUFFIX_WIDTH_LSB |
                     QMI_M0_RFMT_DUMMY_WIDTH_VALUE_Q << QMI_M0_RFMT_DUMMY_WIDTH_LSB |
                     QMI_M0_RFMT_DATA_WIDTH_VALUE_Q << QMI_M0_RFMT_DATA_WIDTH_LSB |
                     QMI_M0_RFMT_PREFIX_LEN_VALUE_8 << QMI_M0_RFMT_PREFIX_LEN_LSB |
                     QMI_M0_RFMT_SUFFIX_LEN_VALUE_8 << QMI_M0_RFMT_SUFFIX_LEN_LSB |
                     4u << QMI_M0_RFMT_DUMMY_LEN_LSB;
        qmi_hw->m[0].rcmd = 0xebu << QMI_M0_RCMD_PREFIX_LSB | 0xa0u << QMI_M0_RCMD_SUFFIX_LSB;
        qmi_hw->m[0].rfmt = f;
        (void)*(volatile uint32_t *)XIP_NOCACHE_NOALLOC_BASE;
        qmi_hw->m[0].rfmt = f & ~QMI_M0_RFMT_PREFIX_LEN_BITS;
    }
    xip_cache_invalidate_all();
    restore_interrupts(irq);
}

// Words of the 256 KiB test region that read wrong, as 32-bit and 16-bit reads.
static uint xb_verify(void) {
    const volatile uint32_t *w = (const volatile uint32_t *)XIP_NOCACHE_NOALLOC_BASE;
    const volatile uint16_t *h = (const volatile uint16_t *)XIP_NOCACHE_NOALLOC_BASE;
    const uint16_t *ref = (const uint16_t *)rom;
    uint bad = 0;
    for (uint i = 0; i < ROM_SIZE / 4; ++i) bad += w[i] != ((const uint32_t *)rom)[i];
    for (uint i = 0; i < ROM_SIZE / 2; ++i) bad += h[i] != ref[i];
    return bad;
}

// Cycles for one 16-bit load. The second SysTick read depends on the loaded
// value, so it cannot complete before the load does.
static uint32_t xb_load(uintptr_t addr) {
    uint32_t t0, t1, v, z;
    __asm volatile("ldr %[t0], [%[cvr]]\n"
                   "ldrh %[v], [%[a]]\n"
                   "eor %[z], %[v], %[v]\n"
                   "ldr %[t1], [%[cvr], %[z]]\n"
                   : [t0] "=&r"(t0), [t1] "=&r"(t1), [v] "=&r"(v), [z] "=&r"(z)
                   : [cvr] "r"(&systick_hw->cvr), [a] "r"(addr) : "memory");
    return (t0 - t1) & 0xffffff;
}

static uint32_t xb_rand(void) {
    static uint32_t s = 0x2468ace1;
    s = s * 1664525u + 1013904223u;
    return s >> 8;
}

static uint xb_ns(uint cycles) {
    return (uint)((uint64_t)cycles * 1000000000u / clock_get_hz(clk_sys));
}

// CPU loads: random uncached, sequential uncached, cached miss and hit (ns).
static void xb_cpu(const char *tag) {
    uint32_t irq = save_and_disable_interrupts();
    uint base = UINT32_MAX;
    for (uint i = 0; i < 16; ++i) {
        uint c = xb_load((uintptr_t)&rom[2 * i]);
        if (c < base) base = c;
    }
    uint rmin = UINT32_MAX, rmax = 0, rsum = 0, smax = 0, ssum = 0, msum = 0, hsum = 0, mmax = 0;
    for (uint i = 0; i < 256; ++i) {
        uint c = xb_load(XIP_NOCACHE_NOALLOC_BASE + (xb_rand() & (ROM_SIZE - 2))) - base;
        rmin = MIN(rmin, c); rmax = MAX(rmax, c); rsum += c;
    }
    // +2: the read at start - 2 must stay inside the window (start 0 bus-faulted).
    uintptr_t start = XIP_NOCACHE_NOALLOC_BASE + 2 + (xb_rand() & (ROM_SIZE - 1024));
    xb_load(start - 2);
    for (uint i = 0; i < 256; ++i) {
        uint c = xb_load(start + 2 * i) - base;
        smax = MAX(smax, c); ssum += c;
    }
    for (uint i = 0; i < 64; ++i) {
        uintptr_t a = XIP_BASE + (xb_rand() & (ROM_SIZE - 8));
        xip_cache_invalidate_all();
        uint m = xb_load(a) - base;
        msum += m; mmax = MAX(mmax, m);
        hsum += xb_load(a + 2) - base;
    }
    restore_interrupts(irq);
    printf("cpu,%s,%u,%u,%u,%u,%u,%u,%u,%u\n", tag, xb_ns(rmin), xb_ns(rsum / 256), xb_ns(rmax),
           xb_ns(ssum / 256), xb_ns(smax), xb_ns(msum / 64), xb_ns(mmax), xb_ns(hsum / 64));
}

static void xb_load_generator(void) {
    // Per burst the TX FIFO gives reads - 1 (X), the first /RD low count (Y)
    // and the later count (OSR). /CS falls; AD is sampled one cycle later
    // (the start address the cart latches); /RD falls 3 cycles after /CS.
    // A read with count n samples n + 5 cycles after /CS falls (first) or
    // n + 11 cycles after the previous /RD rise (sequential); /RD rises one
    // cycle after the sample. Autopush at 32 bits: a stall on a full RX FIFO
    // shows in FDEBUG and fails the run. After a burst the SM waits at the
    // next pull with /CS high; a burst already queued starts 15 cycles
    // (50 ns) after the last /RD rise, with /CS high for 6 cycles.
    const uint16_t code[] = {
        pio_encode_pull(false, true),
        pio_encode_mov(pio_x, pio_osr),
        pio_encode_pull(false, true),
        pio_encode_mov(pio_y, pio_osr),
        pio_encode_pull(false, true),
        pio_encode_set(pio_pins, 2),
        pio_encode_in(pio_pins, 32) | pio_encode_delay(1),
        pio_encode_set(pio_pins, 0),
        pio_encode_jmp_y_dec(8),
        pio_encode_in(pio_pins, 32),
        pio_encode_set(pio_pins, 2) | pio_encode_delay(6),
        pio_encode_mov(pio_y, pio_osr),
        pio_encode_jmp_x_dec(7),
#ifdef DUAL_XIP_BENCH
        // Place the next burst's low address on AD after the last sample.
        pio_encode_mov(pio_pins, pio_null),
#endif
        pio_encode_set(pio_pins, 3),
    };
    static_assert(count_of(code) == count_of(xb_code), "generator length");
    memcpy(xb_code, code, sizeof code);
#ifdef DUAL_XIP_BENCH
    // Keep the 15-cycle inter-burst gap. The extra instruction only runs
    // after the last read, so shorten its hold by one cycle for single A.
    xb_code[10] = pio_encode_set(pio_pins, 2) | pio_encode_delay(5);
#endif
    xb_offset = pio_add_program(xb_pio, &xb_program);
    xb_cfg = pio_get_default_sm_config();
    sm_config_set_set_pins(&xb_cfg, CS, 2);
#ifdef DUAL_XIP_BENCH
    sm_config_set_out_pins(&xb_cfg, AD, 16);
#endif
    sm_config_set_in_pins(&xb_cfg, AD - 1);
    sm_config_set_in_shift(&xb_cfg, false, true, 32);
    sm_config_set_wrap(&xb_cfg, xb_offset, xb_offset + count_of(xb_code) - 1);
    hard_assert(pio_sm_init(xb_pio, xb_sm, xb_offset, &xb_cfg) == PICO_OK);
    pio_sm_set_pins_with_mask64(xb_pio, xb_sm, 3ull << CS, 3ull << CS);
    pio_sm_set_consecutive_pindirs(xb_pio, xb_sm, CS, 2, true);
}

// One /CS burst of n reads from halfword `index`; true if every read from
// `from` on had the right value with AD driven at its sample.
static bool xb_run(uint index, uint n, uint first, uint later, uint from, uint *bad, uint prev) {
    // prev > 0 first runs a one-read burst A (first count prev), as a GBA
    // does back to back: burst B then starts while the flash may still be
    // busy with the read the cart issues when A's /RD rises. B's start
    // address is what AD holds when /CS falls (A's data, held by the bus
    // capacitance); the generator samples it as the cart latches it.
    for (uint b = 0; b < 24; ++b) {
        bool high = b < xb_bits && ((index >> b) & 1);
        gpio_set_pulls(AD + b, high, !high);
    }
    uint16_t wrong_value = (uint16_t)~xb_ref(index);  // read before the settle: no flash access near /CS
    if (xb_cached) xip_cache_invalidate_all();
    watchdog_update();
    busy_wait_us_32(30);
    pio0->txf[1] = wrong_value;  // AD holds a wrong value until the reply
    pio_sm_init(xb_pio, xb_sm, xb_offset, &xb_cfg);
    const uint32_t stall = 1u << (PIO_FDEBUG_RXSTALL_LSB + xb_sm);
    xb_pio->fdebug = stall;
    uint32_t later_words[2] = {first, later};
    uint sent = 0;
    if (prev) {
        pio_sm_put(xb_pio, xb_sm, 0);
        pio_sm_put(xb_pio, xb_sm, prev);
        pio_sm_put(xb_pio, xb_sm, prev);
        pio_sm_put(xb_pio, xb_sm, n - 1);  // the TX FIFO is full: B's counts follow
    } else {
        pio_sm_put(xb_pio, xb_sm, n - 1);
        pio_sm_put(xb_pio, xb_sm, first);
        pio_sm_put(xb_pio, xb_sm, later);
        sent = 2;
    }
    uint total = (prev ? 2 : 0) + 1 + n;
    uint32_t s[2 + 1 + XB_SEQ];
    // The override must land well inside A (WS2 8/8 is about 150 cycles):
    // one precomputed store per pin.
    bool switching = prev && xb_switch_to_sram;
    uint upper = 0;
    uint first_bit = 17;
#ifdef DUAL_XIP_BENCH
    if (prev && dual_target != UINT32_MAX) {
        switching = true;
        first_bit = 16;
        upper = dual_target >> 16;
    }
#endif
    uint32_t ctrl_normal[8], ctrl_low[8];
    for (uint b = 0; switching && b < 24 - first_bit; ++b) {
        ctrl_normal[b] = io_bank0_hw->io[AD + first_bit + b].ctrl;
        ctrl_low[b] = (ctrl_normal[b] & ~IO_BANK0_GPIO0_CTRL_INOVER_BITS) |
                      ((upper >> b) & 1 ? GPIO_OVERRIDE_HIGH : GPIO_OVERRIDE_LOW) << IO_BANK0_GPIO0_CTRL_INOVER_LSB;
    }
    uint32_t irq = save_and_disable_interrupts();
    pio_sm_set_enabled(xb_pio, xb_sm, true);
    if (switching) {
        busy_wait_at_least_cycles(15);  // A's /CS has fallen and the cart has latched its address
        for (uint b = 0; b < 24 - first_bit; ++b) io_bank0_hw->io[AD + first_bit + b].ctrl = ctrl_low[b];
    }
    // Bounded waits (about 2 ms): interrupts are off, so a missing sample
    // must not stop USB. A missing sample counts as undriven, i.e. wrong.
    for (uint spins = 0; sent < 2 && ++spins < 100000;)
        if (!pio_sm_is_tx_fifo_full(xb_pio, xb_sm)) xb_pio->txf[xb_sm] = later_words[sent++];
    for (uint k = 0; k < total; ++k) {
        uint spins = 0;
        while (pio_sm_is_rx_fifo_empty(xb_pio, xb_sm) && ++spins < 100000) tight_loop_contents();
        if (spins < 100000) s[k] = pio_sm_get(xb_pio, xb_sm);
        else s[k] = 1, ++xb_timeouts;
    }
    restore_interrupts(irq);
    pio_sm_set_enabled(xb_pio, xb_sm, false);
    for (uint b = 0; switching && b < 24 - first_bit; ++b) io_bank0_hw->io[AD + first_bit + b].ctrl = ctrl_normal[b];
    bool stalled = xb_pio->fdebug & stall;
    xb_stalls += stalled;
    const uint32_t *b = s + (prev ? 2 : 0);  // B: the latched address, then each read
    uint start = prev ? (b[0] >> 1) & ((1u << xb_bits) - 1) : index;
    uint wrong = 0;
#ifdef DUAL_XIP_BENCH
    if (prev && dual_target != UINT32_MAX) {
        if (start != dual_target || ((s[0] >> 1) & 0xffffff) != index) {
            if (!dual_address_errors) printf("latch A=%06x B=%06x expected=%06x/%06x\n",
                (s[0] >> 1) & 0xffffff, start, index, dual_target);
            dual_address_errors++;
            wrong++;
        }
        if ((s[1] & 1) || ((s[1] >> 1) & 0xffff) != xb_ref(index)) dual_first_errors++;
    }
#endif
    for (uint k = from; k < n; ++k) {
        // A GBA starts a new burst at each 128 KiB block, so a burst B that
        // would cross one is checked only up to it.
        if ((start + k) >> 16 != start >> 16 || start + k >= xb_limit) break;
#ifdef DUAL_XIP_BENCH
        dual_checked++;
#endif
        wrong += stalled || (b[1 + k] & 1) || ((b[1 + k] >> 1) & 0xffff) != xb_ref(start + k);
    }
    if (bad) *bad += wrong;
    return wrong == 0;
}

// GBA access windows at 16.78 MHz, in clk_sys cycles from /CS fall (first) or
// /RD rise (sequential) to the latching /RD rise: (1 + waits) GBA cycles.
static uint xb_window(uint waits) {
    return (uint)((uint64_t)(1 + waits) * clock_get_hz(clk_sys) / 16777216u);
}

// Smallest /RD low count that passes, by bisection (reads stay valid once valid).
static int xb_search(uint index, bool seq, bool busy) {
    // busy: just after a one-read burst at WS0 4/2 timing.
    uint lo = 0, hi = 1200, prev = busy ? xb_window(4) - 6 : 0;
    if (!xb_run(index, seq ? XB_SEQ : 1, seq ? 1200 : hi, hi, seq, NULL, prev)) return -1;
    while (lo < hi) {
        uint mid = (lo + hi) / 2;
        if (xb_run(index, seq ? XB_SEQ : 1, seq ? 1200 : mid, mid, seq, NULL, prev)) hi = mid;
        else lo = mid + 1;
    }
    return lo;
}

static void xb_point(uintptr_t base) {
    pio_sm_set_enabled(pio1, 0, false);
    seed_register(pio1, 0, pio_x, base >> ROM_BITS);
    pio_sm_exec(pio1, 0, pio_encode_jmp(cart_address_wrap_target));  // cart_address has .origin 0
    pio_sm_set_enabled(pio1, 0, true);
}

static void xb_pipeline(const char *tag, uintptr_t base) {
    xb_point(base);
    xb_cached = base == XIP_BASE;
    uint fmin = UINT32_MAX, fmax = 0, fsum = 0, smin = UINT32_MAX, smax = 0, ssum = 0, fail = 0, bmax = 0;
    uint32_t t0 = time_us_32();
    xb_timeouts = xb_stalls = 0;
    for (uint i = 0; i < XB_ADDRS; ++i) {
        uint index = xb_rand() & XB_MASK;
        XB_STEP(6, 0);
        int f = xb_search(index, false, false);
        XB_STEP(6, 1);
        int s = xb_search(index, true, false);
        XB_STEP(6, 2);
        int fb = xb_search(index, false, true);
        if (f < 0 || s < 0 || fb < 0) { ++fail; continue; }
        f += 5; s += 11;
        bmax = MAX(bmax, (uint)fb + 5);
        fmin = MIN(fmin, (uint)f); fmax = MAX(fmax, (uint)f); fsum += f;
        smin = MIN(smin, (uint)s); smax = MAX(smax, (uint)s); ssum += s;
    }
    uint ok = XB_ADDRS - fail;
    // Fixed GBA timings: WS2 8/8, WS0 4/2, WS0 3/1. Sample one cycle early.
    static const uint8_t waits[][2] = {{8, 8}, {4, 2}, {3, 1}};
    // Then WS2 8/8 and WS0 4/2 again, each burst right after a one-read
    // burst at the same timing.
    uint errors[5] = {0};
    for (uint t = 0; t < 5; ++t) {
        uint w = t < 3 ? t : t - 3;
        uint first = xb_window(waits[w][0]) - 6, later = xb_window(waits[w][1]) - 12;
        XB_STEP(7, t);
        for (uint b = 0; b < XB_BURSTS; ++b)
            xb_run(xb_rand() & XB_MASK, XB_SEQ, first, later, 0, &errors[t], t >= 3 ? first : 0);
    }
    printf("dbg,%s,%lu ms,timeouts=%u,stalls=%u\n", tag, (unsigned long)(time_us_32() - t0) / 1000,
           xb_timeouts, xb_stalls);
    uint n = XB_BURSTS * XB_SEQ;
    printf("pipe,%s,%u,%u,%u,%u,%u,%u,%u,%u,%u/%u,%u/%u,%u/%u,%u/%u,%u/%u\n", tag, ok,
           ok ? xb_ns(fmin) : 0, ok ? xb_ns(fsum / ok) : 0, xb_ns(fmax),
           ok ? xb_ns(smin) : 0, ok ? xb_ns(ssum / ok) : 0, xb_ns(smax), xb_ns(bmax),
           errors[0], n, errors[1], n, errors[2], n, errors[3], n, errors[4], n);
    stdio_flush();
    xb_cached = false;
}

// Every configuration, with the flash reference copy in `rom`.
static void xb_all(void) {
    systick_hw->rvr = 0xffffff;
    systick_hw->cvr = 0;
    systick_hw->csr = 5;  // processor clock, no interrupt

    pio_sm_set_enabled(xb_pio, xb_sm, false);
    xb_load_generator();

    puts("pipe,tag,ok_addrs,first_min_ns,first_avg_ns,first_max_ns,seq_min_ns,seq_avg_ns,seq_max_ns,first_busy_max_ns,err_ws2_8_8,err_ws0_4_2,err_ws0_3_1,err_ws2_8_8_busy,err_ws0_4_2_busy");
    xb_pipeline("sram", (uintptr_t)rom);

    static const struct { uint8_t mode, clkdiv, cooldown; bool cached, nobreak; } cfg[] = {
        {XM_03H, 6, 1, false, false},
        {XM_EBH, 4, 1, false, false},
        {XM_EBH, 3, 1, false, false},
        {XM_CONT, 4, 0, false, false},
        {XM_CONT, 4, 1, false, false},
        {XM_CONT, 4, 3, false, false},
        {XM_CONT, 4, 1, true, false},
        {XM_CONT, 4, 1, false, true},
        {XM_CONT, 4, 3, false, true},
        {XM_CONT, 3, 0, false, false},
        {XM_CONT, 3, 1, false, false},
        {XM_CONT, 3, 3, false, false},
        {XM_CONT, 3, 1, true, false},
        {XM_CONT, 3, 1, false, true},
        {XM_CONT, 3, 3, false, true},
    };
    puts("rx,mode,sck_mhz,rxdelay,bad_reads");
    puts("cpu,tag,rand_min_ns,rand_avg_ns,rand_max_ns,seq_avg_ns,seq_max_ns,miss_avg_ns,miss_max_ns,hit_avg_ns");
    uint last_mode = UINT32_MAX, last_div = 0, rxdelay = 0;
    for (uint c = 0; c < count_of(cfg); ++c) {
        xb_config = c + 1;
        uint mhz = clock_get_hz(clk_sys) / 1000000u / cfg[c].clkdiv;
        if (cfg[c].mode != last_mode || cfg[c].clkdiv != last_div) {
            // RXDELAY sweep: keep the middle of the longest error-free run.
            int best = -1;
            uint best_len = 0, run = 0;
            for (uint rx = 0; rx < 8; ++rx) {
                XB_STEP(1, rx);
                xip_mode(cfg[c].mode, cfg[c].clkdiv, rx, 1, false);
                watchdog_update();
                XB_STEP(2, rx);
                uint bad = xb_verify();
                printf("rx,%s,%u,%u,%u\n", xm_name[cfg[c].mode], mhz, rx, bad);
                run = bad ? 0 : run + 1;
                if (run > best_len) {
                    best_len = run;
                    best = (int)(rx - run / 2);
                }
            }
            last_mode = cfg[c].mode;
            last_div = cfg[c].clkdiv;
            rxdelay = best < 0 ? UINT32_MAX : (uint)best;
            if (best < 0) printf("skip,%s,%u: no RXDELAY reads correctly\n", xm_name[cfg[c].mode], mhz);
        }
        if (rxdelay == UINT32_MAX) continue;
        XB_STEP(3, 0);
        xip_mode(cfg[c].mode, cfg[c].clkdiv, rxdelay, cfg[c].cooldown, cfg[c].nobreak);
        XB_STEP(4, 0);
        uint bad = xb_verify();
        char tag[48];
        snprintf(tag, sizeof tag, "%s %uMHz rx%u cd%u %s %s", xm_name[cfg[c].mode], mhz, rxdelay,
                 cfg[c].cooldown, cfg[c].nobreak ? "pb0" : "pb1k", cfg[c].cached ? "cached" : "uncached");
        printf("cfg,%s,verify_bad=%u,timing=%08lx,rfmt=%08lx,rcmd=%08lx\n", tag, bad,
               (unsigned long)qmi_hw->m[0].timing, (unsigned long)qmi_hw->m[0].rfmt,
               (unsigned long)qmi_hw->m[0].rcmd);
        stdio_flush();
        if (bad) continue;
        XB_STEP(5, 0);
        if (!cfg[c].cached) xb_cpu(tag);
        xb_pipeline(tag, cfg[c].cached ? XIP_BASE : XIP_NOCACHE_NOALLOC_BASE);
    }
    pio_remove_program(xb_pio, &xb_program, xb_offset);
}

static void xip_bench(void) {
    vreg_set_voltage(VREG_VOLTAGE_1_20);
    sleep_ms(2);
    hard_assert(set_sys_clock_khz(CART_SYS_KHZ, false));
    multicore_reset_core1();  // its SRAM prefetch would answer before the flash
    // A hang reboots into the flash firmware instead of needing a replug.
    printf("previous run stopped at step %08lx\n", (unsigned long)watchdog_hw->scratch[0]);
    xb_config = 0;
    XB_STEP(0, 1);
    watchdog_enable(5000, true);
    printf("clk_sys=%lu Hz bootsel qmi timing=%08lx rfmt=%08lx rcmd=%08lx\n",
           (unsigned long)clock_get_hz(clk_sys), (unsigned long)qmi_hw->m[0].timing,
           (unsigned long)qmi_hw->m[0].rfmt, (unsigned long)qmi_hw->m[0].rcmd);
    uint8_t tx[4] = {0x9f}, rx[4];
    xb_cmd(tx, rx, 4);
    uint8_t sr[3];
    static const uint8_t sr_cmd[3] = {0x05, 0x35, 0x15};
    for (uint i = 0; i < 3; ++i) {
        uint8_t t2[2] = {sr_cmd[i], 0}, r2[2];
        xb_cmd(t2, r2, 2);
        sr[i] = r2[1];
    }
    printf("flash jedec=%02x%02x%02x sr1=%02x sr2=%02x sr3=%02x qe=%u\n", rx[1], rx[2], rx[3],
           sr[0], sr[1], sr[2], (sr[1] >> 1) & 1);

    // Reference copy of flash 0-256 KiB at the safe setting, read twice.
    xb_safe_xip();
    memcpy(rom, (const void *)XIP_NOCACHE_NOALLOC_BASE, ROM_SIZE);
    uint ref_bad = memcmp(rom, (const void *)XIP_NOCACHE_NOALLOC_BASE, ROM_SIZE) != 0;
    printf("reference=%s\n", ref_bad ? "UNSTABLE" : "ok");
    if (!ref_bad) xb_all();

    xb_config = 0;
    XB_STEP(8, 0);
    xb_safe_xip();
    xb_point((uintptr_t)rom);
    memcpy(rom, test_rom, CODE_SIZE);
    fill_test_data();
    multicore_launch_core1(prefetch_idle);
    watchdog_disable();
    watchdog_hw->scratch[0] = 0;
    puts("END xip");
}
