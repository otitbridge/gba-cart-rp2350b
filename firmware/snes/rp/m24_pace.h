#pragma once
#include <stdint.h>

typedef struct {
    uint32_t deadline;
    unsigned phase;
    int started;
} Pace;

// Three step starts per 50 ms. Drop accumulated debt after a slow step.
static inline uint32_t pace_delay(Pace *p, uint32_t now)
{
    int32_t delta = (int32_t)(p->deadline - now);
    if (!p->started || delta < 0) {
        p->started = 1;
        p->deadline = now;
        delta = 0;
    }
    p->deadline += p->phase ? 16667u : 16666u;
    p->phase = (p->phase + 1) % 3;
    return (uint32_t)delta;
}
