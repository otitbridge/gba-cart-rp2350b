#include <assert.h>
#include "../rp/m24_pace.h"

int main(void)
{
    Pace p = {0};
    uint32_t start = UINT32_MAX - 9000u, now = start;
    for (unsigned i = 0; i <= 7200; i++) {
        now += pace_delay(&p, now);
        assert(now - start == i * 50000u / 3);
        now += 12000;
    }
    now += 80000;
    assert(pace_delay(&p, now) == 0);
    assert(pace_delay(&p, now + 10000) == 6667);
}
