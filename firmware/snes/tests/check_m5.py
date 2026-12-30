"""Check the no-history mixer with a synthetic LoROM and no controller input."""
import csv
import os
from pathlib import Path
import subprocess
import sys
import tempfile

from check_m1 import WORK, GUARD, check
import check_m2
import check_m4


def arm_layout():
    src = WORK / 'candidate/snes9x/src'
    header = (src / 'soundux.h').read_text()
    code = (src / 'soundux.c').read_text()
    size = next(line for line in header.splitlines()
                if line.startswith('#define SOUND_BUFFER_SIZE '))
    layout = code[code.index('static struct {'):code.index('} *LocalState;')]
    unit = f"""#include <stdint.h>
{size}
{layout}}} *LocalState;
_Static_assert(sizeof(*LocalState) == 20804, "unexpected Arm layout");
"""
    subprocess.run(['clang', '--target=arm-none-eabi', '-mcpu=cortex-m33',
                    '-ffreestanding', '-fsyntax-only', '-x', 'c', '-'],
                   input=unit, text=True, check=True)
    print('Cortex-M33 LocalState: 20804 bytes')


def mixer():
    run = Path(tempfile.mkdtemp(prefix='mix.', dir=WORK))
    rom = run / 'probe.sfc'
    subprocess.run([sys.executable, Path(__file__).with_name('make_probe.py'), rom],
                   check=True)
    data = bytearray(rom.read_bytes())
    for region, frames in ((1, 735), (2, 882)):
        data[0x7fd9] = region
        data[0x7fdc:0x7fe0] = b'\xff\xff\0\0'
        total = sum(data) & 65535
        data[0x7fdc:0x7fe0] = (total ^ 65535).to_bytes(2, 'little') + total.to_bytes(2, 'little')
        rom.write_bytes(data)
        for binary in ('fb1_nolut', 'fb1_asan'):
            exe = WORK / 'candidate/tools/host-harness' / binary
            for skip in (0, 1):
                tag = f'{binary}-{region}-{skip}'
                log = run / (tag + '.csv')
                pcm = run / (tag + '.pcm')
                env = dict(M6_ALL='1', PATH=os.environ['PATH'], STATE_CSV=log, AUDIO_OUT=pcm,
                           M5_ECHO='1', MEM_CSV=run / (tag + '.mem'), **GUARD)
                if skip:
                    env['M5_SKIP'] = '1'
                proc = subprocess.run([exe, rom, run, tag, '19', '0'], env=env,
                                      cwd=run, capture_output=True, text=True, timeout=30)
                check(proc.returncode == 0 and 'M5 echo PASS' in proc.stdout,
                      (tag, proc.stderr[-1200:]))
                rows = list(csv.DictReader(log.read_text().splitlines()))
                check(len(rows) == 20 and pcm.stat().st_size == 20 * frames * 4, tag)
                for i, row in enumerate(rows):
                    check(int(row['mixed']) == (i+1)*frames and int(row['draw']) == 1-skip
                          and int(row['counter']) == i+1, (tag, row))
                print(tag, 'PASS')


if __name__ == '__main__':
    arm_layout()
    mixer()
    check_m4.boundaries()
    check_m2.main('m5', 457408)
