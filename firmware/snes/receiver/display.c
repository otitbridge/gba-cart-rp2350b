/* GBA receiver. After startup there must be no instruction or literal
 * fetches from the cartridge while a frame is being received. */
#include "../link/window.h"
#define IO16(a) (*(volatile uint16_t *)(0x04000000u + (a)))
#define IO32(a) (*(volatile uint32_t *)(0x04000000u + (a)))
enum { ROM = 0x08000000, VIDEO = 0x06000000, PAGE = 0xa000, MODE = 0x405 };
static const volatile Header *const status = (const volatile Header *)(ROM + CONTROL);

#ifdef SNES_METRICS
#include "metrics.h"
#endif

#ifdef SNES_DISPLAY_DIAG
#define STAGE(color) (*(volatile uint16_t *)0x05000000 = (color))
#else
#define STAGE(color) ((void)0)
#endif

static inline void vblank(void)
{
    while (IO16(6) >= 160) {}
    while (IO16(6) < 160) {}
#ifdef SNES_PAD
    /* One full, active-high snapshot per observed VBlank, even without READY. */
    (void)*(volatile uint16_t *)(ROM + pad_offset(~IO16(0x130)));
#endif
}

static inline void acknowledge(uint16_t seq)
{
    (void)*(volatile uint16_t *)(ROM + ack_offset(seq));
}

static inline bool receive(unsigned page, uint16_t seq)
{
    STAGE(0x03ff); /* yellow: DMA */
    uint32_t expected = status->low;
    expected |= (uint32_t)status->high << 16;
    for (unsigned y = 0; y < HEIGHT; ++y) {
        IO32(0xd4) = ROM + IMAGE + 2 * WIDTH * y;
        IO32(0xd8) = VIDEO + page + 320 * y;
        IO32(0xdc) = 0x80000000u | WIDTH; /* DMA3, immediate, 16 bit */
        __asm volatile ("nop\n nop" ::: "memory");
        while (IO16(0xde) & 0x8000) {}
    }
    uint32_t actual = image_sum((volatile uint16_t *)(VIDEO + page), 160, seq);
#ifdef SNES_DISPLAY_DIAG
    if (actual != expected) {
        STAGE(0x001f); /* red: checksum */
        return false;
    }
    if (status->seq != seq || status->ready != READY) {
        STAGE(0x7c1f); /* magenta: unstable header */
        return false;
    }
    STAGE(0x03e0); /* green: validated */
    return true;
#else
    return actual == expected && status->seq == seq && status->ready == READY;
#endif
}

int main(void)
{
    IO16(0x208) = 0;
#ifdef SNES_DISPLAY_DIAG
    STAGE(0x7fe0); /* cyan: IWRAM main, awaiting READY */
#else
    IO16(0) = 0x80; /* forced blank until the first validated frame */
#endif
    IO16(0x204) = 0; /* conservative Game Pak waits, prefetch off */
    IO16(0x0c) = 0;
    IO16(0x20) = IO16(0x26) = WIDTH * 256 / 240;
    IO16(0x22) = IO16(0x24) = 0;
    IO32(0x28) = IO32(0x2c) = 0;
#ifdef SNES_METRICS
    IO32(0x10c) = 0x00840000; /* TM3 counts TM2 overflows */
    IO32(0x108) = 0x00830000; /* TM2 at 16777216 / 1024 Hz */
#endif
    unsigned page = PAGE;
    uint16_t last = 0;
    bool shown = false;
    for (;;) {
        vblank();
        if (status->ready != READY) continue;
        uint16_t seq = status->seq;
        if (shown && seq == last) {
            if (status->seq == seq && status->ready == READY) {
                acknowledge(seq);
#ifdef SNES_METRICS
                ++metrics.reacks;
#endif
            }
            continue;
        }
#ifdef SNES_METRICS
        uint32_t step = status->step_lo;
        step |= (uint32_t)status->step_hi << 16;
        if (metrics.retry) ++metrics.retries;
        if (!receive(page, seq) || status->step_lo != (uint16_t)step ||
            status->step_hi != (step >> 16)) {
            ++metrics.errors;
            metrics.retry = true;
            continue;
        }
        metrics.retry = false;
#else
        if (!receive(page, seq)) continue;
#endif
        acknowledge(seq);
#ifdef SNES_METRICS
        overlay((volatile uint16_t *)(VIDEO + page));
#endif
        vblank();
        IO16(0) = MODE | (page ? 16 : 0);
#ifdef SNES_METRICS
        measure(step);
#endif
        page ^= PAGE;
        last = seq;
        shown = true;
    }
}
