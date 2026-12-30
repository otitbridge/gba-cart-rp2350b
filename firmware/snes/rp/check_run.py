"""Run the linked ELF on the host and compare it with the Mac build after every step.

Usage: check_run.py ELF ROM [steps] [stride]. ROM is the file embedded in the ELF. The Mac
candidate must be built (SNES_WORK). Stride 4 is the default, 3 is optional, 1 draws every step.
Instruction results only: constructors and main run, but no boot code, interrupts, flash wait states or real-time speed."""
import csv
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import time
import zlib

from unicorn import UC_HOOK_CODE, UcError
from unicorn.arm_const import UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_PC

from machine import Machine, check


VIEW = ('ram', 'vram', 'save', 'save_size', 'save_mask', 'pb', 'pc', 'apu_ram', 'out_ports',
        'dsp', 'apu_at', 'palette', 'oam')
RESULT = ('status', 'step', 'image_step', 'images', 'checksum', 'mixed', 'pool_peak', 'counter',
          'magic', 'phase', 'cpu_pc', 'apu_pc', 'apu_in', 'apu_out')

elf, rom = (Path(p).resolve() for p in sys.argv[1:3])
steps = int(sys.argv[3]) if len(sys.argv) > 3 else 7200
stride = int(sys.argv[4]) if len(sys.argv) > 4 else None
work = Path(os.environ.get('SNES_WORK', Path(__file__).resolve().parents[3]/'build/snes-core')).resolve()

arm = Machine(elf, probe_steps=steps, probe_stride=stride)
if stride is None:
    stride = arm.built['probe_stride']
cpu, sym = arm.cpu, arm.sym
if 'm24_play_start' in sym:
    # No PLL, QMI or wall clock in Unicorn. Test pacing separately on the host.
    from unicorn.arm_const import UC_ARM_REG_LR
    def skip_hardware(uc, *_):
        uc.reg_write(UC_ARM_REG_PC, uc.reg_read(UC_ARM_REG_LR))
    for name in ('m24_play_start', 'm24_pace'):
        addr = sym[name] & ~1
        cpu.hook_add(UC_HOOK_CODE, skip_hardware, begin=addr, end=addr)
    print('M24 clock and pacing bypassed in Unicorn', file=sys.stderr)
IMAGE = sym['image']
width, height = (120, 80) if IMAGE == 0x20079000 else (96, 64)
IMAGE_BYTES = width*height*2
cart = None
if 'bus_start' in sym:
    from cart_model import Cartridge
    cart = Cartridge(arm, (elf.parent/'display.gba').read_bytes(), os.getenv('SNES_DELAY_ACK') == '1')
data = rom.read_bytes()
check(arm.read(sym['probe_rom'], sym['probe_end'] - sym['probe_rom']) == data, 'embedded ROM differs')
print('embedded ROM equals the file:', len(data), 'bytes', flush=True)
print('built with', arm.built, flush=True)
profile = 'wide_stats' in sym
if profile:
    from unicorn import UC_HOOK_MEM_READ
    cpu.mem_map(0x400b0000, 4096)
    def tick(uc, access, addr, size, value, data):
        uc.mem_write(addr, ((arm.word(addr)+1) & 0xffffffff).to_bytes(4, 'little'))
    cpu.hook_add(UC_HOOK_MEM_READ, tick, begin=0x400b0028, end=0x400b0028)
check(arm.built['probe_stride'] in ((0,3,4,5,6) if profile else (3,4)), 'bad render interval')

# Reference: the Mac candidate with the same ROM, zero save, no input and the same drawn steps.
check(stride in ((0,3,4,5,6) if profile else (1,3,4)), 'bad stride')
reference = work/'candidate/tools/host-harness/fb1_nolut'
if width == 120 or stride == 3:
    reference = work/'m19'/f'mac-{width}-{4 if profile or stride == 1 else stride}'
run = Path(tempfile.mkdtemp(prefix='arm.', dir=work))
print(run, flush=True)
pad_test = os.getenv('SNES_PAD_TEST') == '1'
events = []
if pad_test:
    check(cart and 'pad_keys' in sym and steps > 120, 'pad test configuration')
    # Active-high GBA snapshots and independently specified SNES masks.
    buttons = [0x8000, 0x4000, 0x2000, 0x1000, 0x100, 0x200, 0x800, 0x400, 0x80, 0x40]
    cart.keys = [0] * steps
    for i in range(10):
        cart.keys[2+i*10] = 1 << i
    for i in range(120, steps):
        phase = (i-120) % 900
        cart.keys[i] = (8 if phase < 6 else 1 if phase in range(60,66) else
                        0x12 | (1 if phase % 60 < 15 else 0) if 180 <= phase < 800 else 0)
    for i, keys in enumerate(cart.keys):
        mask = sum(m for j, m in enumerate(buttons) if keys & (1 << j))
        events.append(f'{i} {mask:04x}\n')
(run/'idle').write_text(''.join(events) + f'{steps} end\n')
(run/'zero.sav').write_bytes(bytes(8192))
env = dict(PATH=os.environ['PATH'], SRAM='zero.sav', PAD_PLAY='idle', STATE_CSV='mac.csv',
           ARM_CSV='arm.csv', GBA_OUT='mac.raw', AUDIO_OUT='mac.pcm')
if profile or stride == 1:
    env['M6_ALL'] = '1'
with (run/'mac.log').open('w') as log:
    subprocess.run([reference, rom, '.', 'mac', str(steps-1), '0'],
                   cwd=run, env=env, stdout=log, stderr=log, check=True, timeout=300)
expected = list(csv.DictReader((run/'mac.csv').read_text().splitlines()))
extra = list(csv.DictReader((run/'arm.csv').read_text().splitlines()))
frames = (run/'mac.raw').read_bytes()
pcm = (run/'mac.pcm').read_bytes()
check(len(expected) == len(extra) == steps and len(frames) == (steps if profile else (steps+stride-1)//stride)*IMAGE_BYTES, 'Mac run')

at = dict(zip(VIEW, (arm.word(sym['probe_view'] + 4*i) for i in range(len(VIEW)))))
done = 0
images = 0
last_frame = 0
played = 0          # bytes of mixer output compared so far
mixing = None       # the block being mixed: address and bytes
start = time.time()


def fnv1a(data):
    value = 2166136261
    for byte in data:
        value = (value ^ byte) * 16777619 & 0xffffffff
    return value


def result():
    return dict(zip(RESULT, (arm.word(sym['probe_result'] + 4*i) for i in range(len(RESULT)))))


def mixed_block():
    """The output exists only on the Mac's disk and, until the next call, in one Arm buffer."""
    global played, mixing
    if mixing:
        got = arm.read(*mixing)
        check(got == pcm[played:played+len(got)], f'step {done}: mixer output differs near byte {played}')
        played += len(got)
        mixing = None


def mix(*_):
    global mixing
    mixed_block()
    mixing = cpu.reg_read(UC_ARM_REG_R0), 2*cpu.reg_read(UC_ARM_REG_R1)


def compare(*_):
    global done, images, last_frame
    if done == steps:   # seen again when main resumes for its cleanup
        return
    mixed_block()
    if pad_test:
        check(arm.word(sym['pad_keys']) == cart.keys[done], f'pad step {done}')
    state = result()
    check(played == 4*state['mixed'], f'step {done}: {played} bytes mixed')
    ram = arm.read(arm.word(at['ram']), 0x20000)
    save = int.from_bytes(arm.read(at['save_mask'], 2), 'little') + 1 if arm.read(at['save_size'], 1)[0] else 0
    drawn = state['images'] - images
    apu_ram = arm.word(at['apu_ram'])
    ports = arm.read(apu_ram + 0xf4, 4), arm.read(at['out_ports'], 4)
    actual = {
        'step': str(state['step']),
        'pb': arm.read(at['pb'], 1).hex(),
        'pc': f"{int.from_bytes(arm.read(at['pc'], 2), 'little'):04x}",
        'wram': f'{zlib.crc32(ram):08x}',
        'vram': f"{zlib.crc32(arm.read(arm.word(at['vram']), 0x10000)):08x}",
        'save': f"{zlib.crc32(arm.read(arm.word(at['save']), save)):08x}" if save else '00000000',
        'apu_in': ports[0].hex(),
        'apu_out': ports[1].hex(),
        'draw': str(drawn),
        'counter': str(ram[0x10]),
        'mixed': str(state['mixed']),
        'apu_pc': f"{arm.word(at['apu_at']) - apu_ram:04x}",
        'apu_ram': f'{zlib.crc32(arm.read(apu_ram, 0x10000)):08x}',
        'dsp': f"{zlib.crc32(arm.read(at['dsp'], 128)):08x}",
        'palette': f"{zlib.crc32(arm.read(at['palette'], 512)):08x}",
        'oam': f"{zlib.crc32(arm.read(at['oam'], 544)):08x}",
    }
    row = {**extra[done], **expected[done]}
    if profile:
        row['draw'] = str(int(bool(stride) and done % stride == 0))
    if cart and cart.delay and 0 < done <= 8:
        row['draw'] = '0'
    wrong = {k: (row[k], v) for k, v in actual.items() if row[k] != v}
    check(not wrong, f'step {done} (Mac, Arm): {wrong}')
    # What a debugger would see must agree with the emulator's own state.
    seen = {'status': 1, 'phase': 9, 'magic': 0x53464331, 'counter': ram[0x10],
            'cpu_pc': int(actual['pb'] + actual['pc'], 16), 'apu_pc': int(actual['apu_pc'], 16),
            'apu_in': int.from_bytes(ports[0], 'little'), 'apu_out': int.from_bytes(ports[1], 'little')}
    check(all(state[k] == v for k, v in seen.items()), f'probe_result {state}, expected {seen}')
    # The public image must also stay intact during the steps that draw nothing.
    images += drawn
    if drawn:
        last_frame = done if profile else done // stride
    index = last_frame
    want = frames[index*IMAGE_BYTES:(index+1)*IMAGE_BYTES]
    got = arm.read(IMAGE, IMAGE_BYTES)
    if cart:
        cart.step(done, drawn, images, got, run)
    if (images or not profile) and got != want:
        bad = [i//2 for i in range(0, IMAGE_BYTES, 2) if got[i:i+2] != want[i:i+2]]
        check(False, f'step {done}: {len(bad)} pixels differ, first x={bad[0] % width} y={bad[0]//width}')
    if drawn:
        check((state['image_step'], state['checksum']) == (done, cart.hash if '__fast_cart' in sym else fnv1a(got)), f'step {done}: image record')
    done += 1
    if done == steps:
        cpu.emu_stop()
    if done % 1200 == 0:
        print(f'{done} steps, {images} images equal, stack {arm.stack_used()}, {time.time()-start:.0f} s', flush=True)


def failed(*_):
    check(False, f'probe_fail({cpu.reg_read(UC_ARM_REG_R0)}) after {done} steps')


for name, hook in (('S9xMixSamples', mix), ('probe_step_done', compare), ('probe_fail', failed)):
    address = sym[name] & ~1
    cpu.hook_add(UC_HOOK_CODE, hook, begin=address, end=address)
try:
    cpu.emu_start(sym['main'] | 1, 0, timeout=(20 + (steps if profile else steps//10))*1_000_000)
    check(done == steps, f'timeout after {done} steps')
    # Let main release everything. It then loops forever with status 2.
    cpu.emu_start(cpu.reg_read(UC_ARM_REG_PC) | 1, 0, timeout=5_000_000, count=1_000_000)
except UcError as error:
    raise SystemExit(f'step {done}: {error}')
state = result()
check((state['status'], state['phase'], state['step'], state['images']) == (2, 10, steps-1, images), state)
check(played == len(pcm) > 0, 'mixer output length')
check(arm.read(sym['probe_rom'], len(data)) == data, 'ROM changed')
print(f'PASS: {steps} steps, {images} images, {played//4} stereo frames equal the Mac build')
print('observed stack bytes', arm.stack_used(), 'pool peak', state['pool_peak'],
      'last image checksum', hex(state['checksum']))

if profile:
    import struct
    stats = struct.unpack('<28I', arm.read(sym['wide_stats'], 112))
    planned, blocked, published, apu, render, copy, mix_us, publish = stats[:8]
    # DMA can start the next refresh before S9xMainLoop returns.
    complete = (steps + stride - 1)//stride if stride else 0
    check(planned in (complete, complete + int(bool(stride) and steps % stride == 0)), stats)
    planned = complete
    check(published == images == planned-blocked and apu and mix_us, stats)
    check(not images or render >= copy > 0 and publish > 0, stats)
    for offset, count in ((8, steps-images), (18, images)):
        top = stats[offset+2:offset+10]
        check(stats[offset] == count and stats[offset+1] >= sum(top)
              and list(top) == sorted(top, reverse=True) and bool(top[0]) == bool(count), stats)
    print('PASS synthetic timer; planned, blocked, published', planned, blocked, published)
