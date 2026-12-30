/* Standalone RP2350 transport. Wiring and chained DMA follow firmware/main.c. */
#include "bus.h"
#include "hardware/dma.h"
#include "hardware/structs/bus_ctrl.h"
#include "pico/multicore.h"
#include "cart.pio.h"
#include "window.pio.h"

enum { CS = 20, WR = 22, AD = 24, BITS = CART_BITS };
static Sender *sender;
static volatile uint32_t *trace;
static unsigned observer, cursor;

static void seed(PIO pio, enum pio_src_dest reg, uint32_t value)
{
    pio_sm_put(pio, 0, value);
    pio_sm_exec(pio, 0, pio_encode_pull(false, true));
    pio_sm_exec(pio, 0, pio_encode_mov(reg, pio_osr));
}

static void __not_in_flash_func(prefetch)(void)
{
    const volatile uint16_t *base = (const volatile uint16_t *)sender->window;
    unsigned prepared = UINT32_MAX;
    while (true) {
        if (!gpio_get(CS)) {
            prepared = UINT32_MAX;
            continue;
        }
        unsigned index = (gpio_get_all64() >> AD) & (WINDOW / 2 - 1);
        if (index == prepared || !gpio_get(CS)) continue;
        pio0->txf[1] = base[index];
        prepared = index;
    }
}

static void start_dma(void)
{
    int pointer = dma_claim_unused_channel(true);
    int data = dma_claim_unused_channel(true);
    dma_channel_config c = dma_channel_get_default_config(data);
    channel_config_set_transfer_data_size(&c, DMA_SIZE_16);
    channel_config_set_read_increment(&c, false);
    channel_config_set_high_priority(&c, true);
    channel_config_set_dreq(&c, pio_get_dreq(pio0, 1, true));
    channel_config_set_chain_to(&c, pointer);
    dma_channel_configure(data, &c, &pio0->txf[1], sender->window, 1, false);

    c = dma_channel_get_default_config(pointer);
    channel_config_set_read_increment(&c, false);
    channel_config_set_high_priority(&c, true);
    channel_config_set_dreq(&c, pio_get_dreq(pio1, 0, false));
    dma_channel_configure(pointer, &c, &dma_hw->ch[data].al3_read_addr_trig,
                          &pio1->rxf[0], 1, true);

    observer = dma_claim_unused_channel(true);
    c = dma_channel_get_default_config(observer);
    channel_config_set_read_increment(&c, false);
    channel_config_set_write_increment(&c, true);
    channel_config_set_ring(&c, true, 12);
    channel_config_set_dreq(&c, pio_get_dreq(pio2, 0, false));
    dma_channel_configure(observer, &c, trace, &pio2->rxf[0],
                          dma_encode_endless_transfer_count(), true);
}

bool bus_poll(void)
{
    unsigned end = (dma_hw->ch[observer].write_addr & 4095u) / 4;
    __dmb();
    return drain(sender, trace, &cursor, end);
}

void bus_start(Sender *s, volatile uint32_t *ring)
{
    hard_assert((uintptr_t)s->window == CART_BASE && ring && !((uintptr_t)ring & 4095));
    sender = s;
    trace = ring;
    for (unsigned pin = CS; pin <= 47; ++pin) {
        if (pin == 23) continue;
        gpio_init(pin);
        if (pin <= WR) gpio_pull_up(pin);
        else gpio_disable_pulls(pin);
        pio_gpio_init(pio0, pin);
    }
    for (unsigned i = 0; i < 3; ++i)
        hard_assert(pio_set_gpio_base(pio_get_instance(i), 16) == PICO_OK);

#ifdef SNES_HOLD_BUS
    unsigned off = pio_add_program(pio0, &cart_enable_hold_program);
    pio_sm_config cfg = cart_enable_hold_program_get_default_config(off);
    unsigned entry = off + cart_enable_hold_wrap_target;
#else
    unsigned off = pio_add_program(pio0, &cart_enable_program);
    pio_sm_config cfg = cart_enable_program_get_default_config(off);
    unsigned entry = off + cart_enable_wrap_target;
#endif
    sm_config_set_in_pins(&cfg, CS);
    sm_config_set_out_pins(&cfg, AD, 16);
    sm_config_set_out_shift(&cfg, true, false, 32);
    hard_assert(pio_sm_init(pio0, 0, entry, &cfg) == PICO_OK);

    off = pio_add_program(pio0, &cart_data_program);
    cfg = cart_data_program_get_default_config(off);
    sm_config_set_out_pins(&cfg, AD, 16);
    sm_config_set_out_shift(&cfg, true, true, 16);
    hard_assert(pio_sm_init(pio0, 1, off, &cfg) == PICO_OK);

    off = pio_add_program(pio1, &window_address_program);
    cfg = window_address_program_get_default_config(off);
    sm_config_set_in_pins(&cfg, AD);
    sm_config_set_jmp_pin(&cfg, CS);
    sm_config_set_in_shift(&cfg, false, true, BITS);
    sm_config_set_out_shift(&cfg, true, false, 32);
    hard_assert(pio_sm_init(pio1, 0, off + window_address_wrap_target, &cfg) == PICO_OK);
    seed(pio1, pio_x, (uintptr_t)s->window >> BITS);

    off = pio_add_program(pio2, &cart_observe_program);
    cfg = cart_observe_program_get_default_config(off);
    sm_config_set_in_pins(&cfg, CS);
    sm_config_set_out_shift(&cfg, true, false, 32);
    hard_assert(pio_sm_init(pio2, 0, off + cart_observe_wrap_target, &cfg) == PICO_OK);
    seed(pio2, pio_y, UINT32_MAX); /* unreachable 24-bit marker */
    busctrl_hw->priority = BUSCTRL_BUS_PRIORITY_DMA_W_BITS | BUSCTRL_BUS_PRIORITY_DMA_R_BITS;
    start_dma();
    pio_set_sm_mask_enabled(pio0, 3, true);
    pio_sm_set_enabled(pio2, 0, true);
    pio_sm_set_enabled(pio1, 0, true);
    multicore_launch_core1(prefetch);
}

#ifdef SNES_CART_TEST
extern _Noreturn void probe_fail(unsigned code);

/* Inject a burst start into PIO2; the normal observer DMA and poll path
 * must deliver it. No external /CS or /RD edges on the detached board. */
void bus_test_ack(uint32_t address, bool valid)
{
    pio_sm_set_enabled(pio2, 0, false);
    pio_sm_restart(pio2, 0);
    pio_sm_put_blocking(pio2, 0, address);
    pio_sm_exec(pio2, 0, pio_encode_pull(false, true));
    pio_sm_exec(pio2, 0, pio_encode_mov(pio_isr, pio_osr));
    pio_sm_exec(pio2, 0, pio_encode_push(false, true));
    unsigned next = (cursor + 1) % RING_WORDS;
    unsigned timeout = 100000;
    while ((dma_hw->ch[observer].write_addr & 4095u) != 4*next)
        if (!--timeout) probe_fail(49);
    __dmb();
    if (trace[cursor] != address || bus_poll() != valid) probe_fail(50);
}

void bus_test_stop(void)
{
    pio_set_sm_mask_enabled(pio2, 1, false);
    pio_set_sm_mask_enabled(pio1, 1, false);
    pio_set_sm_mask_enabled(pio0, 3, false);
    dma_channel_abort(observer);
}
#endif
