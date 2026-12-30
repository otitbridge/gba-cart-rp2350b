#ifndef SNES_WINDOW_H
#define SNES_WINDOW_H
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include "../geometry.h"

enum {
    WIDTH = FRAME_WIDTH, HEIGHT = FRAME_HEIGHT, PIXELS = WIDTH * HEIGHT,
    WINDOW = 1 << CART_BITS, CONTROL = 0xf00, ACK = 0xf80, PAD = 0xfc0, IMAGE = 0x1000,
    TOKEN_MASK = (1 << (25 - CART_BITS)) - 1, READY = 0x536e
};

typedef struct {
    uint16_t ready, seq, low, high;
#ifdef SNES_METRICS
    uint16_t step_lo, step_hi;
#endif
} Header;

typedef struct {
    uint8_t boot[CONTROL];
    Header header;
    uint8_t padding[IMAGE - CONTROL - sizeof(Header)];
    uint16_t pixels[PIXELS];
#ifdef SNES_WIDE
    uint8_t unused[WINDOW - IMAGE - 2*PIXELS];
#endif
} Window;

_Static_assert(sizeof(Window) == WINDOW && offsetof(Window, pixels) == IMAGE, "window layout");

/* PIO2 observes a 24-bit halfword address. Encode the token in the
 * mirror number, away from all startup, status and pixel reads. */
static inline uint32_t ack_offset(uint16_t seq)
{
    return ACK + (seq & TOKEN_MASK) * WINDOW;
}

static inline uint32_t image_sum(const volatile uint16_t *src, unsigned stride, uint16_t seq)
{
    uint32_t hash = 0x534e0000u | seq;
    for (unsigned y = 0; y < HEIGHT; ++y) {
        for (unsigned x = 0; x < WIDTH; ++x)
            hash = (hash ^ src[y * stride + x]) * 16777619u;
    }
    return hash;
}

#ifdef SNES_PAD
_Static_assert(TOKEN_MASK == 1023 && PAD > ACK && PAD + 2 <= IMAGE, "pad address");
static inline uint32_t pad_offset(unsigned keys)
{
    return PAD + (keys & TOKEN_MASK) * WINDOW;
}
#endif

typedef struct {
#ifdef SNES_PAD
    uint16_t held, pressed;
    unsigned silent;
#endif
    volatile Window *window;
    uint16_t seq;
    bool writing;
} Sender;

bool sender_init(Sender *, volatile Window *, const uint8_t *, size_t);
volatile uint16_t *sender_begin(Sender *);
bool sender_publish(Sender *);
bool sender_observe(Sender *, uint32_t halfword);
#endif
