#include <assert.h>
#include <stdio.h>
#include "bus.h"

static Window w;
static uint32_t ring[RING_WORDS];

int main(void)
{
    uint8_t boot[CONTROL] = {1};
    Sender s;
    assert(!sender_init(&s, &w, boot, CONTROL + 4));
    assert(!sender_init(&s, &w, boot, 0xbc));
    assert(!sender_init(&s, &w, boot, sizeof boot));
    boot[3] = 0xea;
    boot[0xb2] = 0x96;
    boot[0xbd] = 0x51;
    assert(sender_init(&s, &w, boot, sizeof boot));
    assert(w.boot[0] == 1 && !sender_publish(&s));
    unsigned read = RING_WORDS - 1;
    s.seq = 65534;
    for (unsigned n = 0; n < 4098; ++n) {
        volatile uint16_t *pixels = sender_begin(&s);
        assert(pixels && !sender_begin(&s));
        for (unsigned i = 0; i < PIXELS; ++i) pixels[i] = (i + n) & 0x7fff;
        assert(sender_publish(&s) && !sender_publish(&s));
        assert(w.header.ready == READY && w.header.seq == (uint16_t)(65535 + n));
        assert(!sender_begin(&s));
        assert(!sender_observe(&s, ack_offset(s.seq-1)/2));
        assert(!sender_observe(&s, IMAGE/2));
        uint32_t ack = ack_offset(s.seq)/2;
        assert(ack < (1u << 24) && (ack*2 % WINDOW) == ACK);
        /* A full lap is indistinguishable from no traffic. Retry. */
        unsigned end = read;
        ring[end] = ack;
        for (unsigned j = 0; j < RING_WORDS; ++j) {
            end = (end+1)%RING_WORDS;
            ring[end] = IMAGE/2;
        }
        assert(!drain(&s, ring, &read, end) && !sender_begin(&s));
        ring[(read+1)%RING_WORDS] = ack;
        assert(drain(&s, ring, &read, (read+2)%RING_WORDS));
        assert(!sender_observe(&s, ack) && !w.header.ready);
    }
    puts("PASS sender: 4098 frames, token/sequence/ring wrap, loss, duplicate, stale");
}
