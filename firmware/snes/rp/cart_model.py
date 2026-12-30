"""Model only bus startup and DMA producer. Run the ELF's actual poll and sender."""
import os
import struct
from unicorn import UC_HOOK_CODE, UC_PROT_READ, UC_PROT_WRITE
from unicorn.arm_const import UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_LR, UC_ARM_REG_PC
from machine import check

DMA = 0x50000000


class Cartridge:
    def __init__(self, arm, boot, delay):
        self.arm, self.boot, self.delay = arm, boot, delay
        cpu, sym = arm.cpu, arm.sym
        self.window = sym['cart_window']
        self.size = 0x20080000 - self.window
        self.ring = 0x20077000 if self.size == 32768 else 0x2007a000
        check(arm.built['probe_steps'] == 0 and self.size in (16384, 32768), 'cart layout')
        check(arm.read(sym['receiver_boot'], sym['receiver_end']-sym['receiver_boot']) == boot, 'GBA boot')
        cpu.mem_protect(self.window, 4096, UC_PROT_READ | UC_PROT_WRITE)
        cpu.mem_map(DMA, 4096)
        addr = sym['bus_start'] & ~1
        cpu.hook_add(UC_HOOK_CODE, self.start, begin=addr, end=addr)
        self.first = int(os.environ.get('SNES_CAPTURE_FIRST', 1))
        self.index = 0
        self.pending = False
        self.last = None

    def store(self, addr, value):
        self.arm.cpu.mem_write(addr, struct.pack('<I', value))

    def start(self, cpu, *_):
        sym = self.arm.sym
        check(cpu.reg_read(UC_ARM_REG_R0) == sym['publisher'] and
              cpu.reg_read(UC_ARM_REG_R1) == self.ring, 'bus arguments')
        check(self.arm.read(self.window, len(self.boot)) == self.boot and
              self.arm.word(self.window + 0xf00) == 0, 'boot before core')
        self.store(sym['trace'], self.ring)
        self.store(sym['sender'], sym['publisher'])
        self.store(sym['observer'], 0)
        self.store(DMA + 4, self.ring)
        cpu.reg_write(UC_ARM_REG_PC, cpu.reg_read(UC_ARM_REG_LR))

    def notify(self, seq):
        self.store(self.ring + 4*self.index, (0xf80 + (seq*self.size) % (1 << 25))//2)
        self.index = (self.index+1) % 1024
        self.store(DMA + 4, self.ring + 4*self.index)

    def step(self, i, drawn, images, pixels, run):
        ready, seq, value = struct.unpack('<HHI', self.arm.read(self.window+0xf00, 8))
        check(self.arm.read(self.window, len(self.boot)) == self.boot, 'boot overwritten')
        check(seq == images % 65536 and ready == (0x536e if drawn or self.pending else 0),
              f'header step {i}: {ready}, {seq}')
        if drawn:
            h = 0x534e0000 | seq
            for word in struct.unpack(f'<{len(pixels)//2}H', pixels):
                h = ((h ^ word)*16777619) & 0xffffffff
            check(value == h, f'checksum step {i}')
            if os.getenv('SNES_CHECK_METRICS'):
                check(self.arm.word(self.window + 0xf08) == i, f'metrics step {i}')
            self.hash = h
            self.last = self.arm.read(self.window, self.size)
            if self.first <= images < self.first + 3:
                with (run/'windows.bin').open('ab') as f:
                    f.write(self.last)
        if self.pending:
            check(self.arm.read(self.window, self.size) == self.last, 'unacknowledged image changed')
        self.pending = self.delay and i < 8
        if self.pending:
            self.notify(seq-1)
        elif ready:
            self.notify(seq)
            self.notify(seq)

        if hasattr(self, 'keys') and i+1 < len(self.keys):
            keys = self.keys[i+1]
            # A tap wholly between polls, then a repeated release.
            for k in ([keys, 0, 0] if i == 1 else [keys]):
                self.store(self.ring + 4*self.index, (0xfc0 + k*self.size)//2)
                self.index = (self.index+1) % 1024
                self.store(DMA + 4, self.ring + 4*self.index)
