#pragma once
#include <stdint.h>

/* M11 header slack before the probe result. Top eight in descending order:
 * nearest-rank p99.9 of 7200 observations is the eighth largest. */
typedef struct {
    uint32_t mode, apu, render, mix, hash, top[8];
} Profile;
#define PROFILE ((volatile Profile *)0x2007c040)
_Static_assert(sizeof(Profile) <= 192, "report overlap");
uint32_t profile_clock(void);
