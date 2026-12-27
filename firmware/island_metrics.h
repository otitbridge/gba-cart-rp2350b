#ifndef ISLAND_METRICS_H
#define ISLAND_METRICS_H

#include "island_protocol.h"

typedef struct {
    uint32_t sequence;
    uint32_t count;
    uint32_t cycles;
    uint32_t work_rounds;
    uint32_t work_cycles;
} IslandPrefetchStats;

extern volatile IslandPrefetchStats island_prefetch_stats;
extern volatile uint32_t island_work_level;

void island_metrics_start(void);
void island_dma_work_start(const uint32_t *source, uint32_t *destination, bool gated, bool sweep_rate);
bool island_gated_dma_set_enabled(bool enabled);
void island_work_set_level(unsigned level);
uint32_t island_dma_work_count(void);
void island_metrics_frame(uint32_t elapsed_us);
void island_metrics_poll(uint32_t now, volatile IslandBusStats *output);

#endif
