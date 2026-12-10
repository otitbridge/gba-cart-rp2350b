"""Generate SUNSET GLIDE: an original flight over a valley at sunset, and its music.

The terrain, the camera path, the sky and the tune are all made here from
seeded noise and hand-written notes (Python standard library only).
A column renderer draws 512 frames of 240x120; they are quantized to one
251-colour palette with ordered dithering.

Usage: python3 assets.py OUTPUT_DIR [--preview]
Writes into OUTPUT_DIR:
  glide.h   palette, font, per-frame checksums and the ROM layout
  data.bin  audio then frames, placed at ROM offset 0x40000 by build.sh
  preview-*.png (with --preview) a few frames for a quick look
"""
import math
import random
import struct
import sys
import zlib
from array import array
from pathlib import Path

OUT = Path(sys.argv[1])
PREVIEW = "--preview" in sys.argv[2:]

# ---- layout (must match main.c through glide.h) ----
W, H, TOP = 240, 120, 20          # frame size and its first row on the 240x160 page
N = 512                           # frames per loop
VBL_PER_FRAME = 2                 # each frame is shown for 2 VBlanks (~29.9 fps)
SAMPLES_PER_VBL = 224             # 16.78 MHz / 1254 = 13379 Hz, 280896 cycles per VBlank
AUDIO_FRAME = SAMPLES_PER_VBL * VBL_PER_FRAME
LOOP_VBLANKS = N * VBL_PER_FRAME
AUDIO_OFF = 0x40000               # everything past 256 KiB is read through 0x0C000000
FRAMES_OFF = AUDIO_OFF + N * AUDIO_FRAME
FRAME_BYTES = W * H
UI_COLOURS = [(0, 0, 0), (235, 235, 240), (90, 230, 120), (255, 80, 64), (150, 150, 175)]
IMAGE_COLOURS = 256 - len(UI_COLOURS)


def rotsum(data):
    """Checksum used by main.c: s = rotl(s, 1) + word, over little-endian words."""
    s = 0
    for w in struct.unpack("<%dI" % (len(data) // 4), data):
        s = (((s << 1) | (s >> 31)) + w) & 0xFFFFFFFF
    return s


# ---- terrain: a 512x512 tileable height map ----
M, MASK = 512, 511


def noise(cells, seed, size=M):
    """Tileable value noise, size x size, `cells` lattice cells per side."""
    rnd = random.Random(seed)
    g = [rnd.random() for _ in range(cells * cells)]
    step = size // cells
    sm = [(t / step) * (t / step) * (3 - 2 * t / step) for t in range(step)]
    out = array("d", bytes(8 * size * size))
    for y in range(size):
        cy, fy = divmod(y, step)
        ty = sm[fy]
        r0 = (cy % cells) * cells
        r1 = ((cy + 1) % cells) * cells
        row = y * size
        for x in range(size):
            cx, fx = divmod(x, step)
            tx = sm[fx]
            c0, c1 = cx % cells, (cx + 1) % cells
            a = g[r0 + c0] + (g[r0 + c1] - g[r0 + c0]) * tx
            b = g[r1 + c0] + (g[r1 + c1] - g[r1 + c0]) * tx
            out[row + x] = a + (b - a) * ty
    return out


print("terrain", flush=True)
octaves = [(4, 1.0, 11), (8, 0.5, 12), (16, 0.26, 13), (32, 0.13, 14), (64, 0.065, 15), (128, 0.03, 16)]
layers = [(noise(c, s), a) for c, a, s in octaves]
raw = array("d", (sum(layer[i] * a for layer, a in layers) for i in range(M * M)))
lo, hi = min(raw), max(raw)
HMAX = 150.0
height = array("d", (HMAX * ((v - lo) / (hi - lo)) ** 1.7 for v in raw))
WATER = sorted(height)[int(0.22 * M * M)]
detail = layers[5][0]
forest = noise(16, 21)

# Sun low in the +x direction: diffuse light, and shadows from a row sweep.
SUN_E = math.radians(11)
SUN_TAN, SUN_COS, SUN_SIN = math.tan(SUN_E), math.cos(SUN_E), math.sin(SUN_E)
shadow = bytearray(M * M)
for y in range(M):
    row = y * M
    s = -1e9
    for lap in range(2):                     # two laps so the wrap is seen
        for x in range(M - 1, -1, -1):
            h = max(height[row + x], WATER)
            if lap and h < s:
                shadow[row + x] = 1
            s = max(s, h) - SUN_TAN

AMBIENT = (0.30, 0.27, 0.42)
SUNLIGHT = (1.45, 0.95, 0.62)
SAND, GRASS1, GRASS2, WOOD = (196, 176, 128), (96, 138, 62), (66, 112, 52), (40, 76, 46)
ROCK1, ROCK2, SNOW = (126, 112, 102), (96, 90, 88), (236, 236, 248)
texel = [None] * (M * M)                     # lit colour, None for water
for y in range(M):
    up, down = ((y - 1) & MASK) * M, ((y + 1) & MASK) * M
    row = y * M
    for x in range(M):
        i = row + x
        h = height[i]
        if h <= WATER:
            continue
        nx = height[row + ((x - 1) & MASK)] - height[row + ((x + 1) & MASK)]
        ny = height[up + x] - height[down + x]
        slope = math.sqrt(nx * nx + ny * ny)
        rel = (h - WATER) / (HMAX - WATER)
        d = detail[i]
        if rel < 0.02:
            base = SAND
        elif rel > 0.62 and slope < 3.0 + 4 * (rel - 0.62):
            base = SNOW
        elif slope > 3.4 or rel > 0.5:
            base = ROCK1 if d > 0.5 else ROCK2
        elif forest[i] > 0.56 and rel < 0.4:
            base = WOOD
        else:
            base = GRASS1 if d > 0.5 else GRASS2
        lam = max(0.0, (nx * SUN_COS + 2.0 * SUN_SIN) / math.sqrt(nx * nx + ny * ny + 4.0))
        if shadow[i]:
            lam *= 0.12
        texel[i] = tuple(base[c] * (AMBIENT[c] + lam * SUNLIGHT[c]) for c in range(3))
height = array("d", (max(h, WATER) for h in height))

# ---- sky, haze and water colours ----
SKY_STOPS = [(0, (255, 196, 128)), (6, (255, 158, 96)), (18, (214, 104, 112)),
             (36, (128, 70, 124)), (60, (58, 44, 104)), (90, (30, 30, 78)), (200, (22, 24, 64))]


def lerp(a, b, t):
    return tuple(a[c] + (b[c] - a[c]) * t for c in range(3))


def sky_at(d):
    """Sky colour d rows above the horizon."""
    if d <= 0:
        return SKY_STOPS[0][1]
    for (d0, c0), (d1, c1) in zip(SKY_STOPS, SKY_STOPS[1:]):
        if d < d1:
            return lerp(c0, c1, (d - d0) / (d1 - d0))
    return SKY_STOPS[-1][1]


def pack(c):
    r, g, b = (max(0, min(255, int(v))) for v in c)
    return (r << 16) | (g << 8) | b


HAZE = sky_at(2)
SKY = [pack(sky_at(d)) for d in range(0, 241)]
FOG_LEVELS = 16
ZNEAR, ZMAX = 3.0, 460.0


def fog_t(k):
    return k / (FOG_LEVELS - 1)


print("fog tables", flush=True)
land = [array("I", (pack(lerp(t, HAZE, fog_t(k))) if t else 0 for t in texel)) for k in range(FOG_LEVELS)]
is_water = bytes(1 if t is None else 0 for t in texel)
DEEP = (18, 34, 66)
water = [[pack(lerp(lerp(DEEP, sky_at(d * 1.3 + 1), 0.62), HAZE, fog_t(k))) for d in range(0, 241)]
         for k in range(FOG_LEVELS)]

# clouds: thin bands at fixed elevations, indexed by world azimuth (1024 steps)
CLOUD_AZ, CLOUD_ROWS, CLOUD_D0 = 1024, 40, 10
cloud = []
rnd = random.Random(41)
bands = [(rnd.uniform(0, 1), rnd.uniform(14, 34)) for _ in range(6)]
cl1 = [rnd.random() for _ in range(64)]
cl2 = [rnd.random() for _ in range(256)]


def smooth_lookup(table, pos):
    n = len(table)
    i = int(pos) % n
    t = pos - int(pos)
    t = t * t * (3 - 2 * t)
    return table[i] + (table[(i + 1) % n] - table[i]) * t


for a in range(CLOUD_AZ):
    col = []
    for r in range(CLOUD_ROWS):
        d = CLOUD_D0 + r
        v = 0.0
        for k, (phase, centre) in enumerate(bands):
            thick = 2.2 + 1.6 * smooth_lookup(cl1, (a / CLOUD_AZ) * 64 + k * 9.7)
            dist = abs(d - centre - 3 * math.sin(2 * math.pi * (a / CLOUD_AZ + phase)))
            if dist < thick:
                cover = smooth_lookup(cl1, (a / CLOUD_AZ) * 64 * (0.5 + 0.1 * k) + 31 * k)
                cover = cover * 0.75 + 0.25 * smooth_lookup(cl2, (a / CLOUD_AZ) * 256 + 17 * k)
                v = max(v, max(0.0, cover - 0.42) * 2.2 * (1 - dist / thick))
        col.append(min(1.0, v))
    cloud.append(col)

# ---- camera path: a figure eight over the tiled map ----
FOCAL = 120.0


def path(f):
    t = 2 * math.pi * f / N
    return 256 + 175 * math.cos(t), 256 + 120 * math.sin(2 * t)


def ground(x, y):
    return height[(int(y) & MASK) * M + (int(x) & MASK)]


pos = [path(f) for f in range(N)]
heading = []
for f in range(N):
    (x0, y0), (x1, y1) = pos[(f - 1) % N], pos[(f + 1) % N]
    heading.append(math.atan2(y1 - y0, x1 - x0))
turn = [((heading[(f + 1) % N] - heading[(f - 1) % N] + math.pi) % (2 * math.pi) - math.pi) / 2
        for f in range(N)]
need = []
for f in range(N):
    x, y = pos[f]
    hx, hy = math.cos(heading[f]), math.sin(heading[f])
    top = max(ground(x + hx * a + dx, y + hy * a + dy)
              for a in range(0, 41, 4) for dx in (-6, 0, 6) for dy in (-6, 0, 6))
    need.append(top + 26)


def circular_smooth(values, half):
    n = len(values)
    return [sum(values[(i + k) % n] for k in range(-half, half + 1)) / (2 * half + 1) for i in range(n)]


alt = circular_smooth(circular_smooth([max(need[(f + k) % N] for k in range(-10, 11)) for f in range(N)], 20), 20)
bank = circular_smooth([max(-0.32, min(0.32, -t * 9.0)) for t in turn], 12)
climb = [alt[(f + 2) % N] - alt[(f - 2) % N] for f in range(N)]
pitch = circular_smooth([max(-8.0, min(8.0, c * 0.6)) for c in climb], 8)

BAYER = [0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5]


def render(f):
    """One frame as packed 0xRRGGBB values, row-major."""
    px, py = pos[f]
    ph = heading[f]
    fx, fy = math.cos(ph), math.sin(ph)
    rx, ry = -fy, fx
    cam = alt[f]
    h0 = 44 + pitch[f]
    slope = bank[f]
    hor = [h0 + (i - 120) * slope for i in range(W)]
    hor_i = [int(v) for v in hor]
    ybuf = [H] * W
    cb = [0] * (W * H)                      # column-major
    wet = bytearray(W * H)
    hgt, land_, water_, wmask = height, land, water, is_water
    z, dz = ZNEAR, 0.22
    while z < ZMAX:
        lx, ly = px + z * (fx - rx), py + z * (fy - ry)
        sx, sy_ = 2 * z * rx / W, 2 * z * ry / W
        inv = FOCAL / z
        k = min(FOG_LEVELS - 1, int((z / ZMAX) ** 1.25 * FOG_LEVELS))
        tex, wtab = land_[k], water_[k]
        for i in range(W):
            idx = ((int(ly) & MASK) << 9) | (int(lx) & MASK)
            top = int((cam - hgt[idx]) * inv + hor[i])
            yb = ybuf[i]
            if top < yb:
                if top < 0:
                    top = 0
                base = i * H
                if wmask[idx]:
                    hi_ = hor_i[i]
                    cb[base + top:base + yb] = [wtab[min(240, max(0, y - hi_))] for y in range(top, yb)]
                    wet[base + top:base + yb] = b"\x01" * (yb - top)
                else:
                    cb[base + top:base + yb] = [tex[idx]] * (yb - top)
                ybuf[i] = top
            lx += sx
            ly += sy_
        z += dz
        dz = 0.22 + z * 0.011
    # sun position on screen (the sun is toward +x)
    sf, sr = fx, rx
    sun = None
    if sf > 0.25:
        scol = 120 + FOCAL * sr / sf
        srow = h0 + (scol - 120) * slope - FOCAL * SUN_TAN / sf
        sun = (scol, srow)
    for i in range(W):
        base = i * H
        az = (ph + math.atan((i - 120) / FOCAL)) % (2 * math.pi)
        ccol = cloud[int(az / (2 * math.pi) * CLOUD_AZ) % CLOUD_AZ]
        near = max(0.0, math.cos(az))        # 1 toward the sun, 0 at 90 degrees
        cloud_col = lerp((112, 62, 112), (255, 176, 110), near ** 1.5)
        hv = hor[i]
        for y in range(ybuf[i]):
            d = hv - y
            c = sky_at(d) if d > 0 else HAZE
            r = int(d) - CLOUD_D0
            if 0 <= r < CLOUD_ROWS and ccol[r] > 0:
                c = lerp(c, cloud_col, ccol[r] * 0.85)
            if sun:
                ddx, ddy = i - sun[0], (y - sun[1]) * 1.3
                dist = math.sqrt(ddx * ddx + ddy * ddy)
                if dist < 4.5:
                    c = (255, 244, 210)
                else:
                    g = 0.75 * math.exp(-dist / 16.0) + 0.25 * math.exp(-dist / 60.0)
                    c = (c[0] + 230 * g, c[1] + 140 * g, c[2] + 60 * g)
            cb[base + y] = pack(c)
    # sparkles on the water below the sun
    if sun:
        lo_i, hi_i = max(0, int(sun[0]) - 26), min(W, int(sun[0]) + 27)
        for i in range(lo_i, hi_i):
            base = i * H
            spread = math.exp(-((i - sun[0]) / 9.0) ** 2)
            for y in range(ybuf[i], H):
                if wet[base + y]:
                    hsh = ((i * 73856093) ^ (y * 19349663) ^ (f * 83492791)) & 0xFFFF
                    if hsh < 0xFFFF * 0.55 * spread / (1 + 0.04 * (y - hor[i])):
                        cb[base + y] = pack((255, 226, 168))
    return array("I", (cb[i * H + y] for y in range(H) for i in range(W)))


print("rendering %d frames" % N, flush=True)
frames = []
for f in range(N):
    frames.append(render(f))
    if f % 64 == 63:
        print("  %d/%d" % (f + 1, N), flush=True)

# ---- palette: median cut over 15-bit colours of every 4th frame ----
print("palette", flush=True)
hist = {}
for f in range(0, N, 4):
    for p in frames[f]:
        key = ((p >> 19) & 31) << 10 | ((p >> 11) & 31) << 5 | ((p >> 3) & 31)
        hist[key] = hist.get(key, 0) + 1
boxes = [list(hist.items())]


def spread_of(box):
    best = (-1, 0)
    for shift in (10, 5, 0):
        vals = [(k >> shift) & 31 for k, _ in box]
        best = max(best, (max(vals) - min(vals), shift))
    return best


while len(boxes) < IMAGE_COLOURS:
    scored = [(spread_of(b)[0] * math.sqrt(sum(n for _, n in b)), i) for i, b in enumerate(boxes) if len(b) > 1]
    if not scored:
        break
    _, i = max(scored)
    box = boxes.pop(i)
    shift = spread_of(box)[1]
    box.sort(key=lambda kv: (kv[0] >> shift) & 31)
    total, acc, cut = sum(n for _, n in box), 0, 1
    for j, (_, n) in enumerate(box):
        acc += n
        if acc * 2 >= total:
            cut = max(1, min(len(box) - 1, j + 1))
            break
    boxes += [box[:cut], box[cut:]]
image_pal = []
for box in boxes:
    total = sum(n for _, n in box)
    image_pal.append(tuple(sum(((k >> s) & 31) * n for k, n in box) / total for s in (10, 5, 0)))
while len(image_pal) < IMAGE_COLOURS:
    image_pal.append((0.0, 0.0, 0.0))
lut = {}


def nearest(key):
    r, g, b = (key >> 10) & 31, (key >> 5) & 31, key & 31
    best, bi = 1e9, 0
    for i, (pr, pg, pb) in enumerate(image_pal):
        dd = (pr - r) ** 2 * 3 + (pg - g) ** 2 * 4 + (pb - b) ** 2 * 2
        if dd < best:
            best, bi = dd, i
    return bi + len(UI_COLOURS)


print("dithering", flush=True)
ch = [[max(0, min(31, (v + (BAYER[k] - 7.5) * 0.85) // 8)) for v in range(256)] for k in range(16)]
ch = [[int(v) for v in t] for t in ch]
order = [BAYER[(y & 3) * 4 + (x & 3)] for y in range(H) for x in range(W)]
frame_bytes = []
for f in range(N):
    out = bytearray(FRAME_BYTES)
    src = frames[f]
    for j in range(FRAME_BYTES):
        p = src[j]
        t = ch[order[j]]
        key = t[p >> 16] << 10 | t[(p >> 8) & 255] << 5 | t[p & 255]
        v = lut.get(key)
        if v is None:
            v = lut[key] = nearest(key)
        out[j] = v
    frame_bytes.append(bytes(out))
bgr555 = [(b >> 3) << 10 | (g >> 3) << 5 | r >> 3 for r, g, b in UI_COLOURS]
bgr555 += [int(b + 0.5) << 10 | int(g + 0.5) << 5 | int(r + 0.5) for r, g, b in image_pal]

# ---- music: original, 8 bars of 4 beats, loops with the picture ----
print("music", flush=True)
RATE = 16777216 / 1254
NS = N * AUDIO_FRAME
BAR = NS / 8
BEAT = BAR / 4
mix = array("d", bytes(8 * NS))


def hz(m):
    return 440.0 * 2 ** ((m - 69) / 12)


def add_note(start, length, freq, amp, shape, attack, release, decay=None):
    s0 = int(start)
    n = int(length + release)
    a_n, r0 = max(1, int(attack)), int(length)
    step = freq / RATE
    ph = 0.0
    for j in range(n):
        if j < a_n:
            env = j / a_n
        elif j < r0:
            env = 1.0
        else:
            env = max(0.0, 1 - (j - r0) / max(1, release))
        if decay:
            env *= math.exp(-j / decay)
        mix[(s0 + j) % NS] += amp * env * shape(ph)
        ph += step
        ph -= int(ph)


def tri(p):
    return 4 * abs(p - 0.5) - 1


def bell(p):
    return math.sin(2 * math.pi * p) + 0.28 * math.sin(4 * math.pi * p) + 0.1 * math.sin(6 * math.pi * p)


def sine(p):
    return math.sin(2 * math.pi * p)


CHORDS = [  # bass, pad voicing (MIDI notes)
    (38, [62, 66, 69, 73]),   # Dmaj7
    (37, [61, 64, 69, 76]),   # A/C#
    (35, [59, 62, 66, 69]),   # Bm7
    (43, [59, 62, 66, 71]),   # Gmaj7
    (40, [59, 62, 64, 67]),   # Em7
    (42, [61, 64, 66, 69]),   # F#m7
    (43, [62, 66, 67, 71]),   # Gmaj7
    (45, [62, 64, 67, 69]),   # A7sus4
]
MELODY = [
    [74, None, 76, 78, None, 81, None, 78],
    [76, None, None, 73, 76, None, 81, None],
    [78, None, 76, 74, None, 71, None, 74],
    [None, 71, 74, 76, None, 78, None, None],
    [76, None, 79, 78, None, 74, None, 76],
    [73, None, 76, 78, None, 81, 78, None],
    [79, None, 78, 74, None, 71, None, 74],
    [76, None, None, 74, 76, None, 69, None],
]
for b, (bass, pad) in enumerate(CHORDS):
    t0 = b * BAR
    for m in pad:
        for cents in (-4, 4):
            add_note(t0, BAR, hz(m) * 2 ** (cents / 1200), 0.055, tri, 0.35 * RATE, 0.45 * RATE)
    for beat in (0, 2):
        add_note(t0 + beat * BEAT, BEAT * 1.6, hz(bass), 0.30, sine, 0.01 * RATE, 0.25 * RATE, decay=0.9 * RATE)
    for s, m in enumerate(MELODY[b]):
        if m is not None:
            add_note(t0 + s * BEAT / 2, BEAT / 2, hz(m), 0.20, bell, 0.004 * RATE, 0.5 * RATE, decay=0.32 * RATE)
    for s in range(16):                      # quiet sixteenth arpeggio an octave up
        m = pad[(s * 3) % 4] + 12
        add_note(t0 + s * BEAT / 4, BEAT / 4, hz(m), 0.045, sine, 0.003 * RATE, 0.12 * RATE, decay=0.1 * RATE)
rnd = random.Random(51)
lp = 0.0
for j in range(NS):                          # soft wind, swelling twice per loop
    lp += 0.06 * (rnd.uniform(-1, 1) - lp)
    mix[j] += lp * 0.55 * (0.5 - 0.5 * math.cos(4 * math.pi * j / NS))
peak = max(abs(v) for v in mix)
audio = bytes((int(round(v / peak * 112)) & 0xFF) for v in mix)

# ---- outputs ----
data = audio + b"".join(frame_bytes)
assert FRAMES_OFF - AUDIO_OFF == len(audio)
(OUT / "data.bin").write_bytes(data)
rom_bytes = AUDIO_OFF + len(data)
frame_sum = [rotsum(fb) for fb in frame_bytes]
audio_sum = [rotsum(audio[f * AUDIO_FRAME:(f + 1) * AUDIO_FRAME]) for f in range(N)]

FONT = {
    " ": ["     "] * 7,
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
    "L": ["#    ", "#    ", "#    ", "#    ", "#    ", "#    ", "#####"],
    "M": ["#   #", "## ##", "# # #", "# # #", "#   #", "#   #", "#   #"],
    "N": ["#   #", "#   #", "##  #", "# # #", "#  ##", "#   #", "#   #"],
    "O": [" ### ", "#   #", "#   #", "#   #", "#   #", "#   #", " ### "],
    "P": ["#### ", "#   #", "#   #", "#### ", "#    ", "#    ", "#    "],
    "R": ["#### ", "#   #", "#   #", "#### ", "# #  ", "#  # ", "#   #"],
    "S": [" ####", "#    ", "#    ", " ### ", "    #", "    #", "#### "],
    "T": ["#####", "  #  ", "  #  ", "  #  ", "  #  ", "  #  ", "  #  "],
    "U": ["#   #", "#   #", "#   #", "#   #", "#   #", "#   #", " ### "],
    "V": ["#   #", "#   #", "#   #", "#   #", "#   #", " # # ", "  #  "],
    "W": ["#   #", "#   #", "#   #", "# # #", "# # #", "# # #", " # # "],
    "X": ["#   #", "#   #", " # # ", "  #  ", " # # ", "#   #", "#   #"],
    "Y": ["#   #", "#   #", " # # ", "  #  ", "  #  ", "  #  ", "  #  "],
    ":": ["     ", "  #  ", "  #  ", "     ", "  #  ", "  #  ", "     "],
    "-": ["     ", "     ", "     ", "#####", "     ", "     ", "     "],
    ".": ["     ", "     ", "     ", "     ", "     ", " ##  ", " ##  "],
    "/": ["    #", "    #", "   # ", "  #  ", " #   ", "#    ", "#    "],
}
font = []
for c in range(32, 91):
    rows = FONT.get(chr(c), FONT[" "])
    font += [sum(1 << (4 - x) for x in range(5) if r[x] == "#") for r in rows]


def carray(name, ctype, values, fmt):
    body = ",\n".join("    " + ", ".join(fmt % v for v in values[i:i + 8]) for i in range(0, len(values), 8))
    return "static const %s %s[%d] = {\n%s\n};\n" % (ctype, name, len(values), body)


mib = rom_bytes / (1 << 20)
header = [
    "/* Generated by assets.py; do not edit. */",
    "#define N_FRAMES %d" % N,
    "#define FRAME_W %d" % W,
    "#define FRAME_H %d" % H,
    "#define FRAME_TOP %d" % TOP,
    "#define FRAME_BYTES %d" % FRAME_BYTES,
    "#define VBL_PER_FRAME %d" % VBL_PER_FRAME,
    "#define LOOP_VBLANKS %d" % LOOP_VBLANKS,
    "#define AUDIO_FRAME %d" % AUDIO_FRAME,
    "#define AUDIO_OFF 0x%x" % AUDIO_OFF,
    "#define FRAMES_OFF 0x%x" % FRAMES_OFF,
    "#define ROM_BYTES 0x%x" % rom_bytes,
    '#define SIZE_TEXT "%.1f MIB  WS2 8/8"' % mib,
    carray("PALETTE", "uint16_t", bgr555, "0x%04x"),
    carray("FONT", "uint8_t", font, "0x%02x"),
    carray("FRAME_SUM", "uint32_t", frame_sum, "0x%08x"),
    carray("AUDIO_SUM", "uint32_t", audio_sum, "0x%08x"),
]
(OUT / "glide.h").write_text("\n".join(header))


def png(path, w, h, rgb_rows):
    raw = b"".join(b"\0" + bytes(r) for r in rgb_rows)
    chunk = lambda t, d: struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d))
    path.write_bytes(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0))
                     + chunk(b"IDAT", zlib.compress(raw, 9)) + chunk(b"IEND", b""))


if PREVIEW:
    rgb = [(((v >> 0) & 31) * 8, ((v >> 5) & 31) * 8, ((v >> 10) & 31) * 8) for v in bgr555]
    picks = [0, 64, 128, 192, 256, 320, 384, 448]
    rows = []
    for half in (picks[:4], picks[4:]):
        for y in range(H):
            row = []
            for f in half:
                for x in range(W):
                    row += rgb[frame_bytes[f][y * W + x]]
                row += [0, 0, 0] * 4
            rows.append(row)
        rows.append([0] * len(rows[-1]))
    png(OUT / "preview-sheet.png", len(rows[0]) // 3, len(rows), rows)

print("ROM %d bytes (%.2f MiB), %d frames, %d audio bytes, %d palette colours used"
      % (rom_bytes, mib, N, len(audio), len(set(b for fb in frame_bytes for b in fb))))
