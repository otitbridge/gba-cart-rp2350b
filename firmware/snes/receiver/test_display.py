"""Run the actual ARM/Thumb boot image. Model DMA3 and scanline boundaries, not bus timing."""
from pathlib import Path
from struct import pack, unpack
import sys
from unicorn import Uc, UC_ARCH_ARM, UC_MODE_ARM, UC_HOOK_MEM_READ, UC_HOOK_MEM_WRITE
from unicorn.arm_const import UC_ARM_REG_PC

ROM, IO, VRAM = 0x08000000, 0x04000000, 0x06000000
boot = Path(sys.argv[1]).read_bytes()
assert 192 <= len(boot) <= 3840 and (sum(boot[160:190]) + 25) % 256 == 0
windows = Path(sys.argv[2]).read_bytes()
span = len(windows)//3
assert span in (16384, 32768) and len(windows) == 3*span
width, height, scale = (120, 80, 128) if span == 32768 else (96, 64, 102)
length = width*2
end = 4096 + height*length
mask = 0x2000000//span - 1
captured = '--cart' in sys.argv[3:]
diag = '--diag' in sys.argv[3:]
metrics = '--metrics' in sys.argv[3:]
pad = '--pad' in sys.argv[3:]
samples = [0, 1, 2, 4, 8, 16, 32, 64, 128, 256, 512, 1023]
sent = []
colors = []
first = unpack('<H', windows[0xf02:0xf04])[0] if captured else 65535
seqs = [(first + i) & 65535 for i in range(3)]
cpu = Uc(UC_ARCH_ARM, UC_MODE_ARM)
for addr, size in [(ROM, 0x2000000), (IO, 4096), (0x05000000, 4096), (VRAM, 0x18000), (0x03000000, 32768)]:
    cpu.mem_map(addr, size)
cpu.mem_write(ROM, boot)
cpu.mem_write(VRAM, b'\xa5' * 0x18000)
ticks = dma = 0
acks, flips = [], []


def publish(seq):
    start = seqs.index(seq)*span
    frame = windows[start:start+span]
    row = (unpack(f'<{width*height}H', frame[4096:end]) if captured else
           [(i * 73 + seq) & 32767 for i in range(width*height)])
    value = 0x534e0000 | seq
    for word in row:
        value = ((value ^ word) * 16777619) & 0xffffffff
    assert frame[:len(boot)] == boot
    assert frame[0xf00:0xf08] == pack('<HHI', 0x536e, seq, value)
    assert frame[4096:end] == pack(f'<{width*height}H', *row)
    cpu.mem_write(ROM, frame)


def read(uc, access, addr, size, value, data):
    global ticks
    assert 0x03000000 <= uc.reg_read(UC_ARM_REG_PC) < 0x03008000
    if metrics and addr in (IO + 0x108, IO + 0x10c):
        # Two seconds between the second and third flips, across timer wrap.
        now = [None, 0xffffc000, 0x4000, 0x4400][len(flips)-1]
        uc.mem_write(addr, pack('<H', (now >> (16 if addr == IO + 0x10c else 0)) & 65535))
    elif pad and addr == IO + 0x130:
        assert size == 2 and ticks % 2 == 0
        uc.mem_write(addr, pack('<H', 1023 ^ samples[ticks//2-1]))
    elif pad and (addr-ROM) % span == 0xfc0:
        assert size == 2
        sent.append((ticks//2, (addr-ROM)//span))
    elif addr == IO + 6:
        ticks += 1
        uc.mem_write(addr, pack('<H', 160 if ticks % 2 == 0 else 0))
        if ticks in (4, 8, 14, 18):
            publish(seqs[{4: 0, 8: 0, 14: 1, 18: 2}[ticks]])
        elif metrics and ticks == 22:
            # One more page to display the rates computed after flip three.
            seq = (seqs[2]+1) & 65535
            value = 0x534e0000 | seq
            for word in unpack(f'<{width*height}H', uc.mem_read(ROM+4096, height*length)):
                value = ((value ^ word)*16777619) & 0xffffffff
            step = unpack('<I', uc.mem_read(ROM+0xf08, 4))[0]
            uc.mem_write(ROM+0xf02, pack('<HII', seq, value, step+3))
    elif addr == IO + 0xde:
        uc.mem_write(addr, bytes(2))
    elif (addr - ROM) % span == 0xf80:
        assert size == 2
        acks.append((ticks // 2, (addr - ROM) // span))


def check_overlay(row, y):
    # First attempt corrupted, second unstable, third succeeds. ACK repeated once.
    label = ['F0000S0000E0002R0002A0000', 'F0000S0000E0002R0002A0001',
             'F0000S0000E0002R0002A0001', 'F0001S0002E0002R0002A0001'][len(flips)]
    font = dict(F='74644', S='74317', E='74647', R='65654', A='25755')
    font.update({'0': '75557', '1': '26227', '2': '71747'})
    expected = [32767 if int(font[c][y]) & bit else 0 for c in label for bit in (4, 2, 1, 0)]
    assert row[:200] == pack('<100H', *expected), (label, y)


def write(uc, access, addr, size, value, data):
    global dma
    if addr == 0x05000000:
        colors.append(value)
    elif diag and addr == IO and value == 0:
        assert ticks == 0 and colors == [0x7c00]
    elif addr == IO + 0xdc:
        assert value == (0x80000000 | width) and size == 4
        src, dst = unpack('<II', uc.mem_read(IO + 0xd4, 8))
        y = dma % height
        dma += 1
        assert src == ROM + 4096 + length*y
        assert dst == VRAM + (0 if len(flips) % 2 else 0xa000) + 320*y
        pixels = uc.mem_read(src, length)
        if ticks == 4 and y == 24:
            pixels[0] ^= 1  # corrupt a pixel, no ACK or flip
        if ticks == 6 and y == height-1:
            uc.mem_write(ROM + 0xf02, bytes(2))  # sequence changes during DMA
        uc.mem_write(dst, bytes(pixels))
    elif addr == IO and value != 128:
        assert ticks % 2 == 0 and value in (0x415, 0x405)
        page = VRAM + (0xa000 if value & 16 else 0)
        for y in range(height):
            row = uc.mem_read(page + 320*y, 320)
            start = 0
            if metrics and y < 5:
                check_overlay(row, y)
                start = 200
            assert row[start:length] == uc.mem_read(ROM + 4096 + length*y + start, length-start)
            assert row[length:] == b'\xa5' * (320-length)
        flips.append((ticks//2, value))
        if len(flips) == 3 + metrics:
            uc.emu_stop()


cpu.hook_add(UC_HOOK_MEM_READ, read, begin=IO, end=IO+0x3ff)
cpu.hook_add(UC_HOOK_MEM_READ, read, begin=ROM+0xf00, end=ROM+0x1ffffff)
cpu.hook_add(UC_HOOK_MEM_WRITE, write, begin=IO, end=IO+0x3ff)
cpu.hook_add(UC_HOOK_MEM_WRITE, write, begin=0x05000000, end=0x05000001)
cpu.emu_start(ROM, ROM + len(boot), count=2000000)
if metrics:
    assert acks.pop() == (11, (seqs[2]+1) & mask)
    assert flips.pop() == (12, 0x405)
assert acks == [(t, seqs[i] & mask) for t, i in [(4, 0), (6, 0), (7, 1), (9, 2)]], acks
assert flips == [(5, 0x415), (8, 0x405), (10, 0x415)], flips
assert dma == height*(5+metrics)
if pad:
    assert sent == list(enumerate(samples, 1)), sent
    print('PASS 12 VBlank input snapshots including no READY, retries and page flips')
if metrics:
    assert unpack('<HH', cpu.mem_read(IO+0x10a, 2) + cpu.mem_read(IO+0x10e, 2)) == (0x83, 0x84)
    print('PASS metrics overlay, timer wrap, rates, errors, retries and repeated ACK')
if diag:
    assert colors == [0x7c00, 0x7fe0, 0x3ff, 0x1f, 0x3ff, 0x7c1f] + [0x3ff, 0x3e0]*(3+metrics), colors
else:
    assert not colors
assert unpack('<4HII', cpu.mem_read(IO+0x20, 16)) == (scale, 0, 0, scale, 0, 0)
assert {x * scale // 256 for x in range(240)} == set(range(width))
assert {y * scale // 256 for y in range(160)} == set(range(height))
print(f'PASS boot, IWRAM, {dma} DMA rows, corruption, sequence change, ACK retry, {3+metrics} flips; sequences', seqs)
