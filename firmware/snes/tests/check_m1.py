"""Run the M1 video probe against already-built fb1_nolut binaries."""
import csv
import hashlib
import os
from pathlib import Path
import subprocess
import sys
import tempfile

WORK = Path(os.environ.get('SNES_WORK', Path(__file__).resolve().parents[3] / 'build/snes-core'))
BINARY = Path('tools/host-harness/fb1_nolut')
# GUARD_POISON=1 lets AddressSanitizer see the guards (m2_host.h). Use it from patch 13 on.
GUARD = {k: v for k, v in os.environ.items() if k == 'GUARD_POISON'}
PROBE = '78466279fe5e0cb4a877dc08c2454a2898dfc8f912ac1915545c19b8fa699ff0'
FRAMES = '07c8198928803c0e982f66b887e562d1967ed8c0e0025e824fba22b4a4d8e8d7'
TRACE = '841642422a4bb39df09f96bdfa45d11e3bc365201cbf52e244cf1eae5ddb8e76'


def check(ok, message):
    if not ok:
        raise SystemExit(message)


def main():
    run = Path(tempfile.mkdtemp(prefix='m1.', dir=WORK))
    print(run, flush=True)
    rom = run / 'probe.sfc'
    subprocess.run([sys.executable, Path(__file__).with_name('make_probe.py'), rom],
                   check=True)
    check(hashlib.sha256(rom.read_bytes()).hexdigest() == PROBE, 'ROM mismatch')
    (run / 'zero.sav').write_bytes(bytes(8192))
    pad = run / 'idle.pad'
    for name, tree in [('record', 'reference'), ('replay', 'reference'),
                       ('candidate', 'candidate')]:
        out = run / name
        out.mkdir()
        log = run / (name + '.csv')
        env = {'PATH': os.environ['PATH'], 'M6_ALL': '1', 'SRAM': 'zero.sav', 'STATE_CSV': log,
               'PAD_REC' if name == 'record' else 'PAD_PLAY': pad}
        subprocess.run([WORK / tree / BINARY, rom, out, 'check', '599', '20', '0'],
                       cwd=run, env=env, check=True, timeout=120)
        events = [s for s in pad.read_text().splitlines() if not s.startswith('#')]
        check(events == ['600 end'], f'{name}: unexpected input {events}')
        files = sorted(out.glob('*.ppm'))
        check([f.name for f in files] == [f'check_f{i:05d}.ppm' for i in range(0, 600, 20)],
              f'{name}: missing or extra frame')
        images = [f.read_bytes() for f in files]
        check(len(set(images)) == 30, f'{name}: repeated frame')
        check(hashlib.sha256(b''.join(images)).hexdigest() == FRAMES,
              f'{name}: PPM differs from pre-trace baseline')
        rows = list(csv.DictReader(log.read_text().splitlines()))
        check(len(rows) == 600, f'{name}: expected 600 steps')
        for i, row in enumerate(rows):
            check(int(row['step']) == i and int(row['counter']) == (i + 1) % 256
                  and row['draw'] == '1' and int(row['mixed']) == (i + 1) * 735,
                  f'{name}: bad state at step {i}')
        check(log.read_bytes() == (run / 'record.csv').read_bytes(),
              f'{name}: compare {log} against record.csv')
        check(hashlib.sha256(log.read_bytes()).hexdigest() == TRACE,
              f'{name}: trace differs from M1 on macOS arm64')
        print(f'{name}: PASS, 600 states, 30 distinct images, 441000 stereo frames')


if __name__ == '__main__':
    main()
