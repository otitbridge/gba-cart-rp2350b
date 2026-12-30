#include <assert.h>
#include "../strip.h"

int main(void)
{
    uint16_t strip[S9X_STRIP_ROWS * 256];
    uint8_t image[GBA_BYTES];
    for (int blue = 0; blue <= 1; ++blue) {
        StripOutput out = {image, 0, 224};
        assert(!strip_copy(&out, strip, 0, 3, 239));
        assert(!strip_copy(&out, strip, 0, S9X_STRIP_ROWS, 224));
        assert(!strip_copy(&out, strip, 2, 3, 224));
        for (int i = 0; i < S9X_STRIP_ROWS * 256; ++i)
            strip[i] = 0x8000 | (blue ? 31 : 0x7c00);
        for (unsigned start = 0; start < 224;) {
            unsigned end = start + start % S9X_STRIP_ROWS;
            if (end > 223) end = 223;
            assert(strip_copy(&out, strip, start, end, 224));
            start = end + 1;
        }
        assert(out.next_row == GBA_HEIGHT);
        for (int i = 0; i < GBA_BYTES; i += 2) {
            assert(image[i] == (blue ? 0 : 31));
            assert(image[i+1] == (blue ? 124 : 0));
        }
    }

    /* A coordinate ramp checks every sample position independently of strip_copy. */
    StripOutput out = {image, 0, 224};
    for (unsigned y = 0; y < 224; ++y) {
        for (unsigned x = 0; x < 256; ++x)
            strip[x] = ((x + y * 256) & 0x7fff);
        assert(strip_copy(&out, strip, y, y, 224));
    }
    assert(out.next_row == GBA_HEIGHT);
    for (unsigned y = 0; y < GBA_HEIGHT; ++y) {
        for (unsigned x = 0; x < GBA_WIDTH; ++x) {
            unsigned sx = (unsigned)((x + 0.5) * 256 / GBA_WIDTH);
            unsigned sy = (unsigned)((y + 0.5) * 224 / GBA_HEIGHT);
            unsigned i = 2 * (y * GBA_WIDTH + x);
            unsigned pixel = image[i] | (image[i+1] << 8);
            unsigned original = (pixel >> 10) | (pixel & 992) | ((pixel & 31) << 10);
            assert(original == ((sx + sy*256) & 0x7fff));
        }
    }
}
