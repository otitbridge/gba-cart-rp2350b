"""Exercise M2 on generated data only. Run after building both host variants."""
import csv
import hashlib
from pathlib import Path
import os
import subprocess
import sys
import tempfile

from check_m1 import WORK, TRACE, PROBE, GUARD, check


def audit(path, expected_peak):
    live = {}
    peak = count = 0
    with path.open() as f:
        for row in csv.DictReader(f):
            name = row['name']
            size = int(row['bytes'])
            check(int(row['alignment']) >= 4, name)
            if row['event'] == 'alloc':
                check(name not in live and row['phase'] == 'init', row)
                live[name] = size
                count += 1
            else:
                check(row['event'] == 'free' and row['phase'] == 'end'
                      and live.pop(name) == size, row)
            total = sum(live.values())
            check(total == int(row['live_bytes']), row)
            peak = max(peak, total)
    check(not live and count == 18 and peak == expected_peak, (live, count, peak))
    return peak


def main(stage="m2", expected_peak=1200512):
    run = Path(tempfile.mkdtemp(prefix=stage + '.', dir=WORK))
    print(run, flush=True)
    rom = run / 'probe.sfc'
    subprocess.run([sys.executable, Path(__file__).with_name('make_probe.py'), rom],
                   check=True)
    data = rom.read_bytes()
    check(hashlib.sha256(data).hexdigest() == PROBE, 'probe mismatch')
    (run / 'zero.sav').write_bytes(bytes(8192))
    (run / 'idle.pad').write_text('600 end\n')
    cases = {'plain': data, 'prefix': bytes([0xab])*512 + data,
             'short': data[:-1], 'misaligned': data + b'x'}
    for offset, value, name in [(21, 0x21, 'hirom'), (22, 0x13, 'chip'),
                                (23, 7, 'size'), (24, 4, 'save'), (61, 0, 'vector')]:
        bad = bytearray(data)
        bad[0x7fc0 + offset] = value
        cases[name] = bytes(bad)

    for binary in ('fb1_asan', 'fb1_nolut'):
        exe = WORK / 'candidate/tools/host-harness' / binary
        for name, payload in cases.items():
            tag = binary + '-' + name
            path = run / (tag + '.sfc')
            path.write_bytes(payload)
            path.chmod(0o444)
            log = run / (tag + '.csv')
            mem = run / (tag + '.mem.csv')
            env = dict(M6_ALL='1', PATH=os.environ['PATH'], MEM_CSV=mem, STATE_CSV=log,
                       SRAM='zero.sav', PAD_PLAY='idle.pad', **GUARD)
            proc = subprocess.run([exe, path, run, tag, '599', '0'], cwd=run,
                                  env=env, capture_output=True, text=True, timeout=120)
            check(path.read_bytes() == payload, tag)
            if name == 'save' and stage == 'm4':
                check('exceeds 8 KiB' in proc.stderr, tag)
            if name not in ('plain', 'prefix'):
                check(proc.returncode == 1 and not mem.exists()
                      and proc.stderr.startswith(('expected regular', 'unsupported')),
                      (tag, proc.stderr))
                continue
            check(proc.returncode == 0, (tag, proc.stderr, proc.stdout))
            check(hashlib.sha256(log.read_bytes()).hexdigest() == TRACE, tag)
            peak = audit(mem, expected_peak)
            check(f'init={peak} run={peak} peak={peak} final=0' in proc.stdout, tag)
        print(f'{binary}: PASS plain/prefix, 7 rejected, peak={peak}, final=0')


if __name__ == '__main__':
    main()
