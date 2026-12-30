"""Compute the six M21 signatures from an independent all-frame Mac trace."""
import csv
import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile

work = Path(os.getenv('SNES_WORK', Path(__file__).resolve().parents[3]/'build/snes-core')).resolve()
run = Path(tempfile.mkdtemp(dir=work, prefix='m21-mac.'))
print(run, flush=True)
(run/'idle').write_text('7200 end\n')
(run/'zero.sav').write_bytes(bytes(8192))
with (run/'mac.log').open('w') as log:
    subprocess.run([work/'m19/mac-120-4', Path(sys.argv[1]).resolve(), '.', 'mac', '7199', '0'],
                   cwd=run, env=dict(PATH=os.environ['PATH'], SRAM='zero.sav', PAD_PLAY='idle',
                                     STATE_CSV='mac.csv', ARM_CSV='arm.csv', M6_ALL='1',
                                     GBA_OUT='mac.raw'), stdout=log, stderr=log, check=True)


def fold(h, x):
    return ((h ^ x)*16777619) & 0xffffffff


state = 2166136261
images = dict.fromkeys([3, 0, 4, 5, 6], state)
with (run/'mac.csv').open() as f, (run/'arm.csv').open() as a, (run/'mac.raw').open('rb') as raw:
    for i, (r, b) in enumerate(zip(csv.DictReader(f), csv.DictReader(a))):
        assert i == int(r['step']) == int(b['step']) and r['draw'] == '1'
        for x in [int(r['pb']+r['pc'], 16), int(b['apu_pc'], 16),
                  int.from_bytes(bytes.fromhex(r['apu_in']), 'little'),
                  int.from_bytes(bytes.fromhex(r['apu_out']), 'little')]:
            state = fold(state, x)
        pixels = struct.unpack('<9600H', raw.read(19200))
        for s in images:
            if s and i % s == 0:
                h = 0x534e0000 | (i//s + 1)
                for pixel in pixels:
                    h = fold(h, pixel)
                images[s] = fold(images[s], h)
    assert i == 7199 and not raw.read(1)
print('CPU/APU', hex(state), 'images', {s: hex(x) for s, x in images.items()}, flush=True)
for page, s in enumerate([3, 0, 4, 5, 6, 3]):
    result = work/'m21/board'/str(page)/'result.bin'
    assert struct.unpack_from('<II', result.read_bytes(), 16) == (state, images[s]), page
    print('PASS page', page)
