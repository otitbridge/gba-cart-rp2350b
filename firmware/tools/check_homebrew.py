"""Run the CATCH homebrew in Unicorn up to its first VBlankIntrWait.

Unicorn has no GBA hardware, so a write hook performs DMA3 transfers. Checks
the I/O setup, that the background reached VRAM without the red error frame,
and that a ROM with one corrupted background pixel shows the red frame.
Requires unicorn 2.1.4.
"""
import struct
import sys
from pathlib import Path
from unicorn import (Uc, UC_ARCH_ARM, UC_MODE_ARM, UC_HOOK_MEM_WRITE,
                     UC_HOOK_INTR)

BASE, W, H, RED = 0x08000000, 240, 160, 0x001F


def run(rom):
    cpu = Uc(UC_ARCH_ARM, UC_MODE_ARM)
    for addr, size in [(BASE, 0x40000), (0x03000000, 32768),
                       (0x04000000, 4096), (0x06000000, 98304)]:
        cpu.mem_map(addr, size)
    cpu.mem_write(BASE, bytes(rom))

    def dma(cpu, _access, address, size, value, _data):
        if address == 0x040000DC and size == 4 and value & 0x80000000:
            src, dst = struct.unpack("<II", cpu.mem_read(0x040000D4, 8))
            count = value & 0xFFFF
            cpu.mem_write(dst, bytes(cpu.mem_read(src, 2 * count)))

    swi = []

    def intr(cpu, number, _data):
        swi.append(number)
        cpu.emu_stop()

    cpu.hook_add(UC_HOOK_MEM_WRITE, dma, begin=0x040000D4, end=0x040000DF)
    cpu.hook_add(UC_HOOK_INTR, intr)
    cpu.emu_start(BASE, BASE + len(rom), count=20_000_000)
    io = lambda off, fmt="<H": struct.unpack(fmt, cpu.mem_read(0x04000000 + off, struct.calcsize(fmt)))[0]
    assert swi == [2], swi  # SWI exception
    assert io(0x000) == 0x0403 and io(0x204) == 0x4317, (hex(io(0)), hex(io(0x204)))
    assert io(0x004) == 8 and io(0x200) == 1 and io(0x208) == 1
    vector = struct.unpack("<I", cpu.mem_read(0x03007FFC, 4))[0]
    assert 0x03000000 <= vector < 0x03008000, hex(vector)
    return bytes(cpu.mem_read(0x06000000, W * H * 2))


rom = bytearray(Path(sys.argv[1]).read_bytes())
assert rom[0xB2] == 0x96 and (sum(rom[0xA0:0xBE]) + 0x19) % 256 == 0
art = rom.find(Path(sys.argv[2]).read_bytes()) if len(sys.argv) > 2 else None
vram = run(rom)
assert struct.unpack_from("<H", vram, 0)[0] != RED, "error frame on an intact ROM"
if art is not None:
    assert art > 0 and vram == rom[art:art + W * H * 2], "VRAM differs from the background"
    bad = bytearray(rom)
    bad[art + 2 * (80 * W + 120)] ^= 0x01  # one background pixel
    assert struct.unpack_from("<H", run(bad), 0)[0] == RED, "no error frame"
print("PASS: WAITCNT 0x4317, mode 3, VBlank IRQ set up, background in VRAM,"
      " first VBlankIntrWait reached" + ("; corrupted pixel shows the red frame" if art else ""))
