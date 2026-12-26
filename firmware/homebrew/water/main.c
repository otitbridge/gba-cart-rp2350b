#include <stdbool.h>
#include <stdint.h>
#include "water_protocol.h"

#define REG16(address) (*(volatile uint16_t *)(address))
#define REG32(address) (*(volatile uint32_t *)(address))
#define DISPCNT  REG16(0x04000000)
#define VCOUNT   REG16(0x04000006)
#define BG0CNT   REG16(0x04000008)
#define BG0HOFS  REG16(0x04000010)
#define BG0VOFS  REG16(0x04000012)
#define DMA0SAD  REG32(0x040000b0)
#define DMA0DAD  REG32(0x040000b4)
#define DMA0CNT  REG32(0x040000b8)
#define DMA3SAD  REG32(0x040000d4)
#define DMA3DAD  REG32(0x040000d8)
#define DMA3CNT  REG32(0x040000dc)
#define KEYINPUT REG16(0x04000130)
#define WAITCNT  REG16(0x04000204)
#define STATUS_COLOR REG16(0x050001f4)  // palette entry 250, used only by the HUD dot

enum {
    KEY_A = 1,
    DMA_ENABLE = 1u << 31,
    DMA_HBLANK = 2u << 28,
    DMA_REPEAT = 1u << 25,
    DMA_DST_FIXED = 2u << 21,
    COLOR_LIVE = 0x3fe6,
    COLOR_STILL = 0x1bff,
    COLOR_WAIT = 0x253f,
};

extern const uint16_t water_palette[], water_tiles[], water_map[];

static WaterFrame packet;
static uint16_t scanline_scroll[WATER_LINES + 1];

static void copy16(const void *source, void *destination, unsigned halfwords) {
    DMA3SAD = (uintptr_t)source;
    DMA3DAD = (uintptr_t)destination;
    DMA3CNT = DMA_ENABLE | halfwords;
    __asm__ volatile("nop\n\tnop" ::: "memory");
}

static void __attribute__((section(".iwram"), noinline)) animate(void) {
    const volatile WaterFrame *mailbox = (const volatile WaterFrame *)(0x08000000 + WATER_OFFSET);
    uint16_t last_sequence = 0;
    unsigned frames_without_update = 12;
    bool still = false, a_was_down = false;

    for (;;) {
        while (VCOUNT >= WATER_LINES) {}
        while (VCOUNT < WATER_LINES) {}

        DMA0CNT = 0;
        bool a_down = !(KEYINPUT & KEY_A);
        if (a_down && !a_was_down) still = !still;
        a_was_down = a_down;

        copy16((const void *)mailbox, &packet, sizeof packet / 2);
        uint16_t sequence = mailbox->sequence;
        bool valid = packet.magic == WATER_MAGIC && !(sequence & 1) &&
                     packet.sequence == sequence && water_checksum(packet.scroll) == packet.checksum;
        if (valid) {
            for (unsigned y = 0; y < WATER_LINES; ++y)
                if (packet.scroll[y] > WATER_MAX_SCROLL) valid = false;
        }

        if (valid && sequence != last_sequence) {
            last_sequence = sequence;
            frames_without_update = 0;
        } else if (frames_without_update < 12) {
            ++frames_without_update;
        }

        if (still || frames_without_update == 12) {
            for (unsigned y = 0; y < WATER_LINES; ++y) scanline_scroll[y] = WATER_CENTER;
        } else if (valid) {
            for (unsigned y = 0; y < WATER_LINES; ++y) scanline_scroll[y] = packet.scroll[y];
        }
        scanline_scroll[WATER_LINES] = WATER_CENTER;
        STATUS_COLOR = frames_without_update == 12 ? COLOR_WAIT : still ? COLOR_STILL : COLOR_LIVE;

        // HBlank after line 0 sets the scroll for line 1, and so on.
        BG0HOFS = scanline_scroll[0];
        DMA0SAD = (uintptr_t)&scanline_scroll[1];
        DMA0DAD = 0x04000010;
        DMA0CNT = DMA_ENABLE | DMA_HBLANK | DMA_REPEAT | DMA_DST_FIXED | 1;
    }
}

int main(void) {
    WAITCNT = 0x4317;  // WS0 3/1 + prefetch, the verified SRAM read mode
    DISPCNT = 0x0080;  // forced blank while copying the scene
    copy16(water_palette, (void *)0x05000000, 256);
    copy16(water_tiles, (void *)0x06000000, 32 * 20 * 32);
    copy16(water_map, (void *)0x0600f800, 32 * 32);
    BG0CNT = (31 << 8) | (1 << 7);  // 256-color tiles and a 32x32 tile map
    BG0HOFS = WATER_CENTER;
    BG0VOFS = 0;
    DISPCNT = 1 << 8;  // Mode 0, BG0
    animate();
}
