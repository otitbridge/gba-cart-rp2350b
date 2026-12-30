/* Private to the GBA receiver. Only validated pages get an overlay.
 * Rates on a page describe the preceding completed display interval. */
static struct {
    uint32_t start, step, flips, fps, sps, errors, retries, reacks;
    bool first_seen, started, retry;
} metrics;

static void measure(uint32_t step)
{
    /* The first READY may predate the receiver by many seconds.
     * Start at the first publication following its ACK. */
    if (!metrics.first_seen) {
        metrics.first_seen = true;
        return;
    }
    uint32_t hi, lo;
    do {
        hi = IO16(0x10c);
        lo = IO16(0x108);
    } while (hi != IO16(0x10c));
    uint32_t now = (hi << 16) | lo;
    if (metrics.started) {
        ++metrics.flips;
        uint32_t elapsed = now - metrics.start;
        if (elapsed < 32768) return;
        metrics.fps = (metrics.flips * 16384u + elapsed/2) / elapsed;
        metrics.sps = ((step - metrics.step) * 16384u + elapsed/2) / elapsed;
    }
    metrics.started = true;
    metrics.start = now;
    metrics.step = step;
    metrics.flips = 0;
}

static void overlay(volatile uint16_t *dst)
{
    /* Five rows of three bits, most significant row first. */
    static const uint16_t glyph[] = {
        075557, 026227, 071747, 071717, 055711, 074717, 074757, 071111, 075757, 075717,
        074644, 074317, 074647, 065654, 025755, 0 /* F S E R A space */
    };
    uint32_t values[] = {metrics.fps, metrics.sps, metrics.errors, metrics.retries, metrics.reacks};
    for (unsigned i = 0; i < 5; ++i) {
        unsigned v = values[i] > 9999 ? 9999 : values[i];
        for (int col = 4; col >= 0; --col) {
            unsigned g = col ? v % 10 : 10 + i;
            v /= 10;
            for (unsigned y = 0; y < 5; ++y) {
                unsigned row = glyph[g] >> (12 - 3*y);
                for (unsigned x = 0; x < 4; ++x)
                    dst[y*160 + i*20 + col*4 + x] = (row & (4u >> x)) ? 0x7fff : 0;
            }
        }
    }
}
