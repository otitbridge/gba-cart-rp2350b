/*
 * SUNSET GLIDE: an original animation with music, streamed from the part of
 * the ROM past 256 KiB (the WeAct large-ROM mode, firmware v6.3).
 *
 * The first 256 KiB (this code, the palette, the font and the checksums) is
 * served from the RP2350's SRAM and runs at WS0 3/1 with prefetch. The audio
 * and the frames lie past 256 KiB and are read only through the WS2 window
 * (0x0C000000) at 8/8, the timing the flash side can meet.
 *
 * - Picture: mode 4, two pages. Each 240x120 frame is copied by DMA3 into the
 *   hidden page between the black bars, checked against its sum and shown
 *   2 VBlanks later (about 30 frames a second, 512 frames per loop).
 * - Sound: DMA1 feeds 8-bit PCM straight from the ROM to FIFO A at 13379 Hz,
 *   224 samples per VBlank, so the music stays in step with the picture.
 *   The VBlank handler restarts it from the top every LOOP_VBLANKS.
 * - Bottom bar: loop count, frame number and error counts. "ERR" turns red,
 *   with the first bad frame, if a frame (V) or an audio block (A) read
 *   back with a wrong sum.
 */
#include <stdint.h>
#include "glide.h"

#define REG16(a) (*(volatile uint16_t *)(a))
#define REG32(a) (*(volatile uint32_t *)(a))
#define DISPCNT    REG16(0x04000000)
#define DISPSTAT   REG16(0x04000004)
#define SOUNDCNT_L REG16(0x04000080)
#define SOUNDCNT_H REG16(0x04000082)
#define SOUNDCNT_X REG16(0x04000084)
#define DMA1SAD    REG32(0x040000bc)
#define DMA1DAD    REG32(0x040000c0)
#define DMA1CNT    REG32(0x040000c4)
#define DMA3SAD    REG32(0x040000d4)
#define DMA3DAD    REG32(0x040000d8)
#define DMA3CNT    REG32(0x040000dc)
#define DMA3CNT_H  REG16(0x040000de)
#define TM0CNT     REG32(0x04000100)
#define IE         REG16(0x04000200)
#define IF         REG16(0x04000202)
#define WAITCNT    REG16(0x04000204)
#define IME        REG16(0x04000208)
#define BIOS_IF    REG16(0x03007ff8)
#define IRQ_VECTOR REG32(0x03007ffc)
#define PAL_RAM    ((volatile uint16_t *)0x05000000)

#define MODE4_BG2   0x0404
#define PAGE_BIT    0x0010
#define PAGE_ADDR(n) (0x06000000u + (n) * 0xa000u)
#define WS2(off)    (0x0c000000u + (uint32_t)(off))
#define FIFO_A      0x040000a0u
#define DMA_ON_32   0x84000000u   /* enable, 32-bit, immediate, increment both */
#define DMA_FILL_32 0x85000000u   /* the same with a fixed source */
#define DMA_SOUND   0xb6400000u   /* enable, FIFO timing, 32-bit, repeat, fixed destination */
#define SOUND_A     0x0b04        /* FIFO A: 100 %, left and right, timer 0, reset */
#define TIMER_13379 (0x00800000u | (65536u - 1254u))

#define WHITE 1
#define GREEN 2
#define RED   3
#define GREY  4
#define STATUS_Y 147
#define TITLE_Y  7

static volatile uint32_t vblanks;
static uint32_t video_errors, audio_errors, first_bad;
/* Source of the DMA fills. It must be in RAM: a DMA from the cartridge
 * always increments its source, so a fixed source in ROM would copy the
 * bytes that follow it. */
static uint32_t zero;

static inline __attribute__((always_inline)) void audio_restart(void)
{
    DMA1CNT = 0;
    SOUNDCNT_H = SOUND_A;
    DMA1SAD = WS2(AUDIO_OFF);
    DMA1DAD = FIFO_A;
    DMA1CNT = DMA_SOUND;
}

/* Called by the BIOS in ARM state, in IRQ mode. */
__attribute__((target("arm"), section(".iwram"), noinline))
void isr(void)
{
    uint16_t flags = IF & IE;
    if (flags & 1) {
        uint32_t n = vblanks + 1;
        vblanks = n;
        if ((n & (LOOP_VBLANKS - 1)) == 0)
            audio_restart();
    }
    IF = flags;
    BIOS_IF |= flags;
}

/* s = rotl(s, 1) + word: the same sum as assets.py. ARM code in IWRAM. */
__attribute__((target("arm"), section(".iwram"), noinline, long_call))
uint32_t sum_words(uint32_t addr, uint32_t count)
{
    const volatile uint32_t *p = (const volatile uint32_t *)addr;
    uint32_t s = 0;
    while (count--)
        s = ((s << 1) | (s >> 31)) + *p++;
    return s;
}

static void vblank_wait(void)
{
    __asm__ volatile("swi 0x05" ::: "r0", "r1", "r2", "r3", "memory");
}

static void dma3(uint32_t src, uint32_t dst, uint32_t control)
{
    DMA3SAD = src;
    DMA3DAD = dst;
    DMA3CNT = control;
    while (DMA3CNT_H & 0x8000)
        ;
}

static void put(int page, int x, int y, uint8_t c)
{
    uint32_t a = PAGE_ADDR(page) + (uint32_t)(y * 240 + x);
    volatile uint16_t *p = (volatile uint16_t *)(a & ~1u);
    uint16_t v = *p;
    *p = (a & 1) ? (uint16_t)((v & 0x00ff) | (c << 8)) : (uint16_t)((v & 0xff00) | c);
}

/* 5x7 glyphs, 6 pixels apart. Returns the x after the text. */
static int text(int page, int x, int y, const char *s, uint8_t c)
{
    for (; *s; s++, x += 6) {
        unsigned ch = (unsigned char)*s;
        if (ch < 32 || ch > 90)
            ch = 32;
        const uint8_t *g = &FONT[(ch - 32) * 7];
        for (int r = 0; r < 7; r++)
            for (int b = 0; b < 5; b++)
                if (g[r] & (0x10 >> b))
                    put(page, x + b, y + r, c);
    }
    return x;
}

static char *number(char *end, uint32_t v)
{
    *--end = 0;
    do {
        *--end = (char)('0' + v % 10);
        v /= 10;
    } while (v);
    return end;
}

static void draw_status(int page, uint32_t frame, uint32_t loop)
{
    char buf[12];
    /* clear the status rows (both halfwords of each pair) */
    for (int y = STATUS_Y; y < STATUS_Y + 7; y++)
        dma3((uint32_t)&zero, PAGE_ADDR(page) + (uint32_t)(y * 240), DMA_FILL_32 | 60);
    int x = text(page, 4, STATUS_Y, "LOOP ", GREY);
    x = text(page, x, STATUS_Y, number(buf + sizeof buf, loop), WHITE);
    x = text(page, x + 12, STATUS_Y, "FRAME ", GREY);
    x = text(page, x, STATUS_Y, number(buf + sizeof buf, frame), WHITE);
    text(page, x, STATUS_Y, "/512", GREY);
    if (video_errors + audio_errors == 0) {
        text(page, 236 - 5 * 6, STATUS_Y, "ERR 0", GREEN);
        return;
    }
    x = text(page, 130, STATUS_Y, "ERR V", RED);
    x = text(page, x, STATUS_Y, number(buf + sizeof buf, video_errors), RED);
    x = text(page, x, STATUS_Y, " A", RED);
    x = text(page, x, STATUS_Y, number(buf + sizeof buf, audio_errors), RED);
    x = text(page, x, STATUS_Y, " @", RED);
    text(page, x, STATUS_Y, number(buf + sizeof buf, first_bad - 1), RED);
}

/* Copy frame `frame` into page `page`, check it and its audio, draw the bar. */
static void prepare(uint32_t frame, int page, uint32_t loop)
{
    uint32_t dst = PAGE_ADDR(page) + FRAME_TOP * 240;
    dma3(WS2(FRAMES_OFF + frame * FRAME_BYTES), dst, DMA_ON_32 | (FRAME_BYTES / 4));
    int bad = 0;
    if (sum_words(dst, FRAME_BYTES / 4) != FRAME_SUM[frame]) {
        video_errors++;
        bad = 1;
    }
    if (sum_words(WS2(AUDIO_OFF + frame * AUDIO_FRAME), AUDIO_FRAME / 4) != AUDIO_SUM[frame]) {
        audio_errors++;
        bad = 1;
    }
    if (bad && !first_bad)
        first_bad = frame + 1;
    draw_status(page, frame, loop);
}

int main(void)
{
    IME = 0;
    WAITCNT = 0x4314;          /* WS0 3/1 + prefetch for code, WS2 8/8 for the data */
    DISPCNT = 0x0080;          /* forced blank while setting up */
    for (int i = 0; i < 256; i++)
        PAL_RAM[i] = PALETTE[i];
    dma3((uint32_t)&zero, PAGE_ADDR(0), DMA_FILL_32 | (0x14000 / 4));
    for (int page = 0; page < 2; page++) {
        text(page, 4, TITLE_Y, "SUNSET GLIDE", WHITE);
        text(page, 236 - (int)(sizeof SIZE_TEXT - 1) * 6, TITLE_Y, SIZE_TEXT, GREY);
    }
    prepare(0, 1, 0);

    SOUNDCNT_X = 0x0080;
    SOUNDCNT_L = 0;
    IRQ_VECTOR = (uint32_t)isr;
    DISPSTAT = 0x0008;
    IE = 1;
    IME = 1;
    DISPCNT = MODE4_BG2;       /* page 0: the bars only */
    vblank_wait();

    /* Frame 0, the music and the VBlank count all start at this VBlank. */
    IME = 0;
    vblanks = 0;
    audio_restart();
    TM0CNT = TIMER_13379;
    DISPCNT = MODE4_BG2 | PAGE_BIT;
    IME = 1;

    for (uint32_t shown = 1;; shown++) {
        int page = (shown + 1) & 1;  /* frame 0 went to page 1 */
        prepare(shown % N_FRAMES, page, shown / N_FRAMES);
        while (vblanks < shown * VBL_PER_FRAME)
            vblank_wait();
        DISPCNT = MODE4_BG2 | (page ? PAGE_BIT : 0);
    }
}
