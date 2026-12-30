#include <string.h>
#include "snes9x.h"
#include "memmap.h"
#include "apu.h"
#include "gfx.h"
#include "ppu.h"
#include "soundux.h"
#include "display.h"
#include "cpuexec.h"
#include "port_alloc.h"
#include "../strip.h"
#ifdef SNES_WIDE_PROFILE
#include "wide_profile.h"
#endif

#ifdef SNES_BOARD_TEST
void board_begin(void);
uint32_t board_ready(void);
uint32_t board_step(uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t);
_Noreturn void board_finish(const volatile void *, unsigned);
#endif

extern const uint8_t probe_rom[], probe_end[];
/* Flash constants. The host checks patch their emulated copy to change the run. */
__attribute__((used)) const volatile uint32_t probe_steps = PROBE_STEPS, probe_stride = SNES_STRIDE;
/* Readable by a debugger at any time. Symbol address: check_layout.py prints it.
 * status: 0 main not reached, 1 running, 2 finished, else the probe_fail() code:
 * 10 pool or owner count exceeded, 11 bad free, 12 started twice, 13 not all released,
 * 20 screen height, 21 strip row, 22 strip output, 31-38 a start stage failed,
 * 40 incomplete image, 41 invalid receiver, 42 publication failed, 90 the core called exit() (core_config.h), 91 HardFault.
 * phase: 1 APU, 2 memory, 3 sound, 4 ROM header, 5 ROM load, 6 reset, 7 display, 8 renderer,
 * 9 running, 10 released. After a failure it still names the stage that was entered.
 * image_step, images and checksum describe the last finished image, which may belong to the
 * step in progress. The other fields describe the last completed step; mixed is 0 until
 * the first one completes.
 * fault_* are valid with status 91: stacked PC and LR, then CFSR and BFAR. Append only. */
volatile struct {
    uint32_t status, step, image_step, images, checksum, mixed, pool_peak, counter;
    uint32_t magic, phase, cpu_pc, apu_pc, apu_in, apu_out;
    uint32_t fault_pc, fault_lr, fault_cfsr, fault_address;
} probe_result;
#define PROBE_MAGIC 0x53464331u /* "SFC1" */

/* What check_run.py reads after each step. Addresses only, so no SRAM is used. */
const void *const probe_view[] = {
    &Memory.RAM, &Memory.VRAM, &Memory.SRAM, &Memory.SRAMSize, &Memory.SRAMMask,
    &ICPU.Registers.PB, &ICPU.Registers.PC, &IAPU.RAM, APU.OutPorts, APU.DSP,
    &IAPU.PC, PPU.CGDATA, PPU.OAMData,
};

/* Observation point: the step, its mixing and any image are complete.
 * The operand keeps the table through the linker's section garbage collection. */
__attribute__((noinline)) void probe_step_done(void) { __asm volatile ("" : : "r" (probe_view)); }

__attribute__((noinline)) _Noreturn void probe_fail(unsigned code)
{
    probe_result.status = code;
#ifdef SNES_BOARD_TEST
    board_finish(&probe_result, sizeof probe_result);
#else
    for (;;) __asm volatile ("nop");
#endif
}

/* The SDK default handler only stops, which looks like a healthy run in probe_result. */
static __attribute__((used, noinline)) _Noreturn void record_fault(const uint32_t *frame)
{
    probe_result.fault_pc = frame[6];
    probe_result.fault_lr = frame[5];
    probe_result.fault_cfsr = *(const volatile uint32_t *)0xe000ed28;
    probe_result.fault_address = *(const volatile uint32_t *)0xe000ed38;
    probe_fail(91);
}

/* The program uses the main stack only. */
__attribute__((naked)) void isr_hardfault(void)
{
    __asm volatile ("mrs r0, msp\n b record_fault");
}

/* A single lifetime per run. Reclaim only after all owners release. */
#define POOL_BYTES (422656 + (S9X_STRIP_ROWS - 4) * 1536)
static _Alignas(8) uint8_t arena[POOL_BYTES];
static void *owners[18];
static unsigned used, count, live;
static bool active;

void *port_alloc_sram(size_t n)
{
    if (!active || !n || count == 18 || n > sizeof arena - used)
        probe_fail(10);
    void *p = arena + used;
    owners[count++] = p;
    ++live;
    used += (n + 7u) & ~(size_t)7;
    if (used > probe_result.pool_peak) probe_result.pool_peak = used;
    return p;
}

/* Compatibility entry point. Both APIs use the same internal SRAM. */
void *port_alloc_psram(size_t n) { return port_alloc_sram(n); }

void port_alloc_free(void *p)
{
    if (!p) return;
    for (unsigned i = 0; i < count; ++i) {
        if (owners[i] == p) {
            owners[i] = NULL;
            --live;
            return;
        }
    }
    probe_fail(11);
}

#ifdef SNES_PAD
static unsigned pad_keys;
uint32_t S9xReadJoypad(int32_t port)
{
    static const uint16_t mask[] = {
        SNES_B_MASK, SNES_Y_MASK, SNES_SELECT_MASK, SNES_START_MASK,
        SNES_RIGHT_MASK, SNES_LEFT_MASK, SNES_UP_MASK, SNES_DOWN_MASK,
        SNES_A_MASK, SNES_X_MASK
    };
    uint32_t result = 0;
    if (!port)
        for (unsigned i = 0; i < 10; ++i)
            if (pad_keys & (1u << i)) result |= mask[i];
    return result;
}
#else
uint32_t S9xReadJoypad(int32_t port) { return 0; }
#endif
bool S9xReadMousePosition(int32_t port, int32_t *x, int32_t *y, uint32_t *b) { return false; }
bool S9xReadSuperScopePosition(int32_t *x, int32_t *y, uint32_t *b) { return false; }
bool JustifierOffscreen(void) { return true; }
void JustifierButtons(uint32_t *b) { *b = 0; }

static uint8_t *screen, *sub, *depth, *subdepth;
uint8_t *s9x_port_objonline;
int s9x_port_max_endy = 223;
#ifdef SNES_CART
#include "../link/bus.h"
extern const uint8_t receiver_boot[], receiver_end[];
static Window cart_window __attribute__((section(".cart_window"), aligned(4)));
static Sender publisher;
#ifdef SNES_CART_TEST
void cart_check(Sender *, unsigned, unsigned);
#endif
#define image ((uint8_t *)cart_window.pixels)
_Static_assert(sizeof(cart_window.pixels) == GBA_BYTES, "receiver dimensions");
#else
static uint8_t image[GBA_BYTES] __attribute__((section(".gba_image"), aligned(4)));
#endif
static StripOutput output;
static unsigned refresh_count;

void s9x_port_anchor_screen(void)
{
    if (PPU.ScreenHeight && PPU.ScreenHeight != 224) probe_fail(20);
}

void s9x_port_strip_repoint(uint32_t row)
{
    if (row >= 224) probe_fail(21);
    /* The upstream renderer adds the absolute scanline offset back.
     * Bias integer addresses, never subtract beyond the arena in C. */
    size_t offset = row * SNES_WIDTH;
    GFX.Screen = (uint8_t *)((uintptr_t)screen - 2 * offset);
    GFX.SubScreen = (uint8_t *)((uintptr_t)sub - 2 * offset);
    GFX.ZBuffer = (uint8_t *)((uintptr_t)depth - offset);
    GFX.SubZBuffer = (uint8_t *)((uintptr_t)subdepth - offset);
}

void s9x_port_strip_copyout(uint32_t start, uint32_t end)
{
#ifdef SNES_WIDE_PROFILE
    uint32_t before = stamp();
#endif
    if (!strip_copy(&output, (const uint16_t *)screen, start, end, PPU.ScreenHeight))
        probe_fail(22);
#ifdef SNES_WIDE_PROFILE
    wide_stats.copy += stamp() - before;
#endif
}

bool S9xInitDisplay(void)
{
    const size_t area = (S9X_STRIP_ROWS + 1) * SNES_WIDTH;
    GFX.Pitch = SNES_WIDTH * 2;
    GFX.ZPitch = SNES_WIDTH;
    screen = port_alloc_sram(area * 2);
    sub = port_alloc_sram(area * 2);
    depth = port_alloc_sram(area);
    subdepth = port_alloc_sram(area);
    s9x_port_objonline = port_alloc_sram(SNES_HEIGHT_EXTENDED * 128);
    s9x_port_strip_repoint(0);
    return true;
}

/* Same limits as map_input() in tests/m2_host.h: plain LoROM, no chip, save up to 8 KiB.
 * Unlike there, a 512-byte copier header is not accepted. CMakeLists.txt refuses it. */
static bool supported(const uint8_t *rom, uint32_t bytes)
{
    const uint8_t *h = rom + 0x7fc0;
    return bytes >= 65536 && (h[21] == 0x20 || h[21] == 0x30) && h[22] <= 2 &&
           h[23] >= 6 && h[23] <= 12 && bytes == 1024u << h[23] &&
           h[24] <= 3 && h[25] <= 13 && h[61] >= 0x80;
}

static __attribute__((noinline)) void start(void)
{
    const uint32_t rom_bytes = (uintptr_t)probe_end - (uintptr_t)probe_rom;
    if (active || live) probe_fail(12);
    active = true;
    refresh_count = 0;
    used = count = 0;
    memset(arena, 0, sizeof arena);
    memset(&Settings, 0, sizeof Settings);
    Settings.CyclesPercentage = 100;
    Settings.H_Max = SNES_CYCLES_PER_SCANLINE;
    Settings.HBlankStart = 256 * Settings.H_Max / SNES_HCOUNTER_MAX;
    Settings.FrameTimePAL = 20000;
    Settings.FrameTimeNTSC = 16667;
    Settings.ControllerOption = SNES_JOYPAD;
    Settings.SoundPlaybackRate = Settings.SoundInputRate = 44100;
    Settings.SoundBufferSize = 1024;
    Settings.DisableSoundEcho = Settings.APUEnabled = Settings.Shutdown = true;
    probe_result.phase = 1;
    if (!S9xInitAPU()) probe_fail(31);
    probe_result.phase = 2;
    if (!S9xInitMemory()) probe_fail(32);
    probe_result.phase = 3;
    if (!S9xInitSound(0, 0)) probe_fail(33);
    S9xSetPlaybackRate(44100);
    probe_result.phase = 4;
    if (!supported(probe_rom, rom_bytes)) probe_fail(34);
    probe_result.phase = 5;
    Memory.ROMReadOnly = true;
    Memory.ROM = (uint8_t *)probe_rom;
    Memory.ROM_AllocSize = rom_bytes;
    Memory.ROM_Offset = 0;
    if (!LoadROM(NULL) || Memory.ROM != probe_rom || Settings.PAL) probe_fail(35);
    probe_result.phase = 6;
    S9xReset();
    memset(Memory.SRAM, 0, SRAM_SIZE);
    probe_result.phase = 7;
    if (!S9xInitDisplay()) probe_fail(36);
    probe_result.phase = 8;
    if (!S9xInitGFX()) probe_fail(37);
    if (live != 18) probe_fail(38);
    probe_result.phase = 9;
}

static void stop(void)
{
    if (!active) return;
    S9xDeinitGFX();
    port_alloc_free(screen);
    port_alloc_free(sub);
    port_alloc_free(depth);
    port_alloc_free(subdepth);
    port_alloc_free(s9x_port_objonline);
    S9xDeinitSound();
    S9xDeinitMemory();
    S9xDeinitAPU();
    if (live) probe_fail(13);
    active = false;
    probe_result.phase = 10;
}

#ifdef SNES_PROFILE
#include "profile.h"
#endif
bool s9x_port_begin_frame(void)
{
#if defined(SNES_PROFILE) && SNES_PROFILE != 4
    if (++refresh_count != 1 || !SNES_PROFILE) return false;
#else
#ifdef SNES_WIDE_PROFILE
    if (!probe_stride) {
        ++refresh_count;
        return false;
    }
#endif
    if (refresh_count++ % probe_stride) return false;
#endif
#ifdef SNES_CART
#ifdef SNES_WIDE_PROFILE
    ++wide_stats.planned;
#endif
    if (!sender_begin(&publisher)) {
#ifdef SNES_WIDE_PROFILE
        ++wide_stats.blocked;
#endif
        return false;
    }
#endif
    output = (StripOutput){image, 0, PPU.ScreenHeight};
    return true;
}

void s9x_port_finish_frame(void)
{
    if (output.next_row != GBA_HEIGHT || output.height != PPU.ScreenHeight)
        probe_fail(40);
#ifdef SNES_PROFILE
    uint32_t hash_start = profile_clock();
#endif
#ifndef SNES_FAST
    uint32_t hash = 2166136261u;
    for (unsigned j = 0; j < GBA_BYTES; ++j)
        hash = (hash ^ image[j]) * 16777619u;
#ifdef SNES_PROFILE
    PROFILE->hash += profile_clock() - hash_start;
#endif
    probe_result.checksum = hash;
#endif
    probe_result.image_step = refresh_count - 1;
    ++probe_result.images;
#ifdef SNES_CART
#ifdef SNES_METRICS
    cart_window.header.step_lo = probe_result.image_step;
    cart_window.header.step_hi = probe_result.image_step >> 16;
#endif
#ifdef SNES_WIDE_PROFILE
    uint32_t before = stamp();
#endif
    if (!sender_publish(&publisher)) probe_fail(42);
#ifdef SNES_WIDE_PROFILE
    wide_stats.publish += stamp() - before;
    ++wide_stats.published;
#endif
#ifdef SNES_FAST
    /* Reuse the receiver checksum instead of traversing the full frame twice. */
    probe_result.checksum = cart_window.header.low | (uint32_t)cart_window.header.high << 16;
#endif
#endif
}

#ifdef SNES_WIDE_BOARD
void wide_begin(void);
void wide_sample(uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, bool);
_Noreturn void wide_finish(const volatile void *, unsigned, unsigned);
#endif

static void run(void)
{
#ifdef SNES_BOARD_TEST
    uint32_t last = board_ready();
#endif
#ifdef SNES_CART
#ifdef SNES_WIDE_BOARD
    wide_begin();
#endif
    /* Zero is continuous. The Mac test sets a finite bound in its ELF copy. */
    for (unsigned i = 0; !probe_steps || i < probe_steps; ++i) {
#ifdef SNES_WIDE_PROFILE
        uint32_t begin = stamp(), images = probe_result.images;
#endif
#ifdef SNES_M24_PLAY
        extern void m24_pace(void);
        m24_pace();
#endif
        bus_poll();
#ifdef SNES_PAD
        pad_keys = pad_sample(&publisher);
#endif
#else
    for (unsigned i = 0; i < probe_steps; ++i) {
#endif
        S9xMainLoop();
#ifdef SNES_PROFILE
        uint32_t mix_start = profile_clock();
#endif
#ifdef SNES_WIDE_PROFILE
        uint32_t mix_begin = stamp();
#endif
        probe_result.mixed += S9xMixSilentFrame(Settings.PAL, NULL);
#ifdef SNES_PROFILE
        PROFILE->mix += profile_clock() - mix_start;
#endif
#ifdef SNES_WIDE_PROFILE
        wide_stats.mix += stamp() - mix_begin;
        record_step(probe_result.images != images, stamp() - begin);
#endif
        probe_result.step = i;
        probe_result.counter = Memory.RAM[0x10];
        probe_result.cpu_pc = (uint32_t)ICPU.Registers.PB << 16 | ICPU.Registers.PC;
        probe_result.apu_pc = (uint32_t)(IAPU.PC - IAPU.RAM);
        probe_result.apu_in = *(const uint32_t *)(IAPU.RAM + 0xf4);
        probe_result.apu_out = *(const uint32_t *)APU.OutPorts;
#ifdef SNES_CART_TEST
        cart_check(&publisher, i, probe_result.checksum);
#endif
#ifdef SNES_WIDE_BOARD
        bool ready = cart_window.header.ready == READY;
        wide_sample(probe_result.cpu_pc, probe_result.apu_pc, probe_result.apu_in,
                    probe_result.apu_out, probe_result.checksum, ready);
        if (ready && !sender_observe(&publisher, ack_offset(publisher.seq)/2)) probe_fail(50);
#endif
        probe_step_done();
#ifdef SNES_BOARD_TEST
        last = board_step(last, i, probe_result.images, probe_result.checksum,
                          probe_result.cpu_pc, probe_result.apu_pc,
                          probe_result.apu_in, probe_result.apu_out);
#endif
    }
}

int main(void)
{
#ifdef SNES_BOARD_TEST
    board_begin();
#endif
#ifdef SNES_M24_USB
    extern void m24_start(void);
    m24_start();
#elif defined(SNES_M24_PLAY)
    extern void m24_play_start(void);
    m24_play_start();
#endif
    probe_result.magic = PROBE_MAGIC;
    probe_result.status = 1;
#ifdef SNES_CART
    if (!sender_init(&publisher, &cart_window, receiver_boot,
                     (uintptr_t)receiver_end - (uintptr_t)receiver_boot)) probe_fail(41);
    bus_start(&publisher, (volatile uint32_t *)CART_RING);
#else
    start();
    stop();
    stop();
#endif
    start();
    run();
#ifdef SNES_WIDE_BOARD
#ifdef SNES_WIDE_PROFILE
    wide_finish(&wide_stats, sizeof wide_stats, probe_result.images);
#else
    wide_finish(NULL, 0, probe_result.images);
#endif
#endif
    stop();
    probe_result.status = 2;
#ifdef SNES_BOARD_TEST
    board_finish(&probe_result, sizeof probe_result);
#else
    for (;;) __asm volatile ("nop");
#endif
}
