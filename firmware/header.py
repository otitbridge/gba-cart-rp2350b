"""Fill the GBA boot header, its complement byte and the test data region."""
from pathlib import Path

import argparse
import os

parser = argparse.ArgumentParser()
parser.add_argument("rom")
parser.add_argument("--boot-logo", type=Path, help="Path to 156 boot-header bytes supplied by the builder")
# Header variants for DS header-check experiments; the logo and 0x96 stay fixed.
parser.add_argument("--title", default="WEACTROMTEST")
parser.add_argument("--code", default="TSTJ")
parser.add_argument("--maker", default="00")
parser.add_argument("--version", type=lambda v: int(v, 0), default=0)
# The test ROM is exactly 256 KiB with a generated data region; other images
# (homebrew) only get the logo, header fields and complement.
parser.add_argument("--no-data", action="store_true")
# Size of a test ROM with a data region (large.S is 1 MiB).
parser.add_argument("--size", type=lambda v: int(v, 0), default=0x40000)
args = parser.parse_args()
assert len(args.title) <= 12 and len(args.code) == 4 and len(args.maker) == 2
path = Path(args.rom)
rom = bytearray(path.read_bytes())
assert rom[3] == 0xea and (args.no_data or len(rom) == args.size)
logo_path = args.boot_logo or os.environ.get("GBA_BOOT_LOGO_FILE")
if not logo_path:
    parser.error("supply --boot-logo or set GBA_BOOT_LOGO_FILE to a 156-byte input file")
try:
    logo = Path(logo_path).read_bytes()
except OSError as error:
    parser.error(f"could not read boot logo input: {error}")
if len(logo) != 0x9c:
    parser.error("the boot logo input must contain exactly 156 bytes")
rom[4:0xa0] = logo
rom[0xa0:0xb3] = (args.title.encode().ljust(12, b"\0") + args.code.encode() +
                  args.maker.encode() + b"\x96")
rom[0xbc] = args.version
rom[0xbd] = (-sum(rom[0xa0:0xbd]) - 0x19) & 0xff
# Data region checked by pattern.S and large.S: word i = h(i) for byte
# offsets 0x2000 to the end of the ROM.
DATA, END = 0x2000, args.size
assert args.no_data or not any(rom[DATA:END])
for i in range(DATA // 4, END // 4) if not args.no_data else ():
    v = (i * 0x9E3779B1) & 0xFFFFFFFF
    rom[4 * i:4 * i + 4] = (v ^ (v >> 16)).to_bytes(4, "little")
path.write_bytes(rom)
