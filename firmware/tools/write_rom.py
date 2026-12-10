"""Write a ROM to the WeAct (or select the built-in test ROM) with picotool.

    write_rom.py game.gba          # the layout follows the size
    write_rom.py --builtin         # boot the built-in test ROM
    write_rom.py --dry-run game.gba

Layouts (firmware v6.3, main.c):
- up to 256 KiB: the slot at 0x10200000 (old rules, no descriptor)
- 512 KiB to 8 MiB, a power of two: the large-ROM layouts of v6.0 to v6.2,
  with the descriptor at 0x101ff000 (see make_slot.py)
- past 8 MiB up to 0xeff000 bytes, any even length: the ROM at 0x10100000
  and a record in the last sector, 0x10fff000

The last sector decides first. So every write goes: record "updating"
(the firmware then boots the built-in test ROM), the data, a full verify
against the file, then the final record (past 8 MiB) or an erased sector
(the older rules). An interrupted write leaves the built-in ROM selected.
The same functions model the firmware's choice for tools/check_slot.py.
"""
import argparse
import struct
import subprocess
import sys
import tempfile
import time
import zlib
from pathlib import Path

FLASH = 0x10000000
SECTOR = 0x1000
SLOT, SLOT_INFO, END_RECORD = 0x200000, 0x1FF000, 0xFFF000
BIG_OFFSET, BIG_MAX, LARGE_MAX, ROM_SIZE = 0x100000, 0xEFF000, 0x800000, 0x40000
END_MAGIC, END_VALID, END_UPDATING, END_MODE_FLASH = 0x58414247, 0x444C4156, 0x54445055, 1
SLOT_MAGIC = 0x4C414247
BLANK = b"\xff" * SECTOR


def header_valid(image):
    return image[3] == 0xEA and image[0xB2] == 0x96 and (sum(image[0xA0:0xBE]) + 0x19) % 256 == 0


def pad(data, unit=256):
    return data + b"\xff" * (-len(data) % unit)


def end_record(rom, state):
    """The 64-byte record (in a 4 KiB sector) for a ROM past 8 MiB."""
    slot_crc = zlib.crc32(pad(rom)[SLOT - BIG_OFFSET:SLOT - BIG_OFFSET + ROM_SIZE])
    body = struct.pack("<7I", END_MAGIC, 1, state, END_MODE_FLASH, len(rom), BIG_OFFSET, slot_crc) + rom[0xA0:0xC0]
    return (body + struct.pack("<I", zlib.crc32(body))).ljust(SECTOR, b"\xff")


def legacy_offset(size):
    return 0x400000 if size == LARGE_MAX else max(SLOT, 2 * size)


def layout(rom):
    """Name of the layout for this ROM; raises ValueError if none fits."""
    size = len(rom)
    if size < 0xC0 or not header_valid(rom):
        raise ValueError("not a GBA ROM (header check failed)")
    if size <= ROM_SIZE:
        return "slot"
    if size <= LARGE_MAX:
        if size & (size - 1):
            raise ValueError("512 KiB to 8 MiB must be a power of two; pad the ROM")
        return "large"
    if size > BIG_MAX:
        raise ValueError(f"past 0x{BIG_MAX:x} bytes the ROM does not fit next to the firmware")
    if size & 1:
        raise ValueError("the length must be even (the cart reads halfwords)")
    return "big"


def plan(rom):
    """Steps (address, bytes) in order; rom=None selects the built-in ROM."""
    kind = "builtin" if rom is None else layout(rom)
    record_rom = rom if kind == "big" else (rom or b"\0" * 0xC0)
    steps = [("record: updating", END_RECORD, end_record(record_rom, END_UPDATING))]
    if kind == "builtin":
        steps += [("descriptor: erase", SLOT_INFO, BLANK), ("slot header: erase", SLOT, BLANK)]
    elif kind == "slot":
        steps += [("descriptor: erase", SLOT_INFO, BLANK), ("ROM", SLOT, pad(rom))]
    elif kind == "large":
        offset = legacy_offset(len(rom))
        info = (b"GBAL" + struct.pack("<I", len(rom)) + rom[0xA0:0xC0]).ljust(SECTOR, b"\xff")
        steps += [("ROM", offset, rom + rom if len(rom) <= 0x100000 else rom), ("descriptor", SLOT_INFO, info)]
    else:
        steps += [("ROM", BIG_OFFSET, pad(rom))]
    steps.append(("record: final", END_RECORD, end_record(rom, END_VALID) if kind == "big" else BLANK))
    for name, address, data in steps:
        assert address % SECTOR == 0 and address + len(data) <= 0x1000000, name
        assert address >= BIG_OFFSET, f"{name} would overwrite the firmware"
        assert not (address < END_RECORD < address + len(data)) or address == END_RECORD, name
    return kind, steps


def pick(flash):
    """The firmware's choice for a 16 MiB flash image: (kind, size, offset, reason)."""
    record = flash[END_RECORD:END_RECORD + 64]
    magic, version, state, mode, length, offset, slot_crc = struct.unpack("<7I", record[:28])
    if magic == END_MAGIC:
        (crc,) = struct.unpack("<I", record[60:64])
        if zlib.crc32(record[:60]) != crc or version != 1:
            return "builtin", ROM_SIZE, 0, "record-invalid"
        if state != END_VALID:
            return "builtin", ROM_SIZE, 0, "record-updating"
        image = flash[BIG_OFFSET:]
        if (mode != END_MODE_FLASH or offset != BIG_OFFSET or not LARGE_MAX < length <= BIG_MAX or length & 1
                or not header_valid(image) or record[28:60] != image[0xA0:0xC0]):
            return "builtin", ROM_SIZE, 0, "record-invalid"
        if zlib.crc32(flash[SLOT:SLOT + ROM_SIZE]) != slot_crc:
            return "builtin", ROM_SIZE, 0, "record-slot-overwritten"
        return "big", length, BIG_OFFSET, "record"
    magic, size = struct.unpack("<2I", flash[SLOT_INFO:SLOT_INFO + 8])
    if magic == SLOT_MAGIC and 0x80000 <= size <= LARGE_MAX and not size & (size - 1):
        offset = legacy_offset(size)
        image = flash[offset:]
        if header_valid(image) and flash[SLOT_INFO + 8:SLOT_INFO + 40] == image[0xA0:0xC0]:
            return "large", size, offset, "old-rules"
    if header_valid(flash[SLOT:]):
        return "slot", ROM_SIZE, SLOT, "old-rules"
    return "builtin", ROM_SIZE, 0, "old-rules"


def picotool(*args, timeout=600):
    result = subprocess.run(["picotool", *args], capture_output=True, text=True, timeout=timeout)
    if result.returncode:
        raise RuntimeError(f"picotool {' '.join(args)}: {result.stdout}{result.stderr}")
    return result.stdout


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("rom", nargs="?")
    parser.add_argument("--builtin", action="store_true")
    parser.add_argument("--dry-run", action="store_true")
    args = parser.parse_args()
    if args.builtin == bool(args.rom):
        parser.error("give a ROM or --builtin")
    rom = None if args.builtin else Path(args.rom).read_bytes()
    kind, steps = plan(rom)
    print(f"layout: {kind}")
    for name, address, data in steps:
        print(f"  {name}: 0x{FLASH + address:08x} +0x{len(data):x}")
    if args.dry_run:
        return
    try:
        picotool("info")
    except RuntimeError:
        subprocess.run(["picotool", "reboot", "-f", "-u"], capture_output=True, timeout=20)
        time.sleep(3)
        picotool("info")
    with tempfile.TemporaryDirectory() as tmp:
        for n, (name, address, data) in enumerate(steps):
            path = Path(tmp) / f"step{n}.bin"
            path.write_bytes(data)
            start = time.monotonic()
            picotool("load", str(path), "-t", "bin", "-o", hex(FLASH + address))
            picotool("verify", str(path), "-t", "bin", "-o", hex(FLASH + address))
            print(f"  {name}: written and verified ({time.monotonic() - start:.0f} s)")
    picotool("reboot")
    print("done; `info` shows the choice (pick=)")


if __name__ == "__main__":
    sys.exit(main())
