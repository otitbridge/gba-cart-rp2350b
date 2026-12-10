// CATCH: a small original game used as homebrew on the WeAct cartridge.
// Thumb code runs from ROM with WAITCNT 0x4317 (3/1, prefetch), frames are
// paced by the VBlank interrupt, the background is copied from ROM by DMA,
// and moving objects are erased by redrawing the background from ROM.
// A red frame at startup means the ROM background did not read back intact.
#include <stdint.h>
#include "art.h"

#define REG16(a) (*(volatile uint16_t *)(a))
#define REG32(a) (*(volatile uint32_t *)(a))
#define DISPCNT  REG16(0x04000000)
#define DISPSTAT REG16(0x04000004)
#define DMA3SAD  REG32(0x040000d4)
#define DMA3DAD  REG32(0x040000d8)
#define DMA3CNT  REG32(0x040000dc)
#define KEYINPUT REG16(0x04000130)
#define IE       REG16(0x04000200)
#define WAITCNT  REG16(0x04000204)
#define IME      REG16(0x04000208)
#define IRQ_VECTOR REG32(0x03007ffc)
#define VRAM ((volatile uint16_t *)0x06000000)

enum { W = 240, H = 160, PAD_W = 24, PAD_H = 5, PAD_Y = 148, BLOCK = 8 };
enum { KEY_RIGHT = 1 << 4, KEY_LEFT = 1 << 5 };

extern const uint16_t art[W * H];
extern void irq_handler(void);

static void vblank_wait(void) {
    __asm__ volatile("swi 0x05" ::: "r0", "r1", "r2", "r3", "memory");
}

// Erase by copying the background from ROM (CPU reads, sequential per row).
static void restore(int x, int y, int w, int h) {
    for (int j = y; j < y + h; ++j)
        for (int i = x; i < x + w; ++i) VRAM[j * W + i] = art[j * W + i];
}

static void fill(int x, int y, int w, int h, uint16_t color) {
    for (int j = y; j < y + h; ++j)
        for (int i = x; i < x + w; ++i) VRAM[j * W + i] = color;
}

static uint32_t seed = 12345;
static int random_x(void) {
    seed = seed * 1664525u + 1013904223u;
    return (int)(((seed >> 16) * (W - BLOCK)) >> 16);  // 0 .. W - BLOCK - 1
}

static void draw_score(int score, uint16_t color) {
    for (int i = 0; i < score && i < 29; ++i) fill(4 + i * 8, 4, 6, 6, color);
}

int main(void) {
    WAITCNT = 0x4317;  // WS0 3/1, prefetch, as most games set it
    DISPCNT = 0x0403;  // mode 3, BG2

    DMA3SAD = (uint32_t)art;
    DMA3DAD = 0x06000000;
    DMA3CNT = 0x80000000u | (W * H);  // 16-bit units, increment both

    // Read the background back twice: CPU sum from ROM and VRAM vs ROM.
    uint16_t sum = 0;
    int bad = 0;
    for (int i = 0; i < W * H; ++i) {
        sum += art[i];
        bad += VRAM[i] != art[i];
    }
    if (sum != ART_SUM || bad) {
        fill(0, 0, W, 3, 0x001f);
        fill(0, H - 3, W, 3, 0x001f);
        fill(0, 0, 3, H, 0x001f);
        fill(W - 3, 0, 3, H, 0x001f);
    }

    IRQ_VECTOR = (uint32_t)irq_handler;
    DISPSTAT = 1 << 3;  // VBlank IRQ
    IE = 1;
    IME = 1;

    int pad = (W - PAD_W) / 2, bx = random_x(), by = 16, speed = 1, score = 0;
    for (;;) {
        vblank_wait();
        restore(pad, PAD_Y, PAD_W, PAD_H);
        restore(bx, by, BLOCK, BLOCK);

        uint16_t keys = ~KEYINPUT;
        if ((keys & KEY_LEFT) && pad > 0) pad -= 3;
        if ((keys & KEY_RIGHT) && pad < W - PAD_W) pad += 3;
        if (pad < 0) pad = 0;
        if (pad > W - PAD_W) pad = W - PAD_W;

        by += speed;
        if (by + BLOCK >= PAD_Y && by < PAD_Y + PAD_H && bx + BLOCK > pad && bx < pad + PAD_W) {
            ++score;                       // caught
            draw_score(score, 0x03ff);
            if ((score & 3) == 0 && speed < 4) ++speed;
            bx = random_x();
            by = 16;
        } else if (by + BLOCK >= H) {
            restore(0, 4, W, 6);          // missed: clear the score
            score = 0;
            speed = 1;
            bx = random_x();
            by = 16;
        }

        fill(pad, PAD_Y, PAD_W, PAD_H, 0x7fff);
        fill(bx, by, BLOCK, BLOCK, 0x7c1f);
    }
}
