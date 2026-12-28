#ifndef NEON_H
#define NEON_H
#include <stdint.h>

// One address phase requests a frame and latches all ten active-high buttons.
// This window sits between wide page 1 and the original profile commands.
#define NEON_ID "NEONVELOCITYNVLJ"
enum { NEON_REQUEST = 0x3c000, NEON_STEP = 8 };
void neon_frame(uint8_t *pixels, unsigned buttons);
#endif
