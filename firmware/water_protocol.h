#ifndef WATER_PROTOCOL_H
#define WATER_PROTOCOL_H

#include <stdint.h>

enum {
    WATER_OFFSET = 0x3f000,
    WATER_MAGIC = 0x5752,
    WATER_LINES = 160,
    WATER_HORIZON = 74,
    WATER_CENTER = 8,
    WATER_MAX_SCROLL = 16,
};

#define WATER_HEADER_ID "WEACTWATER\0\0WTRJ"

typedef struct {
    uint16_t sequence;
    uint16_t magic;
    uint16_t scroll[WATER_LINES];
    uint16_t checksum;
} WaterFrame;

static inline uint16_t water_checksum(const uint16_t scroll[WATER_LINES]) {
    uint16_t sum = WATER_MAGIC;
    for (unsigned y = 0; y < WATER_LINES; ++y)
        sum = (uint16_t)(((sum << 1) | (sum >> 15)) + scroll[y]);
    return sum;
}

#endif
