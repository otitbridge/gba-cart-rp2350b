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
#include "hardware/structs/pads_qspi.h"
#include "pico/bootrom.h"
#include "tusb.h"
#include "cart.pio.h"
#include "island_protocol.h"
#include "island_render.h"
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

enum { CS = 20, RD = 21, WR = 22, AD = 24, ROM_BITS = 18, ROM_SIZE = 1 << ROM_BITS,
       MARKER = 0x1f00 / 2, SYS_KHZ = 300000, LOG_SIZE = 262144 };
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
static uint trace_end(uint *valid) {
    uint end = ((uintptr_t)dma_hw->ch[stamp_dma].write_addr - (uintptr_t)stamp_ring) / 4 % RING;
    uint n = 0;
    for (uint i = 0; i < RING; ++i) n += trace_ring[i] != EMPTY && stamp_ring[i] != EMPTY;
    *valid = n;
    return end;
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
    hard_assert(set_sys_clock_khz(SYS_KHZ, false));
}

// While /CS is high, core1 presents the word at the address on the bus so the
// first word of a burst is valid early. The DMA reply to the latched request
// (PIO1) always lands after any late core1 write, so it has the final say.
static void __not_in_flash_func(prefetch_idle)(void) {
    uint prepared = UINT32_MAX;
    for (;;) {
        if (!gpio_get(CS)) continue;
        uint index = (uint)(gpio_get_all64() >> AD) & (ROM_SIZE / 2 - 1);
        if (index == prepared || !gpio_get(CS)) continue;
        pio0->txf[1] = ((const uint16_t *)rom)[index];
        prepared = index;
    }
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
    sm_config_set_in_pins(&cfg, AD);
    sm_config_set_jmp_pin(&cfg, CS);
    sm_config_set_in_shift(&cfg, false, true, bits + 1);
    sm_config_set_out_shift(&cfg, true, false, 32);
    hard_assert(pio_sm_init(pio2, 0, offset + cart_address_flash_wrap_target, &cfg) == PICO_OK);
    seed_register(pio2, 0, pio_x, (XIP_NOCACHE_NOALLOC_BASE + large_virt) >> (bits + 1));
    chain_dma(pio2);
}

static void init_bus(void) {
#ifdef CART_TIMING_BENCH
    memcpy(rom, test_rom, CODE_SIZE);
    fill_test_data();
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
    memcpy(rom, large_rom ? LARGE_IMAGE : rom_from_slot ? ROM_SLOT : test_rom, sizeof rom);
    water_demo = rom_from_slot && !large_rom &&
                 memcmp(rom + 0xa0, WATER_HEADER_ID, sizeof WATER_HEADER_ID - 1) == 0;
    island_demo = rom_from_slot && !large_rom &&
                   memcmp(rom + 0xa0, ISLAND_HEADER_ID, sizeof ISLAND_HEADER_ID - 1) == 0;
    if (island_demo) {
        memset(rom + ISLAND_CONTROL_OFFSET, 0, sizeof(IslandControl));
        island_init();
    }
    if (large_rom) {
        set_flash_continuous();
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
    multicore_launch_core1(prefetch_idle);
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
        unsigned offset = ISLAND_FRAME_OFFSET + (control->sequence & 1) * ISLAND_FRAME_STRIDE;
        ok = check_burst(ISLAND_CONTROL_OFFSET / 2, sizeof *control / 2) &&
             check_burst(offset / 2, sizeof(IslandFrame) / 2);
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

static IslandFrame *island_frame(unsigned sequence) {
    return (IslandFrame *)(rom + ISLAND_FRAME_OFFSET + (sequence & 1) * ISLAND_FRAME_STRIDE);
}

static void publish_island_frame(unsigned sequence) {
    IslandFrame *out = island_frame(sequence);
    uint32_t start = time_us_32();
    island_render((uint8_t *)out->pixels, sequence);
    uint32_t elapsed = time_us_32() - start;
    out->sequence = (uint16_t)sequence;
    out->render_us = (uint16_t)MIN(elapsed, UINT16_MAX);
    out->checksum = island_checksum(out);
    __dmb();  // DMA must see the complete inactive buffer before the selector changes.
    volatile IslandControl *control = (volatile IslandControl *)(rom + ISLAND_CONTROL_OFFSET);
    control->sequence = out->sequence;
    control->magic = ISLAND_MAGIC;
}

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
    unsigned demo_frames = 0;
    for (;;) {
        uint32_t now = time_us_32();
        if ((water_demo || island_demo) && (int32_t)(now - demo_due) >= 0) {
            if (island_demo) {
                publish_island_frame(++demo_frames);
                demo_due = now + 33486;  // one frame per two GBA refreshes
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
        if (ch == 'j' && island_demo) {
            const IslandFrame *frame = island_frame(demo_frames);
            printf("WEACT-ISLAND frames=%u render_us=%u checksum=%08lx\n",
                   demo_frames, (unsigned)frame->render_us, (unsigned long)frame->checksum);
        }
        if (ch == 'l') dump_logs();
        if (ch == 'i') printf("WEACT-GBA v6.3 rom=%lu offset=%06lx window=%06lx atrans=%03lx/%03lx/%03lx/%03lx mode=%s pick=%s source=%s title=%.12s hold_bus=%u ad_drive=%umA%s clk_sys=%lu qmi_timing=%08lx qmi_rfmt=%08lx qmi_rcmd=%08lx ready_us=%lu\n",
                              (unsigned long)rom_bytes, (unsigned long)large_phys, (unsigned long)large_virt,
                              (unsigned long)(qmi_hw->atrans[0] & 0xfff), (unsigned long)(qmi_hw->atrans[1] & 0xfff),
                              (unsigned long)(qmi_hw->atrans[2] & 0xfff), (unsigned long)(qmi_hw->atrans[3] & 0xfff), large_rom ? "sram+flash" : "sram", rom_pick,
                              rom_from_slot ? "slot" : "builtin", (const char *)rom + 0xa0,
                              (unsigned)CART_HOLD_BUS, (unsigned[]){2, 4, 8, 12}[gpio_get_drive_strength(AD + 8)],
                              gpio_get_slew_rate(AD + 8) == GPIO_SLEW_RATE_FAST ? "-fast" : "-slow",
                              (unsigned long)clock_get_hz(clk_sys),
                              (unsigned long)qmi_hw->m[0].timing, (unsigned long)qmi_hw->m[0].rfmt,
                              (unsigned long)qmi_hw->m[0].rcmd, (unsigned long)ready_us);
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
        }
        tight_loop_contents();
    }
}
#endif
