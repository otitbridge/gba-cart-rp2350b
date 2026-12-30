#include <assert.h>
#include <stdio.h>
#include "../link/bus.h"

int main(void)
{
    static Window window;
    Sender s = {.window = &window, .seq = 1023};
    window.header.ready = READY;
    uint32_t ring[RING_WORDS] = {0};
    unsigned r = 1023;
    for (unsigned k = 0; k < 1024; ++k) {
        unsigned e = (r+1)%RING_WORDS;
        assert(pad_offset(k) == 0xfc0 + k*32768);
        ring[r] = pad_offset(k)/2;
        assert(!drain(&s, ring, &r, e));
        assert(pad_sample(&s) == k && window.header.ready == READY);
    }
    ring[1023] = pad_offset(0)/2;
    ring[0] = pad_offset(3)/2;
    ring[1] = pad_offset(3)/2;
    ring[2] = pad_offset(0)/2;
    ring[3] = ack_offset(1022)/2;
    assert(!drain(&s, ring, &r, 4));
    assert(pad_sample(&s) == 3 && pad_sample(&s) == 0);
    ring[4] = pad_offset(8)/2;
    ring[5] = ack_offset(1023)/2;
    assert(drain(&s, ring, &r, 6) && !window.header.ready);
    assert(pad_sample(&s) == 8);
    for (unsigned i = 1; i <= 8; ++i) {
        ring[r] = 0xf00/2;
        assert(!drain(&s, ring, &r, r+1));
        assert(pad_sample(&s) == (i == 8 ? 0 : 8));
    }
    puts("PASS 1024 masks, ACK isolation, wrap, duplicate, tap, loss and timeout");
}
