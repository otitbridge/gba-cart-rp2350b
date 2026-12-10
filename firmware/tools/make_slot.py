"""Build a UF2 that writes a large ROM (512 KiB to 8 MiB) and its descriptor.

    make_slot.py rom.gba slot.uf2
    picotool load slot.uf2

The descriptor goes to 0x101ff000: "GBAL", the ROM size and a copy of the
header (0xa0-0xbf). The firmware serves the first 256 KiB from SRAM and the
rest from the flash only when the descriptor matches the ROM. It reads the
flash through a window twice the ROM, aligned to its size, so that the read
after the last word stays sequential. The ROM therefore goes to
max(0x10200000, 0x10000000 + 2 x size): the usual slot for 512 KiB and
1 MiB (written twice, so the window mirrors the ROM, as tested on the DS),
0x10400000 for 2 MiB and 0x10800000 for 4 MiB. An 8 MiB ROM goes to
0x10400000-0x10bfffff; the firmware lays its window out with the QMI
address translation. The UF2 uses the "absolute" family, so picotool
writes only these ranges and keeps the firmware; every block is checked to
fall in the descriptor sector, the ROM range or the last sector.
The UF2 also erases the last sector (0x10fff000), where a ROM past 8 MiB
keeps its record, which would otherwise take precedence (firmware v6.3).
ROMs past 8 MiB, and writes that must survive an interruption, use
write_rom.py, which writes in a safe order and verifies each step.
"""
import struct
import sys
from pathlib import Path

rom = Path(sys.argv[1]).read_bytes()
size = len(rom)
assert size in (0x80000, 0x100000, 0x200000, 0x400000, 0x800000), \
    "size must be 512 KiB to 8 MiB, a power of two (past 8 MiB use write_rom.py)"
assert rom[3] == 0xEA and rom[0xB2] == 0x96, "not a GBA ROM header"
offset = 0x400000 if size == 0x800000 else max(0x200000, 2 * size)
info = (b"GBAL" + struct.pack("<I", size) + rom[0xA0:0xC0]).ljust(0x1000, b"\xff")
ranges = [(0x10FFF000, b"\xff" * 0x1000), (0x101FF000, info),
          (0x10000000 + offset, rom + rom if size <= 0x100000 else rom)]

blocks = [(addr + i, data[i:i + 256]) for addr, data in ranges for i in range(0, len(data), 256)]
rom_range = (0x10000000 + offset, 0x10000000 + offset + len(ranges[2][1]))
assert rom_range[1] <= 0x11000000, "past the end of the 16 MiB flash"
for addr, _ in blocks:
    assert (0x101FF000 <= addr < 0x10200000 or rom_range[0] <= addr < rom_range[1]
            or 0x10FFF000 <= addr < 0x11000000), hex(addr)
assert rom_range[1] <= 0x10FFF000, "the ROM would reach the last sector"
ABSOLUTE = 0xE48BFF57
uf2 = b"".join(struct.pack("<8I", 0x0A324655, 0x9E5D5157, 0x2000, addr, 256, n, len(blocks), ABSOLUTE)
               + payload.ljust(476, b"\0") + struct.pack("<I", 0x0AB16F30)
               for n, (addr, payload) in enumerate(blocks))
Path(sys.argv[2]).write_bytes(uf2)
print(f"{sys.argv[2]}: {size // 1024} KiB ROM at 0x{0x10000000 + offset:08x}"
      f"{' (twice)' if size <= 0x100000 else ''}, descriptor at 0x101ff000")
