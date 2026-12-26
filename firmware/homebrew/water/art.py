"""Build original indexed pixel art and the GBA tile map for the water demo."""
import math
import random
import struct
import sys
from pathlib import Path

WIDTH, HEIGHT, HORIZON = 256, 160, 74
palette = [(0, 0, 0)]
pixels = bytearray(WIDTH * HEIGHT)


def color(rgb):
    palette.append(rgb)
    return len(palette) - 1


def ramp(start, end, steps):
    return [color(tuple(round(a + (b - a) * i / (steps - 1)) for a, b in zip(start, end)))
            for i in range(steps)]


def span(y, left, right, ink):
    left, right = max(0, left), min(WIDTH, right)
    if left < right:
        pixels[y * WIDTH + left:y * WIDTH + right] = bytes([ink]) * (right - left)


def ridge(points, ink):
    for (x0, y0), (x1, y1) in zip(points, points[1:]):
        for x in range(x0, x1):
            top = y0 + (y1 - y0) * (x - x0) // (x1 - x0)
            for y in range(top, HORIZON):
                pixels[y * WIDTH + x] = ink


sky = ramp((24, 35, 76), (250, 157, 119), 24)
lake = ramp((58, 74, 112), (9, 30, 57), 18)
sun = color((255, 222, 155))
mist = color((242, 155, 125))
far = color((107, 74, 111))
near = color((50, 53, 88))
shore = color((23, 37, 63))
foam = ramp((212, 144, 134), (84, 96, 139), 6)
glints = ramp((103, 112, 156), (30, 62, 93), 8)
hud = color((224, 223, 225))
hud_background = color((17, 24, 54))

for y in range(HORIZON):
    span(y, 0, WIDTH, sky[y * len(sky) // HORIZON])

for y in range(26, 57):
    radius = math.isqrt(16 ** 2 - (y - 41) ** 2)
    span(y, 167 - radius, 168 + radius, sun)

for y, x, length in [(34, 42, 50), (35, 51, 34), (49, 137, 58), (51, 147, 49),
                     (55, 24, 41), (56, 21, 57), (61, 176, 64)]:
    span(y, x, x + length, mist)

ridge([(0, 54), (18, 57), (42, 45), (49, 43), (67, 55), (73, 53), (88, 61),
       (113, 55), (133, 65), (163, 62), (186, 57), (211, 46), (228, 53), (256, 48)], far)
ridge([(0, 61), (23, 49), (36, 52), (44, 60), (60, 58), (86, 70), (112, 73),
       (181, 71), (207, 67), (223, 59), (235, 62), (247, 55), (256, 57)], near)
ridge([(0, 64), (24, 66), (57, 71), (102, 73), (199, 73), (227, 70), (256, 65)], shore)

for y in range(HORIZON, HEIGHT):
    depth = y - HORIZON
    span(y, 0, WIDTH, lake[min(len(lake) - 1, depth * len(lake) // 86)])
    # Tapered shoreline reflections give the horizontal displacement a visible edge.
    left = 46 - depth // 3 + int(4 * math.sin(depth / 3))
    right = 218 + depth // 4 + int(5 * math.sin(depth / 3.5))
    span(y, 0, left, shore if depth < 12 else lake[min(17, depth // 5 + 2)])
    span(y, right, WIDTH, shore if depth < 16 else lake[min(17, depth // 5 + 2)])

rng = random.Random(2350)
for y in range(HORIZON + 2, HEIGHT):
    depth = y - HORIZON
    for _ in range(2 + depth // 20):
        x = rng.randrange(8, 247)
        width = rng.randrange(2, 6 + depth // 5)
        span(y, x, x + width, glints[min(7, depth // 13 + rng.randrange(2))])
    if depth % 7 in (3, 4, 5):
        center = 165 + int(7 * math.sin(depth / 7)) + rng.randrange(-5, 6)
        width = rng.randrange(3, 12 + depth // 4)
        span(y, center - width, center + width, foam[min(5, depth // 15)])
        if depth % 7 == 4:
            span(y, center - width // 2, center + width // 2, foam[max(0, depth // 18 - 1)])

# Compact status legend stays in the static sky.
font = {
    'A': (2, 5, 7, 5, 5), 'B': (6, 5, 6, 5, 6), 'E': (7, 4, 6, 4, 7),
    'P': (7, 5, 7, 4, 4), 'R': (6, 5, 6, 5, 5),
    'V': (5, 5, 5, 5, 2), 'W': (5, 5, 7, 7, 5), '0': (7, 5, 5, 5, 7),
    '2': (7, 1, 7, 4, 7), '3': (7, 1, 7, 1, 7), '5': (7, 4, 7, 1, 7),
    ' ': (0, 0, 0, 0, 0), ':': (0, 2, 0, 2, 0),
}


def label(x, y, text):
    for index, char in enumerate(text):
        for row, bits in enumerate(font[char]):
            for column in range(3):
                if bits & (4 >> column):
                    pixels[(y + row) * WIDTH + x + 4 * index + column] = hud


for y in range(8, 21):
    span(y, 16, 61, hud_background)
    span(y, 205, 240, hud_background)
for y in range(12, 17):
    span(y, 20, 25, 250)
label(29, 12, "RP2350B")
label(209, 12, "A: WAVE")

tiles = bytearray()
for tile_y in range(20):
    for tile_x in range(32):
        for row in range(8):
            start = (tile_y * 8 + row) * WIDTH + tile_x * 8
            tiles.extend(pixels[start:start + 8])

out = Path(sys.argv[1])
palette += [(0, 0, 0)] * (256 - len(palette))
palette[250] = (248, 72, 72)
colors = [r // 8 | (g // 8) << 5 | (b // 8) << 10 for r, g, b in palette]
(out / "palette.bin").write_bytes(struct.pack("<256H", *colors))
(out / "tiles.bin").write_bytes(tiles)
(out / "map.bin").write_bytes(struct.pack("<1024H", *range(640), *([0] * 384)))
