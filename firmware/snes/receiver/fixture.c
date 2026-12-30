/* Exercise the M13 publisher with test patterns and the actual GBA boot image. */
#include "../link/window.h"
#include <stdio.h>

int main(void)
{
    static Window w;
    uint8_t boot[CONTROL + 1];
    Sender s;
    size_t bytes = fread(boot, 1, sizeof boot, stdin);
    if (ferror(stdin) || !sender_init(&s, &w, boot, bytes)) return 1;
    s.seq = 65534;
    for (unsigned i = 0; i < 3; ++i) {
        volatile uint16_t *pixels = sender_begin(&s);
        if (!pixels) return 2;
        for (unsigned j = 0; j < PIXELS; ++j)
            pixels[j] = (j * 73 + s.seq + 1) & 32767;
        if (!sender_publish(&s) || fwrite(&w, 1, sizeof w, stdout) != sizeof w) return 3;
        if (!sender_observe(&s, ack_offset(s.seq)/2)) return 4;
    }
    return 0;
}
