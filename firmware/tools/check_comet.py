"""Play COMET RAIN in Unicorn with scripted keys and check the game flow.

Unicorn has no GBA video, sound or interrupts. Each VBlankIntrWait (SWI 5)
counts as one frame and returns at once; a write hook performs DMA3; KEYINPUT
is set per frame from a script. Checks title -> play -> game over -> title,
sprites, PSG register writes for the music and effects, and a scoring hit.
Requires unicorn 2.1.4.  Usage: check_comet.py comet.gba
"""
import struct
import sys
from pathlib import Path
from unicorn import (Uc, UC_ARCH_ARM, UC_MODE_ARM, UC_HOOK_MEM_WRITE,
                     UC_HOOK_INTR)

BASE = 0x08000000
KEY_A, KEY_START, KEY_RIGHT, KEY_LEFT = 1, 8, 16, 32
rom = Path(sys.argv[1]).read_bytes()
assert len(rom) <= 0x40000 and rom[0xB2] == 0x96
assert (sum(rom[0xA0:0xBE]) + 0x19) % 256 == 0

cpu = Uc(UC_ARCH_ARM, UC_MODE_ARM)
for addr, size in [(BASE, 0x40000), (0x03000000, 0x8000), (0x04000000, 0x1000),
                   (0x05000000, 0x400), (0x06000000, 0x18000), (0x07000000, 0x400)]:
    cpu.mem_map(addr, size)
cpu.mem_write(BASE, rom)
writes = {}


def io_write(cpu, _access, address, size, value, _data):
    writes.setdefault(address, []).append(value)
    if address == 0x040000DC and size == 4 and value & 0x80000000:
        src, dst = struct.unpack("<II", cpu.mem_read(0x040000D4, 8))
        unit = 4 if value & (1 << 26) else 2
        count = value & 0xFFFF
        cpu.mem_write(dst, bytes(cpu.mem_read(src, unit * count)))


def text_row(row):
    raw = cpu.mem_read(0x0600F000 + 64 * row, 64)
    return "".join(chr(v & 0x3FF) if 32 <= (v & 0x3FF) < 96 else " "
                   for v in struct.unpack("<32H", raw))


def visible_sprites():
    oam = struct.unpack("<512H", cpu.mem_read(0x07000000, 1024))
    return [(oam[4 * i + 1] & 0x1FF, oam[4 * i] & 0xFF, oam[4 * i + 2] & 0x3FF)
            for i in range(128) if not oam[4 * i] & 0x200]


# Frame -> keys held. Start, then sweep right/left firing, then stop moving
# under the falling comets until the game is over, then start again.
def keys_for(frame):
    if 60 <= frame < 64 or 2900 <= frame < 2904:
        return KEY_START
    if 64 <= frame < 1500:
        return KEY_A | (KEY_RIGHT if (frame // 90) % 2 else KEY_LEFT)
    return 0


frame = [0]
seen = {"title": False, "play_ship": False, "over": False, "title_again": False}
best_score = [0]


def swi(cpu, number, _data):
    assert number == 2  # SWI
    f = frame[0]
    rows = [text_row(r) for r in (0, 6, 9)]
    if "COMET RAIN" in rows[1]:
        seen["title"] = True
        if seen["over"]:
            seen["title_again"] = True
            cpu.emu_stop()
    if "SCORE" in rows[0]:
        best_score[0] = max(best_score[0], int(rows[0][7:12]))
        if any(t == 0 for _, _, t in visible_sprites()):
            seen["play_ship"] = True
    if "GAME OVER" in rows[2]:
        seen["over"] = True
    cpu.mem_write(0x04000130, struct.pack("<H", 0x3FF & ~keys_for(f)))
    frame[0] += 1
    if frame[0] > 6000:
        cpu.emu_stop()


cpu.mem_write(0x04000130, struct.pack("<H", 0x3FF))
cpu.hook_add(UC_HOOK_MEM_WRITE, io_write, begin=0x04000000, end=0x04000FFF)
cpu.hook_add(UC_HOOK_INTR, swi)
cpu.emu_start(BASE, BASE + len(rom), count=400_000_000)

assert seen["title"] and seen["play_ship"] and seen["over"] and seen["title_again"], (seen, frame[0])
assert best_score[0] > 0, "no comet was hit"
assert writes.get(0x04000084) == [0x80], "sound master not enabled"
triggers = lambda reg: sum(1 for v in writes.get(reg, []) if v & 0x8000)
music, bass, shots, booms = (triggers(0x0400006C), triggers(0x04000074),
                             triggers(0x04000064), triggers(0x0400007C))
assert music > 50 and bass > 10 and shots > 10 and booms > 3, (music, bass, shots, booms)
print(f"PASS: {frame[0]} frames; title, play, game over, title again; best score {best_score[0]};"
      f" PSG triggers: lead {music}, bass {bass}, square-1 effects {shots}, noise {booms}")
