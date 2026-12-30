#pragma once
#include <stdbool.h>
#include <stdint.h>

#include "geometry.h"

enum { GBA_WIDTH = FRAME_WIDTH, GBA_HEIGHT = FRAME_HEIGHT, GBA_BYTES = GBA_WIDTH * GBA_HEIGHT * 2 };

#ifndef S9X_STRIP_ROWS
#define S9X_STRIP_ROWS 4
#endif

/* One pass over ordered, inclusive strips. The caller owns the output. */
typedef struct {
    uint8_t *pixels;
    unsigned next_row;
    unsigned height;
} StripOutput;

static inline bool strip_copy(StripOutput *out, const uint16_t *src,
                              unsigned first, unsigned last, unsigned height)
{
    if (height != 224 || height != out->height || first > last ||
        last >= height || last - first >= S9X_STRIP_ROWS)
        return false;
    while (out->next_row < GBA_HEIGHT) {
        unsigned y = out->next_row;
        unsigned sy = (2 * y + 1) * height / (2 * GBA_HEIGHT);
        if (sy > last) break;
        if (sy < first) return false;
        const uint16_t *line = src + (sy - first) * 256;
        uint8_t *dst = out->pixels + y * GBA_WIDTH * 2;
        for (unsigned x = 0; x < GBA_WIDTH; ++x) {
            unsigned p = line[(2 * x + 1) * 256 / (2 * GBA_WIDTH)];
            unsigned gba = ((p >> 10) & 31) | (p & 0x3e0) | ((p & 31) << 10);
            *dst++ = (uint8_t)gba;
            *dst++ = (uint8_t)(gba >> 8);
        }
        ++out->next_row;
    }
    return true;
}
