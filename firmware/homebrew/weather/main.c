#include "weather.h"
#include "../glyph.h"

#define REG16(addr) (*(volatile uint16_t *)(addr))
#define DISPLAY REG16(0x04000000)
#define VCOUNT REG16(0x04000006)
#define RGB(r,g,b) ((r) | (g) << 5 | (b) << 10)

enum { BACK, WHITE, WARM, AQUA, BLUE, MUTED, ALERT };
static volatile uint16_t *page;

static void box(int x, int y, int width, int height, unsigned ink) {
    // Mode 4 packs two pixels per halfword. All rectangles are even-aligned.
    for (int row = y; row < y + height; ++row)
        for (int col = x; col < x + width; col += 2)
            page[row * 120 + col / 2] = ink * 257;
}

static void text(int x, int y, const char *s, int size, unsigned ink) {
    while (*s) {
        char ch = *s++;
        unsigned bits = glyph(ch);
        for (int row = 0; row < 5; ++row) {
            for (int col = 0; col < 3; ++col)
                if (bits & (4 >> col))
                    box(x + col * size, y + row * size, size, size, ink);
            bits >>= 3;
        }
        if (ch == ' ') x += 2 * size;
        else if (ch == '[' || ch == ']') x += 3 * size;
        else x += 4 * size;
    }
}

static void value(int y, int n, int decimals) {
    char buffer[9];
    buffer[8] = 0;
    int i = 8;
    unsigned magnitude = n < 0 ? -n : n;
    do {
        buffer[--i] = '0' + magnitude % 10;
        magnitude /= 10;
        if (--decimals == 0) buffer[--i] = '.';
    } while (magnitude || decimals >= 0);
    if (n < 0) buffer[--i] = '-';
    text(194 - (8 - i) * 16, y, buffer + i, 4, WHITE);
}

static void draw(const WeatherFrame *frame, bool stale) {
    bool live = !stale && frame->status == WEATHER_OK;
    box(0, 0, 240, 160, BACK);
    text(4, 9, "[GBA-CART-RP2350] BME280", 2, WHITE);
    text(stale || live ? 194 : 188, 9, stale ? "WAIT" : live ? "LIVE" : "I2C ERR",
         2, live ? AQUA : ALERT);
    if (live) box(228, 11, 6, 6, frame->sequence & 1 ? AQUA : MUTED);
    const char *labels[] = {"TEMP", "RH", "PRESS"};
    const char *units[] = {"C", "%", "hPa"};
    for (int i = 0; i < 3; ++i) {
        int y = 36 + 44 * i;
        box(12, y - 11, 216, 1, MUTED);
        box(12, y, 4, 20, WARM + i);
        text(24, y + 5, labels[i], 2, WARM + i);
        text(204, y + 5, units[i], 2, WARM + i);
        if (!live) text(144, y, "---", 4, MUTED);
    }
    if (live) {
        value(36, frame->temperature, 2);
        value(80, frame->humidity, 2);
        value(124, frame->pressure, 1);
    }
}

static void vblank(void) {
    while (VCOUNT >= 160) {}
    while (VCOUNT < 160) {}
}

int main(void) {
    REG16(0x04000204) = 0x4317;
    DISPLAY = 0x80;
    const uint16_t colors[] = {RGB(2,4,7), RGB(31,31,30), RGB(31,19,8), RGB(7,29,23),
                               RGB(12,22,31), RGB(8,12,16), RGB(31,12,10)};
    for (unsigned i = 0; i < sizeof colors / sizeof colors[0]; ++i)
        REG16(0x05000000 + i * 2) = colors[i];
    const volatile WeatherFrame *source = (const volatile WeatherFrame *)(0x08000000 + WEATHER_OFFSET);
    unsigned last = 0, age = 0, bank = 0;
    WeatherFrame current = {0};
    for (;;) {
        page = (volatile uint16_t *)(0x06000000 + bank * 0xa000);
        draw(&current, age >= 180 || !last);
        vblank();
        DISPLAY = 0x404 | (bank << 4);
        bank ^= 1;
        do {
            vblank();
            WeatherFrame next = *source;
            if (next.sequence && next.sequence != last && next.sequence == source->sequence &&
                (next.status == WEATHER_OK || next.status == WEATHER_ERROR) &&
                next.checksum == weather_checksum(&next)) {
                current = next;
                last = next.sequence;
                age = 0;
                break;
            }
        } while (++age != 180);
    }
}
