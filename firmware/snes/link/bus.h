#pragma once
#include "window.h"
enum { RING_WORDS = 1024 };

#ifdef SNES_PAD
/* Preserve short taps across a slow render. Consume once per emulated step. */
static inline unsigned pad_sample(Sender *s)
{
    unsigned keys = s->held | s->pressed;
    s->pressed = 0;
    return keys;
}
#endif

static inline bool drain(Sender *s, const volatile uint32_t *ring, unsigned *read, unsigned end)
{
    bool released = false;
    while (*read != end) {
        uint32_t address = ring[*read];
#ifdef SNES_PAD
        if (address < (1u << 24) && address % (WINDOW/2) == PAD/2) {
            unsigned keys = address / (WINDOW/2);
            s->pressed |= keys & ~s->held;
            s->held = keys;
            s->silent = 0;
        } else
#endif
        released |= sender_observe(s, address);
        *read = (*read + 1) % RING_WORDS;
    }
#ifdef SNES_PAD
    if (s->silent < 9 && ++s->silent == 9)
        s->held = s->pressed = 0;
#endif
    return released;
}

/* Supply the initialized window and a 4096-aligned 4 KiB DMA ring.
 * Caller owns the sender and polls it on one core only. */
void bus_start(Sender *, volatile uint32_t *ring);
bool bus_poll(void);
