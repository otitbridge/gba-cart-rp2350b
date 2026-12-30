/* M2 host diagnostics. Included only in the host harness translation unit. */
#include <sys/mman.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <unistd.h>
#include <stddef.h>
#include "apu.h"
#include "ppu.h"

typedef struct {
    unsigned char *raw;
    size_t bytes;
    const char *name, *tier;
} Block;
static Block blocks[64];
static size_t live_bytes, peak, init_peak, run_peak;
static const char *phase = "init";
static FILE *events;
enum { GUARD = 32 };
_Static_assert(GUARD % _Alignof(max_align_t) == 0, "misaligned guard");

/* The guards are ordinary heap to AddressSanitizer, which hides stray reads.
 * GUARD_POISON=1 makes them inaccessible to the core in ASan builds. */
#if defined(__SANITIZE_ADDRESS__) || (defined(__has_feature) && __has_feature(address_sanitizer))
#include <sanitizer/asan_interface.h>
#define NO_ASAN __attribute__((no_sanitize("address")))
static void set_guards(const Block *b, bool poison)
{
    const char *e = getenv("GUARD_POISON");
    if (!e || *e != '1') return;
    unsigned char *tail = b->raw + GUARD + b->bytes;
    if (poison) {
        __asan_poison_memory_region(b->raw, GUARD);
        __asan_poison_memory_region(tail, GUARD);
    } else {
        __asan_unpoison_memory_region(b->raw, GUARD);
        __asan_unpoison_memory_region(tail, GUARD);
    }
}
#else
#define NO_ASAN
static void set_guards(const Block *b, bool poison) { (void)b; (void)poison; }
#endif

static void log_block(const Block *b, const char *action)
{
    if (events)
        fprintf(events, "%s,%s,%s,%s,%zu,%zu,%zu\n", phase, action,
                b->tier, b->name, b->bytes, _Alignof(max_align_t), live_bytes);
}

/* ARM_CSV=<file>: further state after each step, for the comparison with the Arm build (M10).
 * Kept apart from STATE_CSV, whose format is the fixed baseline. */
static uint32_t probe_crc(const uint8_t *data, size_t n);
static void arm_trace(void)
{
    static FILE *out;
    static unsigned step;
    if (!getenv("ARM_CSV") || strcmp(phase, "run")) return;
    if (!out) {
        if (!(out = fopen(getenv("ARM_CSV"), "w"))) abort();
        setvbuf(out, NULL, _IOLBF, 0);
        fprintf(out, "step,apu_pc,apu_ram,dsp,palette,oam\n");
    }
    fprintf(out, "%u,%04x,%08x,%08x,%08x,%08x\n", step++, (unsigned)(IAPU.PC - IAPU.RAM),
            probe_crc(IAPU.RAM, 0x10000), probe_crc(APU.DSP, sizeof APU.DSP),
            probe_crc((const uint8_t *)PPU.CGDATA, sizeof PPU.CGDATA),
            probe_crc(PPU.OAMData, sizeof PPU.OAMData));
}

NO_ASAN static void check_guards(void)
{
    arm_trace();
    for (Block *b = blocks; b < blocks + 64; b++) {
        if (!b->raw) continue;
        for (int j = 0; j < GUARD; j++)
            if (b->raw[j] != 0xa5 || b->raw[GUARD + b->bytes + j] != 0x5a) {
                fprintf(stderr, "guard damaged: %s\n", b->name);
                abort();
            }
    }
}

void *probe_alloc(size_t n, const char *tier, const char *name)
{
    if (!n || n > SIZE_MAX - 2 * GUARD) abort();
    for (Block *b = blocks; b < blocks + 64; b++) {
        if (b->raw) continue;
        *b = (Block){malloc(n + 2 * GUARD), n, name, tier};
        if (!b->raw) abort();
        memset(b->raw, 0xa5, GUARD);
        memset(b->raw + GUARD + n, 0x5a, GUARD);
        set_guards(b, true);
        live_bytes += n;
        if (live_bytes > peak) peak = live_bytes;
        if (!strcmp(phase, "run") && live_bytes > run_peak) run_peak = live_bytes;
        log_block(b, "alloc");
        return b->raw + GUARD;
    }
    abort();
}

void port_alloc_free(void *p)
{
    if (!p) return;
    check_guards();
    for (Block *b = blocks; b < blocks + 64; b++) {
        if (!b->raw || b->raw + GUARD != p) continue;
        live_bytes -= b->bytes;
        log_block(b, "free");
        set_guards(b, false);
        free(b->raw);
        b->raw = NULL;
        return;
    }
    abort();
}

/* Keep the original mapping for munmap. LoadROM handles the prefix once. */
static uint8_t *map_input(const char *path, long *length)
{
    int fd = open(path, O_RDONLY);
    struct stat st;
    if (fd < 0 || fstat(fd, &st) || !S_ISREG(st.st_mode) ||
        st.st_size < 65536 || st.st_size > 0x400000 + 512) {
        fprintf(stderr, "expected regular LoROM file (64 KiB to 4 MiB)\n");
        exit(1);
    }
    *length = (long)st.st_size;
    uint8_t *base = mmap(NULL, *length, PROT_READ, MAP_PRIVATE, fd, 0);
    close(fd);
    if (base == MAP_FAILED) { perror("mmap"); exit(1); }
    size_t prefix = *length % 32768;
    if (prefix != 0 && prefix != 512) { fprintf(stderr, "unsupported file length\n"); exit(1); }
    const uint8_t *h = base + prefix + 0x7fc0;
    if (h[24] > 3) {
        fprintf(stderr, "unsupported save size: exceeds 8 KiB\n");
        exit(1);
    }
    if ((h[21] != 0x20 && h[21] != 0x30)
        || h[22] > 2 || h[23] < 6 || h[23] > 12
        || (1024u << h[23]) != *length - prefix
        || h[25] > 13 || h[61] < 0x80) {
        fprintf(stderr, "unsupported LoROM header, size, chip or vector\n");
        exit(1);
    }
    return base;
}
