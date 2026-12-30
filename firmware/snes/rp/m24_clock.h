#pragma once
#include "hardware/clocks.h"
#include "hardware/timer.h"
#include "hardware/sync.h"
#include "hardware/vreg.h"
#include "hardware/structs/qmi.h"

// Same 75 MHz flash clock as firmware/main.c. Change QMI before starting core 1.
static void __no_inline_not_in_flash_func(m24_flash_timing)(void)
{
    uint32_t t = qmi_hw->m[0].timing;
    t &= ~(QMI_M0_TIMING_CLKDIV_BITS | QMI_M0_TIMING_RXDELAY_BITS);
    qmi_hw->m[0].timing = t | (4u << QMI_M0_TIMING_CLKDIV_LSB)
                            | (4u << QMI_M0_TIMING_RXDELAY_LSB);
    __dsb();
}

static inline void m24_raise_clock(void)
{
    m24_flash_timing();
    vreg_set_voltage(VREG_VOLTAGE_1_20);
    busy_wait_us_32(2000);
    hard_assert(set_sys_clock_khz(300000, false));
}
