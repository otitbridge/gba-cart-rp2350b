// PIO2 SM1 drives /CS and /RD. Sample AD and the OE witness one cycle before /RD rises.
#include "hardware/clocks.h"
#include "hardware/vreg.h"
#include "xip_bench.h"
#include "large_bench.h"
static void measure(uint setup, uint width, bool replay, uint offset_bytes) {
    uint16_t code[] = {
        pio_encode_set(pio_pins, 2) | pio_encode_delay(setup - 1),
        pio_encode_set(pio_pins, 0) | pio_encode_delay(width - 2),
        pio_encode_mov(pio_isr, pio_pins),
        replay ? pio_encode_set(pio_pins, 3) : (pio_encode_set(pio_pins, 2) | pio_encode_delay(7)),
        pio_encode_push(false, true),
        pio_encode_set(pio_pins, 0) | pio_encode_delay(width - 2),
        pio_encode_mov(pio_isr, pio_pins),
        pio_encode_set(pio_pins, 3),
        pio_encode_push(false, true),
        pio_encode_jmp(9)
    };
    if (replay) code[5] = pio_encode_jmp(5); // one observed start per /CS interval
    const struct pio_program program = {.instructions=code, .length=10, .origin=-1};
    uint offset = pio_add_program(pio2, &program);
    pio_sm_config cfg = pio_get_default_sm_config();
    sm_config_set_set_pins(&cfg, CS, 2);
    sm_config_set_in_pins(&cfg, AD - 1);
    hard_assert(pio_sm_init(pio2, 1, offset, &cfg) == PICO_OK);
    pio_sm_set_pins_with_mask64(pio2, 1, 3ull << CS, 3ull << CS);
    pio_sm_set_consecutive_pindirs(pio2, 1, CS, 2, true);
    if (replay) {
        for (uint bit = 0; bit < 24; ++bit) {
            bool high = (offset_bytes >> (bit + 1)) & 1u;
            gpio_set_pulls(AD + bit, high, !high);
        }
    }
    sleep_us(20);
    uint idle = gpio_get_all64() >> AD;
    pio_sm_set_enabled(pio2, 1, true);
    uint first = pio_sm_get_blocking(pio2, 1);
    uint second = replay ? 0 : pio_sm_get_blocking(pio2, 1);
    pio_sm_set_enabled(pio2, 1, false);
    pio_remove_program(pio2, &program, offset);
    if (replay) {
        uint index = offset_bytes & (ROM_SIZE - 1);
        uint expected = rom[index] | ((uint)rom[index+1] << 8);
        printf("%u,%u,%06x,%06x,%04x,%04x,%u\n", setup, width, offset_bytes,
               (idle & 0xffffff) * 2, expected, (first >> 1) & 65535, !(first & 1));
        return;
    }
    printf("%u,%u,%04x,%04x,%u,%04x,%u\n", setup,width,idle & 65535,
           (first >> 1) & 65535,!(first & 1),(second >> 1) & 65535,!(second & 1));
}

// Two reads in one /CS interval with an explicit /RD high time between them.
// Both samples are held in X and Y, so the high time is exactly `high` cycles.
static void measure_seq(uint setup, uint width, uint high) {
    uint16_t code[] = {
        pio_encode_set(pio_pins, 2) | pio_encode_delay(setup - 1),
        pio_encode_set(pio_pins, 0) | pio_encode_delay(width - 2),
        pio_encode_mov(pio_x, pio_pins),
        pio_encode_set(pio_pins, 2) | pio_encode_delay(high - 1),
        pio_encode_set(pio_pins, 0) | pio_encode_delay(width - 2),
        pio_encode_mov(pio_y, pio_pins),
        pio_encode_set(pio_pins, 3),
        pio_encode_mov(pio_isr, pio_x),
        pio_encode_push(false, true),
        pio_encode_mov(pio_isr, pio_y),
        pio_encode_push(false, true),
        pio_encode_jmp(11)
    };
    const struct pio_program program = {.instructions=code, .length=12, .origin=-1};
    uint offset = pio_add_program(pio2, &program);
    pio_sm_config cfg = pio_get_default_sm_config();
    sm_config_set_set_pins(&cfg, CS, 2);
    sm_config_set_in_pins(&cfg, AD - 1);
    hard_assert(pio_sm_init(pio2, 1, offset, &cfg) == PICO_OK);
    pio_sm_set_pins_with_mask64(pio2, 1, 3ull << CS, 3ull << CS);
    pio_sm_set_consecutive_pindirs(pio2, 1, CS, 2, true);
    sleep_us(20);
    pio_sm_set_enabled(pio2, 1, true);
    uint first = pio_sm_get_blocking(pio2, 1);
    uint second = pio_sm_get_blocking(pio2, 1);
    pio_sm_set_enabled(pio2, 1, false);
    pio_remove_program(pio2, &program, offset);
    printf("%u,%u,%u,%04x,%u,%04x,%u\n", setup, width, high, (first >> 1) & 65535,
           !(first & 1), (second >> 1) & 65535, !(second & 1));
}

// One /CS burst of 8 reads from address 0 with `high` cycles between them.
// Returns the number of reads whose value or output enable was wrong.
static uint burst_errors(uint setup, uint width, uint high) {
    enum { N = 8 };
    uint16_t code[] = {
        pio_encode_set(pio_pins, 2) | pio_encode_delay(setup - 1),
        pio_encode_set(pio_x, N - 1),
        pio_encode_set(pio_pins, 0) | pio_encode_delay(width - 2),   // loop
        pio_encode_mov(pio_isr, pio_pins),
        pio_encode_set(pio_pins, 2) | pio_encode_delay(high - 3),
        pio_encode_push(false, true),
        pio_encode_jmp_x_dec(2),
        pio_encode_set(pio_pins, 3),
        pio_encode_jmp(8),
    };
    const struct pio_program program = {.instructions=code, .length=9, .origin=-1};
    uint offset = pio_add_program(pio2, &program);
    pio_sm_config cfg = pio_get_default_sm_config();
    sm_config_set_set_pins(&cfg, CS, 2);
    sm_config_set_in_pins(&cfg, AD - 1);
    sm_config_set_fifo_join(&cfg, PIO_FIFO_JOIN_RX);
    hard_assert(pio_sm_init(pio2, 1, offset, &cfg) == PICO_OK);
    pio_sm_set_pins_with_mask64(pio2, 1, 3ull << CS, 3ull << CS);
    pio_sm_set_consecutive_pindirs(pio2, 1, CS, 2, true);
    sleep_us(20);
    pio_sm_set_enabled(pio2, 1, true);
    uint errors = 0;
    for (uint i = 0; i < N; ++i) {
        uint sample = pio_sm_get_blocking(pio2, 1);
        uint expected = rom[2 * i] | ((uint)rom[2 * i + 1] << 8);
        errors += ((sample >> 1) & 65535) != expected || (sample & 1);
    }
    pio_sm_set_enabled(pio2, 1, false);
    pio_remove_program(pio2, &program, offset);
    return errors;
}

int main(void) {
    init_bus();
    pio_sm_set_enabled(pio2, 0, false);
    for (uint pin=AD; pin<=40; ++pin) gpio_pull_down(pin);
    pio2->input_sync_bypass |= 0x1ffffu << (AD-1-16);
    pio_gpio_init(pio2, CS);
    pio_gpio_init(pio2, RD);
    stdio_init_all();
    for (;;) {
        int cmd = getchar_timeout_us(1000);
#ifdef DUAL_XIP_BENCH
        static bool started;
        if (started || cmd != 'L') continue;
        started = true;
#endif
        if (cmd == 'r') {
            static const uint offsets[] = {0x0000b4, 0x1ffffe0, 0x1ffffe2, 0x1ffffe4, 0x1ffffe6, 0x1ffffe8, 0x1ffffea, 0x1ffffec, 0x1ffffee, 0x1fffff0, 0x1fffff2, 0x00009c, 0x00009e, 0x00009e, 0x0000a0, 0x0000a0, 0x0000a2, 0x0000a2, 0x0000a4, 0x0000a4, 0x0000a6, 0x0000a6, 0x0000a8, 0x0000a8, 0x0000aa, 0x0000aa, 0x0000ac, 0x0000ac, 0x0000ae, 0x0000ae, 0x0000b0, 0x0000b0, 0x0000b2, 0x0000b2, 0x0000b4, 0x0000b4, 0x0000b6, 0x0000b6, 0x00009e, 0x000004, 0x000006, 0x000008, 0x00000a, 0x00000c, 0x00000e, 0x000010, 0x000012, 0x000014};
            const uint setups[] = {2,8,16,32}, widths[] = {4,8,16,32};
            for (uint i=0;i<4;++i)
                for (uint j=0;j<4;++j)
                    for (uint k=0;k<count_of(offsets);++k)
                        measure(setups[i], widths[j], true, offsets[k]);
            puts("END replay");
            continue;
        }
        if (cmd == 'o' || cmd == 'f') {  // PIO2 observer and timestamp DMA on/off
            stop_trace();
            pio_sm_set_enabled(pio2, 0, false);
            pio_sm_clear_fifos(pio2, 0);
            if (cmd == 'o') {
                restart_observer(MARKER);
                arm_trace();
                pio_sm_set_enabled(pio2, 0, true);
            }
            printf("observer=%s Hz\n", cmd == 'o' ? "on" : "off");
            continue;
        }
        if (cmd == 'p') {
            uint valid, end = trace_end(&valid);
            printf("pairs=%u end=%u last=%06lx@%lu Hz\n", valid, end,
                   (unsigned long)trace_ring[(end + RING - 1) % RING] * 2,
                   (unsigned long)stamp_ring[(end + RING - 1) % RING]);
            continue;
        }
        if (cmd == 'b' || cmd == 'B') {  // DMA bus priority on/off
            busctrl_hw->priority = cmd == 'b' ?
                BUSCTRL_BUS_PRIORITY_DMA_W_BITS | BUSCTRL_BUS_PRIORITY_DMA_R_BITS : 0;
            printf("dma_priority=%s Hz\n", cmd == 'b' ? "on" : "off");
            continue;
        }
        if (cmd == 'x') {  // serve from the QSPI flash and time each read
            xip_bench();
            continue;
        }
        if (cmd == 'L' || cmd == 'W') {  // large ROM: SRAM and flash parts ('W': no wider window)
            large_bench(cmd == 'L' ? 2 : 1);
            continue;
        }
        if (cmd == 'k') {  // repeated 8-read bursts near the sequential limit
            static const uint8_t cond[][3] = {
                {8, 14, 9}, {8, 16, 7}, {8, 16, 9}, {8, 18, 5}, {8, 18, 7},
                {8, 20, 3}, {8, 20, 5}, {8, 22, 3}, {8, 27, 9}};
            printf("clk_sys=%lu Hz; setup,width,high,bursts,bad_reads\n",
                   (unsigned long)clock_get_hz(clk_sys));
            for (uint c = 0; c < count_of(cond); ++c) {
                uint bad = 0;
                for (uint r = 0; r < 2000; ++r) bad += burst_errors(cond[c][0], cond[c][1], cond[c][2]);
                printf("%u,%u,%u,2000,%u\n", cond[c][0], cond[c][1], cond[c][2], bad);
            }
            puts("END stress");
            continue;
        }
        if (cmd >= '1' && cmd <= '3') {
            static const uint khz[] = {150000, 250000, 300000};
            vreg_set_voltage(VREG_VOLTAGE_1_20);
            sleep_ms(2);
            bool ok = set_sys_clock_khz(khz[cmd - '1'], false);
            printf("set=%s clk_sys=%lu Hz\n", ok ? "ok" : "fail",
                   (unsigned long)clock_get_hz(clk_sys));
            continue;
        }
        if (cmd == 's') {
            for (uint pin=AD; pin<=47; ++pin) gpio_pull_down(pin);
            printf("clk_sys=%lu Hz; setup,width,high,first,oe1,second,oe2\n",
                   (unsigned long)clock_get_hz(clk_sys));
            const uint setups[] = {2,8}, widths[] = {12,16,20,24,32}, highs[] = {3,4,5,9};
            for (uint i=0;i<2;++i)
                for (uint j=0;j<5;++j)
                    for (uint k=0;k<4;++k) measure_seq(setups[i],widths[j],highs[k]);
            puts("END seq");
            continue;
        }
        if (cmd != 'm') continue;
        for (uint pin=AD; pin<=47; ++pin) gpio_pull_down(pin);
        printf("clk_sys=%lu Hz; setup,width,idle,first,oe1,second,oe2\n",
               (unsigned long)clock_get_hz(clk_sys));
        const uint setups[] = {2,8,16,32}, widths[] = {4,8,16,32};
        for (uint i=0;i<4;++i)
            for (uint j=0;j<4;++j) measure(setups[i],widths[j],false,0);
        puts("END timing");
    }
}
