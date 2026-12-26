#include <stdbool.h>
#include <stdint.h>
#include "island_protocol.h"
#include "island_render.h"

#define REG16(address) (*(volatile uint16_t *)(address))
#define REG32(address) (*(volatile uint32_t *)(address))
#define DISPCNT  REG16(0x04000000)
#define VCOUNT   REG16(0x04000006)
#define BG2PA    REG16(0x04000020)
#define BG2PB    REG16(0x04000022)
#define BG2PC    REG16(0x04000024)
#define BG2PD    REG16(0x04000026)
#define BG2X     REG32(0x04000028)
#define BG2Y     REG32(0x0400002c)
#define DMA3SAD  REG32(0x040000d4)
#define DMA3DAD  REG32(0x040000d8)
#define DMA3CNT  REG32(0x040000dc)
#define TM0      REG16(0x04000100)
#define TM0CNT   REG16(0x04000102)
#define TM1      REG16(0x04000104)
#define TM1CNT   REG16(0x04000106)
#define WAITCNT  REG16(0x04000204)
#define PALETTE  ((volatile uint16_t *)0x05000000)
#define STAGING  ((IslandFrame *)0x02000000)

#define IWRAM __attribute__((section(".iwram"), noinline))

enum {
    SCREEN_WIDTH = 240, SCREEN_HEIGHT = 160,
    VIEW_X = (SCREEN_WIDTH - ISLAND_WIDTH) / 2,
    VIEW_Y = (SCREEN_HEIGHT - ISLAND_HEIGHT) / 2,
    PAGE_BYTES = 0xa000, TIMER_HZ = 16384,
    MODE4 = (1 << 10) | 4,
    INK = 240, ERROR_INK = 241, LABEL_INK = 242,
};

static volatile uint16_t *page_pixels(unsigned page) {
    return (volatile uint16_t *)(0x06000000 + page * PAGE_BYTES);
}

static uint16_t rgb(unsigned r, unsigned g, unsigned b) {
    return (uint16_t)(r | g << 5 | b << 10);
}

static void set_palette(void) {
    static const uint8_t material[][4] = {
        {ISLAND_REEF, 9, 29, 25}, {ISLAND_SAND, 31, 26, 15}, {ISLAND_GRASS, 16, 26, 13},
        {ISLAND_ROCK, 22, 19, 17}, {ISLAND_LEAF, 10, 27, 13}, {ISLAND_BARK, 21, 15, 9},
        {ISLAND_STONE, 31, 30, 25}, {ISLAND_RED, 31, 12, 10}, {ISLAND_LANTERN, 31, 26, 13},
    };
    PALETTE[0] = rgb(2, 5, 9);
    for (unsigned n = 0; n < 16; ++n) {
        PALETTE[ISLAND_SKY + n] = rgb(8 + n, 16 + n * 10 / 15, 24 + n * 6 / 15);
        PALETTE[ISLAND_SEA + n] = rgb(7 - n / 3, 22 - n / 2, 27 - n / 2);
    }
    PALETTE[ISLAND_CLOUD] = rgb(26, 28, 29);
    PALETTE[ISLAND_GLINT] = rgb(9, 20, 23);
    for (unsigned n = 0; n < sizeof material / sizeof material[0]; ++n) {
        for (unsigned shade = 0; shade < 8; ++shade) {
            unsigned brightness = 10 + shade * 3;
            PALETTE[material[n][0] + shade] =
                rgb(material[n][1] * brightness / 31, material[n][2] * brightness / 31,
                    material[n][3] * brightness / 31);
        }
    }
    PALETTE[INK] = rgb(27, 31, 26);
    PALETTE[ERROR_INK] = rgb(31, 13, 10);
    PALETTE[LABEL_INK] = rgb(13, 23, 27);
}

#define GLYPH(a, b, c, d, e) ((a) | (b) << 3 | (c) << 6 | (d) << 9 | (e) << 12)

static uint16_t glyph(char ch) {
    static const uint16_t digits[] = {
        GLYPH(7, 5, 5, 5, 7), GLYPH(2, 6, 2, 2, 7), GLYPH(7, 1, 7, 4, 7),
        GLYPH(7, 1, 7, 1, 7), GLYPH(5, 5, 7, 1, 1), GLYPH(7, 4, 7, 1, 7),
        GLYPH(7, 4, 7, 5, 7), GLYPH(7, 1, 2, 2, 2), GLYPH(7, 5, 7, 5, 7),
        GLYPH(7, 5, 7, 1, 7),
    };
    if (ch >= '0' && ch <= '9') return digits[ch - '0'];
    switch (ch) {
    case 'A': return GLYPH(2, 5, 7, 5, 5);
    case 'B': return GLYPH(6, 5, 6, 5, 6);
    case 'D': return GLYPH(6, 5, 5, 5, 6);
    case 'E': return GLYPH(7, 4, 6, 4, 7);
    case 'F': return GLYPH(7, 4, 6, 4, 4);
    case 'I': return GLYPH(7, 2, 2, 2, 7);
    case 'L': return GLYPH(4, 4, 4, 4, 7);
    case 'M': return GLYPH(5, 7, 7, 5, 5);
    case 'N': return GLYPH(5, 7, 7, 7, 5);
    case 'O': return GLYPH(7, 5, 5, 5, 7);
    case 'P': return GLYPH(7, 5, 7, 4, 4);
    case 'R': return GLYPH(6, 5, 6, 5, 5);
    case 'S': return GLYPH(7, 4, 7, 1, 7);
    case 'T': return GLYPH(7, 2, 2, 2, 2);
    case 'W': return GLYPH(5, 5, 7, 7, 5);
    case '.': return GLYPH(0, 0, 0, 0, 2);
    default: return 0;
    }
}

static void letter(volatile uint16_t *page, unsigned x, unsigned y, char ch, unsigned ink) {
    uint16_t bits = glyph(ch);
    for (unsigned row = 0; row < 5; ++row, bits >>= 3) {
        unsigned left = ((bits & 4) ? ink : 0) | ((bits & 2) ? ink << 8 : 0);
        unsigned right = (bits & 1) ? ink : 0;
        volatile uint16_t *line = page + (y + 2 * row) * (SCREEN_WIDTH / 2) + x / 2;
        line[0] = line[SCREEN_WIDTH / 2] = (uint16_t)left;
        line[1] = line[SCREEN_WIDTH / 2 + 1] = (uint16_t)right;
    }
}

static void text(volatile uint16_t *page, unsigned x, unsigned y, const char *label, unsigned ink) {
    for (; *label; ++label, x += 6) letter(page, x, y, *label, ink);
}

static void number(volatile uint16_t *page, unsigned x, unsigned y, unsigned value,
                   unsigned digits, unsigned ink) {
    do {
        --digits;
        letter(page, x + 6 * digits, y, (char)('0' + value % 10), ink);
        value /= 10;
    } while (digits);
}

static void show_stats(unsigned page, unsigned render_us, unsigned fps, unsigned errors) {
    volatile uint16_t *pixels = page_pixels(page);
    const unsigned y = 145;
    unsigned tenths = (render_us + 50) / 100;
    number(pixels, 44, y, tenths / 10, 2, INK);
    number(pixels, 62, y, tenths % 10, 1, INK);
    number(pixels, 128, y, fps, 2, INK);
    number(pixels, 188, y, errors, 6, errors ? ERROR_INK : INK);
}

static uint32_t ticks(void) {
    uint16_t hi, lo;
    do {
        hi = TM1;
        lo = TM0;
    } while (hi != TM1);
    return (uint32_t)hi << 16 | lo;
}

static inline void copy32(const void *source, volatile void *destination, unsigned words) {
    DMA3SAD = (uintptr_t)source;
    DMA3DAD = (uintptr_t)destination;
    DMA3CNT = 0x84000000u | words;
    __asm__ volatile("nop\n\tnop" ::: "memory");
}

typedef enum { NO_FRAME, FRAME_VALID, FRAME_CORRUPT } Receive;

static IWRAM Receive receive(uint16_t last, bool have_last, unsigned back) {
    const volatile IslandControl *control = (const volatile IslandControl *)(0x08000000 + ISLAND_CONTROL_OFFSET);
    if (control->magic != ISLAND_MAGIC) return NO_FRAME;
    uint16_t sequence = control->sequence;
    if (have_last && sequence == last) return NO_FRAME;

    const void *source = (const void *)(0x08000000 + ISLAND_FRAME_OFFSET +
                                        (sequence & 1) * ISLAND_FRAME_STRIDE);
    copy32(source, STAGING, sizeof *STAGING / 4);
    if (control->sequence != sequence) return NO_FRAME;  // the producer advanced during the DMA
    if (STAGING->sequence != sequence || STAGING->checksum != island_checksum(STAGING))
        return FRAME_CORRUPT;

    volatile uint16_t *destination = page_pixels(back) + (VIEW_Y * SCREEN_WIDTH + VIEW_X) / 2;
    for (unsigned y = 0; y < ISLAND_HEIGHT; ++y) {
        copy32(STAGING->pixels + y * ISLAND_WIDTH / 4, destination, ISLAND_WIDTH / 4);
        destination += SCREEN_WIDTH / 2;
    }
    return FRAME_VALID;
}

int main(void) {
    WAITCNT = 0x4317;  // WS0 3/1 + prefetch, as verified with the SRAM ROM path
    DISPCNT = 0x0080;
    BG2PA = BG2PD = 0x100;
    BG2PB = BG2PC = 0;
    BG2X = BG2Y = 0;
    set_palette();
    for (unsigned page = 0; page < 2; ++page) {
        volatile uint16_t *pixels = page_pixels(page);
        for (unsigned i = 0; i < SCREEN_WIDTH * SCREEN_HEIGHT / 2; ++i) pixels[i] = 0;
        text(pixels, 40, 6, "ISLAND ORBIT", INK);
        text(pixels, 158, 6, "RP2350B", LABEL_INK);
        text(pixels, 14, 145, "DRAW", LABEL_INK);
        text(pixels, 56, 145, ".", INK);
        text(pixels, 68, 145, "MS", LABEL_INK);
        text(pixels, 104, 145, "FPS", LABEL_INK);
        text(pixels, 164, 145, "ERR", LABEL_INK);
    }
    TM0CNT = TM1CNT = 0;
    TM0 = TM1 = 0;
    TM1CNT = 0x84;  // cascade, incremented by timer 0 overflow
    TM0CNT = 0x83;  // 16,777,216 Hz / 1024
    DISPCNT = MODE4;

    unsigned page = 0, render_us = 0, flips = 0, fps = 0, errors = 0;
    uint16_t last = 0;
    bool have_last = false, ready = false;
    uint32_t since = ticks();

    for (;;) {
        while (VCOUNT >= SCREEN_HEIGHT) {}
        while (VCOUNT < SCREEN_HEIGHT) {}
        if (ready) {
            page ^= 1;
            DISPCNT = MODE4 | (page << 4);
            render_us = STAGING->render_us;
            ++flips;
        }

        uint32_t now = ticks(), elapsed = now - since;
        if (elapsed >= TIMER_HZ) {
            fps = (flips * TIMER_HZ + elapsed / 2) / elapsed;
            flips = 0;
            since = now;
        }
        show_stats(page, render_us, fps, errors);

        Receive result = receive(last, have_last, page ^ 1);
        ready = result == FRAME_VALID;
        if (ready) {
            have_last = true;
            last = STAGING->sequence;
        }
        if (result == FRAME_CORRUPT && errors < 999999) ++errors;
    }
}
