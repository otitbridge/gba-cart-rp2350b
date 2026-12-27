#ifndef ISLAND_PROTOCOL_H
#define ISLAND_PROTOCOL_H

#include <stdbool.h>
#include <stdint.h>

enum {
    ISLAND_WIDTH = 160,
    ISLAND_HEIGHT = 120,
    ISLAND_WORDS = ISLAND_WIDTH * ISLAND_HEIGHT / 4,
    ISLAND_FRAME_OFFSET = 0x30000,
    ISLAND_FRAME_STRIDE = 0x5000,
    ISLAND_WIDE_WIDTH = 240,
    ISLAND_WIDE_HEIGHT = 160,
    ISLAND_WIDE_WORDS = ISLAND_WIDE_WIDTH * ISLAND_WIDE_HEIGHT / 4,
    ISLAND_WIDE_OFFSET = 0x28000,
    ISLAND_WIDE_STRIDE = 0xa000,
    ISLAND_SRAM_WORK_OFFSET = 0x20000,
    ISLAND_COMBINED_CPU_OFFSET = 0x1c000,
    ISLAND_SRAM_WORK_BYTES = 0x4000,
    ISLAND_DMA_WORK_DEST = ISLAND_SRAM_WORK_OFFSET + ISLAND_SRAM_WORK_BYTES + 4,
    ISLAND_REQUEST_30 = 0x3e000,
    ISLAND_REQUEST_60 = 0x3e020,
    ISLAND_HEADROOM_REQUEST = 0x3e040,
    ISLAND_HEADROOM_STEP = 0x20,
    ISLAND_HEADROOM_LEVELS = 7,
    ISLAND_DMA_SWEEP_LEVELS = 5,
    ISLAND_DMA_TWO_THIRDS_LEVEL = ISLAND_DMA_SWEEP_LEVELS,
    ISLAND_DMA_RATE_LEVELS = 6,
    ISLAND_FIXED_DMA_ON = 0x3e120,
    ISLAND_FIXED_DMA_OFF = 0x3e140,
    ISLAND_DRAW_REQUEST = 0x3e180,
    ISLAND_DRAW_LEVELS = 9,
    ISLAND_DRAW_LEVEL_SHIFT = 8,
    ISLAND_TIMING_BEGIN = 0x3e2a0,
    ISLAND_TIMING_END = 0x3e2c0,
    ISLAND_TIMING_OUTPUT = 0x3f100,
    ISLAND_TIMING_READY = 0x54494d45,
    ISLAND_CONTROL_OFFSET = 0x3f000,
    ISLAND_BUS_STATS_OFFSET = 0x3f040,
    ISLAND_MAGIC = 0x4933,
    ISLAND_DENSE_ROM_VERSION = 2,
    ISLAND_TEXTURED_ROM_VERSION = 3,
    ISLAND_BOAT_ROM_VERSION = 4,
    ISLAND_METRICS_ROM_VERSION = 5,
    ISLAND_HEADROOM_ROM_VERSION = 6,
    ISLAND_SRAM_ROM_VERSION = 7,
    ISLAND_DMA_ROM_VERSION = 8,
    ISLAND_COMBINED_ROM_VERSION = 9,
    ISLAND_FIXED_DMA_ROM_VERSION = 11,
    ISLAND_DMA_SWEEP_ROM_VERSION = 12,
    ISLAND_DMA_BOUNDARY_ROM_VERSION = 13,
    ISLAND_DRAW_SWEEP_ROM_VERSION = 14,
    ISLAND_STABILITY_ROM_VERSION = 15,
    ISLAND_DENSE_TRIANGLES = 1660,
    ISLAND_BOAT_TRIANGLES = 25,
};

#define ISLAND_HEADER_ID "WEACTISLAND\0ISLJ"
#define ISLAND_LOAD_HEADER_ID "WEACTLOAD3D\0ILBJ"
#define ISLAND_PROFILE_HEADER_ID "WEACTPROFILEIPFJ"
#define ISLAND_WIDE_HEADER_ID "WEACTWIDE3D\0IW3J"

enum { ISLAND_PERIOD_US = 33486 };

typedef struct {
    uint16_t sequence;
    uint16_t render_us;
    uint32_t checksum;
} IslandFrameHeader;

typedef struct {
    IslandFrameHeader header;
    uint32_t pixels[ISLAND_WORDS];
} IslandFrame;

typedef struct {
    uint16_t sequence;
    uint16_t passes;
    uint16_t peak_us;
    uint16_t late;
    uint32_t checksum;
} IslandLoadStats;

typedef struct {
    IslandFrame frame;
    IslandLoadStats stats;
} IslandLoadFrame;

typedef struct {
    uint16_t sequence;
    uint16_t target_fps;
    uint32_t checksum;
} IslandProfileStats;

typedef struct {
    IslandFrame frame;
    IslandProfileStats stats;
} IslandProfileFrame;

typedef struct {
    IslandFrameHeader header;
    uint32_t pixels[ISLAND_WIDE_WORDS];
    IslandProfileStats stats;
} IslandWideFrame;

typedef struct {
    uint16_t sequence;
    uint16_t magic;
} IslandControl;

enum { ISLAND_SRAM03, ISLAND_SRAM47, ISLAND_SRAM89, ISLAND_FASTPERI, ISLAND_BUS_GROUPS };

typedef struct {
    uint32_t sequence;
    uint32_t window_us;
    uint32_t prefetch_hz;
    uint16_t core0_permille;
    uint16_t core1_permille;
    uint16_t contested[ISLAND_BUS_GROUPS];
    uint16_t stalled[ISLAND_BUS_GROUPS];
    uint16_t invalid_samples;
    uint16_t reserved;
    uint32_t checksum;
    uint32_t work_hz;
    uint16_t work_permille;
    uint16_t work_level;
    uint32_t work_checksum;
    uint32_t cpu_work_hz;
    uint32_t cpu_work_checksum;
} IslandBusStats;

typedef struct {
    uint32_t ready, count, draw_max, draw_seq, draw_p999, publish_max, publish_seq, publish_p999;
    uint32_t sys_khz;
} IslandTimingReport;

_Static_assert(sizeof(IslandLoadFrame) <= ISLAND_FRAME_STRIDE, "island frame exceeds stride");
_Static_assert(sizeof(IslandProfileFrame) <= ISLAND_FRAME_STRIDE, "island profile frame exceeds stride");
_Static_assert(sizeof(IslandWideFrame) <= ISLAND_WIDE_STRIDE, "wide island frame exceeds stride");
_Static_assert(ISLAND_FRAME_OFFSET + 2 * ISLAND_FRAME_STRIDE <= ISLAND_REQUEST_30,
               "island frames overlap command addresses");
_Static_assert(ISLAND_WIDE_OFFSET + 2 * ISLAND_WIDE_STRIDE <= ISLAND_REQUEST_30,
               "wide island frames overlap command addresses");
_Static_assert(ISLAND_SRAM_WORK_OFFSET + ISLAND_SRAM_WORK_BYTES <= ISLAND_WIDE_OFFSET,
               "SRAM workload overlaps the frame buffers");
_Static_assert(ISLAND_COMBINED_CPU_OFFSET + ISLAND_SRAM_WORK_BYTES <= ISLAND_SRAM_WORK_OFFSET,
               "concurrent CPU and DMA work areas overlap");
_Static_assert(ISLAND_DMA_WORK_DEST + sizeof(uint32_t) <= ISLAND_WIDE_OFFSET,
               "DMA workload overlaps the frame buffers");
_Static_assert(ISLAND_SRAM_WORK_OFFSET % ISLAND_SRAM_WORK_BYTES == 0,
               "DMA read ring must be naturally aligned");
_Static_assert((ISLAND_SRAM_WORK_BYTES & (ISLAND_SRAM_WORK_BYTES - 1)) == 0,
               "SRAM workload wraps at a power of two");
_Static_assert(ISLAND_CONTROL_OFFSET + sizeof(IslandControl) <= ISLAND_BUS_STATS_OFFSET &&
               ISLAND_BUS_STATS_OFFSET + sizeof(IslandBusStats) <= 0x40000,
               "island bus statistics overlap the control or extend past the ROM slot");

static inline unsigned island_frame_offset(unsigned sequence, bool wide) {
    return wide ? ISLAND_WIDE_OFFSET + (sequence & 1) * ISLAND_WIDE_STRIDE :
                  ISLAND_FRAME_OFFSET + (sequence & 1) * ISLAND_FRAME_STRIDE;
}

static inline uint32_t island_frame_checksum(const IslandFrameHeader *header,
                                             const uint32_t *pixels, unsigned words) {
    uint32_t hash = 2166136261u ^ ((uint32_t)header->render_us << 16 | header->sequence);
    for (unsigned i = 0; i < words; ++i)
        hash = (hash ^ pixels[i]) * 16777619u;
    return hash;
}

static inline uint32_t island_load_checksum(const IslandLoadStats *stats, uint32_t frame_checksum) {
    uint32_t hash = (frame_checksum ^ ((uint32_t)stats->sequence << 16 | stats->passes)) * 16777619u;
    return (hash ^ ((uint32_t)stats->peak_us << 16 | stats->late)) * 16777619u;
}

static inline uint32_t island_profile_checksum(const IslandProfileStats *stats, uint32_t frame_checksum) {
    return (frame_checksum ^ ((uint32_t)stats->sequence << 16 | stats->target_fps)) * 16777619u;
}

static inline uint32_t island_bus_checksum(const IslandBusStats *stats) {
    uint32_t hash = (stats->sequence ^ stats->window_us) * 16777619u;
    hash = (hash ^ stats->prefetch_hz) * 16777619u;
    hash = (hash ^ ((uint32_t)stats->core0_permille << 16 | stats->core1_permille)) * 16777619u;
    for (unsigned i = 0; i < ISLAND_BUS_GROUPS; ++i)
        hash = (hash ^ ((uint32_t)stats->contested[i] << 16 | stats->stalled[i])) * 16777619u;
    return (hash ^ ((uint32_t)stats->invalid_samples << 16 | stats->reserved)) * 16777619u;
}

static inline uint32_t island_work_checksum(const IslandBusStats *stats) {
    uint32_t hash = (stats->checksum ^ stats->work_hz) * 16777619u;
    return (hash ^ ((uint32_t)stats->work_permille << 16 | stats->work_level)) * 16777619u;
}

static inline uint32_t island_cpu_work_checksum(const IslandBusStats *stats) {
    return (stats->work_checksum ^ stats->cpu_work_hz) * 16777619u;
}

#endif
