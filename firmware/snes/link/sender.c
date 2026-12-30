#include "window.h"

bool sender_init(Sender *s, volatile Window *w, const uint8_t *boot, size_t size)
{
    if (!w || !boot || size < 0xc0 || size > CONTROL || size % 4) return false;
    unsigned sum = 0x19;
    for (unsigned i = 0xa0; i <= 0xbd; ++i) sum += boot[i];
    if (boot[3] != 0xea || boot[0xb2] != 0x96 || (sum & 255)) return false;
    *s = (Sender){.window = w};
    w->header = (Header){0};
    for (unsigned i = 0; i < CONTROL; ++i) w->boot[i] = i < size ? boot[i] : 0;
    return true;
}

volatile uint16_t *sender_begin(Sender *s)
{
    if (s->writing || s->window->header.ready) return NULL;
    s->writing = true;
    return s->window->pixels;
}

bool sender_publish(Sender *s)
{
    if (!s->writing) return false;
    ++s->seq;
    uint32_t hash = image_sum(s->window->pixels, WIDTH, s->seq);
    volatile Header *h = &s->window->header;
    h->seq = s->seq;
    h->low = hash;
    h->high = hash >> 16;
    __atomic_thread_fence(__ATOMIC_RELEASE);
    h->ready = READY;
    s->writing = false;
    return true;
}

bool sender_observe(Sender *s, uint32_t halfword)
{
    if (s->window->header.ready != READY || halfword != ack_offset(s->seq) / 2)
        return false;
    s->window->header.ready = 0;
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    return true;
}
