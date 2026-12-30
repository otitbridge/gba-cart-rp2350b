/* Detached board only. No emulation of cartridge electrical timing. */
#include "cart_test.h"
#include "../link/bus.h"
#include "hardware/dma.h"
#include "hardware/pio.h"
#include "hardware/timer.h"
#include "pico/multicore.h"
#include <string.h>

extern uint8_t __StackOneBottom[], __StackOneTop[];
extern const uint8_t receiver_boot[], receiver_end[];
extern _Noreturn void probe_fail(unsigned code);
void bus_test_ack(uint32_t address, bool valid);
void bus_test_stop(void);

typedef struct {
    uint32_t tag, transfers, accepted, stale, duplicate, core1, total_us, max_us;
} Stats;
static volatile Stats *const stats = (volatile Stats *)0x2007b040;
static int channel;

void cart_prepare(void)
{
    *stats = (Stats){.tag = 0x4d313601};
    memset(__StackOneBottom, 0xa5, (uintptr_t)__StackOneTop - (uintptr_t)__StackOneBottom);
    channel = dma_claim_unused_channel(true);
}

void cart_check(Sender *sender, unsigned step, unsigned expected)
{
    volatile Window *w = sender->window;
    if (step % 4) {
        if (w->header.ready) probe_fail(43);
        return;
    }
    uint32_t start = time_us_32();
    uint16_t seq = step / 4 + 1;
    if (w->header.ready != READY || w->header.seq != seq) probe_fail(44);
    /* A row buffer after the 1800 image hashes in the bus reservation. */
    uint16_t *row = (uint16_t *)(__cart_scratch + 7200);
    uint32_t h = 0x534e0000u | seq, bytes = 2166136261u;
    dma_channel_config cfg = dma_channel_get_default_config(channel);
    channel_config_set_transfer_data_size(&cfg, DMA_SIZE_16);
    channel_config_set_read_increment(&cfg, true);
    channel_config_set_write_increment(&cfg, true);
    for (unsigned y = 0; y < HEIGHT; ++y) {
        dma_channel_configure(channel, &cfg, row, &w->pixels[y*WIDTH], WIDTH, true);
        dma_channel_wait_for_finish_blocking(channel);
        for (unsigned x = 0; x < WIDTH; ++x) {
            uint32_t v = row[x];
            h = (h ^ v) * 16777619u;
            bytes = (bytes ^ (v & 255)) * 16777619u;
            bytes = (bytes ^ (v >> 8)) * 16777619u;
        }
    }
    if (h != (w->header.low | (uint32_t)w->header.high << 16) || bytes != expected ||
        w->header.seq != seq || w->header.ready != READY) probe_fail(45);
    if (memcmp((const void *)w->boot, receiver_boot,
               (uintptr_t)receiver_end - (uintptr_t)receiver_boot)) probe_fail(46);
    ++stats->transfers;
    bus_test_ack(ack_offset(seq-1)/2, false);
    if (w->header.ready != READY || sender_begin(sender)) probe_fail(47);
    ++stats->stale;
    bus_test_ack(ack_offset(seq)/2, true);
    if (w->header.ready) probe_fail(48);
    ++stats->accepted;
    bus_test_ack(ack_offset(seq)/2, false);
    ++stats->duplicate;
    uint32_t dt = time_us_32() - start;
    stats->total_us += dt;
    if (dt > stats->max_us) stats->max_us = dt;
}

void cart_shutdown(void)
{
    multicore_reset_core1();
    bus_test_stop();
    volatile uint8_t *p = __StackOneBottom;
    while ((uintptr_t)p < (uintptr_t)__StackOneTop && *p == 0xa5) ++p;
    stats->core1 = (uintptr_t)__StackOneTop - (uintptr_t)p;
}
