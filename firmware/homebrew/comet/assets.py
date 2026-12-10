"""Generate graphics, palettes and music tables for COMET RAIN as a C header.

All art and the tune are original and drawn procedurally here.
Usage: python3 assets.py OUTPUT_DIR  (writes assets.h)
"""
import math
import sys
from pathlib import Path


def rgb(r, g, b):  # 0..31 each, BGR555
    return (b << 10) | (g << 5) | r


# ---- 5x7 font, tiles at their ASCII codes (32..95) ----
FONT = {
    "0": [" ### ", "#   #", "#  ##", "# # #", "##  #", "#   #", " ### "],
    "1": ["  #  ", " ##  ", "  #  ", "  #  ", "  #  ", "  #  ", " ### "],
    "2": [" ### ", "#   #", "    #", "   # ", "  #  ", " #   ", "#####"],
    "3": ["#####", "   # ", "  #  ", "   # ", "    #", "#   #", " ### "],
    "4": ["   # ", "  ## ", " # # ", "#  # ", "#####", "   # ", "   # "],
    "5": ["#####", "#    ", "#### ", "    #", "    #", "#   #", " ### "],
    "6": ["  ## ", " #   ", "#    ", "#### ", "#   #", "#   #", " ### "],
    "7": ["#####", "    #", "   # ", "  #  ", " #   ", " #   ", " #   "],
    "8": [" ### ", "#   #", "#   #", " ### ", "#   #", "#   #", " ### "],
    "9": [" ### ", "#   #", "#   #", " ####", "    #", "   # ", " ##  "],
    "A": [" ### ", "#   #", "#   #", "#####", "#   #", "#   #", "#   #"],
    "B": ["#### ", "#   #", "#   #", "#### ", "#   #", "#   #", "#### "],
    "C": [" ### ", "#   #", "#    ", "#    ", "#    ", "#   #", " ### "],
    "D": ["#### ", "#   #", "#   #", "#   #", "#   #", "#   #", "#### "],
    "E": ["#####", "#    ", "#    ", "#### ", "#    ", "#    ", "#####"],
    "F": ["#####", "#    ", "#    ", "#### ", "#    ", "#    ", "#    "],
    "G": [" ### ", "#   #", "#    ", "# ###", "#   #", "#   #", " ####"],
    "H": ["#   #", "#   #", "#   #", "#####", "#   #", "#   #", "#   #"],
    "I": [" ### ", "  #  ", "  #  ", "  #  ", "  #  ", "  #  ", " ### "],
    "J": ["  ###", "   # ", "   # ", "   # ", "   # ", "#  # ", " ##  "],
    "K": ["#   #", "#  # ", "# #  ", "##   ", "# #  ", "#  # ", "#   #"],
    "L": ["#    ", "#    ", "#    ", "#    ", "#    ", "#    ", "#####"],
    "M": ["#   #", "## ##", "# # #", "# # #", "#   #", "#   #", "#   #"],
    "N": ["#   #", "#   #", "##  #", "# # #", "#  ##", "#   #", "#   #"],
    "O": [" ### ", "#   #", "#   #", "#   #", "#   #", "#   #", " ### "],
    "P": ["#### ", "#   #", "#   #", "#### ", "#    ", "#    ", "#    "],
    "Q": [" ### ", "#   #", "#   #", "#   #", "# # #", "#  # ", " ## #"],
    "R": ["#### ", "#   #", "#   #", "#### ", "# #  ", "#  # ", "#   #"],
    "S": [" ####", "#    ", "#    ", " ### ", "    #", "    #", "#### "],
    "T": ["#####", "  #  ", "  #  ", "  #  ", "  #  ", "  #  ", "  #  "],
    "U": ["#   #", "#   #", "#   #", "#   #", "#   #", "#   #", " ### "],
    "V": ["#   #", "#   #", "#   #", "#   #", "#   #", " # # ", "  #  "],
    "W": ["#   #", "#   #", "#   #", "# # #", "# # #", "# # #", " # # "],
    "X": ["#   #", "#   #", " # # ", "  #  ", " # # ", "#   #", "#   #"],
    "Y": ["#   #", "#   #", " # # ", "  #  ", "  #  ", "  #  ", "  #  "],
    "Z": ["#####", "    #", "   # ", "  #  ", " #   ", "#    ", "#####"],
    ":": ["     ", "  #  ", "  #  ", "     ", "  #  ", "  #  ", "     "],
    "-": ["     ", "     ", "     ", "#####", "     ", "     ", "     "],
    "!": ["  #  ", "  #  ", "  #  ", "  #  ", "  #  ", "     ", "  #  "],
    ".": ["     ", "     ", "     ", "     ", "     ", " ##  ", " ##  "],
}


def tile4(pixels):
    """8x8 list of palette indices -> 8 u32 words (4bpp, low nibble = left)."""
    words = []
    for row in pixels:
        w = 0
        for x, c in enumerate(row):
            w |= (c & 15) << (4 * x)
        words.append(w)
    return words


def blank():
    return [[0] * 8 for _ in range(8)]


def split16(img):
    """16x16 image -> four 8x8 tiles in 1D order (TL, TR, BL, BR)."""
    out = []
    for ty in (0, 8):
        for tx in (0, 8):
            out.append(tile4([img[ty + y][tx:tx + 8] for y in range(8)]))
    return out


# ---- background tiles: 0 blank, 1-3 stars, 32..95 font ----
bg = [tile4(blank()) for _ in range(96)]
for i, (x, y, c) in enumerate([(3, 4, 1), (5, 2, 2), (2, 6, 3)], start=1):
    t = blank()
    t[y][x] = c
    if i == 1:  # a brighter star with a small cross
        t[y - 1][x] = t[y + 1][x] = t[y][x - 1] = t[y][x + 1] = 2
    bg[i] = tile4(t)
for ch, rows in FONT.items():
    t = blank()
    for y, row in enumerate(rows):
        for x, p in enumerate(row):
            if p == "#":
                t[y][x + 1] = 1
    bg[ord(ch)] = tile4(t)

bg_pal = [0] * 48
bg_pal[0:4] = [rgb(1, 1, 4), rgb(31, 31, 31), rgb(18, 20, 26), rgb(10, 12, 20)]
bg_pal[16 + 1] = rgb(31, 31, 31)   # bank 1: white text
bg_pal[32 + 1] = rgb(31, 27, 6)    # bank 2: yellow text

# ---- sprites (16x16 unless noted) ----
ship = [[0] * 16 for _ in range(16)]
for y in range(16):
    half = (y + 1) // 2 if y < 12 else 6 - (y - 12)
    for x in range(8 - half, 8 + half):
        ship[y][x] = 2 if abs(x - 7.5) > half - 2 else 1
for y in range(5, 9):  # cockpit
    for x in (7, 8):
        ship[y][x] = 3
for x in (4, 5, 10, 11):  # engines
    ship[15][x] = 4

meteor = [[0] * 16 for _ in range(16)]
for y in range(16):
    for x in range(16):
        r = math.hypot(x - 7.5, y - 7.5) + 0.9 * math.sin(3 * math.atan2(y - 7.5, x - 7.5))
        if r < 7.2:
            shade = 1 if (x + y) < 13 else 2
            if math.hypot(x - 10, y - 5) < 1.8 or math.hypot(x - 5, y - 10) < 1.4:
                shade = 3  # craters
            meteor[y][x] = shade

bullet = blank()
for y in range(1, 7):
    bullet[y][3] = bullet[y][4] = 1 if y > 2 else 2

frames = []
for f, (r0, r1) in enumerate([(0, 3.5), (2.5, 5.5), (4.5, 7.5)]):
    img = [[0] * 16 for _ in range(16)]
    for y in range(16):
        for x in range(16):
            d = math.hypot(x - 7.5, y - 7.5)
            if r0 <= d < r1 and (x * 7 + y * 3 + f) % 5:
                img[y][x] = 1 + int((d - r0) / (r1 - r0) * 3)
    frames.append(img)

obj = split16(ship) + split16(meteor) + [tile4(bullet)]
for img in frames:
    obj += split16(img)

obj_pal = [0] * 64
obj_pal[0:5] = [0, rgb(28, 30, 31), rgb(10, 16, 28), rgb(31, 22, 4), rgb(31, 10, 4)]  # ship
obj_pal[16:20] = [0, rgb(22, 17, 12), rgb(13, 9, 6), rgb(8, 5, 3)]                  # meteor
obj_pal[32:36] = [0, rgb(31, 31, 20), rgb(31, 20, 4), rgb(24, 6, 2)]               # explosion
obj_pal[48:52] = [0, rgb(20, 24, 31), rgb(10, 13, 24), rgb(6, 8, 16)]              # icy meteor

# ---- music: an original loop in A minor, one step = 8 frames ----
NOTE = {n: i for i, n in enumerate(["C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"])}


def midi(name):
    return 12 * (int(name[-1]) + 1) + NOTE[name[:-1]]


def freq(m):
    return 440.0 * 2 ** ((m - 69) / 12)


lead = ("A4 C5 E5 C5 D5 E5 G5 E5 A4 C5 E5 A5 G5 E5 D5 C5 "
        "F4 A4 C5 A4 G4 B4 D5 B4 E5 D5 C5 B4 A4 - E4 -").split()
bass = "A2 G2 A2 E2 F2 G2 E2 A2".split()  # one per four lead steps
lead_reg = [0 if n == "-" else 2048 - round(131072 / freq(midi(n))) for n in lead]
bass_reg = [2048 - round(65536 / freq(midi(n))) for n in bass]


def carray(name, ctype, values, per_line=8, fmt="0x%08x"):
    lines = []
    for i in range(0, len(values), per_line):
        lines.append("    " + ", ".join(fmt % v for v in values[i:i + per_line]) + ",")
    return "static const %s %s[%d] = {\n%s\n};\n" % (ctype, name, len(values), "\n".join(lines))


out = Path(sys.argv[1])
flat = lambda tiles: [w for t in tiles for w in t]
text = "// Generated by assets.py. Do not edit.\n#include <stdint.h>\n"
text += carray("bg_tiles", "uint32_t", flat(bg))
text += carray("obj_tiles", "uint32_t", flat(obj))
text += carray("bg_palette", "uint16_t", bg_pal, 8, "0x%04x")
text += carray("obj_palette", "uint16_t", obj_pal, 8, "0x%04x")
text += carray("music_lead", "uint16_t", lead_reg, 8, "%d")
text += carray("music_bass", "uint16_t", bass_reg, 8, "%d")
text += "enum { OBJ_SHIP = 0, OBJ_METEOR = 4, OBJ_BULLET = 8, OBJ_BOOM = 9 };\n"
(out / "assets.h").write_text(text)
