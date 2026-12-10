"""Run SUNSET GLIDE (homebrew/glide) in Unicorn up to its first VBlankIntrWait.

Unicorn has no GBA hardware: a write hook performs DMA3 transfers and a read
hook clears DMA3's enable bit. As on the GBA, a fixed source works only outside
the cartridge; a DMA from the ROM always increments its source. The ROM is
mapped at 0x08000000 and again at 0x0C000000 (the WS2 window).
Checks the I/O setup, that frame 0 reached page 1 between the bars, that the
bars hold only black and text colours (black away from the text rows), that
the status bar shows no error, and that one corrupted frame byte or audio
byte turns the status red. Requires unicorn 2.1.4.

Usage: check_glide.py build/glide/glide.gba
"""
import struct
import sys
from pathlib import Path
from unicorn import (Uc, UC_ARCH_ARM, UC_MODE_ARM, UC_HOOK_MEM_WRITE,
                     UC_HOOK_MEM_READ, UC_HOOK_INTR)

W, H, TOP, N = 240, 120, 20, 512
AUDIO_OFF, AUDIO_FRAME = 0x40000, 448
FRAMES_OFF = AUDIO_OFF + N * AUDIO_FRAME
STATUS_Y, TITLE_Y = 147, 7
GREEN, RED, WHITE = 2, 3, 1


def run(rom):
    cpu = Uc(UC_ARCH_ARM, UC_MODE_ARM)
    size = (len(rom) + 0xFFFF) & ~0xFFFF
    for addr, n in [(0x08000000, size), (0x0C000000, size), (0x03000000, 0x8000),
                    (0x04000000, 0x1000), (0x05000000, 0x400), (0x06000000, 0x18000)]:
        cpu.mem_map(addr, n)
    cpu.mem_write(0x08000000, bytes(rom))
    cpu.mem_write(0x0C000000, bytes(rom))

    def dma(cpu, _access, address, sz, value, _data):
        if address == 0x040000DC and sz == 4 and value & 0x80000000:
            src, dst = struct.unpack("<II", cpu.mem_read(0x040000D4, 8))
            count = value & 0xFFFF or 0x10000
            unit = 4 if value & 0x04000000 else 2
            if (value >> 23) & 3 == 2 and not 0x08000000 <= src < 0x0E000000:
                data = bytes(cpu.mem_read(src, unit)) * count
            else:
                data = bytes(cpu.mem_read(src, unit * count))
            cpu.mem_write(dst, data)

    def dma_done(cpu, _access, _address, _sz, _value, _data):
        cnt = struct.unpack("<I", cpu.mem_read(0x040000DC, 4))[0]
        cpu.mem_write(0x040000DC, struct.pack("<I", cnt & 0x7FFFFFFF))

    swi = []

    def intr(cpu, number, _data):
        swi.append(number)
        cpu.emu_stop()

    cpu.hook_add(UC_HOOK_MEM_WRITE, dma, begin=0x040000D4, end=0x040000DF)
    cpu.hook_add(UC_HOOK_MEM_READ, dma_done, begin=0x040000DC, end=0x040000DF)
    cpu.hook_add(UC_HOOK_INTR, intr)
    cpu.emu_start(0x08000000, 0x08000000 + 0x40000, count=50_000_000)
    io = lambda off, fmt="<H": struct.unpack(fmt, cpu.mem_read(0x04000000 + off, struct.calcsize(fmt)))[0]
    assert swi == [2], swi
    assert io(0x204) == 0x4314, hex(io(0x204))
    assert io(0x000) == 0x0404 and io(0x004) == 8, (hex(io(0)), hex(io(4)))
    assert io(0x200) == 1 and io(0x208) == 1 and io(0x084) == 0x80
    vector = struct.unpack("<I", cpu.mem_read(0x03007FFC, 4))[0]
    assert 0x03000000 <= vector < 0x03008000, hex(vector)
    return bytes(cpu.mem_read(0x06000000, 0x14000))


def page(vram, n):
    return vram[n * 0xA000:n * 0xA000 + W * 160]


def colours(p, y, rows=7):
    return set(p[y * W:(y + rows) * W])


rom = bytearray(Path(sys.argv[1]).read_bytes())
assert rom[0xB2] == 0x96 and (sum(rom[0xA0:0xBE]) + 0x19) % 256 == 0
assert len(rom) == FRAMES_OFF + N * W * H, hex(len(rom))
vram = run(rom)
p0, p1 = page(vram, 0), page(vram, 1)
assert p1[TOP * W:(TOP + H) * W] == rom[FRAMES_OFF:FRAMES_OFF + W * H], "frame 0 not in page 1"
assert set(p0[TOP * W:(TOP + H) * W]) == {0}, "page 0 should be blank between the bars"
assert WHITE in colours(p0, TITLE_Y) and WHITE in colours(p1, TITLE_Y), "title missing"
text_rows = set(range(TITLE_Y, TITLE_Y + 7)) | set(range(STATUS_Y, STATUS_Y + 7))
for n, p in enumerate((p0, p1)):
    for y in list(range(TOP)) + list(range(TOP + H, 160)):
        allowed = {0, 1, 2, 3, 4} if y in text_rows else {0}
        assert colours(p, y, 1) <= allowed, "page %d row %d: %s" % (n, y, sorted(colours(p, y, 1))[:8])
status = colours(p1, STATUS_Y)
assert GREEN in status and RED not in status, status
for name, offset in [("frame byte", FRAMES_OFF + 100 * W + 45), ("audio byte", AUDIO_OFF + 300)]:
    bad = bytearray(rom)
    bad[offset] ^= 0x10
    assert RED in colours(page(run(bad), 1), STATUS_Y), "no red status for a corrupted " + name
print("PASS: WAITCNT 0x4314, mode 4, VBlank IRQ and sound set up; frame 0 in page 1;"
      " status green; a corrupted frame byte and audio byte each turn it red")
