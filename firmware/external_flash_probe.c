#include <stdio.h>
#include <string.h>
#include "pico/stdlib.h"
#include "pico/bootrom.h"
#include "hardware/structs/qmi.h"
#include "hardware/sync.h"

enum { CS = WEACT_STUDIO_RP2350B_PSRAM_CS_PIN };

// GP0 selects only U7. Keep both QMI automatic chip selects disabled.
static bool transfer(const uint8_t *cmd, unsigned length, uint8_t *out, unsigned count) {
    uint32_t irq = save_and_disable_interrupts();
    uint32_t saved = qmi_hw->direct_csr;
    qmi_hw->direct_csr = (10u << QMI_DIRECT_CSR_CLKDIV_LSB) | QMI_DIRECT_CSR_EN_BITS;
    uint32_t start = time_us_32();
    gpio_put(CS, false);
    bool ok = true;
    for (unsigned i = 0; i < length + count; ++i) {
        qmi_hw->direct_tx = i < length ? cmd[i] : 0;
        while (qmi_hw->direct_csr & QMI_DIRECT_CSR_RXEMPTY_BITS) {
            if (time_us_32() - start > 2000) {
                ok = false;
                break;
            }
        }
        if (!ok) break;
        uint8_t byte = qmi_hw->direct_rx;
        if (i >= length) out[i - length] = byte;
    }
    gpio_put(CS, true);
    qmi_hw->direct_csr = saved;
    restore_interrupts(irq);
    return ok;
}

#if defined(U7_WRITE_TEST) || defined(U7_INSTALL)
enum { PAGE = 256, SECTOR = 4096 };

static bool ready(bool enabled) {
    uint8_t cmd = 0x05, status;
    absolute_time_t deadline = make_timeout_time_ms(2000);
    do {
        if (!transfer(&cmd, 1, &status, 1)) return false;
        if (!(status & 1)) return !!(status & 2) == enabled;
        sleep_us(100);
    } while (!time_reached(deadline));
    return false;
}

static bool modify(const uint8_t *cmd, unsigned size) {
    uint8_t enable = 0x06;
    return ready(false) && transfer(&enable, 1, NULL, 0) && ready(true) &&
           transfer(cmd, size, NULL, 0) && ready(false);
}

#ifdef U7_INSTALL
extern const uint8_t u7_header[0x2000];

// Recreate header.py's data region in RAM. Program the boot page last.
// A retry can complete a partially programmed page if all zero bits agree.
static bool install_image(uint32_t bytes) {
    uint8_t cmd[4 + PAGE], data[PAGE];
    uint32_t crc = ~0u;
#ifdef DUAL_INSTALL
    extern const uint8_t previous_sector[SECTOR];
    bool old = true, current = true;
#endif
    for (unsigned pass = 0; pass < 3; ++pass) {
#ifdef DUAL_INSTALL
        if (pass == 1) {
            if (current) continue;
            if (!old) return false;
            const uint8_t erase[] = {0x20, 0, 0, 0};
            if (!modify(erase, sizeof erase)) return false;
        }
#endif
        for (uint32_t pos = 0; pos < bytes; pos += PAGE) {
            uint32_t addr = pass == 1 ? (pos + PAGE) % bytes : pos;
            cmd[0] = 3;
            cmd[1] = addr >> 16;
            cmd[2] = addr >> 8;
            cmd[3] = addr;
            if (addr < sizeof u7_header) {
                memcpy(cmd + 4, u7_header + addr, PAGE);
            } else {
                for (unsigned i = 0; i < PAGE; i += 4) {
                    uint32_t v = ((addr + i) / 4) * 0x9e3779b1u;
                    v ^= v >> 16;
                    memcpy(cmd + 4 + i, &v, 4);
                }
            }
            if (!transfer(cmd, 4, data, PAGE)) return false;
            if (!pass) {
#ifdef DUAL_INSTALL
                if (addr < SECTOR)
                    old &= !memcmp(data, previous_sector + addr, PAGE);
                else if (memcmp(data, cmd + 4, PAGE)) return false;
                current &= !memcmp(data, cmd + 4, PAGE);
#else
                for (unsigned i = 0; i < PAGE; ++i)
                    if ((data[i] & cmd[4+i]) != cmd[4+i]) {
                        printf("conflict at %06lx\n", (unsigned long)(addr+i));
                        return false;
                    }
#endif
            } else if (pass == 1) {
#ifdef DUAL_INSTALL
                if (addr >= SECTOR) continue;
#endif
                if (memcmp(data, cmd + 4, PAGE)) {
                    cmd[0] = 2;
                    if (!modify(cmd, sizeof cmd)) return false;
                }
            } else {
                if (memcmp(data, cmd + 4, PAGE)) {
                    printf("verify failed at %06lx\n", (unsigned long)addr);
                    return false;
                }
                for (unsigned i = 0; i < PAGE; ++i) {
                    crc ^= data[i];
                    for (int bit = 0; bit < 8; ++bit)
                        crc = (crc >> 1) ^ ((crc & 1) ? 0xedb88320u : 0);
                }
            }
            if (!((pos + PAGE) % 0x100000))
                printf("pass=%u MiB=%lu\n", pass, (unsigned long)((pos + PAGE) >> 20));
        }
    }
    printf("readback CRC32=%08lx\n", (unsigned long)~crc);
    return true;
}
#else
static void pattern(uint32_t addr, uint8_t *data) {
    uint32_t state = 0x7351ab09 ^ addr;
    for (unsigned i = 0; i < PAGE; ++i) {
        state = state * 1664525u + 1013904223u;
        data[i] = state >> 24;
    }
}

static const uint32_t bases[] = {0, 0x800000, 0xfff000};

#ifdef U7_XIP_TEST
#include "hardware/clocks.h"
#include "hardware/xip_cache.h"
#include "hardware/structs/pads_qspi.h"

static const uint32_t quad_io =
    QMI_M1_RFMT_RESET |
    QMI_M1_RFMT_ADDR_WIDTH_VALUE_Q << QMI_M1_RFMT_ADDR_WIDTH_LSB |
    QMI_M1_RFMT_SUFFIX_WIDTH_VALUE_Q << QMI_M1_RFMT_SUFFIX_WIDTH_LSB |
    QMI_M1_RFMT_DUMMY_WIDTH_VALUE_Q << QMI_M1_RFMT_DUMMY_WIDTH_LSB |
    QMI_M1_RFMT_DATA_WIDTH_VALUE_Q << QMI_M1_RFMT_DATA_WIDTH_LSB |
    QMI_M1_RFMT_SUFFIX_LEN_VALUE_8 << QMI_M1_RFMT_SUFFIX_LEN_LSB |
    QMI_M1_RFMT_DUMMY_LEN_VALUE_16 << QMI_M1_RFMT_DUMMY_LEN_LSB;

static const uint32_t quad_out =
    QMI_M1_RFMT_RESET |
    QMI_M1_RFMT_DUMMY_LEN_VALUE_8 << QMI_M1_RFMT_DUMMY_LEN_LSB |
    QMI_M1_RFMT_DATA_WIDTH_VALUE_Q << QMI_M1_RFMT_DATA_WIDTH_LSB;

static bool check_map(uint32_t base, unsigned opcode, unsigned format, unsigned div,
                      unsigned delay) {
    qmi_hw->m[1].timing = (2u << QMI_M1_TIMING_COOLDOWN_LSB) |
                          (delay << QMI_M1_TIMING_RXDELAY_LSB) | div;
    qmi_hw->m[1].rcmd = opcode; // EB mode byte 00 keeps each transaction independent.
    qmi_hw->m[1].rfmt = format;
    xip_cache_invalidate_all();
    uint32_t expected[PAGE / 4], data[PAGE / 4];
    unsigned errors = 0, elapsed = 0;
    for (unsigned i = 0; i < count_of(bases); ++i) {
        for (unsigned pos = 0; pos < SECTOR; pos += PAGE) {
            uint32_t offset = bases[i] + pos;
            const volatile uint32_t *src = (const volatile uint32_t *)(base + offset);
            pattern(offset, (uint8_t *)expected);
            uint32_t start = time_us_32();
            for (unsigned j = 0; j < PAGE / 4; ++j) data[j] = src[j];
            elapsed += time_us_32() - start;
            for (unsigned j = 0; j < PAGE / 4; ++j) errors += data[j] != expected[j];
        }
    }
    printf("base=%08lx cmd=%02x kHz=%u delay=%u errors=%u/3072 us=%u\n",
           (unsigned long)base, opcode, clock_get_hz(clk_sys) / div / 1000,
           delay, errors, elapsed);
    return errors == 0;
}

static bool test_xip(void) {
    uint32_t old_timing = qmi_hw->m[1].timing;
    uint32_t old_format = qmi_hw->m[1].rfmt;
    uint32_t old_cmd = qmi_hw->m[1].rcmd;
    uint32_t pads[5];
    for (int i = 0; i < 5; ++i) pads[i] = pads_qspi_hw->io[i];
    pads_qspi_hw->io[0] = 2u << PADS_QSPI_GPIO_QSPI_SCLK_DRIVE_LSB |
                          PADS_QSPI_GPIO_QSPI_SCLK_SLEWFAST_BITS;
    for (int i = 1; i <= 4; ++i)
        hw_clear_bits(&pads_qspi_hw->io[i], PADS_QSPI_GPIO_QSPI_SD0_SCHMITT_BITS);
    gpio_set_function(CS, GPIO_FUNC_XIP_CS1);
    const uint32_t raw = XIP_NOCACHE_NOALLOC_BASE + 0x1000000;
    const uint32_t cached = XIP_BASE + 0x1000000;
    bool ok = check_map(raw, 3, QMI_M1_RFMT_RESET, 10, 0);
    for (unsigned div = 8; div >= 2; div /= 2) {
        unsigned delay = div == 2 ? 2 : 1;
        ok &= check_map(raw, 0x6b, quad_out, div, delay);
        ok &= check_map(raw, 0xeb, quad_io, div, delay);
        ok &= check_map(cached, 0xeb, quad_io, div, delay);
    }
    sleep_us(10);
    gpio_set_function(CS, GPIO_FUNC_SIO);
    qmi_hw->m[1].timing = old_timing;
    qmi_hw->m[1].rfmt = old_format;
    qmi_hw->m[1].rcmd = old_cmd;
    for (int i = 0; i < 5; ++i) pads_qspi_hw->io[i] = pads[i];
    xip_cache_invalidate_all();
    return ok;
}
#endif

static bool test_sectors(void) {
    bool passed = true;
#ifdef U7_XIP_TEST
    uint8_t status_cmd = 0x35, status;
    if (!transfer(&status_cmd, 1, &status, 1)) return false;
    printf("SR2=%02x QE=%u\n", status, (status >> 1) & 1);
    if (!(status & 2)) return false;
#endif
    uint8_t cmd[4 + PAGE], actual[PAGE];
    // Write all three before reading back to expose address aliasing.
    for (unsigned phase = 0; phase < 4; ++phase) {
#ifdef U7_XIP_TEST
        if (phase == 2) passed = test_xip();
#endif
        const char *names[] = {"program", "verify", "erase", "blank"};
        for (unsigned i = 0; i < count_of(bases); ++i) {
            for (uint32_t addr = bases[i]; addr < bases[i] + SECTOR; addr += PAGE) {
                cmd[1] = addr >> 16;
                cmd[2] = addr >> 8;
                cmd[3] = addr;
                if (phase == 2) {
                    cmd[0] = 0x20;
                    if (!modify(cmd, 4)) return false;
                    break;
                }
                pattern(addr, cmd + 4);
                if (phase == 0) {
                    cmd[0] = 0x02;
                    if (!modify(cmd, sizeof cmd)) return false;
                } else {
                    cmd[0] = 0x03;
                    if (phase == 3) memset(cmd + 4, 0xff, PAGE);
                    if (!transfer(cmd, 4, actual, PAGE) || memcmp(actual, cmd + 4, PAGE)) {
                        printf("mismatch at %06lx\n", (unsigned long)addr);
                        return false;
                    }
                }
            }
            printf("%s %06lx 4096 bytes OK\n", names[phase], (unsigned long)bases[i]);
        }
    }
    return passed;
}
#endif

#endif

static void probe(void) {
    const uint8_t id_cmd[] = {0x9f};
    const uint8_t sfdp_cmd[] = {0x5a, 0, 0, 0, 0};
    uint8_t id[3], header[16];
    if (!transfer(id_cmd, sizeof id_cmd, id, sizeof id) ||
        !transfer(sfdp_cmd, sizeof sfdp_cmd, header, sizeof header)) {
        puts("QMI timeout");
        return;
    }
    printf("U7 GP0 JEDEC=%02x%02x%02x SFDP=%02x%02x%02x%02x\n",
           id[0], id[1], id[2], header[0], header[1], header[2], header[3]);
    if (memcmp(header, "SFDP", 4) || header[8] != 0 || header[11] < 2) return;
    uint8_t table_cmd[] = {0x5a, header[14], header[13], header[12], 0};
    uint8_t table[8];
    if (!transfer(table_cmd, sizeof table_cmd, table, sizeof table)) return;
    uint32_t density;
    memcpy(&density, table + 4, sizeof density);
    if (density >= 0x80000000u) return;
    uint32_t bytes = (density + 1) / 8;
    printf("SFDP v%u.%u bytes=%lu\n", header[5], header[4], (unsigned long)bytes);
    if (bytes < 1024 || bytes > 0x1000000) return;
    static bool scanned;
    if (scanned) return;
#ifdef U7_INSTALL
    scanned = true;
    if (bytes == 0x1000000 && !memcmp(id, "\x1f\x89\x01", 3) && ready(false))
        puts(install_image(bytes) ? "INSTALL PASS" : "INSTALL FAIL");
    else
        puts("INSTALL blocked");
    return;
#endif
    uint8_t first[512], second[512];
    uint32_t blank = 0;
    for (uint32_t offset = 0; offset < bytes; offset += sizeof first) {
        uint8_t cmd[] = {3, offset >> 16, offset >> 8, offset};
        unsigned size = MIN(bytes - offset, sizeof first);
        if (!transfer(cmd, sizeof cmd, first, size) ||
            !transfer(cmd, sizeof cmd, second, size)) {
            printf("read timeout at %06lx\n", (unsigned long)offset);
            return;
        }
        if (memcmp(first, second, size)) {
            printf("repeat FAIL at %06lx\n", (unsigned long)offset);
            return;
        }
        for (unsigned j = 0; j < size; ++j) blank += first[j] == 0xff;
        if ((offset + size) % 0x100000 == 0)
            printf("checked=%lu MiB\n", (unsigned long)((offset + size) >> 20));
    }
    printf("repeat=OK FF=%lu/%lu\n", (unsigned long)blank, (unsigned long)bytes);
    scanned = true;
#ifdef U7_WRITE_TEST
    const uint8_t expected[] = {0x1f, 0x89, 0x01};
    if (bytes != 0x1000000 || blank != bytes || memcmp(id, expected, sizeof id)) {
        puts("Write test blocked: unexpected device or nonblank data");
        return;
    }
    puts(test_sectors() ? "U7 test PASS" : "U7 test FAIL");
#endif
}

int main(void) {
    gpio_init(CS);
    gpio_put(CS, true);
    gpio_set_dir(CS, GPIO_OUT);
    rom_connect_internal_flash();
    stdio_init_all();
    while (true) {
        if (stdio_usb_connected()) probe();
        sleep_ms(1000);
    }
}
