"""Run the large-ROM test (large.S, 512 KiB to 0xeff000 bytes) in Unicorn for one round.

Checks the intact image (seven green bands, zero results, one round) and
copies with one corrupted word in the flash part (the five tests that read
it turn red, with that offset, the value and the same value re-read) and
in the SRAM part (the three tests that read it). DMA3 is emulated here.
WAITCNT and prefetch have no effect. With --png FILE, also writes the
screen of the intact run. Requires unicorn 2.1.4.
"""
import struct
import sys
import zlib
from pathlib import Path
from unicorn import Uc, UC_ARCH_ARM, UC_MODE_ARM, UC_HOOK_MEM_READ, UC_HOOK_MEM_WRITE

ROM, ROM2, ROUND, RESULTS, TESTS = 0x08000000, 0x0C000000, 0x1F20, 0x03007E00, 7
GREEN, RED = 0x03E0, 0x001F


def run(rom):
    cpu = Uc(UC_ARCH_ARM, UC_MODE_ARM)
    for addr, size in [(ROM, len(rom)), (ROM2, len(rom)), (0x02000000, 0x40000),
                       (0x03000000, 0x8000), (0x04000000, 0x1000), (0x06000000, 0x18000)]:
        cpu.mem_map(addr, size)
    cpu.mem_write(ROM, bytes(rom))
    cpu.mem_write(ROM2, bytes(rom))
    phases = []

    def read(cpu, _access, address, _size, _value, _data):
        offset = (address - ROM) % 0x04000000
        if 0x1F10 <= offset < 0x1F10 + 2 * TESTS:
            phases.append(offset)
        if offset == ROUND:
            cpu.emu_stop()

    def io(cpu, _access, address, size, value, _data):
        if address == 0x040000DC and size == 4 and value & 0x80000000:
            src, dst = struct.unpack("<II", cpu.mem_read(0x040000D4, 8))
            n = (value & 0xFFFF) * (4 if value & (1 << 26) else 2)
            cpu.mem_write(dst, bytes(cpu.mem_read(src, n)))

    cpu.hook_add(UC_HOOK_MEM_READ, read, begin=ROM, end=ROM2 + len(rom) - 1)
    cpu.hook_add(UC_HOOK_MEM_WRITE, io, begin=0x04000000, end=0x04000FFF)
    cpu.emu_start(ROM, ROM + len(rom), count=2_000_000_000)
    assert cpu.mem_read(0x04000000, 2) == struct.pack("<H", 0x0403)
    assert cpu.mem_read(0x04000204, 2) == struct.pack("<H", 0x4314)
    words = struct.unpack("<33I", cpu.mem_read(RESULTS, 132))
    results = [words[4 * n:4 * n + 4] for n in range(TESTS)]  # first, count, value, re-read
    vram = cpu.mem_read(0x06000000, 240 * 160 * 2)
    pixel = lambda x, y: struct.unpack_from("<H", vram, 2 * (y * 240 + x))[0]
    colors = [pixel(238, 20 * n + 1) for n in range(TESTS)]
    return phases, colors, results, words[32], vram


def png(vram, path):
    rows = b""
    for y in range(160):
        rows += b"\0"
        for x in range(240):
            c = struct.unpack_from("<H", vram, 2 * (y * 240 + x))[0]
            rows += bytes(((c & 31) * 255 // 31, (c >> 5 & 31) * 255 // 31, (c >> 10 & 31) * 255 // 31))
    chunk = lambda t, d: struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d))
    Path(path).write_bytes(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", 240, 160, 8, 2, 0, 0, 0))
                           + chunk(b"IDAT", zlib.compress(rows)) + chunk(b"IEND", b""))


rom = bytearray(Path(sys.argv[1]).read_bytes())
assert 0x80000 <= len(rom) <= 0xEFF000 and len(rom) % 0x1000 == 0 and rom[0xB2] == 0x96
assert (sum(rom[0xA0:0xBE]) + 0x19) % 256 == 0

phases, colors, results, rounds, vram = run(rom)
assert phases == [0x1F10 + 2 * n for n in range(TESTS)], phases
assert colors == [GREEN] * TESTS and results == [(0, 0, 0, 0)] * TESTS and rounds == 1, (colors, results, rounds)
if "--png" in sys.argv:
    png(vram, sys.argv[sys.argv.index("--png") + 1])

# Tests that read the word: flash part 1, 2 (DMA), 3, 5 (alternating), 6;
# SRAM part 0, 4, 5.
# Near the end of the ROM only the sweeps read the word (test 5 covers the
# first 248 KiB of the flash part).
cases = [(0x47654, [1, 2, 3, 5, 6]), (0x23454, [0, 4, 5]), (len(rom) - 0x10, [1, 2, 3, 6])]
for offset, bad_tests in cases:
    bad = bytearray(rom)
    bad[offset] ^= 0x01
    word = int.from_bytes(bad[offset:offset + 4], "little")
    _, colors, results, _, _ = run(bad)
    assert colors == [RED if n in bad_tests else GREEN for n in range(TESTS)], (hex(offset), colors)
    for n in range(TESTS):
        if n in bad_tests:
            first, count, value, reread = results[n]
            assert first == offset and count >= 1 and value == word and reread == word, (n, results[n])
        else:
            assert results[n] == (0, 0, 0, 0), (n, results[n])
print(f"PASS ({len(rom) // 1024} KiB): one round, seven green bands; a corrupted word at 0x47654 turns "
      "the five flash-part tests red, one at 0x23454 the three SRAM-part tests, and one near the end "
      "the four that reach it, each with that offset, value and re-read")
