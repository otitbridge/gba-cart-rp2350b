#ifndef ISLAND_PROTOCOL_H
#define ISLAND_PROTOCOL_H

#include <stdint.h>

enum {
    ISLAND_WIDTH = 160,
    ISLAND_HEIGHT = 120,
    ISLAND_WORDS = ISLAND_WIDTH * ISLAND_HEIGHT / 4,
    ISLAND_FRAME_OFFSET = 0x30000,
    ISLAND_FRAME_STRIDE = 0x5000,
    ISLAND_CONTROL_OFFSET = 0x3f000,
    ISLAND_MAGIC = 0x4933,
};

#define ISLAND_HEADER_ID "WEACTISLAND\0ISLJ"

typedef struct {
    uint16_t sequence;
    uint16_t render_us;
    uint32_t checksum;
    uint32_t pixels[ISLAND_WORDS];
} IslandFrame;

typedef struct {
    uint16_t sequence;
    uint16_t magic;
} IslandControl;

_Static_assert(sizeof(IslandFrame) <= ISLAND_FRAME_STRIDE, "island frame exceeds stride");
_Static_assert(ISLAND_FRAME_OFFSET + 2 * ISLAND_FRAME_STRIDE <= ISLAND_CONTROL_OFFSET,
               "island frames overlap control");

static inline uint32_t island_checksum(const IslandFrame *frame) {
    uint32_t hash = 2166136261u ^ ((uint32_t)frame->render_us << 16 | frame->sequence);
    for (unsigned i = 0; i < ISLAND_WORDS; ++i)
        hash = (hash ^ frame->pixels[i]) * 16777619u;
    return hash;
}

#endif
