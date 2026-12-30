#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

static uint32_t timer;
#define IO16(addr) ((uint16_t)(timer >> ((addr) == 0x108 ? 0 : 16)))
#include "../receiver/metrics.h"

int main(void)
{
    /* 24 flips in 2.01s, 540 steps before the receiver started.
     * Recreate M20 by treating the stale first frame as the baseline. */
    for (unsigned legacy = 0; legacy <= 1; ++legacy) {
        for (unsigned delay = 0; delay <= 540; delay += 270) {
            metrics.first_seen = legacy;
            metrics.started = false;
            timer = 0;
            measure(0);
            for (unsigned i = 1; i <= 25; ++i) {
                timer = i * 1374;
                measure(delay + 3*i);
            }
            unsigned old = 36 + delay / 2;
            printf("legacy=%u delay=%u F=%u S=%u\n", legacy, delay, metrics.fps, metrics.sps);
            assert(metrics.fps == 12);
            assert(metrics.sps == (legacy ? (old*32768 + 16488)/32976 : 36));
        }
    }
    metrics.started = metrics.first_seen = false;
    metrics.fps = metrics.sps = 0;
    timer = UINT32_MAX - 1000;
    uint32_t step = UINT32_MAX - 20;
    measure(0);
    measure(step);
    /* 24 page changes but 90 steps, including six skipped publications. */
    for (unsigned i = 1; i <= 24; ++i) {
        timer = UINT32_MAX - 1000 + 32768u*i/24;
        step += i % 4 ? 3 : 6;
        measure(step);
        if (i < 24) assert(!metrics.fps && !metrics.sps);
    }
    assert(metrics.fps == 12 && metrics.sps == 45);
    timer += 40960;
    measure(step + 120);
    assert(metrics.fps == 0 && metrics.sps == 48);
    uint16_t page[160*5] = {0};
    metrics.errors = 10000;
    overlay(page);
    for (unsigned x = 44; x < 60; x += 4)
        assert(page[x] == 32767 && page[x+1] == 32767 && page[x+2] == 32767);
    puts("PASS independent rates, step/timer wrap, interval reset and display saturation");
}
