#pragma once
/* Core 0 only. TIMER0 TIMERAWL (RP2350), free-running microseconds.
 * Unsigned differences also work across a single timer rollover. */
static inline uint32_t stamp(void)
{
    return *(volatile uint32_t *)0x400b0028u;
}

typedef struct {
    uint32_t count, total, top[8];
} StepTimes;

static volatile struct {
    uint32_t planned, blocked, published, apu, render, copy, mix, publish;
    StepTimes times[2]; /* skipped, drawn */
} wide_stats;

static void record_step(unsigned drawn, uint32_t dt)
{
    volatile StepTimes *t = &wide_stats.times[drawn];
    ++t->count;
    t->total += dt;
    for (unsigned i = 0; i < 8 && dt; ++i) {
        if (dt > t->top[i]) {
            unsigned smaller = t->top[i];
            t->top[i] = dt;
            dt = smaller;
        }
    }
}

void __real_APUExecute(void);
void __wrap_APUExecute(void)
{
    uint32_t start = stamp();
    __real_APUExecute();
    wide_stats.apu += stamp() - start;
}

void profile_redraw(void);
void S9xUpdateScreen(void)
{
    uint32_t start = stamp();
    profile_redraw();
    wide_stats.render += stamp() - start;
}
