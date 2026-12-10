"""Generate the 240x160 BGR555 background and its 16-bit word sum.

Writes art.bin (76,800 bytes) and art.h (ART_SUM) into the output directory.
"""
import math
import sys
from pathlib import Path

out = Path(sys.argv[1])
W, H = 240, 160


def rgb(r, g, b):
    return (min(31, b) << 10) | (min(31, g) << 5) | min(31, r)


pixels = []
for y in range(H):
    for x in range(W):
        hill = 110 + 18 * math.sin(x / 23.0) + 9 * math.sin(x / 7.0 + 1.3)
        if y < hill:  # sky: vertical gradient with faint bands
            t = y / hill
            c = rgb(6 + int(10 * t), 12 + int(12 * t), 26 - int(6 * t) + (x // 40 + y // 20) % 2)
        else:  # ground: checker of two greens
            c = rgb(4, 14 + 4 * ((x // 8 + y // 8) % 2), 6)
        pixels.append(c)

data = b"".join(p.to_bytes(2, "little") for p in pixels)
(out / "art.bin").write_bytes(data)
(out / "art.h").write_text("#define ART_SUM 0x%04xu\n" % (sum(pixels) & 0xFFFF))
