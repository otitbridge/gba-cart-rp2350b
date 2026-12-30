/* M21 USB-only benchmark. One blank page per run. Never erase on device. */
#include "pico/bootrom.h"
#include "pico/multicore.h"
#include "hardware/clocks.h"
#include "hardware/timer.h"
#include "hardware/watchdog.h"
#include "hardware/flash.h"
#include "hardware/sync.h"
#include <string.h>

static uint32_t report[64] = {0x21315742, SNES_RUN_PAGE, SNES_BOARD_STRIDE, 7200,
                              2166136261u, 2166136261u};
static uint32_t begin;

#ifdef SNES_M24_USB
#include "m24_clock.h"

void m24_start(void)
{
    if (watchdog_enable_caused_reboot()) reset_usb_boot(0, 1);
    watchdog_enable(4000, false);
    m24_raise_clock();
}
#endif

void wide_begin(void)
{
#ifdef SNES_M24_USB
    // Enabling changes scratch[4]. Only test the reset reason before enabling.
    watchdog_update();
#else
    if (watchdog_enable_caused_reboot()) reset_usb_boot(0, 1);
    watchdog_enable(4000, false);
#endif
    report[6] = clock_get_hz(clk_sys);
    begin = time_us_32();
}

void wide_sample(uint32_t pc, uint32_t apc, uint32_t in, uint32_t out, uint32_t hash, bool drawn)
{
    uint32_t h = report[4];
    h = (h ^ pc) * 16777619u;
    h = (h ^ apc) * 16777619u;
    h = (h ^ in) * 16777619u;
    report[4] = (h ^ out) * 16777619u;
    if (drawn) report[5] = (report[5] ^ hash) * 16777619u;
    watchdog_update();
}

_Noreturn void wide_finish(const volatile void *stats, unsigned size, unsigned images)
{
    report[7] = time_us_32() - begin;
    multicore_reset_core1();
#ifdef SNES_M24_USB
    // Flash programming restores boot ROM XIP timings. Return to stock first.
    hard_assert(set_sys_clock_khz(150000, false));
    report[9] = clock_get_hz(clk_sys);
#endif
    report[8] = images;
    if (size > 54*4) reset_usb_boot(0, 1);
    if (size) memcpy(report+9, (const void *)stats, size);
    report[63] = 0x454e4421;
    unsigned offset = 0xb6000 + 256 * SNES_RUN_PAGE;
    const volatile uint32_t *slot = (const volatile uint32_t *)(XIP_BASE + offset);
    for (unsigned i = 0; i < 64; ++i)
        if (slot[i] != UINT32_MAX) reset_usb_boot(0, 1);
    uint32_t irq = save_and_disable_interrupts();
    flash_range_program(offset, (const uint8_t *)report, sizeof report);
    restore_interrupts(irq);
    reset_usb_boot(0, 1);
}
