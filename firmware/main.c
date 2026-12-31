#include <stdio.h>
#include <string.h>
#include "pico/stdlib.h"
#include "hardware/dma.h"
#include "pico/multicore.h"
#include "hardware/flash.h"
#include "hardware/pio.h"
#include "hardware/sync.h"
#include "hardware/clocks.h"
#include "hardware/vreg.h"
#include "hardware/structs/qmi.h"
#include "hardware/structs/busctrl.h"
#include "hardware/structs/sio.h"
#include "hardware/structs/pads_qspi.h"
#include "pico/bootrom.h"
#include "tusb.h"
#include "cart.pio.h"
#include "island_protocol.h"
#include "island_metrics.h"
#include "island_render.h"
#ifdef NEON_VELOCITY
#include "neon.h"
_Static_assert(ISLAND_WIDE_OFFSET + ISLAND_WIDE_STRIDE + sizeof(IslandWideFrame) <= NEON_REQUEST &&
               NEON_REQUEST + 1024 * NEON_STEP <= ISLAND_REQUEST_30, "input window overlaps frame protocol");
static unsigned neon_buttons;
#endif
#include "water_protocol.h"

#ifndef CART_AD_DRIVE
#define CART_AD_DRIVE GPIO_DRIVE_STRENGTH_4MA
#endif
#ifndef CART_HOLD_BUS
#define CART_HOLD_BUS 1  // keep AD driven from the first /RD until /CS rises
#endif
#if CART_HOLD_BUS
#define enable_program cart_enable_hold_program
#define enable_wrap_target cart_enable_hold_wrap_target
#define enable_config cart_enable_hold_program_get_default_config
#else
#define enable_program cart_enable_program
#define enable_wrap_target cart_enable_wrap_target
#define enable_config cart_enable_program_get_default_config
#endif
#ifndef CART_AD_SLEW_FAST
#define CART_AD_SLEW_FAST 0
#endif

#ifndef CART_SYS_KHZ
#define CART_SYS_KHZ 300000
#endif

enum { CS = 20, RD = 21, WR = 22, AD = 24, ROM_BITS = 18, ROM_SIZE = 1 << ROM_BITS,
       MARKER = 0x1f00 / 2, LOG_SIZE = 262144 };
extern const uint8_t test_rom[ROM_SIZE];
// The PIO address prefix needs ROM_SIZE alignment. In .bss it would sort first
// and push the rest of .bss past the end of SRAM, so it goes in the NOLOAD heap
// section after .bss instead (nothing here allocates from the heap).
static uint8_t rom[ROM_SIZE] __attribute__((aligned(ROM_SIZE), section(".heap.cart_rom")));
#ifdef CART_TIMING_BENCH
enum { CODE_SIZE = 0x2000 };  // the SRAM-only bench embeds only the code part
// Same data words as header.py: word i = h(i) from byte offset CODE_SIZE.
static void fill_test_data(void) {
    for (uint i = CODE_SIZE / 4; i < ROM_SIZE / 4; ++i) {
        uint32_t v = i * 0x9e3779b1u;
        ((uint32_t *)rom)[i] = v ^ (v >> 16);
    }
}
#endif
extern const uint8_t cart_log[LOG_SIZE];
static uint32_t ready_us;
static bool usb_session;

// Flash data is read through the untranslated, uncached XIP alias, by
// physical offset: an 8 MiB ROM remaps the translated windows (see
// map_large_window).
#define FLASH_PHYS(offset) ((const uint8_t *)(XIP_NOCACHE_NOALLOC_NOTRANSLATE_BASE + (offset)))
#define LOG_FLASH FLASH_PHYS((uintptr_t)cart_log - XIP_BASE)

// ROM slot: a .gba image written with picotool at this flash address replaces
// the built-in test ROM when its header is valid. Firmware updates keep it.
#define ROM_SLOT FLASH_PHYS(0x200000)
static bool rom_from_slot;
static bool water_demo;
static bool island_demo;
static bool island_load_demo;
static bool island_profile_demo;
static bool island_wide_demo;
static bool island_textured_demo;
static bool island_metrics_demo;
static bool island_headroom_demo;
static bool island_sram_demo;
static bool island_dma_demo;
static bool island_combined_demo;
static bool island_fixed_dma_demo, island_dma_sweep_demo, island_draw_sweep_demo;
static unsigned island_draw_level, island_draw_frame;

static bool header_valid(const uint8_t *image) {
    if (image[3] != 0xea || image[0xb2] != 0x96) return false;
    uint8_t sum = 0x19;
    for (uint i = 0xa0; i <= 0xbd; ++i) sum += image[i];
    return sum == 0;  // header complement check, as the GBA BIOS does
}

static bool slot_valid(void) {
    return header_valid(ROM_SLOT);
}

// Large ROM (512 KiB to 8 MiB). tools/make_slot.py writes a descriptor at
// 0x1ff000: "GBAL", the size, and a copy of the header (0xa0-0xbf), so a
// stale descriptor never matches a newer ROM. The first 256 KiB is still
// served from SRAM, the rest straight from the flash through the uncached
// XIP window. A ROM without a descriptor is served as before.
// PIO2 reads a flash window twice the ROM, so the read the cart issues past
// the last word stays sequential (see init_flash_path). Its address is
// window base | index, so the window is aligned to its size. Up to 4 MiB the
// window is plain flash and the ROM sits at max(0x200000, 2 x size): in the
// slot for 512 KiB and 1 MiB, at 0x400000 for 2 MiB, at 0x800000 for 4 MiB.
// For 8 MiB the window is all 16 MiB of XIP space, laid out by the QMI
// address translation, and the ROM sits at 0x400000 (map_large_window).
// large_phys is where the ROM is in the flash; large_virt is where PIO2's
// window starts in XIP space. They differ only for 8 MiB.
#define SLOT_INFO FLASH_PHYS(0x1ff000)
enum { SLOT_MAGIC = 0x4c414247, LARGE_MAX = 0x800000 };
// Window layouts: identity (512 KiB to 4 MiB), the 8 MiB one, and the one
// for ROMs past 8 MiB (see end_record_pick).
enum { LAYOUT_IDENTITY, LAYOUT_8M, LAYOUT_BIG };
static uint32_t rom_bytes = ROM_SIZE;
static uint32_t large_phys, large_virt;
#ifdef U7_CART
enum { CART_CS_INDEX = 1 };
#else
enum { CART_CS_INDEX = 0 };
#endif
static uint large_layout = LAYOUT_IDENTITY;
static uint large_bits;        // halfword index width of PIO2's window (twice the ROM)
static uint large_window = 2;  // flash window / ROM size; the bench `W` command uses 1
static bool large_rom;
static const char *rom_pick = "old-rules";  // why this ROM was chosen (info)
#define LARGE_IMAGE FLASH_PHYS(large_phys)

// Size of a valid large ROM (and its place in large_phys and large_virt),
// else ROM_SIZE.
static uint32_t large_size(void) {
    uint32_t magic, size;
    memcpy(&magic, SLOT_INFO, 4);
    memcpy(&size, SLOT_INFO + 4, 4);
    if (magic != SLOT_MAGIC || size < 0x80000 || size > LARGE_MAX || (size & (size - 1)))
        return ROM_SIZE;
    uint32_t phys = size == LARGE_MAX ? 0x400000 : MAX(0x200000u, 2 * size);
    const uint8_t *image = FLASH_PHYS(phys);
    if (!header_valid(image) || memcmp(SLOT_INFO + 8, image + 0xa0, 32) != 0) return ROM_SIZE;
    large_phys = phys;
    large_virt = size == LARGE_MAX ? 0 : phys;
    large_layout = size == LARGE_MAX ? LAYOUT_8M : LAYOUT_IDENTITY;
    large_bits = 31 - __builtin_clz(size);
    return size;
}

// zlib-compatible CRC-32.
static uint32_t crc_table[256];
static uint32_t crc_step(uint32_t c, const uint8_t *p, size_t n) {
    if (!crc_table[1]) {
        for (uint i = 0; i < 256; ++i) {
            uint32_t v = i;
            for (uint k = 0; k < 8; ++k) v = v & 1 ? 0xedb88320u ^ (v >> 1) : v >> 1;
            crc_table[i] = v;
        }
    }
    while (n--) c = crc_table[(c ^ *p++) & 0xff] ^ (c >> 8);
    return c;
}

static uint32_t crc32_flash(uint32_t offset, uint32_t len) {
    static uint8_t chunk[4096];
    uint32_t c = ~0u;
    for (uint32_t done = 0; done < len; done += sizeof chunk) {
        memcpy(chunk, FLASH_PHYS(offset + done), sizeof chunk);
        c = crc_step(c, chunk, sizeof chunk);
    }
    return ~c;
}

// ROMs past 8 MiB (up to 0xeff000 bytes, any even length) sit right after
// the firmware image, at 0x100000, with a record in the last flash sector,
// 0xfff000. When that sector holds a record ("GBAX"), it alone decides, so
// no ROM data at the old descriptor or slot address can: a valid record
// selects its ROM; a record being written ("UPDT"), damaged, or no longer
// matching the flash selects the built-in test ROM. Only an erased sector
// leaves the choice to the older rules (descriptor at 0x1ff000, slot).
// tools/write_rom.py writes the record last, after the whole ROM verified.
// slot_crc covers physical 0x200000-0x23ffff: a ROM written straight to the
// old 256 KiB slot would overwrite it.
#define END_RECORD FLASH_PHYS(0xfff000)
enum { END_MAGIC = 0x58414247, END_VALID = 0x444c4156, END_MODE_FLASH = 1,
       BIG_OFFSET = 0x100000, BIG_MAX = 0xeff000, SLOT_CHECK = 0x200000 };
typedef struct {
    uint32_t magic, version, state, mode, length, offset, slot_crc;
    uint8_t header[32];
    uint32_t crc;
} EndRecord;
static_assert(sizeof(EndRecord) == 64, "record layout");
enum { PICK_OLD_RULES, PICK_BIG, PICK_BUILTIN };

static uint end_record_pick(void) {
    EndRecord r;
    memcpy(&r, END_RECORD, sizeof r);
    if (r.magic != END_MAGIC) return PICK_OLD_RULES;
    rom_pick = "record-invalid";
    if (~crc_step(~0u, (const uint8_t *)&r, offsetof(EndRecord, crc)) != r.crc || r.version != 1)
        return PICK_BUILTIN;
    if (r.state != END_VALID) {
        rom_pick = "record-updating";
        return PICK_BUILTIN;
    }
    const uint8_t *image = FLASH_PHYS(BIG_OFFSET);
    if (r.mode != END_MODE_FLASH || r.offset != BIG_OFFSET || r.length <= LARGE_MAX || r.length > BIG_MAX ||
        (r.length & 1) || !header_valid(image) || memcmp(r.header, image + 0xa0, 32) != 0)
        return PICK_BUILTIN;
    if (crc32_flash(SLOT_CHECK, ROM_SIZE) != r.slot_crc) {
        rom_pick = "record-slot-overwritten";
        return PICK_BUILTIN;
    }
    rom_pick = "record";
    rom_bytes = r.length;
    large_phys = BIG_OFFSET;
    large_virt = 0;
    large_layout = LAYOUT_BIG;
    large_bits = 23;  // the whole 16 MiB of XIP space
    return PICK_BIG;
}

// 8 MiB: the QMI translates each 4 MiB of XIP space to a physical base (in
// 4 kiB units). PIO2's 16 MiB window then reads the ROM's two halves from
// physical 0x400000 and 0x800000, then 0xc00000, which directly follows the
// ROM, so the read after its last word continues the flash transfer; the
// last 4 MiB repeats the ROM start (what the DS menu reads near the top of
// the cart address space). Physical 0-4 MiB (firmware, logs, descriptor,
// slot) is then reachable only through the untranslated alias. Runs from
// SRAM with interrupts off, before the cart path or core1 starts; the whole
// firmware runs from SRAM (copy_to_ram). A reset restores the identity map.
// Past 8 MiB the same 16 MiB window maps, from the ROM at 0x100000, to
// 0x100000, 0x500000, 0x900000 and 0xd00000: the ROM and the flash after it,
// wrapping to the flash start past 16 MiB (all readable, no bus error).
static void __no_inline_not_in_flash_func(map_large_window)(void) {
    if (large_layout == LAYOUT_IDENTITY) return;
    uint16_t base[4] = {0x400, 0x800, 0xc00, 0x400};
    if (large_layout == LAYOUT_BIG) {
        for (uint i = 0; i < 4; ++i) base[i] = (uint16_t)((large_phys >> 12) + 0x400 * i);
    }
    rom_flash_flush_cache_fn flush = rom_func_lookup_inline(ROM_FUNC_FLASH_FLUSH_CACHE);
    uint32_t irq = save_and_disable_interrupts();
    for (uint i = 0; i < 4; ++i)
        qmi_hw->atrans[i] = 0x400u << QMI_ATRANS0_SIZE_LSB | base[i] << QMI_ATRANS0_BASE_LSB;
    flush();  // the XIP cache is virtually addressed
    restore_interrupts(irq);
}

static void seed_register(PIO pio, uint sm, enum pio_src_dest reg, uint32_t value) {
    pio_sm_put(pio, sm, value);
    pio_sm_exec(pio, sm, pio_encode_pull(false, true));
    pio_sm_exec(pio, sm, pio_encode_mov(reg, pio_osr));
}

// Each burst start from PIO2 is paired with the 1 MHz timer: channel A moves
// the address, then chains to B, which copies TIMERAWL and chains back to A.
// PIO2 stops at the first marker, so the rings keep the history before it.
enum { RING = 1024, EMPTY = 0xffffffff };
static uint trace_dma, stamp_dma;
static volatile uint32_t trace_ring[RING] __attribute__((aligned(RING * 4)));
static volatile uint32_t stamp_ring[RING] __attribute__((aligned(RING * 4)));

static void arm_trace(void) {
    for (uint i = 0; i < RING; ++i) trace_ring[i] = stamp_ring[i] = EMPTY;
    dma_channel_config cfg = dma_channel_get_default_config(stamp_dma);
    channel_config_set_read_increment(&cfg, false);
    channel_config_set_write_increment(&cfg, true);
    channel_config_set_ring(&cfg, true, 12);  // 2^12 bytes = RING words
    channel_config_set_dreq(&cfg, DREQ_FORCE);
    channel_config_set_chain_to(&cfg, trace_dma);
    dma_channel_configure(stamp_dma, &cfg, stamp_ring, &timer0_hw->timerawl, 1, false);
    cfg = dma_channel_get_default_config(trace_dma);
    channel_config_set_read_increment(&cfg, false);
    channel_config_set_write_increment(&cfg, true);
    channel_config_set_ring(&cfg, true, 12);
    channel_config_set_dreq(&cfg, pio_get_dreq(pio2, 0, false));
    channel_config_set_chain_to(&cfg, stamp_dma);
    dma_channel_configure(trace_dma, &cfg, trace_ring, &pio2->rxf[0], 1, true);
}

static void stop_trace(void) {
    dma_channel_abort(trace_dma);
    dma_channel_abort(stamp_dma);
}

// Index after the newest complete pair, and the number of valid pairs.
static uint trace_head(void) {
    return ((uintptr_t)dma_hw->ch[stamp_dma].write_addr - (uintptr_t)stamp_ring) / 4 % RING;
}

static uint trace_end(uint *valid) {
    uint end = trace_head();
    uint n = 0;
    for (uint i = 0; i < RING; ++i) n += trace_ring[i] != EMPTY && stamp_ring[i] != EMPTY;
    *valid = n;
    return end;
}

// The observer records the address of the first read in each /CS burst.
// Requests are explicit, so ROM accesses outside the two reserved addresses
// neither start a frame nor change the indicated target rate.
enum { TIMING_BINS = 256, TIMING_SHIFT = 7 };
typedef struct {
    uint32_t bins[TIMING_BINS], maximum, sequence;
} FrameTiming;

static bool island_stability_demo, timing_running;
static uint32_t timing_count;
static FrameTiming draw_timing, publish_timing;
#define TIMING_REPORT ((volatile IslandTimingReport *)(rom + ISLAND_TIMING_OUTPUT))

static void timing_sample(FrameTiming *timing, uint32_t us, unsigned sequence) {
    ++timing->bins[MIN(us >> TIMING_SHIFT, TIMING_BINS - 1)];
    if (us > timing->maximum) {
        timing->maximum = us;
        timing->sequence = sequence;
    }
}

static uint32_t timing_percentile(const FrameTiming *timing) {
    if (!timing_count) return 0;
    uint32_t rank = timing_count - timing_count / 1000;
    for (unsigned i = 0; i < TIMING_BINS - 1; ++i) {
        if (rank <= timing->bins[i]) return ((i + 1) << TIMING_SHIFT) - 1;
        rank -= timing->bins[i];
    }
    return UINT32_MAX;  // Percentile reached the open-ended final bin.
}

static void timing_end(void) {
    if (!timing_running) return;
    timing_running = false;
    TIMING_REPORT->count = timing_count;
    TIMING_REPORT->draw_max = draw_timing.maximum;
    TIMING_REPORT->draw_seq = draw_timing.sequence;
    TIMING_REPORT->draw_p999 = timing_percentile(&draw_timing);
    TIMING_REPORT->publish_max = publish_timing.maximum;
    TIMING_REPORT->publish_seq = publish_timing.sequence;
    TIMING_REPORT->publish_p999 = timing_percentile(&publish_timing);
    TIMING_REPORT->sys_khz = clock_get_hz(clk_sys) / 1000;
    __dmb();
    TIMING_REPORT->ready = ISLAND_TIMING_READY;
}

static unsigned island_request(uint *cursor) {
    uint end = trace_head();
    unsigned rate = 0;
    while (*cursor != end) {
        uint32_t address = trace_ring[*cursor];
#ifdef NEON_VELOCITY
        unsigned command = address - NEON_REQUEST / 2;
        if (command < 1024 * (NEON_STEP / 2) && command % (NEON_STEP / 2) == 0) {
            neon_buttons = command / (NEON_STEP / 2);
            rate = 60;
        }
#endif
        if (address == ISLAND_REQUEST_30 / 2) rate = 30;
        if (address == ISLAND_REQUEST_60 / 2) rate = 60;
        if (island_fixed_dma_demo || island_dma_sweep_demo) {
            if (address == ISLAND_FIXED_DMA_ON / 2) island_gated_dma_set_enabled(true);
            if (address == ISLAND_FIXED_DMA_OFF / 2) island_gated_dma_set_enabled(false);
        }
        if (island_headroom_demo && address >= ISLAND_HEADROOM_REQUEST / 2) {
            unsigned offset = address - ISLAND_HEADROOM_REQUEST / 2;
            unsigned level = offset / (ISLAND_HEADROOM_STEP / 2);
            unsigned levels = island_dma_sweep_demo ? ISLAND_DMA_RATE_LEVELS : ISLAND_HEADROOM_LEVELS;
            if (level < levels && offset % (ISLAND_HEADROOM_STEP / 2) == 0)
                island_work_set_level(level);
        }
        if (island_draw_sweep_demo && address >= ISLAND_DRAW_REQUEST / 2) {
            unsigned offset = address - ISLAND_DRAW_REQUEST / 2;
            unsigned level = offset / (ISLAND_HEADROOM_STEP / 2);
            if (level < ISLAND_DRAW_LEVELS && offset % (ISLAND_HEADROOM_STEP / 2) == 0) {
                island_draw_level = level;
                island_draw_frame = 0;
            }
        }
        if (island_stability_demo && address == ISLAND_TIMING_BEGIN / 2 && !timing_running) {
            TIMING_REPORT->ready = 0;
            timing_count = 0;
            memset(&draw_timing, 0, sizeof draw_timing);
            memset(&publish_timing, 0, sizeof publish_timing);
            timing_running = true;
        }
        if (island_stability_demo && address == ISLAND_TIMING_END / 2) {
            timing_end();
            rate = 0;
        }
        *cursor = (*cursor + 1) % RING;
    }
    return rate;
}

// At 300 MHz the boot ROM's flash timing would be too fast. Keep the serial
// clock at clk_sys/4 = 75 MHz and the read delay at the same 6.7 ns as the
// SDK default at 150 MHz. Runs from SRAM because it changes XIP timing.
static void __no_inline_not_in_flash_func(set_flash_timing)(void) {
    uint32_t t = qmi_hw->m[0].timing;
    t &= ~(QMI_M0_TIMING_CLKDIV_BITS | QMI_M0_TIMING_RXDELAY_BITS);
    t |= 4u << QMI_M0_TIMING_CLKDIV_LSB | 4u << QMI_M0_TIMING_RXDELAY_LSB;
    qmi_hw->m[0].timing = t;
    __dsb();
}

// Re-entering XIP after programming restores the boot ROM timing; replace it
// before any flash-resident code runs again.
static void __no_inline_not_in_flash_func(program_log)(uint32_t offset, const void *data, size_t len) {
    uint32_t irq = save_and_disable_interrupts();
    flash_range_program(offset, data, len);
    set_flash_timing();
    restore_interrupts(irq);
}

// Large ROM: EBh quad read in continuous mode (address, mode bits A0h and
// dummy cycles, no command byte) at 75 MHz, COOLDOWN 3 (the chip select
// stays low for 640 ns, so the read the cart issues at each /RD rise only
// continues the transfer) and no page break: the setting that passed the
// bench `xip` command, back-to-back bursts included, at WS2 8/8.
// Runs from SRAM with the boot ROM functions looked up first: while XIP is
// off, nothing may be fetched from the flash (the compiler may outline the
// SDK's inline rom_* wrappers into flash).
static void __no_inline_not_in_flash_func(set_flash_continuous)(void) {
    rom_connect_internal_flash_fn connect = rom_func_lookup_inline(ROM_FUNC_CONNECT_INTERNAL_FLASH);
    rom_flash_exit_xip_fn exit_xip = rom_func_lookup_inline(ROM_FUNC_FLASH_EXIT_XIP);
    rom_flash_flush_cache_fn flush = rom_func_lookup_inline(ROM_FUNC_FLASH_FLUSH_CACHE);
    rom_flash_select_xip_read_mode_fn select = rom_func_lookup_inline(ROM_FUNC_FLASH_SELECT_XIP_READ_MODE);
    uint32_t irq = save_and_disable_interrupts();
    connect();
    exit_xip();
    flush();
    select(BOOTROM_XIP_MODE_EBH_QUAD, 4);
    pads_qspi_hw->io[0] = 2u << PADS_QSPI_GPIO_QSPI_SCLK_DRIVE_LSB | PADS_QSPI_GPIO_QSPI_SCLK_SLEWFAST_BITS;
    for (uint i = 1; i <= 4; ++i) hw_clear_bits(&pads_qspi_hw->io[i], PADS_QSPI_GPIO_QSPI_SD0_SCHMITT_BITS);
    uint32_t t = qmi_hw->m[0].timing & ~(QMI_M0_TIMING_CLKDIV_BITS | QMI_M0_TIMING_RXDELAY_BITS |
                                         QMI_M0_TIMING_COOLDOWN_BITS | QMI_M0_TIMING_PAGEBREAK_BITS);
    qmi_hw->m[0].timing = t | 4u << QMI_M0_TIMING_CLKDIV_LSB | 3u << QMI_M0_TIMING_RXDELAY_LSB |
                          3u << QMI_M0_TIMING_COOLDOWN_LSB;
    uint32_t f = QMI_M0_RFMT_PREFIX_WIDTH_VALUE_S << QMI_M0_RFMT_PREFIX_WIDTH_LSB |
                 QMI_M0_RFMT_ADDR_WIDTH_VALUE_Q << QMI_M0_RFMT_ADDR_WIDTH_LSB |
                 QMI_M0_RFMT_SUFFIX_WIDTH_VALUE_Q << QMI_M0_RFMT_SUFFIX_WIDTH_LSB |
                 QMI_M0_RFMT_DUMMY_WIDTH_VALUE_Q << QMI_M0_RFMT_DUMMY_WIDTH_LSB |
                 QMI_M0_RFMT_DATA_WIDTH_VALUE_Q << QMI_M0_RFMT_DATA_WIDTH_LSB |
                 QMI_M0_RFMT_PREFIX_LEN_VALUE_8 << QMI_M0_RFMT_PREFIX_LEN_LSB |
                 QMI_M0_RFMT_SUFFIX_LEN_VALUE_8 << QMI_M0_RFMT_SUFFIX_LEN_LSB |
                 4u << QMI_M0_RFMT_DUMMY_LEN_LSB;
    qmi_hw->m[0].rcmd = 0xebu << QMI_M0_RCMD_PREFIX_LSB | 0xa0u << QMI_M0_RCMD_SUFFIX_LSB;
    qmi_hw->m[0].rfmt = f;
    (void)*(volatile uint32_t *)XIP_NOCACHE_NOALLOC_BASE;  // one EBh enters continuous mode
    qmi_hw->m[0].rfmt = f & ~QMI_M0_RFMT_PREFIX_LEN_BITS;
    flush();
    restore_interrupts(irq);
}

static void raise_clock(void) {
    set_flash_timing();
    vreg_set_voltage(VREG_VOLTAGE_1_20);
    busy_wait_us_32(2000);
    hard_assert(set_sys_clock_khz(CART_SYS_KHZ, false));
}

// While /CS is high, core1 presents the word at the address on the bus so the
// first word of a burst is valid early. The DMA reply to the latched request
// (PIO1) always lands after any late core1 write, so it has the final say.
static inline __attribute__((always_inline)) void prefetch_loop(bool measure) {
    uint prepared = UINT32_MAX;
    uint32_t count = 0, cycles = 0, sequence = 0;
    for (;;) {
        if (!gpio_get(CS)) continue;
        uint index = (uint)(gpio_get_all64() >> AD) & (ROM_SIZE / 2 - 1);
        if (index == prepared || !gpio_get(CS)) continue;
        uint32_t start = 0;
        if (measure) {
            start = sio_hw->mtime;
            __compiler_memory_barrier();
        }
        pio0->txf[1] = ((const uint16_t *)rom)[index];
        if (measure) {
            cycles += sio_hw->mtime - start;
            // Batch the cross-core SRAM writes, after feeding the FIFO.
            if ((++count & 15) == 0) {
                island_prefetch_stats.sequence = ++sequence;
                __dmb();
                island_prefetch_stats.count = count;
                island_prefetch_stats.cycles = cycles;
                __dmb();
                island_prefetch_stats.sequence = ++sequence;
            }
        }
        prepared = index;
    }
}

static void __not_in_flash_func(prefetch_idle)(void) {
    prefetch_loop(false);
}

static void __not_in_flash_func(prefetch_measured)(void) {
    prefetch_loop(true);
}

static inline __attribute__((always_inline)) void run_headroom(bool sram, unsigned scratch_offset, bool fixed_dma) {
    uint prepared = UINT32_MAX;
    uint32_t polls = 0, count = 0, cycles = 0, sequence = 0;
    uint32_t work = 0, work_cycles = 0, state = 1;
    unsigned index_work = 0;
    volatile uint32_t *scratch = (volatile uint32_t *)(rom + scratch_offset);
    enum { SCRATCH_WORDS = ISLAND_SRAM_WORK_BYTES / sizeof(uint32_t) };
    for (;;) {
        if (gpio_get(CS)) {
            uint index = (uint)(gpio_get_all64() >> AD) & (ROM_SIZE / 2 - 1);
            if (index != prepared && gpio_get(CS)) {
                uint32_t start = sio_hw->mtime;
                __compiler_memory_barrier();
                pio0->txf[1] = ((const uint16_t *)rom)[index];
                cycles += sio_hw->mtime - start;
                ++count;
                prepared = index;
            }
        }
        unsigned level = island_work_level;
        if (level) {
            unsigned rounds = fixed_dma ? (512u << (level - 1)) : (1u << (2 * level - 1));
            uint32_t start = sio_hw->mtime;
            unsigned remaining = rounds;
            if (sram) {
                // Follow consecutive words across the four striped banks.
                // Volatile accesses guarantee a 32-bit load and store per round.
                do {
                    uint32_t value = scratch[index_work];
                    scratch[index_work] = value + 1;
                    index_work = (index_work + 1) & (SCRATCH_WORDS - 1);
                } while (--remaining);
            } else {
                // One round is a dependent multiply/add, decrement and branch.
                __asm__ volatile(
                    "1: mla %[state], %[state], %[factor], %[bias]\n"
                    "subs %[remaining], %[remaining], #1\n"
                    "bne 1b"
                    : [state] "+&r"(state), [remaining] "+&r"(remaining)
                    : [factor] "r"(1664525u), [bias] "r"(1013904223u)
                    : "cc", "memory");
            }
            work_cycles += sio_hw->mtime - start;
            work += rounds;
        }
        if ((++polls & 255) == 0) {
            island_prefetch_stats.sequence = ++sequence;
            __dmb();
            island_prefetch_stats.count = count;
            island_prefetch_stats.cycles = cycles;
            island_prefetch_stats.work_rounds = work;
            island_prefetch_stats.work_cycles = work_cycles;
            __dmb();
            island_prefetch_stats.sequence = ++sequence;
        }
    }
}

static void __not_in_flash_func(prefetch_headroom)(void) {
    run_headroom(false, 0, false);
}

static void __not_in_flash_func(prefetch_sram)(void) {
    run_headroom(true, ISLAND_SRAM_WORK_OFFSET, false);
}

static void __not_in_flash_func(prefetch_combined)(void) {
    run_headroom(true, ISLAND_COMBINED_CPU_OFFSET, false);
}

static void __not_in_flash_func(prefetch_fixed_dma)(void) {
    run_headroom(true, ISLAND_COMBINED_CPU_OFFSET, true);
}

static uint observer_offset;

// The test ROM's end marker stops the burst log. A ROM from the slot may read
// 0x1f00 as ordinary data, so there the log keeps running (Y never matches a
// 24-bit address).
static uint32_t log_marker(void) {
    return rom_from_slot ? UINT32_MAX : MARKER;
}

// After a marker PIO2 parks in its stop loop; resume at select with `marker`
// in Y.
static void restart_observer(uint32_t marker) {
    pio_sm_restart(pio2, 0);
    seed_register(pio2, 0, pio_y, marker);
    pio_interrupt_clear(pio2, 0);
    pio_interrupt_clear(pio2, 1);
    pio_sm_exec(pio2, 0, pio_encode_jmp(observer_offset + cart_observe_wrap_target));
}

// PIO1 SM0 answers from SRAM; with `gated` it leaves the flash part of a
// large ROM to PIO2. Both programs have .origin 0.
static void load_address_program(bool gated) {
    const pio_program_t *program = gated ? &cart_address_sram_program : &cart_address_program;
    uint offset = pio_add_program(pio1, program);
    pio_sm_config cfg = gated ? cart_address_sram_program_get_default_config(offset)
                              : cart_address_program_get_default_config(offset);
    sm_config_set_in_pins(&cfg, AD);
    sm_config_set_jmp_pin(&cfg, CS);
    sm_config_set_in_shift(&cfg, false, true, ROM_BITS);
    sm_config_set_out_shift(&cfg, true, false, 32);
    hard_assert(pio_sm_init(pio1, 0, offset + (gated ? cart_address_sram_wrap_target
                                                      : cart_address_wrap_target), &cfg) == PICO_OK);
    seed_register(pio1, 0, pio_x, (uintptr_t)rom >> ROM_BITS);
}

// Address request (pointer) and data channels: each request word from the
// PIO RX FIFO becomes the read address of one 16-bit copy into PIO0's TX FIFO.
static void chain_dma(PIO pio) {
    int pointer = dma_claim_unused_channel(true);
    int data = dma_claim_unused_channel(true);
    dma_channel_config dc = dma_channel_get_default_config(data);
    channel_config_set_transfer_data_size(&dc, DMA_SIZE_16);
    channel_config_set_read_increment(&dc, false);
    channel_config_set_high_priority(&dc, true);
    channel_config_set_dreq(&dc, pio_get_dreq(pio0, 1, true));
    channel_config_set_chain_to(&dc, pointer);
    dma_channel_configure(data, &dc, &pio0->txf[1], rom, 1, false);

    dc = dma_channel_get_default_config(pointer);
    channel_config_set_read_increment(&dc, false);
    channel_config_set_high_priority(&dc, true);
    channel_config_set_dreq(&dc, pio_get_dreq(pio, 0, false));
    dma_channel_configure(pointer, &dc, &dma_hw->ch[data].al3_read_addr_trig, &pio->rxf[0], 1, true);
}

// Large ROM, flash part: PIO2 SM0 and its own DMA pair. The SM is left
// disabled. Needs set_flash_continuous() and PIO2 instruction memory free.
// The flash window is twice the ROM: past the last word the read the cart
// issues at each /RD rise stays sequential, so the flash only continues its
// transfer. Wrapping to the ROM start instead took a new transfer (about
// 300 ns) that held up the DMA, and the SRAM code fetch right after the last
// word came too late on the DS. For 512 KiB and 1 MiB make_slot.py writes
// the ROM twice, so the window still mirrors the ROM; above that the second
// half is whatever the flash holds.
static void init_flash_path(void) {
#if defined(DUAL_XIP_BENCH) || defined(DUAL_CART)
    uint bits = 23;
    const uint entry = cart_address_dual_offset_select;
    uint offset = pio_add_program(pio2, &cart_address_dual_program);
    pio_sm_config cfg = cart_address_dual_program_get_default_config(offset);
#elif defined(U7_CART)
    uint bits = 23;
    const uint entry = cart_address_u7_wrap_target;
    uint offset = pio_add_program(pio2, &cart_address_u7_program);
    pio_sm_config cfg = cart_address_u7_program_get_default_config(offset);
#else
    const uint entry = cart_address_flash_wrap_target;
    uint bits = large_bits - (large_window == 1);  // halfword index width of the window
    uint16_t code[32];
    pio_program_t program = cart_address_flash_program;
    memcpy(code, program.instructions, program.length * sizeof code[0]);
    for (uint i = 0; i < program.length; ++i) {
        if (code[i] == pio_encode_in(pio_osr, 19)) code[i] = pio_encode_in(pio_osr, bits);
    }
    program.instructions = code;
    uint offset = pio_add_program(pio2, &program);
    pio_sm_config cfg = cart_address_flash_program_get_default_config(offset);
#endif
    sm_config_set_in_pins(&cfg, AD);
    sm_config_set_jmp_pin(&cfg, CS);
    sm_config_set_in_shift(&cfg, false, true, bits + 1);
    sm_config_set_out_shift(&cfg, true, false, 32);
    hard_assert(pio_sm_init(pio2, 0, offset + entry, &cfg) == PICO_OK);
    seed_register(pio2, 0, pio_x, (XIP_NOCACHE_NOALLOC_BASE + large_virt) >> (bits + 1));
    chain_dma(pio2);
}

#ifdef U7_CART
// The firmware executes in SRAM. Keep U6 available for reboot and logging.
#if defined(DUAL_XIP_BENCH) || defined(DUAL_CART)
static void configure_dual(void) {
    rom_bytes = 30u << 20;
    qmi_hw->m[0].timing = qmi_hw->m[1].timing;
    qmi_hw->m[0].rfmt = qmi_hw->m[1].rfmt;
    qmi_hw->m[0].rcmd = qmi_hw->m[1].rcmd;
    // The CS0 window starts at physical 1 MiB. CS1 stays identity mapped.
    large_layout = LAYOUT_BIG;
    large_phys = 1u << 20;
    rom_pick = "U7+U6";
}
#endif

static void select_u7(void) {
    rom_pick = "U7";
    rom_bytes = 0x1000000;
    large_phys = large_virt = 0x1000000;
    large_bits = 23;
    rom_from_slot = true;
    gpio_pull_up(WEACT_STUDIO_RP2350B_PSRAM_CS_PIN);
    gpio_set_function(WEACT_STUDIO_RP2350B_PSRAM_CS_PIN, GPIO_FUNC_XIP_CS1);
    pads_qspi_hw->io[0] = 2u << PADS_QSPI_GPIO_QSPI_SCLK_DRIVE_LSB |
                          PADS_QSPI_GPIO_QSPI_SCLK_SLEWFAST_BITS;
    for (uint i = 1; i <= 4; ++i)
        hw_clear_bits(&pads_qspi_hw->io[i], PADS_QSPI_GPIO_QSPI_SD0_SCHMITT_BITS);
    qmi_hw->m[1].timing = (3u << QMI_M1_TIMING_COOLDOWN_LSB) |
                          (4u << QMI_M1_TIMING_RXDELAY_LSB) | 4u;
    qmi_hw->m[1].rcmd = 0xeb;
    qmi_hw->m[1].rfmt = QMI_M1_RFMT_RESET |
        QMI_M1_RFMT_ADDR_WIDTH_VALUE_Q << QMI_M1_RFMT_ADDR_WIDTH_LSB |
        QMI_M1_RFMT_SUFFIX_WIDTH_VALUE_Q << QMI_M1_RFMT_SUFFIX_WIDTH_LSB |
        QMI_M1_RFMT_DUMMY_WIDTH_VALUE_Q << QMI_M1_RFMT_DUMMY_WIDTH_LSB |
        QMI_M1_RFMT_DATA_WIDTH_VALUE_Q << QMI_M1_RFMT_DATA_WIDTH_LSB |
        QMI_M1_RFMT_SUFFIX_LEN_VALUE_8 << QMI_M1_RFMT_SUFFIX_LEN_LSB |
        QMI_M1_RFMT_DUMMY_LEN_VALUE_16 << QMI_M1_RFMT_DUMMY_LEN_LSB;
    __dsb();
}
#endif

static void init_bus(void) {
#ifdef CART_TIMING_BENCH
    memcpy(rom, test_rom, CODE_SIZE);
    fill_test_data();
#else
#ifdef U7_CART
    select_u7();
    large_rom = true;
#else
    uint pick = end_record_pick();
    if (pick == PICK_OLD_RULES) {
        rom_bytes = large_size();
        large_rom = rom_bytes > ROM_SIZE;
        rom_from_slot = large_rom || slot_valid();
    } else {
        large_rom = pick == PICK_BIG;
        rom_from_slot = large_rom;
    }
#endif
    memcpy(rom, large_rom ? LARGE_IMAGE : rom_from_slot ? ROM_SLOT : test_rom, sizeof rom);
    water_demo = rom_from_slot && !large_rom &&
                 memcmp(rom + 0xa0, WATER_HEADER_ID, sizeof WATER_HEADER_ID - 1) == 0;
#ifdef NEON_VELOCITY
    island_wide_demo = rom_from_slot && !large_rom && !memcmp(rom + 0xa0, NEON_ID, 16);
    island_demo = island_profile_demo = island_wide_demo;
    if (island_demo) memset(rom + ISLAND_CONTROL_OFFSET, 0, sizeof(IslandControl));
#else
    island_demo = rom_from_slot && !large_rom &&
                   memcmp(rom + 0xa0, ISLAND_HEADER_ID, sizeof ISLAND_HEADER_ID - 1) == 0;
    island_load_demo = rom_from_slot && !large_rom &&
                        memcmp(rom + 0xa0, ISLAND_LOAD_HEADER_ID, sizeof ISLAND_LOAD_HEADER_ID - 1) == 0;
    island_profile_demo = rom_from_slot && !large_rom &&
                          memcmp(rom + 0xa0, ISLAND_PROFILE_HEADER_ID, sizeof ISLAND_PROFILE_HEADER_ID - 1) == 0;
    island_wide_demo = rom_from_slot && !large_rom &&
                       memcmp(rom + 0xa0, ISLAND_WIDE_HEADER_ID, sizeof ISLAND_WIDE_HEADER_ID - 1) == 0;
    island_profile_demo |= island_wide_demo;
    island_demo |= island_load_demo || island_profile_demo;
    island_sram_demo = island_wide_demo && rom[0xbc] == ISLAND_SRAM_ROM_VERSION;
    island_stability_demo = island_wide_demo && rom[0xbc] == ISLAND_STABILITY_ROM_VERSION;
    island_draw_sweep_demo = island_stability_demo ||
                            (island_wide_demo && rom[0xbc] == ISLAND_DRAW_SWEEP_ROM_VERSION);
    if (island_stability_demo) TIMING_REPORT->ready = 0;
    island_fixed_dma_demo = island_draw_sweep_demo ||
                            (island_wide_demo && rom[0xbc] == ISLAND_FIXED_DMA_ROM_VERSION);
    island_combined_demo = island_fixed_dma_demo ||
                           (island_wide_demo && rom[0xbc] == ISLAND_COMBINED_ROM_VERSION);
    island_dma_sweep_demo = island_wide_demo &&
                            (rom[0xbc] == ISLAND_DMA_SWEEP_ROM_VERSION ||
                             rom[0xbc] == ISLAND_DMA_BOUNDARY_ROM_VERSION);
    island_dma_demo = island_combined_demo || island_dma_sweep_demo || (island_wide_demo && rom[0xbc] == ISLAND_DMA_ROM_VERSION);
    island_headroom_demo = island_sram_demo || island_dma_demo ||
                           (island_wide_demo && rom[0xbc] == ISLAND_HEADROOM_ROM_VERSION);
    island_metrics_demo = island_headroom_demo || (island_wide_demo && rom[0xbc] == ISLAND_METRICS_ROM_VERSION);
    bool island_boat_demo = island_metrics_demo || (island_wide_demo && rom[0xbc] == ISLAND_BOAT_ROM_VERSION);
    island_textured_demo = island_boat_demo || (island_wide_demo && rom[0xbc] == ISLAND_TEXTURED_ROM_VERSION);
    if (island_demo) {
        memset(rom + ISLAND_CONTROL_OFFSET, 0, sizeof(IslandControl));
        IslandScene scene = island_wide_demo && rom[0xbc] == ISLAND_DENSE_ROM_VERSION ?
                            ISLAND_DENSE : ISLAND_COARSE;
        if (island_textured_demo) scene = ISLAND_TEXTURED;
        if (island_boat_demo) scene = ISLAND_BOAT;
        island_init(scene);
    }
#endif
    if (island_metrics_demo) memset(rom + ISLAND_BUS_STATS_OFFSET, 0, sizeof(IslandBusStats));
    if (island_sram_demo) memset(rom + ISLAND_SRAM_WORK_OFFSET, 0, ISLAND_SRAM_WORK_BYTES);
    if (island_combined_demo) memset(rom + ISLAND_COMBINED_CPU_OFFSET, 0, ISLAND_SRAM_WORK_BYTES);
    if (island_dma_demo) {
        memset(rom + ISLAND_SRAM_WORK_OFFSET, 0x9d, ISLAND_SRAM_WORK_BYTES);
        memset(rom + ISLAND_DMA_WORK_DEST, 0, sizeof(uint32_t));
    }
    if (large_rom) {
#ifndef U7_CART
        set_flash_continuous();
#endif
#ifdef DUAL_CART
        configure_dual();
#endif
        map_large_window();
    }
#endif
    for (uint pin = CS; pin <= 47; ++pin) {
        if (pin == 23) continue;  // WeAct USER button
        gpio_init(pin);
        if (pin <= WR) gpio_pull_up(pin);
        else gpio_disable_pulls(pin);
        pio_gpio_init(pio0, pin);
    }
    // AD0-15 output drive (build option). 12 mA with fast slew raised the
    // error count on the DS, so the default is the pad reset value: 4 mA, slow.
    for (uint pin = AD; pin < AD + 16; ++pin) {
        gpio_set_drive_strength(pin, CART_AD_DRIVE);
        gpio_set_slew_rate(pin, CART_AD_SLEW_FAST ? GPIO_SLEW_RATE_FAST : GPIO_SLEW_RATE_SLOW);
    }
    for (uint n = 0; n < 3; ++n) {
        hard_assert(pio_set_gpio_base(pio_get_instance(n), 16) == PICO_OK);
    }
    uint offset = pio_add_program(pio0, &enable_program);
    pio_sm_config cfg = enable_config(offset);
    sm_config_set_in_pins(&cfg, CS);
    sm_config_set_out_pins(&cfg, AD, 16);
    sm_config_set_out_shift(&cfg, true, false, 32);
#ifdef CART_TIMING_BENCH
    sm_config_set_out_pins(&cfg, AD - 1, 17);
#endif
    hard_assert(pio_sm_init(pio0, 0, offset + enable_wrap_target, &cfg) == PICO_OK);

#ifdef CART_TIMING_BENCH
    // GP23 is an active-low output-enable witness on the detached bench fixture.
    // INSTR_MEM is write-only: find the instructions in the program image.
    for (uint i = 0; i < enable_program.length; ++i) {
        if (enable_program.instructions[i] == pio_encode_out(pio_pindirs, 16))
            pio0->instr_mem[offset + i] = pio_encode_out(pio_pindirs, 17);
    }
    pio_gpio_init(pio0, AD - 1);
    gpio_pull_up(AD - 1);
    pio_sm_set_pins_with_mask64(pio0, 0, 0, 1ull << (AD - 1));
#endif

    offset = pio_add_program(pio0, &cart_data_program);
    cfg = cart_data_program_get_default_config(offset);
    sm_config_set_out_pins(&cfg, AD, 16);
    sm_config_set_out_shift(&cfg, true, true, 16);
    hard_assert(pio_sm_init(pio0, 1, offset, &cfg) == PICO_OK);

    load_address_program(large_rom);
    chain_dma(pio1);
    if (large_rom) {
        // PIO2 serves the flash part instead of observing: no burst log.
        init_flash_path();
    } else {
        offset = pio_add_program(pio2, &cart_observe_program);
        cfg = cart_observe_program_get_default_config(offset);
        sm_config_set_in_pins(&cfg, CS);
        sm_config_set_out_shift(&cfg, true, false, 32);
        hard_assert(pio_sm_init(pio2, 0, offset + cart_observe_wrap_target, &cfg) == PICO_OK);
        observer_offset = offset;
        seed_register(pio2, 0, pio_y, log_marker());
    }
    // The cores must not delay the DMA that feeds the bus (SRAM, PIO FIFOs).
    busctrl_hw->priority = BUSCTRL_BUS_PRIORITY_DMA_W_BITS | BUSCTRL_BUS_PRIORITY_DMA_R_BITS;
    if (island_metrics_demo) {
        if (island_dma_demo)
            island_dma_work_start((const uint32_t *)(rom + ISLAND_SRAM_WORK_OFFSET),
                                  (uint32_t *)(rom + ISLAND_DMA_WORK_DEST), island_fixed_dma_demo || island_dma_sweep_demo,
                                  island_dma_sweep_demo);
        island_metrics_start();
        multicore_launch_core1(island_fixed_dma_demo ? prefetch_fixed_dma :
                               island_combined_demo ? prefetch_combined : island_sram_demo ? prefetch_sram :
                               island_headroom_demo && !island_dma_demo ? prefetch_headroom : prefetch_measured);
    } else {
        multicore_launch_core1(prefetch_idle);
    }
    if (!large_rom) {
        trace_dma = dma_claim_unused_channel(true);
        stamp_dma = dma_claim_unused_channel(true);
        arm_trace();
    }
    pio_set_sm_mask_enabled(pio0, 3, true);
    pio_sm_set_enabled(pio2, 0, true);
    pio_sm_set_enabled(pio1, 0, true);
    ready_us = time_us_32();
}

enum { LOG_MAGIC = 0x34414247, READY = 1, READ = 2, DRAWN = 4, USB_TEST = 8 };
typedef struct {
    uint32_t magic, flags, ready_us, snapshot_us, pairs, checksum;
} Record;
static uint32_t checksum(const Record *r) {
    return ~(r->magic ^ r->flags ^ r->ready_us ^ r->snapshot_us ^ r->pairs);
}

// Records are packed at flash-page boundaries; each takes only the pages it needs.
enum { PAGE = FLASH_PAGE_SIZE, PAIR_MAX = 1020, SLOT_MAX = 8192 };
static uint record_bytes(uint pairs) {
    uint bytes = sizeof(Record) + 4 * (2 + 2 * pairs);
    return (bytes + PAGE - 1) / PAGE * PAGE;
}

static bool read_record(uint pos, Record *r) {
    memcpy(r, LOG_FLASH + pos, sizeof *r);
    return r->magic == LOG_MAGIC && checksum(r) == r->checksum && r->pairs <= PAIR_MAX;
}

// Offset after the record at `pos`, or the next page if there is none.
static uint next_record(uint pos) {
    Record r;
    return read_record(pos, &r) ? pos + record_bytes(r.pairs) : pos + PAGE;
}

static bool erased(const uint8_t *p, uint len) {
    for (uint i = 0; i < len; ++i) if (p[i] != 0xff) return false;
    return true;
}

// One slot: the record, then up to PAIR_MAX (offset, timer) pairs, oldest
// first, and a hash. A snapshot taken while PIO2 still records may tear the
// newest pairs; the one at the marker is frozen.
static bool save_snapshot(uint32_t extra) {
    Record r = {.magic = LOG_MAGIC, .flags = READY | extra, .ready_us = ready_us,
                .snapshot_us = time_us_32()};
    uint valid, end = trace_end(&valid);
    if (valid > PAIR_MAX) valid = PAIR_MAX;
    r.pairs = valid;
    if (pio_interrupt_get(pio2, 0) || valid) r.flags |= READ;
    if (pio_interrupt_get(pio2, 1)) r.flags |= DRAWN;
    r.checksum = checksum(&r);
    static uint32_t slot[SLOT_MAX / 4];
    memset(slot, 0xff, sizeof slot);
    memcpy(slot, &r, sizeof r);
    uint32_t *body = slot + sizeof r / 4;
    uint32_t hash = body[0] = valid;
    for (uint j = 0; j < valid; ++j) {
        uint k = (end + RING - valid + j) % RING;
        body[1 + 2 * j] = trace_ring[k];
        body[2 + 2 * j] = stamp_ring[k];
        hash = (hash * 16777619u ^ body[1 + 2 * j]) * 16777619u ^ body[2 + 2 * j];
    }
    body[1 + 2 * valid] = ~hash;
    uint len = record_bytes(valid);
    for (uint i = 0; i + len <= LOG_SIZE;) {
        if (!erased(LOG_FLASH + i, len)) { i = next_record(i); continue; }
        program_log((uintptr_t)(cart_log + i) - XIP_BASE, slot, len);
        return memcmp(LOG_FLASH + i, slot, len) == 0;
    }
    return false;  // preserve old records, never erase while serving the GBA
}

static void dump_logs(void) {
    unsigned count = 0;
    for (uint i = 0; i < LOG_SIZE; i = next_record(i)) {
        Record r;
        if (!read_record(i, &r)) continue;
        printf("slot=%u source=%s ready_us=%lu snapshot_us=%lu pairs=%lu "
               "first_read=%u marker=%u\n", count,
               r.flags & USB_TEST ? "usb-test" : "standalone", (unsigned long)r.ready_us,
               (unsigned long)r.snapshot_us, (unsigned long)r.pairs,
               !!(r.flags & READ), !!(r.flags & DRAWN));
        const uint32_t *body = (const uint32_t *)(LOG_FLASH + i + sizeof r);
        uint n = body[0];
        uint32_t hash = n;
        if (n <= PAIR_MAX) {
            for (uint j = 0; j < n; ++j)
                hash = (hash * 16777619u ^ body[1 + 2 * j]) * 16777619u ^ body[2 + 2 * j];
        }
        if (n > PAIR_MAX || body[1 + 2 * n] != ~hash) {
            puts("burst trace checksum error");
        } else {
            printf("bursts[%u]=", n);  // byte offset @ timer microseconds
            for (uint j = 0; j < n; ++j)
                printf("%s%06lx@%lu", j ? "," : "", (unsigned long)body[1 + 2 * j] * 2,
                       (unsigned long)body[2 + 2 * j]);
            puts("");
        }
        ++count;
    }
    printf("END records=%u\n", count);
}

static void force_input(uint pin, bool high) {
    gpio_set_inover(pin, high ? GPIO_OVERRIDE_HIGH : GPIO_OVERRIDE_LOW);
}

// USB bench check: internal pad input overrides simulate the GBA. Actual bus
// drivers are inhibited for the entire test. This does not measure pad timing.
static bool check_burst(uint32_t halfword, unsigned length) {
    for (uint bit = 0; bit < 24; ++bit) force_input(AD + bit, (halfword >> bit) & 1);
    force_input(CS, false);
    for (uint i = 0; i < length; ++i) {
        busy_wait_us_32(5);
        force_input(RD, false);
        busy_wait_us_32(5);
        uint32_t expected;
        uint index = ((halfword + i) * 2) & (ROM_SIZE - 1);
        expected = rom[index] | ((uint32_t)rom[index + 1] << 8);
        uint32_t actual = (pio0->dbg_padout >> (AD - 16)) & 0xffff;
        uint32_t enabled = (pio0->dbg_padoe >> (AD - 16)) & 0xffff;
        force_input(RD, true);
        if (actual != expected || enabled != 0xffff) {
            printf("FAIL offset=%lx got=%04lx expected=%04lx oe=%04lx\n",
                   (unsigned long)(halfword + i) * 2, (unsigned long)actual,
                   (unsigned long)expected, (unsigned long)enabled);
            return false;
        }
    }
    force_input(CS, true);
    busy_wait_us_32(5);
    return !(pio0->dbg_padoe & (0xffffu << (AD - 16)));
}

static bool usb_test(void) {
    for (uint i = AD; i < AD + 16; ++i) gpio_set_oeover(i, GPIO_OVERRIDE_LOW);
    force_input(CS, true);
    force_input(RD, true);
    force_input(WR, true);
    busy_wait_us_32(10);
    stop_trace();
    pio_sm_clear_fifos(pio2, 0);
    restart_observer(MARKER);  // the self-test always checks the marker
    arm_trace();
    pio_interrupt_clear(pio2, 0);
    pio_interrupt_clear(pio2, 1);
    bool ok = check_burst(0, 4) && check_burst(0x63, 4) &&
              check_burst(0xffffff, 4) && check_burst(MARKER, 1) &&
              pio_interrupt_get(pio2, 1);
    busy_wait_us_32(10);
    uint valid, end = trace_end(&valid);
    ok = ok && valid == 4 && end == 4 &&
         trace_ring[0] == 0 && trace_ring[1] == 0x63 &&
         trace_ring[2] == 0xffffff && trace_ring[3] == MARKER &&
         stamp_ring[0] <= stamp_ring[3] && stamp_ring[3] - stamp_ring[0] < 1000;
    if (water_demo && ok) ok = check_burst(WATER_OFFSET / 2, sizeof(WaterFrame) / 2);
    if (island_demo && ok) {
        const IslandControl *control = (const IslandControl *)(rom + ISLAND_CONTROL_OFFSET);
        unsigned offset = island_frame_offset(control->sequence, island_wide_demo);
        unsigned bytes = island_load_demo ? sizeof(IslandLoadFrame) : sizeof(IslandFrame);
        if (island_profile_demo) bytes = sizeof(IslandProfileFrame);
        if (island_wide_demo) bytes = sizeof(IslandWideFrame);
        ok = check_burst(ISLAND_CONTROL_OFFSET / 2, sizeof *control / 2) &&
             check_burst(offset / 2, bytes / 2);
    }
    if (island_profile_demo && ok) {
        stop_trace();
        pio_sm_clear_fifos(pio2, 0);
        restart_observer(UINT32_MAX);
        arm_trace();
        uint cursor = 0;
        ok = check_burst(ISLAND_REQUEST_30 / 2, 1) && island_request(&cursor) == 30 &&
             check_burst(ISLAND_REQUEST_60 / 2, 1) && island_request(&cursor) == 60 &&
             island_request(&cursor) == 0;
#ifdef NEON_VELOCITY
        unsigned saved_buttons = neon_buttons;
        ok = ok && check_burst((NEON_REQUEST + 0x325 * NEON_STEP) / 2, 1) &&
             island_request(&cursor) == 60 && neon_buttons == 0x325;
        neon_buttons = saved_buttons;
#endif
        if (island_draw_sweep_demo && ok) {
            ok = check_burst((ISLAND_DRAW_REQUEST + 8 * ISLAND_HEADROOM_STEP) / 2, 1);
            (void)island_request(&cursor);
            ok = ok && island_draw_level == 8;
            bool reset = check_burst(ISLAND_DRAW_REQUEST / 2, 1);
            (void)island_request(&cursor);
            ok = ok && reset && island_draw_level == 0;
        }
        if (island_headroom_demo && ok) {
            uint32_t previous_level = island_work_level;
            bool gated_dma = island_fixed_dma_demo || island_dma_sweep_demo;
            bool previous_dma = gated_dma && island_gated_dma_set_enabled(true);
            unsigned test_level = island_dma_sweep_demo ? 1 : island_dma_demo && !island_combined_demo ? ISLAND_HEADROOM_LEVELS - 1 : 3;
            uint32_t rounds = island_prefetch_stats.work_rounds;
            uint32_t dma_count = island_dma_demo ? island_dma_work_count() : 0;
            unsigned cpu_offset = island_combined_demo ? ISLAND_COMBINED_CPU_OFFSET : ISLAND_SRAM_WORK_OFFSET;
            const volatile uint32_t *scratch = (const volatile uint32_t *)(rom + cpu_offset);
            bool cpu_sram = island_sram_demo || island_combined_demo;
            uint32_t scratch_before = cpu_sram ? *scratch : 0;
            ok = check_burst((ISLAND_HEADROOM_REQUEST + test_level * ISLAND_HEADROOM_STEP) / 2, 1);
            (void)island_request(&cursor);
            // At 2,048 SRAM pairs per poll, publishing 256 polls can take
            // longer than the legacy self-test's 3 ms wait.
            if (island_fixed_dma_demo) {
                uint32_t start = time_us_32();
                while (island_prefetch_stats.work_rounds == rounds &&
                       time_us_32() - start < 50000) tight_loop_contents();
            } else {
                busy_wait_us_32(3000);
            }
            ok = ok && island_work_level == test_level;
            if (island_dma_demo) {
                const volatile uint32_t *dest = (const volatile uint32_t *)(rom + ISLAND_DMA_WORK_DEST);
                ok = ok && island_dma_work_count() != dma_count && *dest == 0x9d9d9d9du &&
                     check_burst(ISLAND_CONTROL_OFFSET / 2, sizeof(IslandControl) / 2);
            } else {
                ok = ok && island_prefetch_stats.work_rounds != rounds;
            }
            if (cpu_sram) ok = ok && island_prefetch_stats.work_rounds != rounds && *scratch != scratch_before;
            island_work_set_level(previous_level);
            if (gated_dma) island_gated_dma_set_enabled(previous_dma);
        }
    }
    if (island_metrics_demo && ok) {
        ok = check_burst(ISLAND_BUS_STATS_OFFSET / 2, sizeof(IslandBusStats) / 2);
        // With the real data drivers inhibited and /CS high, vary the
        // address to exercise core 1's timed prefetch writes on hardware.
        uint32_t count = island_prefetch_stats.count;
        uint32_t cycles = island_prefetch_stats.cycles;
        unsigned addresses = island_headroom_demo ? 512 : 32;
        for (unsigned address = 0; address < addresses; ++address) {
            for (unsigned bit = 0; bit < 5; ++bit) force_input(AD + bit, (address >> bit) & 1);
            busy_wait_us_32(5);
        }
        ok = ok && island_prefetch_stats.count - count >= 16 &&
             island_prefetch_stats.cycles != cycles;
    }

    force_input(RD, true);
    force_input(CS, true);
    busy_wait_us_32(10);
    for (uint i = CS; i <= 47; ++i) {
        if (i != 23) gpio_set_inover(i, GPIO_OVERRIDE_NORMAL);
    }
    for (uint i = AD; i < AD + 16; ++i) gpio_set_oeover(i, GPIO_OVERRIDE_NORMAL);
    return ok;
}

#ifdef CART_TIMING_BENCH
#include "timing_bench.h"
#else
static void __no_inline_not_in_flash_func(park_core0)(void) {
    (void)save_and_disable_interrupts();
    for (;;) __wfe();
}

// A signed periodic wave with a parabolic quarter-wave approximation.
static int water_wave(unsigned phase) {
    unsigned half = phase & 127;
    int magnitude = (int)(half * (128 - half));
    return (phase & 128) ? -magnitude : magnitude;
}

static void publish_water_frame(unsigned frame) {
    uint16_t scroll[WATER_LINES];
    for (unsigned y = 0; y < WATER_LINES; ++y) {
        unsigned depth = y < WATER_HORIZON ? 0 : y - WATER_HORIZON;
        int waves = 2 * water_wave(5 * depth - 3 * frame) +
                    water_wave(13 * depth + 5 * frame);
        // The waves are small at the horizon and grow toward the foreground.
        scroll[y] = (uint16_t)(WATER_CENTER + ((int)depth * waves >> 17));
    }
    uint16_t checksum = water_checksum(scroll);
    volatile WaterFrame *out = (volatile WaterFrame *)(rom + WATER_OFFSET);
    uint16_t sequence = (uint16_t)(2 * frame);
    out->sequence = sequence | 1;
    __dmb();
    out->magic = WATER_MAGIC;
    for (unsigned y = 0; y < WATER_LINES; ++y) out->scroll[y] = scroll[y];
    out->checksum = checksum;
    __dmb();
    out->sequence = sequence;
}

static IslandFrameHeader *island_frame(unsigned sequence) {
    return (IslandFrameHeader *)(rom + island_frame_offset(sequence, island_wide_demo));
}

static unsigned island_frame_words(void) {
    return island_wide_demo ? ISLAND_WIDE_WORDS : ISLAND_WORDS;
}

typedef struct {
    unsigned phase, peak_us, late;
    uint32_t next_phase;
} IslandLoad;

static void publish_island_frame(unsigned sequence, uint32_t due, IslandLoad *load, unsigned target_fps) {
#ifndef NEON_VELOCITY
    static const uint8_t passes_by_phase[] = {1, 4, 8, 12, 16, 20, 24, 28, 32};
#endif
    IslandFrameHeader *out = island_frame(sequence);
    uint32_t *pixels = (uint32_t *)(out + 1);
    unsigned words = island_frame_words();
#ifdef NEON_VELOCITY
    uint32_t start = time_us_32();
    unsigned passes = 1;
    neon_frame((uint8_t *)pixels, neon_buttons);
#else
    int width = island_wide_demo ? ISLAND_WIDE_WIDTH : ISLAND_WIDTH;
    int height = island_wide_demo ? ISLAND_WIDE_HEIGHT : ISLAND_HEIGHT;
    uint32_t start = time_us_32();
    unsigned passes = 1;
    if (island_load_demo) {
        if ((int32_t)(start - load->next_phase) >= 0) {
            load->phase = (load->phase + 1) % count_of(passes_by_phase);
            load->peak_us = load->late = 0;
            load->next_phase = start + 12000000;
        }
        passes = passes_by_phase[load->phase];
    }
    unsigned frame = island_draw_sweep_demo ? island_draw_frame++ : sequence;
    // Sweep other camera angles too. Present the original frame on the last pass.
    for (unsigned pass = passes; pass > 0; --pass)
        island_render((uint8_t *)pixels, frame + 13 * (pass - 1), width, height, island_draw_level);
#endif
    uint32_t elapsed = time_us_32() - start;
    out->sequence = (uint16_t)sequence;
    out->render_us = (uint16_t)MIN(elapsed, UINT16_MAX);
    out->checksum = island_frame_checksum(out, pixels, words);
    if (island_load_demo) {
        load->peak_us = MAX(load->peak_us, out->render_us);
        load->late += (int32_t)(time_us_32() - due) > ISLAND_PERIOD_US;
        IslandLoadStats *stats = (IslandLoadStats *)(pixels + words);
        *stats = (IslandLoadStats){out->sequence, (uint16_t)passes,
                                   (uint16_t)load->peak_us, (uint16_t)load->late, 0};
        stats->checksum = island_load_checksum(stats, out->checksum);
    }
    if (island_profile_demo) {
        IslandProfileStats *stats = (IslandProfileStats *)(pixels + words);
        unsigned profile = target_fps;
        if (island_draw_sweep_demo) profile |= (island_draw_level + 1) << ISLAND_DRAW_LEVEL_SHIFT;
        *stats = (IslandProfileStats){out->sequence, (uint16_t)profile, 0};
        stats->checksum = island_profile_checksum(stats, out->checksum);
    }
    __dmb();  // DMA must see the complete inactive buffer before the selector changes.
    volatile IslandControl *control = (volatile IslandControl *)(rom + ISLAND_CONTROL_OFFSET);
    control->sequence = out->sequence;
    control->magic = ISLAND_MAGIC;
    if (island_metrics_demo) {
        uint32_t published = time_us_32() - start;
        island_metrics_frame(published);
        if (timing_running) {
            ++timing_count;
            timing_sample(&draw_timing, elapsed, sequence);
            timing_sample(&publish_timing, published, sequence);
        }
    }
}

#define ISLAND_METRICS_OUTPUT ((volatile IslandBusStats *)(rom + ISLAND_BUS_STATS_OFFSET))

int main(void) {
    raise_clock();
    init_bus();
    stdio_init_all();
    // Standalone snapshots after bus-ready: the DS menu runs first, so later
    // ones cover GBA mode. The marker adds one immediate snapshot.
    static const uint8_t snapshot_s[] = {1, 2, 3, 4, 5, 6, 8, 20, 40, 60};
    uint next = 0;
    bool marker_saved = false;
    uint32_t demo_due = time_us_32();
    IslandLoad load = {.next_phase = demo_due + 12000000};
    unsigned demo_frames = 0;
    uint request_cursor = 0;
    if (island_profile_demo) publish_island_frame(++demo_frames, demo_due, &load, 30);
    for (;;) {
        uint32_t now = time_us_32();
        if (island_metrics_demo) island_metrics_poll(now, ISLAND_METRICS_OUTPUT);
        if (island_profile_demo) {
            unsigned rate = island_request(&request_cursor);
            if (rate) publish_island_frame(++demo_frames, now, &load, rate);
        } else if ((water_demo || island_demo) && (int32_t)(now - demo_due) >= 0) {
            if (island_demo) {
                publish_island_frame(++demo_frames, demo_due, &load, 30);
                demo_due = now + ISLAND_PERIOD_US;  // one frame per two GBA refreshes
            } else {
                publish_water_frame(++demo_frames);
                demo_due = now + 16743;
            }
        }
        if (tud_mounted()) usb_session = true;
        // Large ROM on the DS: from 2 s on, no core0 code may fetch from the
        // flash while the DMA reads it, so core0 stops here for good.
        if (large_rom && !usb_session && time_us_32() - ready_us >= 2000000) park_core0();
        if (!usb_session && !large_rom && !water_demo && !island_demo) {
            if (!marker_saved && pio_interrupt_get(pio2, 1)) {
                save_snapshot(0);
                marker_saved = true;
            }
            if (next < count_of(snapshot_s) &&
                time_us_32() - ready_us >= snapshot_s[next] * 1000000u) {
                save_snapshot(0);
                ++next;
            }
        }
        int ch = getchar_timeout_us(0);
        if (ch == 'w' && water_demo) {
            const volatile WaterFrame *frame = (const volatile WaterFrame *)(rom + WATER_OFFSET);
            printf("WEACT-WATER frames=%u seq=%u checksum=%04x\n",
                   demo_frames, (unsigned)frame->sequence, (unsigned)frame->checksum);
        }
#ifdef NEON_VELOCITY
        if (ch == 'n' && usb_session && island_demo) {
            // USB-only benchmark, independent of GBA refresh and bus traffic.
            neon_buttons = 0;
            unsigned peak = 0, slow = 0, sum = 0, draw_peak = 0;
            for (unsigned i = 0; i < 3000; i++) {
                uint32_t begin = time_us_32();
                publish_island_frame(++demo_frames, begin, &load, 60);
                unsigned us = time_us_32() - begin;
                sum += us;
                if (us > peak) peak = us;
                if (us > 12000) ++slow;
                unsigned draw = island_frame(demo_frames)->render_us;
                if (draw > draw_peak) draw_peak = draw;
            }
            printf("NEON-BENCH frames=3000 draw_max_us=%u publish_avg_us=%u publish_max_us=%u over12ms=%u\n",
                   draw_peak, sum / 3000, peak, slow);
        }
#endif
        if (ch == 'j' && island_demo) {
            const IslandFrameHeader *frame = island_frame(demo_frames);
            const uint32_t *stats = (const uint32_t *)(frame + 1) + island_frame_words();
            printf("WEACT-ISLAND frames=%u render_us=%u checksum=%08lx",
                   demo_frames, (unsigned)frame->render_us, (unsigned long)frame->checksum);
            if (island_load_demo) {
                const IslandLoadStats *load_stats = (const IslandLoadStats *)stats;
                printf(" passes=%u peak_us=%u late=%u", (unsigned)load_stats->passes,
                       (unsigned)load_stats->peak_us, (unsigned)load_stats->late);
            }
            if (island_profile_demo)
                printf(" target_fps=%u", (unsigned)((const IslandProfileStats *)stats)->target_fps);
#ifdef NEON_VELOCITY
            printf(" scene=NEON keys=%03x", neon_buttons);
#else
            printf(" triangles=%u texture=%s", island_face_count(), island_textured_demo ? "on" : "off");
#endif
            puts("");
        }
        if (ch == 'u' && island_metrics_demo) {
            const volatile IslandBusStats *report = ISLAND_METRICS_OUTPUT;
            printf("WEACT-METRICS window_us=%lu prefetch_hz=%lu c0=%u c1=%u invalid=%u",
                   (unsigned long)report->window_us, (unsigned long)report->prefetch_hz,
                   (unsigned)report->core0_permille, (unsigned)report->core1_permille,
                   (unsigned)report->invalid_samples);
            printf(" contested=%u/%u/%u/%u stall=%u/%u/%u/%u",
                   (unsigned)report->contested[0], (unsigned)report->contested[1],
                   (unsigned)report->contested[2], (unsigned)report->contested[3],
                   (unsigned)report->stalled[0], (unsigned)report->stalled[1],
                   (unsigned)report->stalled[2], (unsigned)report->stalled[3]);
            if (island_headroom_demo)
                printf(" mode=%s level=%u work_hz=%lu work=%u",
                       island_draw_sweep_demo ? "draw-sweep" : island_dma_sweep_demo ? "dma-sweep" : island_fixed_dma_demo ? "fixed-dma" : island_combined_demo ? "combined" : island_dma_demo ? "dma" :
                       island_sram_demo ? "sram" : "register",
                       (unsigned)report->work_level,
                       (unsigned long)report->work_hz, (unsigned)report->work_permille);
            if (island_combined_demo) printf(" cpu_work_hz=%lu", (unsigned long)report->cpu_work_hz);
            puts("");
        }
        if (ch == 'l') dump_logs();
        if (ch == 'i') printf("WEACT-GBA v6.3 rom=%lu offset=%06lx window=%06lx atrans=%03lx/%03lx/%03lx/%03lx mode=%s pick=%s source=%s title=%.12s hold_bus=%u ad_drive=%umA%s clk_sys=%lu qmi_timing=%08lx qmi_rfmt=%08lx qmi_rcmd=%08lx ready_us=%lu\n",
                              (unsigned long)rom_bytes, (unsigned long)large_phys, (unsigned long)large_virt,
                              (unsigned long)(qmi_hw->atrans[0] & 0xfff), (unsigned long)(qmi_hw->atrans[1] & 0xfff),
                              (unsigned long)(qmi_hw->atrans[2] & 0xfff), (unsigned long)(qmi_hw->atrans[3] & 0xfff), large_rom ? "sram+flash" : "sram", rom_pick,
                              CART_CS_INDEX ? rom_pick : rom_from_slot ? "slot" : "builtin", (const char *)rom + 0xa0,
                              (unsigned)CART_HOLD_BUS, (unsigned[]){2, 4, 8, 12}[gpio_get_drive_strength(AD + 8)],
                              gpio_get_slew_rate(AD + 8) == GPIO_SLEW_RATE_FAST ? "-fast" : "-slow",
                              (unsigned long)clock_get_hz(clk_sys),
                              (unsigned long)qmi_hw->m[CART_CS_INDEX].timing, (unsigned long)qmi_hw->m[CART_CS_INDEX].rfmt,
                              (unsigned long)qmi_hw->m[CART_CS_INDEX].rcmd, (unsigned long)ready_us);
        if (ch == 't' && usb_session && large_rom) puts("USB bus test=unavailable (large ROM: PIO2 serves the flash part)");
        if (ch == 't' && usb_session && !large_rom) {
            bool ok = usb_test();
            printf("USB bus test=%s\n", ok ? "PASS" : "FAIL");
            if (ok && !water_demo && !island_demo)
                printf("snapshot=%s\n", save_snapshot(USB_TEST) ? "saved" : "full/error");
            if (ok && (water_demo || island_demo)) puts("snapshot=skipped (graphics demo)");
            stop_trace();  // re-arm so the observer is not left parked at the marker
            pio_sm_clear_fifos(pio2, 0);
            restart_observer(log_marker());
            arm_trace();
            request_cursor = 0;
        }
        tight_loop_contents();
    }
}
#endif
