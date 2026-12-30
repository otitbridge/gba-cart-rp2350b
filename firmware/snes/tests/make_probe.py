"""Generate a self-contained 64 KiB LoROM video probe, no external assets."""
import struct
import sys
from pathlib import Path

code = bytearray()


def emit(*values):
    code.extend(values)


def write(address, value):
    emit(0xa9, value, 0x8d, address & 255, address >> 8)  # LDA #imm, STA abs


emit(0x78, 0xd8)  # SEI, CLD. Stay in emulation mode (8-bit A/X/Y).
write(0x4200, 0)
write(0x2100, 0x80)
write(0x2105, 0)
write(0x2107, 4)  # BG1 map at VRAM word 0x0400, cleared by core reset
write(0x210b, 0)
write(0x2115, 0x80)
write(0x2116, 0)
write(0x2117, 0)
for y in range(8):
    write(0x2118, 0xaa if y % 2 else 0x55)
    write(0x2119, 0)
write(0x2121, 0)
for value in (0, 0, 31, 0):
    write(0x2122, value)
stress = '--strips' in sys.argv
if stress:
    # Two overlapping 8x8 OBJ tiles at (40,42) and (43,45), distinct palettes.
    for index, color in ((129, 0x7c00), (145, 0x03e0)):
        write(0x2121, index)
        write(0x2122, color & 255)
        write(0x2122, color >> 8)
    write(0x2102, 0)
    write(0x2103, 0)
    for v in (40, 42, 0, 0x30, 43, 45, 0, 0x32):
        write(0x2104, v)
write(0x212c, 17 if stress else 1)
write(0x2100, 15)
emit(0x64, 0x10)  # STZ $10
loop = len(code)
emit(0xad, 0x12, 0x42, 0x30, 0xfb)  # wait until active display
if stress:
    # Change brightness during active video, splitting the rendered block.
    write(0x2100, 15)
    emit(0xa2, 173, 0xca, 0xd0, 0xfd)
    write(0x2100, 7)
emit(0xad, 0x12, 0x42, 0x10, 0xfb)  # wait for next VBlank
emit(0xe6, 0x10)  # INC $10
write(0x2116, 0)
write(0x2117, 0)
emit(0xa5, 0x10, 0x8d, 0x18, 0x21)  # change tile row from WRAM counter
emit(0x29, 7, 0x8d, 0x0d, 0x21)  # horizontal scroll, low three bits
write(0x210d, 0)
write(0x2121, 1)
emit(0xa5, 0x10, 0x29, 31, 0x8d, 0x22, 0x21)
write(0x2122, 0x40)
emit(0x4c, loop & 255, 0x80 + (loop >> 8))
rom = bytearray(65536)
rom[:len(code)] = code
rom[0x7fc0:0x7fd5] = b'WEACT VIDEO PROBE'.ljust(21)
rom[0x7fd5:0x7fdc] = bytes([0x20, 2, 6, 3, 1, 0x33, 0])
struct.pack_into('<H', rom, 0x7ffc, 0x8000)
checksum = (sum(rom) + 510) & 65535
struct.pack_into('<HH', rom, 0x7fdc, checksum ^ 65535, checksum)
assert len(rom) == 65536 and sum(rom) & 65535 == checksum
Path(sys.argv[1]).write_bytes(rom)
