"""Opt-in Mac test. Supply a local dump. Never stage a ROM or generated frames.

The reference rewrites one ROM byte at load: $00:806D BEQ (F0) becomes the idle-skip
pseudo-opcode 42. The candidate maps the ROM read-only and runs the original BEQ, so
the two differ (M9). The 'hacked' job feeds the candidate a scratch copy with that one
byte changed. It must equal the reference in every row, so any other deviation fails."""
import csv
import os
from pathlib import Path
import subprocess
import sys
import tempfile

from check_m1 import WORK, BINARY, check
from check_m2 import audit
from check_m6 import oracle, SIZE

STEPS = 7200
rom = Path(sys.argv[1]).resolve()
with rom.open('rb') as source:
    source.seek(0x7fc0)
    check(rom.stat().st_size == 524288 and source.read(16) == b'SUPER MARIOWORLD',
          'expected headerless 512 KiB dump')
run = Path(tempfile.mkdtemp(prefix='smw.', dir=WORK))
print(run)
(run/'idle').write_text(f'{STEPS} end\n')
(run/'zero.sav').write_bytes(bytes(2048))
image = bytearray(rom.read_bytes())
check(image[0x6b:0x6f] == bytes.fromhex('a510f0fc'), 'idle loop at $00:806B')
image[0x6d] = 0x42
hacked = run/'hacked.sfc'
hacked.write_bytes(image)


def launch(tag):
    ref = tag == 'ref'
    exe = WORK/('reference' if ref else 'candidate')/BINARY
    if tag.startswith('asan'):
        exe = exe.with_name('fb1_asan')
    env = dict(PATH=os.environ['PATH'], SRAM='zero.sav', PAD_PLAY='idle',
               STATE_CSV=tag+'.csv')
    if not ref:
        env.update(MEM_CSV=tag+'.mem', GBA_OUT=tag+'.raw', GUARD_POISON='1')
        if tag.endswith('full') or tag == 'hacked':
            env['M6_ALL'] = '1'
    with (run/(tag+'.log')).open('w') as log:
        return subprocess.Popen([exe, hacked if tag == 'hacked' else rom, run, tag,
                                 str(STEPS-1), '120', '0'],
                                cwd=run, env=env, stdout=log, stderr=log)


jobs = {tag: launch(tag) for tag in ('ref', 'full', 'skip', 'asan_full', 'asan_skip', 'hacked')}
results = {tag: proc.wait(timeout=300) for tag, proc in jobs.items()}
hacked.unlink()
print(results)
check(not any(results.values()), results)
traces = {}
for tag in jobs:
    rows = list(csv.DictReader((run/(tag+'.csv')).read_text().splitlines()))
    traces[tag] = rows
    check(len(rows) == STEPS, tag)
    stride = 4 if tag.endswith('skip') else 1
    for i, row in enumerate(rows):
        check(int(row['step']) == i and int(row['mixed']) == (i+1)*735
              and int(row['draw']) == int(i % stride == 0), (tag, i))
    if tag == 'ref':
        continue
    audit(run/(tag+'.mem'), 438976)
    if tag == 'hacked':
        continue
    with (run/(tag+'.raw')).open('rb') as raw, (run/'full.raw').open('rb') as full:
        for i, row in enumerate(rows):
            for key, value in row.items():
                if key != 'draw' and (key != 'image' or i % stride == 0):
                    check(traces['full'][i][key] == value, (tag, i, key))
            if i % stride == 0:
                pixels = raw.read(SIZE)
                full.seek(i*SIZE)
                check(len(pixels) == SIZE and pixels == full.read(SIZE), (tag, i))
                if i % 120 == 0:
                    check(pixels == oracle(run/f'{tag}_f{i:05d}.ppm'), (tag, i, 'oracle'))
        check(not raw.read(1), tag)
    print(tag, STEPS//stride, 'frames PASS')

for i, (a, b) in enumerate(zip(traces['ref'], traces['hacked'])):
    check(a == b, ('hacked', i, a, b))
print('hacked', STEPS, 'rows equal the reference PASS')

# Report baseline deviations separately from candidate consistency checks.
for key in traces['ref'][0]:
    diff = [i for i, (a, b) in enumerate(zip(traces['ref'], traces['full']))
            if a[key] != b[key]]
    if diff:
        print('reference differences', key, len(diff), diff[:25])
print('reference sample mismatches', [i for i in range(0, STEPS, 120)
      if oracle(run/f'ref_f{i:05d}.ppm') != oracle(run/f'full_f{i:05d}.ppm')])
