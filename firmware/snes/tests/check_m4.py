"""Check save mapping and persistence using only generated fixtures."""
import os
import subprocess
import sys
import tempfile
from pathlib import Path

import check_m2
from check_m1 import WORK, GUARD, check


def boundaries():
    run = Path(tempfile.mkdtemp(prefix='save.', dir=WORK))
    rom = run / 'test.sfc'
    subprocess.run([sys.executable, Path(__file__).with_name('make_probe.py'), rom],
                   check=True)
    data = bytearray(rom.read_bytes())
    for exponent, size in enumerate((0, 2048, 4096, 8192)):
        data[0x7fd8] = exponent
        data[0x7fdc:0x7fe0] = b'\xff\xff\0\0'
        total = sum(data) & 65535
        data[0x7fdc:0x7fe0] = (total ^ 65535).to_bytes(2, 'little') + total.to_bytes(2, 'little')
        rom.write_bytes(data)
        (run / 'in.sav').write_bytes(bytes(range(256)) * 32)
        for binary in ('fb1_asan', 'fb1_nolut'):
            exe = WORK / 'candidate/tools/host-harness' / binary
            tag = f'{binary}-{size}'
            out = run / (tag + '.sav')
            env = dict(PATH=os.environ['PATH'], M4_TEST='1', SRAM='in.sav',
                       SRAM_OUT=out, MEM_CSV=run / (tag + '.csv'), **GUARD)
            cmd = [exe, rom, run, tag, '1', '0']
            proc = subprocess.run(cmd, cwd=run, env=env, capture_output=True,
                                  text=True, timeout=30)
            check(proc.returncode == 0 and 'M4 PASS' in proc.stdout,
                  (tag, proc.stderr[-1500:], proc.stdout[-300:]))
            check(out.read_bytes() == bytes((i ^ 85) & 255 for i in range(size))
                  if size else not out.exists(), tag)
            env['M4_PC'] = '1'
            proc = subprocess.run(cmd, cwd=run, env=env, capture_output=True,
                                  text=True, timeout=30)
            check(proc.returncode == 1 and 'unsupported PC mapping' in proc.stderr, tag)
            print(tag, 'PASS')


if __name__ == '__main__':
    boundaries()
    check_m2.main('m4', 553408)
