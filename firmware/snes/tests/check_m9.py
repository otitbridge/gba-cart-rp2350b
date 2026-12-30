"""M9: find where the candidate leaves the reference on the local game dump, and why.

Usage: check_m9.py ROM. Builds every stage from the pinned upstream in a new folder under
build/snes-core. Never stage the ROM, traces or images. check_smw.py holds the regression test."""
from concurrent.futures import ThreadPoolExecutor
import csv
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

from check_m1 import WORK, check
from m9_inject import inject, make_skip_optional

REV = '359b4d1ba12aaa0519aec9fe3ce1be48c1cbd179'
TESTS = Path(__file__).resolve().parent
STEPS = 7200
ASAN = ['-O1', '-fsanitize=address', '-fno-omit-frame-pointer']
STAGES = [f'{n:02d}' for n in range(3, 14)]
TIMING = {'line', 'v', 'cycles'}
rom = Path(sys.argv[1]).resolve()
run = Path(tempfile.mkdtemp(prefix='m9.', dir=WORK))
print(run, flush=True)


def patch(tree, number):
    source, = TESTS.parent.glob(f'patches/{number}-*.patch')
    with source.open() as f:
        subprocess.run(['patch', '-s', '-p1'], cwd=tree, stdin=f, check=True)


def build(tree, name, *flags):
    """Compile one variant with the core list and flags of the tree's own build.sh."""
    host = run/tree/'tools/host-harness'
    script = (host/'build.sh').read_text()
    setup = script[script.index('HERE='):script.index('-DPICO_SNESPLUS_HSTX"')] + '-DPICO_SNESPLUS_HSTX"\n'
    candidate = [] if tree.startswith('02') else ['-DM2_HOST', f'-I{TESTS}']
    setup += f'gcc -o "$HERE/{name}" "$HERE/harness.c" $CORE $COMMON -DNO_ZERO_LUT -DRENDER_TO_FB=1 "$@"'
    subprocess.run(['bash', '-ec', setup, host/'build.sh', *candidate, *flags], check=True)


def launch(tree, name, tag, last=STEPS-1, dump=(0, 0), **env):
    env = dict(PATH=os.environ['PATH'], SRAM='zero.sav', PAD_PLAY='idle', M6_ALL='1',
               STATE_CSV=tag+'.csv', **env)
    with (run/(tag+'.log')).open('w') as log:
        return subprocess.run([run/tree/'tools/host-harness'/name, rom, '.', tag, str(last), *map(str, dump)],
                              cwd=run, env=env, stdout=log, stderr=log, timeout=300).returncode


def rows(name):
    return list(csv.DictReader((run/name).read_text().splitlines()))


def differences(a, b):
    check(len(a) == len(b), 'row count')
    found = {k: [i for i, (x, y) in enumerate(zip(a, b)) if x[k] != y[k]] for k in a[0]}
    return {k: v for k, v in found.items() if v}


(run/'idle').write_text(f'{STEPS} end\n')
(run/'zero.sav').write_bytes(bytes(2048))
(run/'02').mkdir()
archive = subprocess.run(['git', '-C', WORK/'reference', 'archive', REV, 'snes9x', 'tools/host-harness'],
                         check=True, capture_output=True).stdout
subprocess.run(['tar', '-x', '-C', run/'02'], input=archive, check=True)
patch(run/'02', '01')
patch(run/'02', '02')
for old, new in zip(['02'] + STAGES, STAGES):
    shutil.copytree(run/old, run/new)
    patch(run/new, new)
for old, new, edit in [('02', '02-trace', inject), ('13', '13-trace', inject),
                       ('02', '02-noskip', make_skip_optional)]:
    shutil.copytree(run/old, run/new)
    edit(run/new)

with ThreadPoolExecutor(os.cpu_count()) as pool:
    jobs = [pool.submit(build, s, 'asan', *ASAN) for s in STAGES]
    jobs += [pool.submit(build, '02', 'plain'), pool.submit(build, '02', 'nohack', '-DNO_SPEEDHACKS')]
    jobs += [pool.submit(build, '02-noskip', f'noskip{n}', '-DNO_SPEEDHACKS', f'-DM9_NOSKIP={n}') for n in (0, 1, 2)]
    jobs += [pool.submit(build, t, 'trace', f'-I{TESTS}') for t in ('02-trace', '13-trace')]
    for job in jobs:
        job.result()
    print('built', len(jobs), flush=True)
    stage = {s: pool.submit(launch, s, 'asan', s) for s in STAGES}
    other = {'ref': pool.submit(launch, '02', 'plain', 'ref'), 'nohack': pool.submit(launch, '02', 'nohack', 'nohack')}
    other.update({f'noskip{n}': pool.submit(launch, '02-noskip', f'noskip{n}', f'noskip{n}') for n in (0, 1, 2)})
    for t, tree in (('tref', '02-trace'), ('tcand', '13-trace')):
        other[t] = pool.submit(launch, tree, 'trace', t, M9_PASS=t+'.pass')
        other[t+'67'] = pool.submit(launch, tree, 'trace', t+'67', 73, M9_LOG=t+'67.txt', M9_FROM='60', M9_OPS='1')
        other[t+'372'] = pool.submit(launch, tree, 'trace', t+'372', 372, M9_LOG=t+'372.txt', M9_FROM='364')
    strays = {s: pool.submit(launch, s, 'asan', s+'-guard', GUARD_POISON='1') for s in ('12', '13')}
    for name, job in {**stage, **other}.items():
        check(job.result() == 0, name)
    strays = {s: job.result() for s, job in strays.items()}

# M9a: every stage after 02 behaves alike, so the whole difference enters with patch 03.
text = {name: (run/(name+'.csv')).read_bytes() for name in STAGES + ['ref', 'nohack', 'noskip0', 'tref', 'tcand']}
check(all(text[s] == text['03'] for s in STAGES), 'stages 03-13 differ')
ref, cand = rows('ref.csv'), rows('13.csv')
found = differences(ref, cand)
for key, steps in found.items():
    print('M9a reference/03-13', key, len(steps), 'first', steps[:5])
images = found.pop('image')
check(set(found) == {'pc', 'pb', 'wram', 'vram'}, found.keys())

# Cause: remove only the ROM rewrite from the reference.
check(text['nohack'] == text['noskip0'] == text['13'], 'reference without the rewrite')
print('cause: reference without the ROM rewrite equals 03-13 in all', STEPS, 'rows PASS')
for n in (1, 2):
    full = rows(f'noskip{n}.csv')
    check('image' not in differences(full, cand), 'candidate image differs from full execution')
    check(differences(full, ref)['image'] == images, 'reference image')
print('truth: with no idle skipping, images equal 03-13; the reference differs at', images)

# M9b: the first diverging instruction, then the same instruction stream at another time.
check(text['tref'] == text['ref'] and text['tcand'] == text['13'], 'observation changed the run')
logs = [[line.split() for line in (run/f'{t}67.txt').read_text().splitlines()] for t in ('tref', 'tcand')]
at = next(i for i, (a, b) in enumerate(zip(*logs)) if a != b)
print('M9b first divergence', *(' '.join(log[at][:6]) for log in logs), sep='\n  ')
check(logs[0][at][:6] == '67 140 374 op 00806d 42'.split() and logs[1][at][5] == 'f0', 'divergence moved')
code = [[q[4:10] for q in log if q[3] == 'op' and q[4] not in ('00806b', '00806d')] for log in logs]
size = min(map(len, code))
check(code[0][:size] == code[1][:size], 'instruction streams')
print('M9b', size, 'instructions and registers equal outside the wait loop PASS')

# M9c: compare at the same place in the program instead of at the end of a step.
passes = [rows(f'{t}.pass') for t in ('tref', 'tcand')]
delta = differences(*passes)
print('M9c', len(passes[0]), 'main loop entries; differing columns', {k: len(v) for k, v in delta.items()})
check(set(delta) == TIMING | {'stack'}, 'live state differs')   # stack: dead bytes in $01C0-S

# M9d: HDMA reads the window table while the program rewrites it.
regs = [{}, {}]
for table, name in zip(regs, ('tref372.txt', 'tcand372.txt')):
    for line in (run/name).read_text().splitlines():
        q = line.split()
        if q[3] == 'ppu' and q[7] == 'dma=1':
            table[int(q[0]), int(q[1]), q[4]] = q[5]
moved = sorted(k for k in regs[0] if regs[0][k] != regs[1].get(k))
check(regs[0].keys() == regs[1].keys() and {k[2] for k in moved} == {'2126', '2127'}
      and {k[0] for k in moved} == set(range(367, 373)), moved)
print('M9d HDMA differs only in $2126/$2127, steps 367-372,', len(moved), 'writes PASS')

# M9e: reads outside the strip, hidden from AddressSanitizer by the harness guards.
log = (run/'12-guard.log').read_text(errors='replace')
check(strays['12'] and 'WRITE_4PIXELS16' in log and 'READ of size 1' in log, 'stray read not reproduced')
check(strays['13'] == 0 and (run/'13-guard.csv').read_bytes() == text['13'], 'stray read remains')
for name, ok in (('12', False), ('13', True)):
    src = run/name/'snes9x/src'
    subprocess.run(['gcc', '-O1', '-w', '-fsanitize=address', '-fno-strict-aliasing', '-DNO_ZERO_LUT', '-DEDGE',
                    '-DPICO_SNESPLUS_HSTX', '-DRENDER_TO_FB=1', f'-I{src}', '-include', 'stdint.h',
                    '-include', 'stddef.h', TESTS/'check_tiles.c', src/'globals.c', '-o', run/f'edge{name}'], check=True)
    result = subprocess.run([run/f'edge{name}'], capture_output=True, text=True)
    check((result.returncode == 0) == ok, (name, result.stdout, result.stderr[-800:]))
print('M9e stray reads: found in 12, gone in 13;', result.stdout.strip())
