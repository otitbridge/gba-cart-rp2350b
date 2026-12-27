#include <string.h>
#include "pico/stdlib.h"
#include "hardware/clocks.h"
#include "hardware/dma.h"
#include "hardware/structs/busctrl.h"
#include "hardware/structs/sio.h"
#include "hardware/sync.h"
#include "island_metrics.h"

enum { SRAM_PORTS = 10, BUS_PORTS = SRAM_PORTS + 1, DWELL_US = 6113, WINDOW_US = 500000 };
enum { DMA_WORK_COUNT = 1u << 27, DMA_WORK_RING_BITS = 14 };
_Static_assert((1u << DMA_WORK_RING_BITS) == ISLAND_SRAM_WORK_BYTES, "DMA ring size mismatch");

typedef struct {
    uint32_t us, access, contested, upstream, downstream;
} PortSample;

volatile IslandPrefetchStats island_prefetch_stats;
volatile uint32_t island_work_level;
static PortSample samples[BUS_PORTS];
static uint32_t slot_since, window_since, window_cycles, render_us, generation;
static unsigned port, invalid;
static uint32_t window_level;
static int work_channel = -1, work_timer;
static bool dma_gated, dma_sweep, dma_enabled;
static uint32_t last_dma_count, window_transfers;
static IslandPrefetchStats last_prefetch;

void island_dma_work_start(const uint32_t *source, uint32_t *destination, bool gated, bool sweep_rate) {
    work_channel = dma_claim_unused_channel(true);
    work_timer = dma_claim_unused_timer(true);
    dma_gated = gated;
    dma_sweep = sweep_rate;
    dma_timer_set_fraction(work_timer, 0, 1);
    dma_channel_config config = dma_channel_get_default_config(work_channel);
    channel_config_set_transfer_data_size(&config, DMA_SIZE_32);
    channel_config_set_read_increment(&config, true);
    channel_config_set_write_increment(&config, false);
    channel_config_set_ring(&config, false, DMA_WORK_RING_BITS);
    channel_config_set_dreq(&config, dma_get_timer_dreq(work_timer));
    channel_config_set_irq_quiet(&config, true);
    dma_channel_configure(work_channel, &config, destination, source,
                          dma_encode_transfer_count_with_self_trigger(DMA_WORK_COUNT), true);
}

static void set_gated_dma_rate(unsigned level) {
    static const uint16_t numerator[ISLAND_DMA_RATE_LEVELS] = {1, 5, 3, 7, 1, 2};
    static const uint16_t denominator[ISLAND_DMA_RATE_LEVELS] = {2, 8, 4, 8, 1, 3};
    unsigned index = dma_sweep ? level : 0;
    dma_timer_set_fraction(work_timer, dma_enabled ? numerator[index] : 0, denominator[index]);
}

bool island_gated_dma_set_enabled(bool enabled) {
    bool previous = dma_enabled;
    if (dma_gated && previous != enabled) {
        dma_enabled = enabled;
        set_gated_dma_rate(island_work_level);
    }
    return previous;
}

void island_work_set_level(unsigned level) {
    static const uint16_t divisor[ISLAND_HEADROOM_LEVELS] = {1, 256, 64, 32, 16, 8, 2};
    if (work_channel >= 0 && level != island_work_level) {
        if (!dma_gated) dma_timer_set_fraction(work_timer, level != 0, divisor[level]);
        else if (dma_sweep) set_gated_dma_rate(level);
    }
    island_work_level = level;
}

uint32_t island_dma_work_count(void) {
    return (0u - dma_hw->ch[work_channel].transfer_count) & (DMA_WORK_COUNT - 1);
}

static void select_port(void) {
    unsigned access = port == SRAM_PORTS ? BUSCTRL_PERFSEL0_VALUE_FASTPERI_ACCESS :
                      BUSCTRL_PERFSEL0_VALUE_SRAM0_ACCESS - 4 * port;
    for (unsigned i = 0; i < 4; ++i) {
        busctrl_hw->counter[i].sel = access - i;
        busctrl_hw->counter[i].value = 0;
    }
    slot_since = time_us_32();
    busctrl_hw->perfctr_en = 1;
}

void island_metrics_start(void) {
    sio_hw->mtime_ctrl |= SIO_MTIME_CTRL_FULLSPEED_BITS | SIO_MTIME_CTRL_EN_BITS;
    busctrl_hw->perfctr_en = 0;
    select_port();
    window_since = time_us_32();
    window_cycles = sio_hw->mtime;
    if (work_channel >= 0) last_dma_count = island_dma_work_count();
}

void island_metrics_frame(uint32_t elapsed_us) {
    render_us += elapsed_us;
}

static IslandPrefetchStats prefetch_snapshot(void) {
    IslandPrefetchStats snapshot;
    do {
        snapshot.sequence = island_prefetch_stats.sequence;
        __dmb();
        snapshot.count = island_prefetch_stats.count;
        snapshot.cycles = island_prefetch_stats.cycles;
        snapshot.work_rounds = island_prefetch_stats.work_rounds;
        snapshot.work_cycles = island_prefetch_stats.work_cycles;
        __dmb();
    } while ((snapshot.sequence & 1) || snapshot.sequence != island_prefetch_stats.sequence);
    return snapshot;
}

static unsigned group(unsigned index) {
    if (index < 4) return ISLAND_SRAM03;
    if (index < 8) return ISLAND_SRAM47;
    return index < SRAM_PORTS ? ISLAND_SRAM89 : ISLAND_FASTPERI;
}

static void publish(uint32_t now, volatile IslandBusStats *out) {
    uint32_t cycles = sio_hw->mtime;
    IslandPrefetchStats prefetch = prefetch_snapshot();
    uint32_t elapsed = now - window_since;
    uint32_t elapsed_cycles = cycles - window_cycles;
    IslandBusStats report = {
        .sequence = generation += 2,
        .window_us = elapsed,
        .prefetch_hz = (uint32_t)((uint64_t)(prefetch.count - last_prefetch.count) * 1000000 / elapsed),
        .core0_permille = (uint16_t)((uint64_t)render_us * 1000 / elapsed),
        .core1_permille = elapsed_cycles ?
                         (uint16_t)((uint64_t)(prefetch.cycles - last_prefetch.cycles) * 1000 /
                                    elapsed_cycles) : 0,
        .invalid_samples = (uint16_t)(invalid + (elapsed_cycles == 0)),
        .work_hz = (uint32_t)((uint64_t)(prefetch.work_rounds - last_prefetch.work_rounds) * 1000000 / elapsed),
        .work_permille = elapsed_cycles ?
                         (uint16_t)((uint64_t)(prefetch.work_cycles - last_prefetch.work_cycles) * 1000 /
                                    elapsed_cycles) : 0,
        .work_level = island_work_level == window_level ? (uint16_t)window_level : UINT16_MAX,
    };
    report.cpu_work_hz = report.work_hz;
    if (work_channel >= 0) {
        uint32_t transfers = window_transfers;
        report.work_hz = (uint32_t)((uint64_t)transfers * 1000000 / elapsed);
        report.work_permille = elapsed_cycles ? (uint16_t)((uint64_t)transfers * 1000 / elapsed_cycles) : 0;
    }
    uint64_t access[ISLAND_BUS_GROUPS] = {0}, contested[ISLAND_BUS_GROUPS] = {0};
    uint64_t stall_cycles[ISLAND_BUS_GROUPS] = {0};
    for (unsigned i = 0; i < BUS_PORTS; ++i) {
        const PortSample *s = &samples[i];
        if (!s->us) continue;
        unsigned g = group(i);
        // Normalize each bank by its actual sampling time before combining.
        access[g] += (uint64_t)s->access * 1000000 / s->us;
        contested[g] += (uint64_t)s->contested * 1000000 / s->us;
        unsigned stalls = s->upstream > s->downstream ? s->upstream - s->downstream : 0;
        stall_cycles[g] += (uint64_t)stalls * 1000000 / s->us;
    }
    uint32_t hz = clock_get_hz(clk_sys);
    for (unsigned i = 0; i < ISLAND_BUS_GROUPS; ++i) {
        if (access[i]) report.contested[i] = (uint16_t)(1000 * contested[i] / access[i]);
        // The sum across multiple banks can exceed one stalled cycle per clock.
        report.stalled[i] = (uint16_t)(1000 * stall_cycles[i] / hz);
    }
    report.checksum = island_bus_checksum(&report);
    report.work_checksum = island_work_checksum(&report);
    report.cpu_work_checksum = island_cpu_work_checksum(&report);
    out->sequence = report.sequence | 1;
    __dmb();
    out->window_us = report.window_us;
    out->prefetch_hz = report.prefetch_hz;
    out->core0_permille = report.core0_permille;
    out->core1_permille = report.core1_permille;
    for (unsigned i = 0; i < ISLAND_BUS_GROUPS; ++i) {
        out->contested[i] = report.contested[i];
        out->stalled[i] = report.stalled[i];
    }
    out->invalid_samples = report.invalid_samples;
    out->reserved = 0;
    out->checksum = report.checksum;
    out->work_hz = report.work_hz;
    out->work_permille = report.work_permille;
    out->work_level = report.work_level;
    out->work_checksum = report.work_checksum;
    out->cpu_work_hz = report.cpu_work_hz;
    out->cpu_work_checksum = report.cpu_work_checksum;
    __dmb();
    out->sequence = report.sequence;

    last_prefetch = prefetch;
    window_cycles = cycles;
    window_transfers = 0;
    window_since = now;
    window_level = island_work_level;
    invalid = render_us = 0;
    memset(samples, 0, sizeof samples);
}

void island_metrics_poll(uint32_t now, volatile IslandBusStats *output) {
    if (now - slot_since < DWELL_US) return;
    if (work_channel >= 0) {
        // Sample each dwell so 1/1 requests can wrap within a report window.
        uint32_t count = island_dma_work_count();
        window_transfers += (count - last_dma_count) & (DMA_WORK_COUNT - 1);
        last_dma_count = count;
    }
    busctrl_hw->perfctr_en = 0;
    uint32_t access = busctrl_hw->counter[0].value;
    uint32_t contested = busctrl_hw->counter[1].value;
    uint32_t downstream = busctrl_hw->counter[2].value;
    uint32_t upstream = busctrl_hw->counter[3].value;
    if (access == BUSCTRL_PERFCTR0_BITS || contested == BUSCTRL_PERFCTR0_BITS ||
        downstream == BUSCTRL_PERFCTR0_BITS || upstream == BUSCTRL_PERFCTR0_BITS) {
        ++invalid;
    } else {
        PortSample *s = &samples[port];
        s->us += now - slot_since;
        s->access += access;
        s->contested += contested;
        s->upstream += upstream;
        s->downstream += downstream;
    }
    port = (port + 1) % BUS_PORTS;
    if (now - window_since >= WINDOW_US) publish(now, output);
    select_port();
}
