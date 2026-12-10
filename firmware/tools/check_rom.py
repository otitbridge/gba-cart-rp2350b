"""Run the cartridge test ROM in Unicorn up to its final marker loop.

Checks the intact image (four green columns, phase markers, zero-count
report) and a copy with one corrupted data word (red columns, first failing
address and counts on the bus, fail marker). Requires unicorn 2.1.4.
WAITCNT and prefetch have no effect here.
"""
import struct
import sys
from pathlib import Path
from unicorn import Uc, UC_ARCH_ARM, UC_MODE_ARM, UC_HOOK_MEM_READ

BASE, PASS, FAIL = 0x08000000, 0x1F00, 0x1F80
GRAY, GREEN, RED = 0x4210, 0x03E0, 0x001F


def run(rom):
    cpu = Uc(UC_ARCH_ARM, UC_MODE_ARM)
    for addr, size in [(BASE, len(rom)), (0x03000000, 32768),
                       (0x04000000, 4096), (0x06000000, 98304)]:
        cpu.mem_map(addr, size)
    cpu.mem_write(BASE, bytes(rom))
    phases, report = [], []

    def watch(cpu, _access, address, size, _value, _data):
        offset = address - BASE
        if 0x1F10 <= offset < 0x1F20:
            phases.append(offset)
        elif offset >= 0x1F40 and offset < 0x1F48 or report:
            report.append(offset)
        if offset == PASS:
            cpu.emu_stop()

    cpu.hook_add(UC_HOOK_MEM_READ, watch, begin=BASE, end=BASE + len(rom) - 1)
    cpu.emu_start(BASE, BASE + len(rom), count=50_000_000)
    assert cpu.mem_read(0x04000000, 2) == struct.pack("<H", 0x0403)
    vram = cpu.mem_read(0x06000000, 240 * 160 * 2)
    columns = []
    for col in range(4):
        colors = {struct.unpack_from("<H", vram, 2 * (y * 240 + col * 60 + x))[0]
                  for y in range(160) for x in range(60)}
        assert len(colors) == 1, colors
        columns.append(colors.pop())
    # Report per column: tag, first failing offset, 4 * count, 2 * low and
    # 2 * high half of the value read there; then the markers.
    cols = [report[5 * n:5 * n + 5] for n in range(4)]
    assert [c[0] for c in cols] == [0x1F40, 0x1F42, 0x1F44, 0x1F46], report
    results = [(c[1], c[2] // 4, c[3] // 2 | c[4] // 2 << 16) for c in cols]
    return phases, columns, results, report[20:]


rom = bytearray(Path(sys.argv[1]).read_bytes())
assert len(rom) == 0x40000 and rom[0xB2] == 0x96
assert (sum(rom[0xA0:0xBE]) + 0x19) % 256 == 0

phases, columns, results, tail = run(rom)
assert phases == [0x1F10, 0x1F12, 0x1F14, 0x1F16], phases
assert columns == [GREEN] * 4 and results == [(0, 0, 0)] * 4, (columns, results)
assert tail == [PASS], tail

bad = bytearray(rom)
bad[0x23456 & ~3] ^= 0x01  # one data word
phases, columns, results, tail = run(bad)
assert columns == [RED] * 4, columns
word = int.from_bytes(bad[0x23454:0x23458], "little")
assert all(first == 0x23454 and count >= 1 for first, count, _ in results), results
assert [r[2] for r in results[:3]] == [word] * 3, results
assert results[3] == (0x23454, 1, word) and tail == [FAIL, PASS], (results, tail)
print("PASS: three WAITCNT settings and Thumb code in ROM report (first, count, value) =",
      (hex(results[0][0]), results[0][1], hex(results[0][2])), "per column for one corrupted word; intact image all green")
