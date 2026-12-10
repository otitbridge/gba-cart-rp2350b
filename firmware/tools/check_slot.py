"""Check the ROM layouts and write order of write_rom.py and make_slot.py on
the host, against write_rom.pick(), a model of the firmware's choice.

- write_rom.py plans for every layout, replayed on a 16 MiB flash image:
  after each step the choice is either the built-in ROM or, at the end,
  the new ROM; the final image holds the ROM, its padding and the record.
- An interrupted write, a damaged record, a ROM written straight to the
  old slot over a large ROM, and a large ROM whose data holds a valid
  looking old descriptor and header.
- Lengths that must be refused, and make_slot.py UF2s rebuilt from blocks.
Usage: check_slot.py
"""
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).parent))
import write_rom as w  # noqa: E402

# The slot validation checks header fields and checksum, so synthetic bytes suffice.
TEST_LOGO = bytes(range(0x9C))


def header(title):
    h = bytearray(0xC0)
    h[0:4] = b"\x2e\x00\x00\xea"
    h[4:0xA0] = TEST_LOGO
    h[0xA0:0xB3] = title.encode().ljust(12, b"\0") + b"TEST" + b"00" + b"\x96"
    h[0xBD] = (-sum(h[0xA0:0xBD]) - 0x19) & 0xFF
    return bytes(h)


def rom(size, title, seed):
    body = bytes((seed * 7 + i * 13) & 0xFF for i in range(4096)) * (size // 4096 + 1)
    return header(title) + body[0xC0:size]


def replay(flash, steps, upto=None):
    for name, address, data in steps[:upto]:
        flash[address:address + len(data)] = data
        yield name


def write(flash, data):
    """Replay a full write; every intermediate choice must be the built-in ROM."""
    kind, steps = w.plan(data)
    for n in range(1, len(steps)):
        image = bytearray(flash)
        list(replay(image, steps, n))
        assert w.pick(image)[0] == "builtin", (kind, steps[n - 1][0], w.pick(image))
    list(replay(flash, steps))
    return kind


flash = bytearray(b"\xff" * 0x1000000)
assert w.pick(flash) == ("builtin", w.ROM_SIZE, 0, "old-rules")

# Every layout in turn on one flash, as a user would switch.
cases = [rom(0x40000, "SLOT256", 1), rom(0x800000, "OLD8M", 2), rom(0x800002, "MIN", 3),
         rom(0xE00000, "B14M", 4), rom(w.BIG_MAX, "BIGMAX", 5), rom(0x100000, "OLD1M", 6), None]
for data in cases:
    kind = write(flash, data)
    got = w.pick(flash)
    if data is None:
        assert got[0] == "builtin", got
        continue
    assert got[0] == kind and got[1] == (len(data) if kind != "slot" else w.ROM_SIZE), (kind, got)
    offset = got[2]
    assert flash[offset:offset + len(data)] == data, kind
    if kind == "big":
        padded = w.pad(data)
        assert flash[offset + len(data):offset + len(padded)] == b"\xff" * (len(padded) - len(data))
        assert offset + len(padded) <= w.END_RECORD

# A ROM past 8 MiB with a valid-looking old descriptor and header in its
# data, at physical 0x1ff000 and 0x200000: the record still decides.
crafted = bytearray(rom(0xE00000, "CRAFTED", 7))
inner = rom(0x100000, "INNER1M", 8)
crafted[w.SLOT_INFO - w.BIG_OFFSET:w.SLOT_INFO - w.BIG_OFFSET + 0x1000] = (
    b"GBAL" + struct.pack("<I", len(inner)) + inner[0xA0:0xC0]).ljust(0x1000, b"\xff")
crafted[w.SLOT - w.BIG_OFFSET:w.SLOT - w.BIG_OFFSET + 0x1000] = inner[:0x1000]
write(flash, bytes(crafted))
assert w.pick(flash)[:2] == ("big", len(crafted)), w.pick(flash)

# Interrupted write: only the "updating" record landed.
image = bytearray(flash)
list(replay(image, w.plan(rom(0xE00000, "NEXT", 9))[1], 1))
assert w.pick(image) == ("builtin", w.ROM_SIZE, 0, "record-updating")

# Damaged record.
image = bytearray(flash)
image[w.END_RECORD + 20] ^= 1
assert w.pick(image)[3] == "record-invalid"

# The old instructions, a ROM straight into the slot at 0x200000 over the
# ROM past 8 MiB: the record no longer matches, so the built-in ROM boots.
image = bytearray(flash)
image[w.SLOT + 0x1000:w.SLOT + 0x2000] = b"\0" * 0x1000  # first 4 KiB unchanged
assert w.pick(image)[3] == "record-slot-overwritten"

# Refused lengths.
for size, why in ((0x800003, "even"), (0xEFF002, "fit"), (0x300000, "power of two"), (0xF00000, "fit")):
    try:
        w.plan(rom(size, "BAD", 0))
    except ValueError as e:
        assert why in str(e), (hex(size), e)
    else:
        raise AssertionError(f"0x{size:x} accepted")

# make_slot.py UF2s, rebuilt block by block.
tool = Path(__file__).parent / "make_slot.py"
with tempfile.TemporaryDirectory() as tmp:
    for size in (0x80000, 0x100000, 0x200000, 0x400000, 0x800000):
        data = rom(size, "UF2", size >> 19)
        src, uf2 = Path(tmp) / "r.gba", Path(tmp) / "r.uf2"
        src.write_bytes(data)
        subprocess.run([sys.executable, str(tool), str(src), str(uf2)], check=True, capture_output=True)
        blob, image, seen = uf2.read_bytes(), bytearray(flash), set()
        assert len(blob) % 512 == 0
        for n in range(len(blob) // 512):
            block = blob[512 * n:512 * n + 512]
            m0, m1, flags, addr, length, number, total, family = struct.unpack("<8I", block[:32])
            assert (m0, m1, flags, length, number, family) == (0x0A324655, 0x9E5D5157, 0x2000, 256, n, 0xE48BFF57)
            assert total == len(blob) // 512 and addr not in seen and struct.unpack("<I", block[508:])[0] == 0x0AB16F30
            seen.add(addr)
            image[addr - w.FLASH:addr - w.FLASH + 256] = block[32:288]
        assert w.pick(image)[:3] == ("large", size, w.legacy_offset(size)), (hex(size), w.pick(image))
        assert image[w.END_RECORD:w.END_RECORD + 0x1000] == w.BLANK
print("PASS: slot, old 8 MiB, 0x800002, 14 MiB and 0xeff000 written in turn (built-in ROM chosen at every "
      "intermediate step); crafted old descriptor ignored; interrupted write, damaged record and slot "
      "overwrite fall back to the built-in ROM; bad lengths refused; make_slot.py UF2s rebuilt")
