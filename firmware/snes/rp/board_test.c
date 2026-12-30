/* M11/M12 and M16. Use the two reserved rings for image hashes, and the public
 * header for the report. BOOTSEL returns control to the host without USB
 * polling or flash writes during the measurement. */
#include "pico/bootrom.h"
#include "hardware/clocks.h"
#include "hardware/timer.h"
#include "hardware/watchdog.h"
#include "hardware/flash.h"
#include "hardware/sync.h"
#include <string.h>

typedef struct {
    uint32_t tag, hz, init_us, elapsed, peak_stack, max_us, draw_us, skip_us;
    uint32_t state_hash, samples[6], end_tag;
} Report;

#ifdef SNES_CART_TEST
#include "cart_test.h"
static volatile Report *const report = (volatile Report *)0x2007b000;
#define hashes ((volatile uint32_t *)__cart_scratch)
#else
static volatile Report *const report = (volatile Report *)0x2007c000;
static volatile uint32_t *const hashes = (volatile uint32_t *)0x2007a000;
#endif
extern uint8_t __StackBottom[], __StackTop[];

#ifdef SNES_PROFILE
#include "profile.h"
uint32_t profile_clock(void) { return time_us_32(); }

void __real_APUExecute(void);
void __wrap_APUExecute(void)
{
    uint32_t start = time_us_32();
    __real_APUExecute();
    PROFILE->apu += time_us_32() - start;
}

void profile_redraw(void);
void S9xUpdateScreen(void)
{
    uint32_t start = time_us_32();
    profile_redraw();
    PROFILE->render += time_us_32() - start;
}
#endif

void board_begin(void)
{
    if (watchdog_enable_caused_reboot()) reset_usb_boot(0, 1);
    watchdog_enable(4000, false);
    *report = (Report){.tag = 0x4d313101, .hz = clock_get_hz(clk_sys),
                       .state_hash = 2166136261u};
    uintptr_t sp;
    __asm volatile ("mrs %0, msp" : "=r"(sp));
    for (volatile uint8_t *p = __StackBottom; (uintptr_t)p < sp; ++p)
        *p = 0xa5;
#ifdef SNES_CART_TEST
    cart_prepare();
#endif
    report->init_us = time_us_32();
}

uint32_t board_ready(void)
{
    uint32_t now = time_us_32();
    report->init_us = now - report->init_us;
#ifdef SNES_PROFILE
    *PROFILE = (Profile){.mode = SNES_PROFILE};
#endif
    return now;
}

uint32_t board_step(uint32_t last, uint32_t i, uint32_t images, uint32_t pixel_hash,
                    uint32_t pc, uint32_t apu_pc, uint32_t in, uint32_t out)
{
    uint32_t now = time_us_32(), dt = now - last;
    report->elapsed += dt;
    if (dt > report->max_us) report->max_us = dt;
#ifdef SNES_PROFILE
    uint32_t v = dt;
    for (unsigned j = 0; j < 8; ++j) {
        if (v > PROFILE->top[j]) {
            uint32_t next = PROFILE->top[j];
            PROFILE->top[j] = v;
            v = next;
        }
    }
    if (SNES_PROFILE == 4 ? i % 4 == 0 : SNES_PROFILE == 1 && !i) {
#else
    if (i % 4 == 0) {
#endif
        if (images == i/4 + 1 && images <= 1800) hashes[images-1] = pixel_hash;
        report->draw_us += dt;
    } else report->skip_us += dt;
    if ((i+1) % 1200 == 0 && i < 7200) report->samples[i/1200] = report->elapsed;
    uint32_t h = report->state_hash;
    h = (h ^ pc) * 16777619u;
    h = (h ^ apu_pc) * 16777619u;
    h = (h ^ in) * 16777619u;
    report->state_hash = (h ^ out) * 16777619u;
    watchdog_update();
    return now;
}

/* Preserve the report across the ROM's BOOTSEL reset. No erase on
 * device. The host must supply an empty, verified 24 KiB result slot. */
enum { SLOT = 0xb0000, LENGTH = 0x6000 };
extern uint8_t __flash_binary_end;

_Noreturn void board_finish(const volatile void *state, unsigned bytes)
{
    volatile uint8_t *p = __StackBottom;
    while ((uintptr_t)p < (uintptr_t)__StackTop && *p == 0xa5) ++p;
    report->peak_stack = (uintptr_t)__StackTop - (uintptr_t)p;
    report->end_tag = 0x454e4421;
    if ((uintptr_t)&__flash_binary_end > XIP_BASE + SLOT || bytes > 256)
        reset_usb_boot(0, 1);
    const volatile uint32_t *slot = (const volatile uint32_t *)(XIP_BASE + SLOT);
    for (unsigned i = 0; i < LENGTH / 4; ++i)
        if (slot[i] != UINT32_MAX) reset_usb_boot(0, 1);
#ifdef SNES_CART_TEST
    cart_shutdown();
    memcpy((void *)0x2007c000, (const void *)report, 256);
    memcpy((void *)0x2007a000, (const void *)hashes, 7200);
#endif
    volatile uint8_t *copy = (volatile uint8_t *)0x2007c100;
    for (unsigned i = 0; i < bytes; ++i)
        copy[i] = ((const volatile uint8_t *)state)[i];
    watchdog_update();
    uint32_t irq = save_and_disable_interrupts();
    flash_range_program(SLOT, (const uint8_t *)0x2007a000, LENGTH);
    restore_interrupts(irq);
    reset_usb_boot(0, 1);
}
