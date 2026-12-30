#include "m24_clock.h"
#include "m24_pace.h"

void m24_play_start(void)
{
    m24_raise_clock();
}

void m24_pace(void)
{
    static Pace pace;
    uint32_t wait = pace_delay(&pace, time_us_32());
    if (wait) busy_wait_us_32(wait);
}
