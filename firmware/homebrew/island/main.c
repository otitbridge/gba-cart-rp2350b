#include <stdbool.h>
#include <stdint.h>
#include "island_protocol.h"
#include "island_render.h"
#ifdef NEON_VELOCITY
#include "neon.h"
#include "neon_palette.h"
static unsigned race_keys;
static bool telemetry;
#endif

#define REG16(address) (*(volatile uint16_t *)(address))
#define REG32(address) (*(volatile uint32_t *)(address))
#define DISPCNT  REG16(0x04000000)
#define DISPSTAT REG16(0x04000004)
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
#define KEYINPUT REG16(0x04000130)
#define IF       REG16(0x04000202)
#define WAITCNT  REG16(0x04000204)
#define IME      REG16(0x04000208)
#define PALETTE  ((volatile uint16_t *)0x05000000)
#ifdef ISLAND_DIRECT
static IslandFrameHeader direct_header;
static IslandProfileStats direct_stats;
#define STAGING (&direct_header)
#define PROFILE_STATS (&direct_stats)
enum { WIDE_PROFILE = true, FRAME_WORDS = ISLAND_WIDE_WORDS };
#else
#ifdef ISLAND_WIDE
#define PACKET   ((IslandWideFrame *)0x02000000)
#define STAGING  (&PACKET->header)
#define PIXELS   (PACKET->pixels)
enum { WIDE_PROFILE = true, FRAME_WORDS = ISLAND_WIDE_WORDS };
#else
#ifdef ISLAND_PROFILE
#define PACKET   ((IslandProfileFrame *)0x02000000)
#else
#define PACKET   ((IslandLoadFrame *)0x02000000)
#endif
#define STAGING  (&PACKET->frame.header)
#define PIXELS   (PACKET->frame.pixels)
enum { WIDE_PROFILE = false, FRAME_WORDS = ISLAND_WORDS };
#endif
#define PROFILE_STATS (&PACKET->stats)

#if defined(ISLAND_LOAD_TEST) || defined(ISLAND_PROFILE)
#define PACKET_WORDS (sizeof *PACKET / 4)
#else
#define PACKET_WORDS (sizeof(IslandFrame) / 4)
#endif
#endif

#define IWRAM __attribute__((section(".iwram"), noinline))

enum {
    SCREEN_WIDTH = 240, SCREEN_HEIGHT = 160,
#ifndef ISLAND_WIDE
    VIEW_X = (SCREEN_WIDTH - ISLAND_WIDTH) / 2,
#endif
#ifdef ISLAND_PROFILE
    VIEW_Y = 16, TIMER_HZ = 262144, TIMER_START = 0x81,
#else
    VIEW_Y = (SCREEN_HEIGHT - ISLAND_HEIGHT) / 2,
    TIMER_HZ = 16384, TIMER_START = 0x83,
#endif
    PAGE_BYTES = 0xa000,
#ifdef ISLAND_WIDE
    MODE4 = (1 << 12) | (1 << 10) | (1 << 6) | 4,  // OBJ, BG2, 1D OBJ tiles
#else
    MODE4 = (1 << 10) | 4,
#endif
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
        {ISLAND_SAIL, 31, 31, 29},
    };
    PALETTE[0] = rgb(2, 5, 9);
    for (unsigned n = 0; n < 16; ++n) {
        PALETTE[ISLAND_SKY + n] = rgb(8 + n, 16 + n * 10 / 15, 24 + n * 6 / 15);
        PALETTE[ISLAND_SEA + n] = rgb(7 - n / 3, 22 - n / 2, 27 - n / 2);
    }
    PALETTE[ISLAND_CLOUD] = rgb(26, 28, 29);
    PALETTE[ISLAND_GLINT] = rgb(9, 20, 23);
    PALETTE[ISLAND_SHADOW] = rgb(3, 12, 18);
    PALETTE[ISLAND_WAKE] = rgb(17, 26, 29);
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
    case 'C': return GLYPH(7, 4, 4, 4, 7);
    case 'D': return GLYPH(6, 5, 5, 5, 6);
    case 'E': return GLYPH(7, 4, 6, 4, 7);
    case 'F': return GLYPH(7, 4, 6, 4, 4);
    case 'H': return GLYPH(5, 5, 7, 5, 5);
    case 'I': return GLYPH(7, 2, 2, 2, 7);
    case 'K': return GLYPH(5, 6, 4, 6, 5);
    case 'L': return GLYPH(4, 4, 4, 4, 7);
    case 'M': return GLYPH(5, 7, 7, 5, 5);
    case 'N': return GLYPH(5, 7, 7, 7, 5);
    case 'O': return GLYPH(7, 5, 5, 5, 7);
    case 'P': return GLYPH(7, 5, 7, 4, 4);
    case 'R': return GLYPH(6, 5, 6, 5, 5);
    case 'S': return GLYPH(7, 4, 7, 1, 7);
    case 'T': return GLYPH(7, 2, 2, 2, 2);
    case 'U': return GLYPH(5, 5, 5, 5, 7);
    case 'V': return GLYPH(5, 5, 5, 5, 2);
    case 'W': return GLYPH(5, 5, 7, 7, 5);
    case 'X': return GLYPH(5, 5, 2, 5, 5);
    case '/': return GLYPH(1, 1, 2, 4, 4);
    case '.': return GLYPH(0, 0, 0, 0, 2);
    default: return 0;
    }
}

#ifdef ISLAND_WIDE
enum { OBJ_TILE_BASE = 512, OBJ_Y_TOP = 3, OBJ_Y_TIMES = 137 };
#define OAM ((volatile uint16_t *)0x07000000)
#define OBJ_TILES ((volatile uint32_t *)0x06014000)
#define OBJ_PALETTE ((volatile uint16_t *)0x05000200)

static void init_hud(void) {
    for (unsigned i = 0; i < 128; ++i) OAM[4 * i] = 1 << 9;  // hide all sprites
    for (unsigned bank = 0; bank < 3; ++bank) {
        OBJ_PALETTE[16 * bank + 1] = PALETTE[0];
        OBJ_PALETTE[16 * bank + 2] = PALETTE[INK + bank];
    }
    for (unsigned ch = ' '; ch <= 'Z'; ++ch) {
        unsigned bits = glyph((char)ch);
        for (unsigned y = 0; y < 16; ++y) {
            uint32_t row = 0;
            if (y < 12 && ch != ' ') {
                row = 0x11111;  // dark background, three transparent edge pixels
                unsigned mask = y == 0 || y == 11 ? 0 : bits >> (3 * ((y - 1) / 2));
                for (unsigned x = 1; x <= 3; ++x)
                    if (mask & (8 >> x)) row ^= 3u << (4 * x);
            }
            OBJ_TILES[(ch - ' ') * 16 + y] = row;
        }
    }
}
#endif

#ifdef ISLAND_SWEEP
static bool results_screen;
#endif

#if !defined(ISLAND_WIDE) || defined(ISLAND_SWEEP)
static void bitmap_letter(volatile uint16_t *page, unsigned x, unsigned y, char ch,
                          unsigned ink, unsigned height) {
    uint16_t bits = glyph(ch);
    for (unsigned row = 0; row < 5; ++row, bits >>= 3) {
        unsigned left = ((bits & 4) ? ink : 0) | ((bits & 2) ? ink << 8 : 0);
        unsigned right = (bits & 1) ? ink : 0;
        volatile uint16_t *line = page + (y + height * row) * (SCREEN_WIDTH / 2) + x / 2;
        line[0] = (uint16_t)left;
        line[1] = (uint16_t)right;
        if (height == 2) {
            line[SCREEN_WIDTH / 2] = (uint16_t)left;
            line[SCREEN_WIDTH / 2 + 1] = (uint16_t)right;
        }
    }
}
#endif

static void letter(volatile uint16_t *page, unsigned x, unsigned y, char ch, unsigned ink) {
#ifdef ISLAND_WIDE
    (void)page;
#ifdef ISLAND_SWEEP
    if (results_screen) {
        bitmap_letter(page, x, y, ch, ink, 1);
        return;
    }
#endif
    unsigned row = y == OBJ_Y_TOP ? 0 : y == OBJ_Y_TIMES ? 1 : 2;
    volatile uint16_t *object = OAM + 4 * (row * 40 + x / 6);
    if (ch == ' ') {
        object[0] = 1 << 9;
        return;
    }
    object[1] = (uint16_t)x;
    object[2] = (uint16_t)((ink - INK) << 12 | (OBJ_TILE_BASE + 2 * (ch - ' ')));
    object[0] = (uint16_t)((2 << 14) | y);  // 8x16, 4bpp
#else
    bitmap_letter(page, x, y, ch, ink, 2);
#endif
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

#ifndef ISLAND_PROFILE
static void show_stats(unsigned page, unsigned render_us, unsigned fps, unsigned errors) {
    volatile uint16_t *pixels = page_pixels(page);
    const unsigned y = 145;
    unsigned tenths = (render_us + 50) / 100;
    number(pixels, 44, y, tenths / 10, 2, INK);
    number(pixels, 62, y, tenths % 10, 1, INK);
    number(pixels, 128, y, fps, 2, INK);
    number(pixels, 188, y, errors, 6, errors ? ERROR_INK : INK);
}
#endif

#ifdef ISLAND_PROFILE
typedef struct {
    unsigned transfer_ticks, checksum_ticks, vram_ticks;
} ProfileTimes;

static unsigned ticks_us(unsigned elapsed) {
    return (elapsed * 15625u + 2048u) >> 12;  // timer clock is 262,144 Hz
}

static void time_ms(volatile uint16_t *pixels, unsigned x, unsigned us) {
    const unsigned y = 137;
    unsigned tenths = (us + 50) / 100;
    number(pixels, x, y, tenths / 10, 2, INK);
    letter(pixels, x + 12, y, '.', INK);
    number(pixels, x + 18, y, tenths % 10, 1, INK);
}

static void profile_labels(volatile uint16_t *pixels) {
    text(pixels, 12, 3, "SET", LABEL_INK);
    text(pixels, 70, 3, "RP", LABEL_INK);
    text(pixels, 124, 3, "FPS", LABEL_INK);
#ifdef ISLAND_BOAT_HUD
#ifdef ISLAND_HEADROOM
    text(pixels, 180, 3, "LOAD", LABEL_INK);
#ifdef ISLAND_COMBINED
#ifdef ISLAND_SWEEP
#if defined(ISLAND_FIXED_DMA) || defined(ISLAND_DMA_SWEEP) || defined(ISLAND_DRAW_SWEEP)
    text(pixels, 214, 3, "WAIT", LABEL_INK);
#else
    text(pixels, 214, 3, "AUTO", LABEL_INK);
#endif
#else
    text(pixels, 220, 3, "MIX", LABEL_INK);
#endif
#elif defined(ISLAND_SRAM)
    text(pixels, 220, 3, "RAM", LABEL_INK);
#elif defined(ISLAND_DMA)
    text(pixels, 220, 3, "DMA", LABEL_INK);
#endif
#else
    number(pixels, 180, 3, ISLAND_DENSE_TRIANGLES + ISLAND_BOAT_TRIANGLES, 4, INK);
#ifdef ISLAND_METRICS
    text(pixels, 208, 3, "PERF", LABEL_INK);
#else
    text(pixels, 208, 3, "BOAT", LABEL_INK);
#endif
#endif
#elif defined(ISLAND_DENSE_HUD)
    number(pixels, 180, 3, ISLAND_DENSE_TRIANGLES, 4, INK);
#ifdef ISLAND_TEXTURE
    text(pixels, 210, 3, "TEX", LABEL_INK);
#else
    text(pixels, 210, 3, "TRI", LABEL_INK);
#endif
#elif defined(ISLAND_DIRECT)
    text(pixels, 180, 3, "DIRECT", LABEL_INK);
#else
    text(pixels, 180, 3, "A MODE", LABEL_INK);
#endif
    text(pixels, 8, 137, "DRAW", LABEL_INK);
    text(pixels, 66, 137, "XFER", LABEL_INK);
    text(pixels, 124, 137, "CHK", LABEL_INK);
#ifdef ISLAND_DRAW_ENDURANCE
    text(pixels, 178, 137, "SEC", LABEL_INK);
#else
    text(pixels, 178, 137, "VRAM", LABEL_INK);
#endif
    text(pixels, 8, 149, "MS", LABEL_INK);
    text(pixels, 44, 149, "ERR", LABEL_INK);
    text(pixels, 128, 149, "MISS", LABEL_INK);
}

static void show_rates(volatile uint16_t *pixels, unsigned target, unsigned active, unsigned fps) {
    number(pixels, 36, 3, target, 2, INK);
    number(pixels, 88, 3, active, 2, active == target ? INK : LABEL_INK);
    number(pixels, 148, 3, fps, 2, INK);
}

static void show_profile(unsigned page, unsigned target, unsigned active, unsigned fps,
                         unsigned render_us, ProfileTimes times, uint32_t errors, uint32_t missed) {
    volatile uint16_t *pixels = page_pixels(page);
    show_rates(pixels, target, active, fps);
    time_ms(pixels, 38, render_us);
    time_ms(pixels, 96, ticks_us(times.transfer_ticks));
    time_ms(pixels, 148, ticks_us(times.checksum_ticks));
#ifndef ISLAND_DRAW_ENDURANCE
    time_ms(pixels, 208, ticks_us(times.vram_ticks));
#endif
    number(pixels, 68, 149, errors, 6, errors ? ERROR_INK : INK);
    number(pixels, 158, 149, missed > 999999 ? 999999 : missed, 6, INK);
}
#endif

#ifdef ISLAND_LOAD_TEST
static void show_load(unsigned page, IslandLoadStats load) {
    volatile uint16_t *pixels = page_pixels(page);
    unsigned tenths = (load.peak_us + 50) / 100;
    number(pixels, 44, 6, load.passes, 2, INK);
    number(pixels, 112, 6, tenths / 10, 2, INK);
    number(pixels, 130, 6, tenths % 10, 1, INK);
    number(pixels, 198, 6, load.late, 4, load.late ? ERROR_INK : INK);
}
#endif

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

#ifdef ISLAND_METRICS
typedef struct {
    uint32_t frames, ticks;
} DmaTraffic;

static
#if defined(ISLAND_FIXED_DMA) || defined(ISLAND_DMA_SWEEP) || defined(ISLAND_DRAW_SWEEP)
IWRAM
#endif
void read_bus_stats(IslandBusStats *report) {
    const volatile IslandBusStats *source = (const volatile IslandBusStats *)(0x08000000 + ISLAND_BUS_STATS_OFFSET);
    uint32_t sequence = source->sequence;
    if (!sequence || (sequence & 1) || sequence == report->sequence) return;
    IslandBusStats received;
    copy32((const void *)source, &received, sizeof received / 4);
    if (received.sequence != sequence || source->sequence != sequence ||
        received.checksum != island_bus_checksum(&received)) return;
#ifdef ISLAND_HEADROOM
    if (received.work_level >= ISLAND_HEADROOM_LEVELS ||
        received.work_checksum != island_work_checksum(&received)) return;
#endif
#ifdef ISLAND_COMBINED
    if (received.cpu_work_checksum != island_cpu_work_checksum(&received)) return;
#endif
    // The standalone ROM has no libc memcpy.
    volatile unsigned char *destination = (volatile unsigned char *)report;
    const unsigned char *bytes = (const unsigned char *)&received;
    for (unsigned i = 0; i < sizeof received; ++i) destination[i] = bytes[i];
}

static void reset_hud(void) {
    for (unsigned i = 0; i < 120; ++i) OAM[4 * i] = 1 << 9;
}

static void bus_labels(volatile uint16_t *pixels) {
    text(pixels, 12, 3, "SET", LABEL_INK);
    text(pixels, 70, 3, "RP", LABEL_INK);
    text(pixels, 124, 3, "FPS", LABEL_INK);
#ifdef ISLAND_HEADROOM
    text(pixels, 172, 3, "L", LABEL_INK);
    text(pixels, 186, 3, "KS", LABEL_INK);
#else
    text(pixels, 172, 3, "PRE", LABEL_INK);
#endif
    text(pixels, 8, 137, "C0", LABEL_INK);
#ifdef ISLAND_DMA
    text(pixels, 68, 137, "CH", LABEL_INK);
#elif defined(ISLAND_HEADROOM)
    text(pixels, 68, 137, "WRK", LABEL_INK);
#else
    text(pixels, 68, 137, "C1", LABEL_INK);
#endif
    text(pixels, 128, 137, "DMA", LABEL_INK);
    text(pixels, 188, 137, "MB", LABEL_INK);
    text(pixels, 8, 149, "S03", LABEL_INK);
    text(pixels, 68, 149, "S47", LABEL_INK);
#ifdef ISLAND_COMBINED
    text(pixels, 132, 149, "RAM", LABEL_INK);
#else
    text(pixels, 128, 149, "S89", LABEL_INK);
    text(pixels, 188, 149, "FP", LABEL_INK);
#endif
}

static void percentage(volatile uint16_t *pixels, unsigned x, unsigned y, unsigned permille, unsigned ink) {
    if (permille > 999) {
        text(pixels, x, y, "100", ink);
        letter(pixels, x + 18, y, ' ', ink);
        return;
    }
    number(pixels, x, y, permille / 10, 2, ink);
    letter(pixels, x + 12, y, '.', ink);
    number(pixels, x + 18, y, permille % 10, 1, ink);
}

static void show_bus(unsigned page, unsigned target, unsigned active, unsigned fps,
                     const IslandBusStats *bus, unsigned dma, unsigned mb) {
    volatile uint16_t *pixels = page_pixels(page);
    show_rates(pixels, target, active, fps);
#ifdef ISLAND_HEADROOM
    number(pixels, 178, 3, bus->work_level, 1, INK);
    number(pixels, 202, 3, bus->work_hz / 1000, 6, INK);
#else
    number(pixels, 196, 3, bus->prefetch_hz > 999999 ? 999999 : bus->prefetch_hz, 6, INK);
#endif
    percentage(pixels, 30, 137, bus->core0_permille, INK);
#ifdef ISLAND_HEADROOM
    percentage(pixels, 90, 137, bus->work_permille, INK);
#else
    percentage(pixels, 90, 137, bus->core1_permille, INK);
#endif
    percentage(pixels, 152, 137, dma, INK);
    number(pixels, 208, 137, mb / 100, 1, INK);
    letter(pixels, 214, 137, '.', INK);
    number(pixels, 220, 137, mb % 100, 2, INK);
    unsigned ink = bus->invalid_samples ? ERROR_INK : INK;
    percentage(pixels, 30, 149, bus->contested[ISLAND_SRAM03], ink);
    percentage(pixels, 90, 149, bus->contested[ISLAND_SRAM47], ink);
#ifdef ISLAND_COMBINED
    number(pixels, 156, 149, bus->cpu_work_hz / 1000, 6, INK);
#else
    percentage(pixels, 152, 149, bus->contested[ISLAND_SRAM89], ink);
    percentage(pixels, 210, 149, bus->contested[ISLAND_FASTPERI], ink);
#endif
}
#endif

#ifdef ISLAND_WIDE
enum { VBLANK_IRQ = 1, TICKS_PER_REFRESH = 4389, REQUEST_SLACK = 64 };

_Static_assert(FRAME_WORDS % 8 == 0, "wide checksum reads eight words at a time");
extern uint32_t island_wide_pixel_checksum(const volatile uint32_t *pixels, unsigned words, uint32_t seed);

static inline void request_island(unsigned rate) {
#ifdef NEON_VELOCITY
    if (rate) (void)REG16(0x08000000 + NEON_REQUEST + race_keys * NEON_STEP);
#else
    if (rate == 60) (void)REG16(0x08000000 + ISLAND_REQUEST_60);
    else if (rate == 30) (void)REG16(0x08000000 + ISLAND_REQUEST_30);
#endif
}
#endif

typedef enum { NO_FRAME, FRAME_VALID, FRAME_CORRUPT } Receive;

static IWRAM Receive receive(uint16_t last, bool have_last, unsigned back
#ifdef ISLAND_PROFILE
                             , ProfileTimes *times
#endif
#ifdef ISLAND_WIDE
                             , unsigned *request
#endif
#ifdef ISLAND_METRICS
                             , DmaTraffic *traffic
#endif
                             ) {
    const volatile IslandControl *control = (const volatile IslandControl *)(0x08000000 + ISLAND_CONTROL_OFFSET);
    if (control->magic != ISLAND_MAGIC) return NO_FRAME;
    uint16_t sequence = control->sequence;
    if (have_last && sequence == last) return NO_FRAME;

    const void *source = (const void *)(0x08000000 + island_frame_offset(sequence, WIDE_PROFILE));
#ifdef ISLAND_PROFILE
    uint32_t start = ticks();
#endif
#ifdef ISLAND_DIRECT
    const IslandWideFrame *frame = source;
    volatile uint16_t *destination = page_pixels(back);
    copy32(&frame->header, STAGING, sizeof *STAGING / 4);
    copy32(frame->pixels, destination, FRAME_WORDS);
    copy32(&frame->stats, PROFILE_STATS, sizeof *PROFILE_STATS / 4);
#else
    copy32(source, PACKET, PACKET_WORDS);
#endif
#ifdef ISLAND_PROFILE
    uint32_t received = ticks();
#endif
#ifdef ISLAND_METRICS
    ++traffic->frames;
    traffic->ticks += received - start;
#endif
    if (control->sequence != sequence) return NO_FRAME;  // the producer advanced during the DMA
#ifdef ISLAND_WIDE
    // The image is now in DS memory; WeAct can render the next one during CHK.
    request_island(*request);
    *request = 0;
    uint32_t checking = ticks();
    uint32_t seed = 2166136261u ^ ((uint32_t)STAGING->render_us << 16 | STAGING->sequence);
#ifdef ISLAND_DIRECT
    uint32_t checksum = island_wide_pixel_checksum((const volatile uint32_t *)destination, FRAME_WORDS, seed);
#else
    uint32_t checksum = island_wide_pixel_checksum(PIXELS, FRAME_WORDS, seed);
#endif
#else
    uint32_t checksum = island_frame_checksum(STAGING, PIXELS, FRAME_WORDS);
#endif
    if (STAGING->sequence != sequence || STAGING->checksum != checksum)
        return FRAME_CORRUPT;
#ifdef ISLAND_LOAD_TEST
    if (PACKET->stats.sequence != sequence ||
        PACKET->stats.checksum != island_load_checksum(&PACKET->stats, STAGING->checksum))
        return FRAME_CORRUPT;
#endif
#ifdef ISLAND_PROFILE
    if (PROFILE_STATS->sequence != sequence ||
        PROFILE_STATS->checksum != island_profile_checksum(PROFILE_STATS, STAGING->checksum))
        return FRAME_CORRUPT;
    uint32_t validated = ticks();
#endif

#ifdef ISLAND_DIRECT
    *times = (ProfileTimes){received - start, validated - checking, 0};
#elif defined(ISLAND_WIDE)
    copy32(PIXELS, page_pixels(back), FRAME_WORDS);
#else
    volatile uint16_t *destination = page_pixels(back) + (VIEW_Y * SCREEN_WIDTH + VIEW_X) / 2;
    for (unsigned y = 0; y < ISLAND_HEIGHT; ++y) {
        copy32(PIXELS + y * ISLAND_WIDTH / 4, destination, ISLAND_WIDTH / 4);
        destination += SCREEN_WIDTH / 2;
    }
#endif
#if defined(ISLAND_PROFILE) && !defined(ISLAND_DIRECT)
#ifdef ISLAND_WIDE
    *times = (ProfileTimes){received - start, validated - checking, ticks() - validated};
#else
    *times = (ProfileTimes){received - start, validated - received, ticks() - validated};
#endif
#endif
    return FRAME_VALID;
}

#ifdef ISLAND_SWEEP
#ifdef ISLAND_DRAW_ENDURANCE
enum { SWEEP_SETTLE = 2 * TIMER_HZ, SWEEP_DURATION = 600 * TIMER_HZ };
#else
enum { SWEEP_SETTLE = 2 * TIMER_HZ, SWEEP_DURATION = 17 * TIMER_HZ };
#endif

typedef struct {
    unsigned fps_tenths, errors, missed, repeated;
    unsigned draw_us, transfer_ticks, checksum_ticks;
    unsigned dma_ks, ram_ks, s47;
    bool telemetry_valid, complete;
#ifdef ISLAND_DRAW_ENDURANCE
    uint32_t duration_ticks;
#endif
} SweepResult;

#ifdef ISLAND_DRAW_SWEEP
enum { SWEEP_LEVELS = ISLAND_DRAW_LEVELS };
#elif defined(ISLAND_DMA_SWEEP)
enum { SWEEP_LEVELS = ISLAND_DMA_SWEEP_LEVELS };
#else
enum { SWEEP_LEVELS = ISLAND_HEADROOM_LEVELS };
#endif

#ifdef ISLAND_DMA_BOUNDARY
static SweepResult sweep_results[ISLAND_DMA_RATE_LEVELS];
#else
static SweepResult sweep_results[SWEEP_LEVELS];
#endif

#ifdef ISLAND_DMA_DIAGNOSE
static unsigned sweep_first_level, sweep_end_level;
#ifdef ISLAND_DRAW_SWEEP
static unsigned draw_bus_level;
#endif

static void choose_dma_test(void) {
    results_screen = true;
    volatile uint16_t *pixels = page_pixels(0);
    for (unsigned i = 0; i < SCREEN_WIDTH * SCREEN_HEIGHT / 2; ++i) pixels[i] = 0;
#ifdef ISLAND_DRAW_SWEEP
    text(pixels, 12, 20, "DRAW TEST 60", LABEL_INK);
    text(pixels, 12, 48, "A  DRAW ONLY", INK);
    text(pixels, 12, 64, "B  DRAW WITH MIX 6", INK);
#else
    text(pixels, 12, 20, "DMA TEST", LABEL_INK);
#ifdef ISLAND_DMA_BOUNDARY
    text(pixels, 12, 48, "A  START AT 5/8", INK);
    text(pixels, 12, 64, "B  START AT 2/3", INK);
#else
    text(pixels, 12, 48, "A  1/2 TO 5/8", INK);
    text(pixels, 12, 64, "B  START AT 3/4", INK);
#endif
#endif
    DISPCNT = MODE4 & ~(1 << 12);
    while ((KEYINPUT & 3) != 3) {}
    unsigned keys;
    do {
        keys = KEYINPUT & 3;
    } while (keys != 1 && keys != 2);
#ifdef ISLAND_DRAW_SWEEP
    draw_bus_level = keys == 1 ? 3 : 0;  // Fixed-DMA core 1 level 3 is 2,048 pairs.
    sweep_first_level = 0;
    sweep_end_level = SWEEP_LEVELS;
    while ((KEYINPUT & 3) != 3) {}
#elif defined(ISLAND_DMA_BOUNDARY)
    sweep_first_level = keys == 1 ? ISLAND_DMA_TWO_THIRDS_LEVEL : 1;
    sweep_end_level = sweep_first_level + 1;
#else
    sweep_first_level = keys == 1 ? 2 : 0;
    sweep_end_level = keys == 1 ? 3 : 2;
#endif
    DISPCNT = 0x0080;
    results_screen = false;
}
#elif defined(ISLAND_STABILITY)
enum { sweep_first_level = 0, sweep_end_level = 1, draw_bus_level = 3, endurance_counter_digits = 5 };
#elif defined(ISLAND_DRAW_ENDURANCE)
enum { sweep_first_level = 1, sweep_end_level = 2, draw_bus_level = 3, endurance_counter_digits = 5 };
#else
enum { sweep_first_level = 0, sweep_end_level = SWEEP_LEVELS };
#endif


static inline __attribute__((always_inline)) void stop_sweep_load(void) {
#ifdef ISLAND_DRAW_SWEEP
    (void)REG16(0x08000000 + ISLAND_DRAW_REQUEST);
#endif
#if defined(ISLAND_FIXED_DMA) || defined(ISLAND_DMA_SWEEP) || defined(ISLAND_DRAW_SWEEP)
    (void)REG16(0x08000000 + ISLAND_FIXED_DMA_OFF);
#endif
    (void)REG16(0x08000000 + ISLAND_HEADROOM_REQUEST);
}

#ifdef ISLAND_STABILITY
static IslandTimingReport timing_report;

static IWRAM void finish_timing(void) {
    (void)REG16(0x08000000 + ISLAND_TIMING_END);
    uint32_t start = ticks();
    const volatile uint32_t *source = (const volatile uint32_t *)(0x08000000 + ISLAND_TIMING_OUTPUT);
    while (source[0] != ISLAND_TIMING_READY && ticks() - start < TIMER_HZ) {}
    if (source[0] == ISLAND_TIMING_READY)
        copy32((const void *)source, &timing_report, sizeof timing_report / 4);
}
#endif

static void show_sweep_results(unsigned count) {
    DISPCNT = 0x0080;
    reset_hud();
    results_screen = true;
    volatile uint16_t *pixels = page_pixels(0);
    for (unsigned i = 0; i < SCREEN_WIDTH * SCREEN_HEIGHT / 2; ++i) pixels[i] = 0;
#if defined(ISLAND_FIXED_DMA) || defined(ISLAND_DMA_SWEEP) || defined(ISLAND_DRAW_SWEEP)
#ifdef ISLAND_DRAW_ENDURANCE
    text(pixels, 0, 0, "600 SEC MIX 6", LABEL_INK);
    if (count == sweep_first_level) text(pixels, 0, 40, "ABORT", ERROR_INK);
#elif defined(ISLAND_DRAW_SWEEP)
    text(pixels, 0, 0, draw_bus_level ? "DRAW AUTO 60 MIX 6" : "DRAW AUTO 60", LABEL_INK);
#elif defined(ISLAND_DMA_BOUNDARY)
    text(pixels, 0, 0, sweep_first_level == 1 ? "DMA 5/8 DIRECT" : "DMA 2/3 DIRECT", LABEL_INK);
#elif defined(ISLAND_DMA_DIAGNOSE)
    text(pixels, 0, 0, sweep_first_level ? "DMA 3/4 DIRECT" : "DMA 1/2 TO 5/8", LABEL_INK);
#elif defined(ISLAND_DMA_SWEEP)
    text(pixels, 0, 0, "DMA AUTO 60 RAM 0", LABEL_INK);
#else
    text(pixels, 0, 0, "RAM AUTO 60 DMA 1/2", LABEL_INK);
#endif
#else
    text(pixels, 0, 0, "MIX AUTO 60", LABEL_INK);
#endif
    text(pixels, 0, 12, "L  FPS   ERR  MISS REPT DATA", LABEL_INK);
#ifdef ISLAND_DRAW_SWEEP
    text(pixels, 180, 12, "DRAW US", LABEL_INK);
#else
    text(pixels, 0, 80, "L", LABEL_INK);
    text(pixels, 18, 80, "DRAW", LABEL_INK);
    text(pixels, 54, 80, "XFER", LABEL_INK);
    text(pixels, 90, 80, "CHK", LABEL_INK);
    text(pixels, 126, 80, "KS", LABEL_INK);
    text(pixels, 168, 80, "RAM", LABEL_INK);
    text(pixels, 204, 80, "S47", LABEL_INK);
#endif
    for (unsigned level = sweep_first_level; level < count; ++level) {
        const SweepResult *r = &sweep_results[level];
        unsigned y = 22 + (level - sweep_first_level) * 8;
        unsigned ink = r->errors || r->missed || r->repeated || !r->telemetry_valid
                       ? ERROR_INK : INK;
        number(pixels, 0, y, level, 1, ink);
        if (!r->complete) {
            text(pixels, 18, y, "TIMEOUT", ink);
            continue;
        }
        number(pixels, 18, y, r->fps_tenths / 10, 2, ink);
        letter(pixels, 30, y, '.', ink);
        number(pixels, 36, y, r->fps_tenths % 10, 1, ink);
#ifdef ISLAND_DRAW_ENDURANCE
        number(pixels, 54, y, r->errors, endurance_counter_digits, ink);
        number(pixels, 84, y, r->missed, endurance_counter_digits, ink);
        number(pixels, 114, y, r->repeated, endurance_counter_digits, ink);
        bool passed = r->duration_ticks >= SWEEP_DURATION && ink == INK;
#ifdef ISLAND_STABILITY
        passed = passed && timing_report.ready == ISLAND_TIMING_READY && timing_report.count;
#ifdef ISLAND_CLOCK_COMPARE
        passed = passed && (timing_report.sys_khz == 250000 || timing_report.sys_khz == 300000);
#endif
#endif
        text(pixels, 0, 40, passed ? "PASS" : r->duration_ticks < SWEEP_DURATION ? "ABORT" : "FAIL",
             passed ? INK : ERROR_INK);
        number(pixels, 42, 40, r->duration_ticks / TIMER_HZ, 3, INK);
        text(pixels, 66, 40, "SEC", LABEL_INK);
#else
        number(pixels, 54, y, r->errors, 4, ink);
        number(pixels, 84, y, r->missed, 4, ink);
        number(pixels, 114, y, r->repeated, 4, ink);
#endif
        text(pixels, 144, y, r->telemetry_valid ? "OK" : "BAD", ink);
#ifdef ISLAND_DRAW_SWEEP
        number(pixels, 180, y, r->draw_us, 5, INK);
#else
        y = 90 + (level - sweep_first_level) * 8;
        number(pixels, 0, y, level, 1, INK);
        number(pixels, 18, y, r->draw_us, 5, INK);
        number(pixels, 54, y, ticks_us(r->transfer_ticks), 5, INK);
        number(pixels, 90, y, ticks_us(r->checksum_ticks), 5, INK);
        if (r->telemetry_valid) {
            number(pixels, 126, y, r->dma_ks, 6, INK);
            number(pixels, 168, y, r->ram_ks, 6, INK);
            number(pixels, 204, y, r->s47, 3, INK);
        }
#endif
    }
#ifdef ISLAND_STABILITY
    if (timing_report.ready == ISLAND_TIMING_READY && timing_report.count) {
        text(pixels, 0, 61, "RP FRAMES", LABEL_INK);
        number(pixels, 66, 61, timing_report.count, 6, INK);
        text(pixels, 0, 75, "RP US    MAX     SEQ     P999", LABEL_INK);
        text(pixels, 0, 87, "DRAW", LABEL_INK);
        text(pixels, 0, 99, "PUBLISH", LABEL_INK);
        number(pixels, 54, 87, timing_report.draw_max, 7, INK);
        number(pixels, 54, 99, timing_report.publish_max, 7, INK);
        number(pixels, 102, 87, timing_report.draw_seq, 7, INK);
        number(pixels, 102, 99, timing_report.publish_seq, 7, INK);
        if (timing_report.draw_p999 == UINT32_MAX) text(pixels, 150, 87, "OVER", ERROR_INK);
        else number(pixels, 150, 87, timing_report.draw_p999, 6, INK);
        if (timing_report.publish_p999 == UINT32_MAX) text(pixels, 150, 99, "OVER", ERROR_INK);
        else number(pixels, 150, 99, timing_report.publish_p999, 6, INK);
    } else text(pixels, 0, 75, "RP DATA BAD", ERROR_INK);
#endif
#ifdef ISLAND_DRAW_SWEEP
#ifdef ISLAND_CLOCK_COMPARE
    text(pixels, 0, 112, "RP MHZ", LABEL_INK);
    if (timing_report.sys_khz == 250000 || timing_report.sys_khz == 300000)
        number(pixels, 48, 112, timing_report.sys_khz / 1000, 3, INK);
    else text(pixels, 48, 112, "BAD", ERROR_INK);
    text(pixels, 0, 124, "KS", LABEL_INK);
    text(pixels, 108, 124, "RAM", LABEL_INK);
    if (sweep_results[0].telemetry_valid) {
        number(pixels, 24, 124, sweep_results[0].dma_ks, 6, INK);
        number(pixels, 138, 124, sweep_results[0].ram_ks, 6, INK);
    }
#else
    text(pixels, 0, 112, "L TERRAIN EIGHTHS", LABEL_INK);
    text(pixels, 0, 124, "DRAW MAX US", LABEL_INK);
#endif
#else
    text(pixels, 0, 148, "MAX US   S47 PER 1000", LABEL_INK);
#endif
    DISPCNT = MODE4 & ~(1 << 12);
    for (;;) {}
}
#endif

static IWRAM void display(void) {
    unsigned page = 0, render_us = 0, flips = 0, fps = 0, errors = 0;
    uint16_t last = 0;
    bool have_last = false, ready = false;
    uint32_t since = ticks();
#ifdef ISLAND_LOAD_TEST
    IslandLoadStats load = {0};
#endif
#ifdef ISLAND_PROFILE
#ifdef ISLAND_SWEEP
    unsigned target = 60, active = 0;
#ifdef ISLAND_DRAW_SWEEP
    unsigned displayed_draw_stage = 0;
#endif
    bool measuring = false, level_confirmed = false;
#ifdef ISLAND_DRAW_ENDURANCE
    bool telemetry_gap = false;
    uint32_t last_valid_bus = since;
    unsigned seconds_left = SWEEP_DURATION / TIMER_HZ;
#endif
#if defined(ISLAND_FIXED_DMA) || defined(ISLAND_DMA_SWEEP) || defined(ISLAND_DRAW_SWEEP)
    unsigned warmup_flips = 0;
    bool dma_requested = false;
#endif
    uint32_t stage_since = since, measured_since = since, last_refresh = since;
    uint32_t refresh_count = 0, stage_flips = 0, start_errors = 0, start_missed = 0;
#else
#ifdef NEON_VELOCITY
    unsigned target = 60, active = 0;
#else
    unsigned target = 30, active = 0;
#endif
#endif
    uint16_t displayed = 0;
    uint32_t missed = 0;
#ifndef ISLAND_SWEEP
    bool a_was_down = false;
#endif
#ifdef ISLAND_WIDE
    uint32_t request_due = since;
    bool request_started = false;
#else
    bool half_rate_tick = true;
#endif
    static ProfileTimes displayed_times, pending_times;
#endif
#ifdef ISLAND_METRICS
    static IslandBusStats bus;
    static DmaTraffic traffic;
    uint32_t next_bus_read = since;
    unsigned dma_permille = 0, mb_hundredths = 0;
    bool bus_page = false, b_was_down = false, redraw_labels = false;
#ifdef ISLAND_HEADROOM
#ifdef ISLAND_SWEEP
    unsigned level = sweep_first_level;
#else
    unsigned level = 0;
#endif
#ifndef ISLAND_SWEEP
    uint16_t previous_dpad = 0;
#endif
#endif
#endif

#if defined(ISLAND_DMA_DIAGNOSE) || defined(ISLAND_DRAW_ENDURANCE)
    // Program the starting ratio while DMA is stopped, before frame warmup.
    (void)REG16(0x08000000 + ISLAND_FIXED_DMA_OFF);
#ifdef ISLAND_DRAW_SWEEP
    (void)REG16(0x08000000 + ISLAND_HEADROOM_REQUEST);
#else
    (void)REG16(0x08000000 + ISLAND_HEADROOM_REQUEST + level * ISLAND_HEADROOM_STEP);
#endif
#endif
    for (;;) {
#ifdef ISLAND_WIDE
        while (!(IF & VBLANK_IRQ)) {}
        IF = VBLANK_IRQ;
        unsigned line = VCOUNT;
        if (line < SCREEN_HEIGHT || line >= 227) continue;
#else
        while (VCOUNT >= SCREEN_HEIGHT) {}
        while (VCOUNT < SCREEN_HEIGHT) {}
#endif
#ifdef ISLAND_SWEEP
        bool flipped = ready;
#endif
        if (ready) {
            page ^= 1;
            DISPCNT = MODE4 | (page << 4);
            render_us = STAGING->render_us;
#ifdef ISLAND_LOAD_TEST
            load = PACKET->stats;
#endif
#ifdef ISLAND_PROFILE
            active = PROFILE_STATS->target_fps;
#ifdef ISLAND_DRAW_SWEEP
            displayed_draw_stage = active >> ISLAND_DRAW_LEVEL_SHIFT;
            active &= (1u << ISLAND_DRAW_LEVEL_SHIFT) - 1;
#endif
            uint16_t gap = STAGING->sequence - displayed;
            if (gap != 0) missed += gap - 1;
            displayed = STAGING->sequence;
            displayed_times = pending_times;
#endif
            ++flips;
        }

        uint32_t now = ticks(), elapsed = now - since;
#ifdef ISLAND_PROFILE
#ifdef ISLAND_WIDE
        uint32_t frame_start = now - (line - SCREEN_HEIGHT) * 77 / 4;
        if (!request_started) {
            request_due = frame_start;
            request_started = true;
        }
#endif
        uint16_t keys = KEYINPUT;
#ifdef ISLAND_SWEEP
        bool stop_pressed = !(keys & 8);
#ifdef ISLAND_DRAW_ENDURANCE
        if (stop_pressed && !measuring) {
            stop_sweep_load();
            show_sweep_results(level);
        }
#else
        if (stop_pressed) {
            stop_sweep_load();
            show_sweep_results(level);
        }
#endif
        SweepResult *row = &sweep_results[level];
#if defined(ISLAND_FIXED_DMA) || defined(ISLAND_DMA_SWEEP) || defined(ISLAND_DRAW_SWEEP)
        if (!dma_requested && flipped && ++warmup_flips == 120) {
            text(page_pixels(page), 214, 3, "ARM ", LABEL_INK);
#ifdef ISLAND_DRAW_SWEEP
            if (draw_bus_level) {
                (void)REG16(0x08000000 + ISLAND_HEADROOM_REQUEST + draw_bus_level * ISLAND_HEADROOM_STEP);
                (void)REG16(0x08000000 + ISLAND_FIXED_DMA_ON);
            }
            (void)REG16(0x08000000 + ISLAND_DRAW_REQUEST + level * ISLAND_HEADROOM_STEP);
#else
            (void)REG16(0x08000000 + ISLAND_FIXED_DMA_ON);
#endif
            dma_requested = true;
            stage_since = now;
        }
#endif
        if (
#if defined(ISLAND_FIXED_DMA) || defined(ISLAND_DMA_SWEEP) || defined(ISLAND_DRAW_SWEEP)
            dma_requested &&
#endif
            (int32_t)(now - next_bus_read) >= 0) {
            uint32_t previous_sequence = bus.sequence;
            read_bus_stats(&bus);
            next_bus_read = now + TIMER_HZ / 4;
#ifdef ISLAND_DRAW_SWEEP
            bool load_matches = bus.work_level == draw_bus_level &&
                                (draw_bus_level ? bus.work_hz && bus.cpu_work_hz
                                                : !bus.work_hz && !bus.cpu_work_hz);
            if (bus.sequence != previous_sequence && displayed_draw_stage == level + 1 && load_matches) {
#else
            if (bus.sequence != previous_sequence && bus.work_level == level
#if defined(ISLAND_FIXED_DMA) || defined(ISLAND_DMA_SWEEP) || defined(ISLAND_DRAW_SWEEP)
                && bus.work_hz != 0
#endif
            ) {
#endif
                if (!level_confirmed) {
                    level_confirmed = true;
                    stage_since = now;
#if defined(ISLAND_FIXED_DMA) || defined(ISLAND_DMA_SWEEP) || defined(ISLAND_DRAW_SWEEP)
                    text(page_pixels(page), 214, 3, "AUTO", LABEL_INK);
#endif
                }
                if (measuring && !bus.invalid_samples) {
                    row->telemetry_valid = true;
#ifdef ISLAND_DRAW_ENDURANCE
                    last_valid_bus = now;
#endif
                    row->dma_ks = bus.work_hz / 1000;
                    row->ram_ks = bus.cpu_work_hz / 1000;
                    row->s47 = bus.contested[ISLAND_SRAM47];
                }
            }
        }
        if (!level_confirmed && now - stage_since >= 5 * TIMER_HZ) {
            stop_sweep_load();
            show_sweep_results(level + 1);
        }
        if (measuring) {
            unsigned periods = (frame_start - last_refresh + TICKS_PER_REFRESH / 2) /
                               TICKS_PER_REFRESH;
            refresh_count += periods ? periods : 1;
            if (flipped) {
                ++stage_flips;
                if (render_us > row->draw_us) row->draw_us = render_us;
                if (displayed_times.transfer_ticks > row->transfer_ticks)
                    row->transfer_ticks = displayed_times.transfer_ticks;
                if (displayed_times.checksum_ticks > row->checksum_ticks)
                    row->checksum_ticks = displayed_times.checksum_ticks;
            }
#ifdef ISLAND_DRAW_ENDURANCE
            uint32_t duration = now - measured_since;
            if (now - last_valid_bus > 2 * TIMER_HZ) telemetry_gap = true;
            seconds_left = duration >= SWEEP_DURATION ? 0 :
                           (SWEEP_DURATION - duration + TIMER_HZ - 1) / TIMER_HZ;
            if (duration >= SWEEP_DURATION || (stop_pressed && duration)) {
                row->duration_ticks = duration;
#ifdef ISLAND_STABILITY
                finish_timing();
#endif
                row->telemetry_valid = row->telemetry_valid && !telemetry_gap;
#else
            if (now - measured_since >= SWEEP_DURATION) {
#endif
                row->complete = true;
                row->fps_tenths = (unsigned)((10ull * stage_flips * TIMER_HZ) /
                                             (now - measured_since));
                row->errors = errors - start_errors;
                row->missed = missed - start_missed;
                row->repeated = refresh_count - stage_flips;
                if (row->errors || row->missed || row->repeated || !row->telemetry_valid ||
                    level + 1 == sweep_end_level) {
                    stop_sweep_load();
                    show_sweep_results(level + 1);
                }
                ++level;
#ifdef ISLAND_DRAW_SWEEP
                (void)REG16(0x08000000 + ISLAND_DRAW_REQUEST + level * ISLAND_HEADROOM_STEP);
#else
                (void)REG16(0x08000000 + ISLAND_HEADROOM_REQUEST + level * ISLAND_HEADROOM_STEP);
#endif
                stage_since = now;
                measuring = level_confirmed = false;
            }
        } else if (level_confirmed && now - stage_since >= SWEEP_SETTLE) {
            measuring = true;
            measured_since = now;
#ifdef ISLAND_DRAW_ENDURANCE
            last_valid_bus = now;
#ifdef ISLAND_STABILITY
            (void)REG16(0x08000000 + ISLAND_TIMING_BEGIN);
#endif
#endif
            refresh_count = stage_flips = 0;
            start_errors = errors;
            start_missed = missed;
        }
        last_refresh = frame_start;
#else
#ifdef NEON_VELOCITY
        race_keys = ~keys & 1023;
        if ((race_keys & 4) && !a_was_down) telemetry = !telemetry;
        a_was_down = (race_keys & 4) != 0;
        DISPCNT = (MODE4 & ~(1 << 12)) | (telemetry << 12) | (page << 4);
#else
        bool a_down = !(keys & 1);
        if (a_down && !a_was_down) {
            target = target == 30 ? 60 : 30;
#ifdef ISLAND_WIDE
            request_due = frame_start;
#else
            half_rate_tick = true;
#endif
            flips = fps = 0;
            since = now;
            elapsed = 0;
#ifdef ISLAND_METRICS
            traffic.frames = traffic.ticks = 0;
            dma_permille = mb_hundredths = 0;
#endif
        }
        a_was_down = a_down;
#endif
#endif
#ifdef ISLAND_METRICS
        bool b_down = !(keys & 2);
        if (b_down && !b_was_down) {
            bus_page = !bus_page;
            redraw_labels = true;
            next_bus_read = now;
        }
        b_was_down = b_down;
#if defined(ISLAND_HEADROOM) && !defined(ISLAND_SWEEP)
        uint16_t dpad = ~keys & 0x30;
        unsigned next_level = level;
        if ((dpad & ~previous_dpad & 0x10) && level + 1 < ISLAND_HEADROOM_LEVELS) ++next_level;
        if ((dpad & ~previous_dpad & 0x20) && level > 0) --next_level;
        previous_dpad = dpad;
        if (next_level != level) {
            level = next_level;
            (void)REG16(0x08000000 + ISLAND_HEADROOM_REQUEST + level * ISLAND_HEADROOM_STEP);
        }
#endif
#endif
#endif
        if (elapsed >= TIMER_HZ) {
            fps = (flips * TIMER_HZ + elapsed / 2) / elapsed;
#ifdef ISLAND_METRICS
            dma_permille = (unsigned)((1000ull * traffic.ticks + elapsed / 2) / elapsed);
            uint64_t scale = (uint64_t)elapsed * 10000;
            mb_hundredths = (unsigned)(((uint64_t)traffic.frames * FRAME_WORDS * 4 * TIMER_HZ +
                                        scale / 2) / scale);
            traffic.frames = traffic.ticks = 0;
#endif
            flips = 0;
            since = now;
        }
#ifdef ISLAND_PROFILE
#ifdef ISLAND_WIDE
#ifdef ISLAND_METRICS
        if (bus_page && (int32_t)(now - next_bus_read) >= 0) {
            read_bus_stats(&bus);
            next_bus_read = now + TIMER_HZ / 4;
        }
        if (line < 220) {
            if (redraw_labels) {
                reset_hud();
                if (bus_page) bus_labels(page_pixels(page));
                else profile_labels(page_pixels(page));
                redraw_labels = false;
            }
            if (bus_page) show_bus(page, target, active, fps, &bus, dma_permille, mb_hundredths);
            else {
                show_profile(page, target, active, fps, render_us, displayed_times, errors, missed);
#ifdef ISLAND_DRAW_ENDURANCE
                number(page_pixels(page), 208, 137, seconds_left, 3, INK);
#endif
#ifdef ISLAND_HEADROOM
                number(page_pixels(page), 208, 3, level, 1, INK);
#endif
            }
        }
#else
        if (line < 220) show_profile(page, target, active, fps, render_us, displayed_times, errors, missed);
#endif
        unsigned request = 0;
        if ((int32_t)(frame_start - request_due) >= -REQUEST_SLACK) {
            request = target;
            request_due += (target == 30 ? 2 : 1) * TICKS_PER_REFRESH;
            if ((int32_t)(frame_start - request_due) >= -REQUEST_SLACK)
                request_due = frame_start + (target == 30 ? 2 : 1) * TICKS_PER_REFRESH;
        }
        Receive result = receive(last, have_last, page ^ 1, &pending_times, &request
#ifdef ISLAND_METRICS
                                 , &traffic
#endif
                                 );
        request_island(request);
#else
        show_profile(page, target, active, fps, render_us, displayed_times, errors, missed);
        Receive result = receive(last, have_last, page ^ 1, &pending_times);
        // Make the ROM read from IWRAM after taking the previous frame, so a
        // new draw cannot contend with this refresh's frame transfer.
        if (target == 60) (void)REG16(0x08000000 + ISLAND_REQUEST_60);
        else if (half_rate_tick) (void)REG16(0x08000000 + ISLAND_REQUEST_30);
        half_rate_tick = !half_rate_tick;
#endif
#else
        show_stats(page, render_us, fps, errors);
#ifdef ISLAND_LOAD_TEST
        show_load(page, load);
#endif
        Receive result = receive(last, have_last, page ^ 1);
#endif
        ready = result == FRAME_VALID;
        if (ready) {
            have_last = true;
            last = STAGING->sequence;
        }
        if (result == FRAME_CORRUPT && errors < 999999) ++errors;
    }
}

int main(void) {
    WAITCNT = 0x4317;  // WS0 3/1 + prefetch, as verified with the SRAM ROM path
    DISPCNT = 0x0080;
    BG2PA = BG2PD = 0x100;
    BG2PB = BG2PC = 0;
    BG2X = BG2Y = 0;
    set_palette();
#ifdef NEON_VELOCITY
    for (unsigned i = 0; i < 192; i++) {
        uint32_t c = neon_rgb(i);
        PALETTE[i] = rgb(c >> 19, (c >> 11) & 31, (c >> 3) & 31);
    }
#endif
#ifdef ISLAND_WIDE
    init_hud();
#endif
#ifdef ISLAND_DMA_DIAGNOSE
    choose_dma_test();
#endif
    for (unsigned page = 0; page < 2; ++page) {
        volatile uint16_t *pixels = page_pixels(page);
        for (unsigned i = 0; i < SCREEN_WIDTH * SCREEN_HEIGHT / 2; ++i) pixels[i] = 0;
#ifdef ISLAND_PROFILE
        profile_labels(pixels);
#else
#ifdef ISLAND_LOAD_TEST
        text(pixels, 14, 6, "LOAD", LABEL_INK);
        text(pixels, 56, 6, "X", LABEL_INK);
        text(pixels, 82, 6, "PEAK", LABEL_INK);
        text(pixels, 124, 6, ".", INK);
        text(pixels, 136, 6, "MS", LABEL_INK);
        text(pixels, 168, 6, "LATE", LABEL_INK);
#else
        text(pixels, 40, 6, "ISLAND ORBIT", INK);
        text(pixels, 158, 6, "RP2350B", LABEL_INK);
#endif
        text(pixels, 14, 145, "DRAW", LABEL_INK);
        text(pixels, 56, 145, ".", INK);
        text(pixels, 68, 145, "MS", LABEL_INK);
        text(pixels, 104, 145, "FPS", LABEL_INK);
        text(pixels, 164, 145, "ERR", LABEL_INK);
#endif
    }
    TM0CNT = TM1CNT = 0;
    TM0 = TM1 = 0;
    TM1CNT = 0x84;  // cascade, incremented by timer 0 overflow
    TM0CNT = TIMER_START;
#ifdef ISLAND_WIDE
    IME = 0;
    DISPSTAT = 1 << 3;
    IF = VBLANK_IRQ;
#endif
    DISPCNT = MODE4;
    display();
}
