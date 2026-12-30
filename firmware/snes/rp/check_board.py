"""Compare M11/M12/M16 report (picotool save -r 0x100b0000 0x100b6000) with Mac frames."""
import csv
import struct
import sys
from pathlib import Path

from elftools.elf.elffile import ELFFile

BASE = 0x2007a000
IMAGE_BYTES = 12288


def require(ok, message):
    if not ok:
        raise ValueError(message)


def update(h, word):
    return ((h ^ word) * 16777619) & 0xffffffff


def fnv(data):
    h = 2166136261
    for b in data:
        h = update(h, b)
    return h


def compare(data, mac, steps, mode=None):
    require(len(data) == 0x20080000 - BASE, 'incomplete flash capture')
    state = struct.unpack_from('<18I', data, 0x2100)
    print('status, step, last draw, images, checksum, mixed, peak:', state[:7])
    require(state[8] == 0x53464331 and state[0] == 2 and state[9] == 10,
            f'probe failed or stale: {state}')
    report = struct.unpack_from('<16I', data, 0x2007c000 - BASE)
    tag, hz, init, elapsed, stack, worst, draw, skip, digest = report[:9]
    require(tag == 0x4d313101 and report[-1] == 0x454e4421, 'missing report')
    require(0 < stack < 4096 and draw + skip == elapsed and elapsed > 0, report)
    count = (steps + 3)//4
    if mode is not None:
        recorded, apu, render, mix, check, *top = struct.unpack_from('<13I', data, 0x2040)
        require(steps == 7200 and mode == recorded and mode in (0, 1, 4), 'wrong profile')
        count = count if mode == 4 else mode
        require(top == sorted(top, reverse=True) and top[0] == worst and top[-1] > 0, top)
        require(apu and mix and bool(draw) == bool(render) == bool(check) == bool(count), 'timers')
        print(f'mode {mode}, mean {elapsed/steps:.1f} us, p99.9 {top[-1]} us')
        print('APU, update, mix, hash (us):', apu, render, mix, check)
    require(state[1:4] == (steps-1, max(0, count-1)*4, count) and state[5:7] == (735*steps, 422600), state)
    with (mac/'mac.csv').open() as f, (mac/'arm.csv').open() as g:
        rows = list(csv.DictReader(f))
        sound = list(csv.DictReader(g))
    require(len(rows) == len(sound) == steps, 'wrong Mac trace length')
    h = 2166136261
    for i, (r, a) in enumerate(zip(rows, sound)):
        require(int(r['step']) == int(a['step']) == i and int(r['draw']) == (i%4 == 0), i)
        fields = [int(r['pb']+r['pc'], 16), int(a['apu_pc'], 16),
                  int.from_bytes(bytes.fromhex(r['apu_in']), 'little'),
                  int.from_bytes(bytes.fromhex(r['apu_out']), 'little')]
        for word in fields:
            h = update(h, word)
    require(h == digest and tuple(fields) == state[10:14], 'CPU/APU trajectory')
    require(int(rows[-1]['counter']) == state[7], 'WRAM counter')
    hashes = struct.unpack_from(f'<{count}I', data, 0x2007a000 - BASE)
    with (mac/'mac.raw').open('rb') as f:
        for i, value in enumerate(hashes):
            frame = f.read(IMAGE_BYTES)
            require(len(frame) == IMAGE_BYTES and fnv(frame) == value, f'image at step {4*i}')
        if mode in (None, 4):
            require(not f.read(1), 'extra Mac frames')
    if count:
        require(data[-IMAGE_BYTES:] == frame and hashes[-1] == state[4], 'final image')
    else:
        require(state[4] == 0, 'unexpected image')
    print(f'PASS {steps} steps, state hash {h:#010x}, {count} image hashes, last {state[4]:#010x}')
    print(f'{hz} Hz, init {init} us, loop {elapsed} us, stack {stack} bytes, worst {worst} us')
    print(f'{steps*1e6/elapsed:.3f} steps/s, {count*1e6/elapsed:.3f} fps, '
          f'draw {draw/max(1,count):.1f} us, skip {skip/(steps-count):.1f} us')
    print('elapsed per 1200 steps (cumulative us):', report[9:15])


if __name__ == '__main__':
    elf, capture, mac, *args = sys.argv[1:]
    elf, capture, mac = map(Path, (elf, capture, mac))
    with elf.open('rb') as f:
        binary = ELFFile(f)
        table = binary.get_section_by_name('.symtab')
        symbol = table.get_symbol_by_name('probe_steps')[0]
        section = binary.get_section(symbol['st_shndx'])
        steps, = struct.unpack_from('<I', section.data(), symbol['st_value'] - section['sh_addr'])
        require(table.get_symbol_by_name('board_finish') and steps in (12, 7200), 'wrong test ELF')
        require(len(args) == int(bool(table.get_symbol_by_name('profile_clock'))),
                'M12 requires a final mode argument (0, 1, 4), M11 takes none')
        cart = bool(table.get_symbol_by_name('cart_check'))
    data = capture.read_bytes()
    require(len(data) == 24576, 'wrong report length')
    require(cart == (struct.unpack_from('<I', data, 0x2040)[0] == 0x4d313601),
            'M16 report and ELF must match')
    if cart:
        stats = struct.unpack_from('<8I', data, 0x2040)
        tag, transfers, accepted, stale, duplicate, core1, total, worst = stats
        require(stats[1:5] == (steps//4,)*4, 'M16 counts')
        samples = struct.unpack_from('<6I', data, 0x2024)
        if steps == 7200:
            require(all(a < b for a, b in zip((0,) + samples, samples)) and
                    samples[-1] == struct.unpack_from('<I', data, 0x200c)[0], 'M16 checkpoints')
        require(0 < core1 < 4096 and 0 < worst <= total <= struct.unpack_from('<I', data, 0x200c)[0],
                'M16 stack or timing')
    compare(data, mac, steps, int(args[0]) if args else None)
    if cart:
        print(f'M16 PASS: {transfers} transfers, {accepted} ACK, {stale} stale, {duplicate} duplicate')
        print(f'Core 1 stack {core1} bytes, self-test {total} us, mean {total/transfers:.1f}, max {worst}')
