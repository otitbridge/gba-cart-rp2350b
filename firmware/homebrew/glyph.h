#pragma once
#include <stdint.h>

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
    case 'G': return GLYPH(7, 4, 5, 5, 7);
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
    case '-': return GLYPH(0, 0, 7, 0, 0);
    case '%': return GLYPH(5, 1, 2, 4, 5);
    case 'h': return GLYPH(4, 4, 6, 5, 5);
    case 'a': return GLYPH(0, 6, 1, 7, 7);
    case '[': return GLYPH(6, 4, 4, 4, 6);
    case ']': return GLYPH(6, 2, 2, 2, 6);
    default: return 0;
    }
}
