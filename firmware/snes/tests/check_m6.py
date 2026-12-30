"""Independent PPM oracle for the 4-row renderer and GBA output."""
import csv
import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile

from check_m1 import WORK, BINARY, GUARD, check
from check_m2 import audit
import check_m2
import check_m4
import check_m5

SIZE = 96 * 64 * 2


def oracle(path):
    header = b'P6\n320 240\n255\n'
    data = path.read_bytes()
    check(data.startswith(header) and len(data) == len(header)+320*240*3, path)
    pixels = memoryview(data)[len(header):]
    out = bytearray(SIZE)
    for y in range(64):
        row = 8 + int((y + .5) * 3.5)
        for x in range(96):
            pos = 3 * (320*row + 32 + int((x + .5) * 256 / 96))
            r, g, b = pixels[pos:pos+3]
            struct.pack_into('<H', out, 2*(96*y+x), r//8 + 32*(g//8) + 1024*(b//8))
    return out


def exercise(run, stress, stage):
    count = 12 if stress else 600
    rom = run / 'probe.sfc'
    subprocess.run([sys.executable, Path(__file__).with_name('make_probe.py'), rom]
                   + (['--strips'] if stress else []), check=True)
    (run / 'idle').write_text(f'{count} end\n')

    def execute(exe, tag, dump, **opts):
        env = dict(PATH=os.environ['PATH'], PAD_PLAY='idle', STATE_CSV=tag+'.csv',
                   MEM_CSV=tag+'.mem', GBA_OUT=tag+'.gba', **GUARD, **opts)
        subprocess.run([exe, rom, run, tag, str(count-1), str(dump), '0'],
                       cwd=run, env=env, check=True, stdout=subprocess.DEVNULL, timeout=120)
        return list(csv.DictReader((run / (tag+'.csv')).read_text().splitlines()))

    ref = execute(WORK/'reference'/BINARY, 'ref', 1)
    full = execute(WORK/'candidate'/BINARY, 'full', 1, M6_ALL='1')
    check(ref == full and len(full) == count, 'full trace')
    audit(run/'full.mem', 438976)
    for i in range(count):
        suffix = f'_f{i:05d}.ppm'
        path = run/('ref'+suffix)
        check(path.read_bytes() == (run/('full'+suffix)).read_bytes(), suffix)
    print('M6a', count, 'PPMs PASS')
    if stage == 'a':
        return
    pixels = (run/'full.gba').read_bytes()
    check(len(pixels) == count*SIZE, 'full size')
    for i in range(count):
        check(pixels[i*SIZE:(i+1)*SIZE] == oracle(run/f'ref_f{i:05d}.ppm'), i)
    print('M6b', count, 'images PASS')
    if stage == 'b':
        return
    for binary in ('fb1_nolut', 'fb1_asan'):
        rows = execute(WORK/'candidate'/BINARY.parent/binary, binary, 1)
        check(len(rows) == count, binary)
        saved = (run/(binary+'.gba')).read_bytes()
        check(len(saved) == count//4*SIZE, binary)
        for i, row in enumerate(rows):
            drawn = i % 4 == 0
            check(row['draw'] == str(int(drawn)), i)
            check((run/f'{binary}_f{i:05d}.ppm').exists() == drawn, i)
            for key, value in full[i].items():
                if key not in ('draw', 'image') or drawn:
                    check(row[key] == value, (i, key, value, row[key]))
            if drawn:
                j = i//4
                check(saved[j*SIZE:(j+1)*SIZE] == pixels[i*SIZE:(i+1)*SIZE], i)
        print('M6c', binary, count//4, 'images PASS')


if __name__ == '__main__':
    stage = sys.argv[1] if len(sys.argv) > 1 else 'c'
    if stage != 'a':
        with tempfile.TemporaryDirectory(dir=WORK) as tmp:
            exe = Path(tmp)/'strip'
            subprocess.run(['clang', '-fsanitize=address', '-o', exe,
                            Path(__file__).with_name('check_strip.c')], check=True)
            subprocess.run([exe], check=True)
    for stress in (True, False):
        with tempfile.TemporaryDirectory(dir=WORK) as tmp:
            exercise(Path(tmp), stress, stage)
    if stage == 'c':
        check_m5.arm_layout()
        check_m5.mixer()
        check_m4.boundaries()
        check_m2.main('m6', 438976)
