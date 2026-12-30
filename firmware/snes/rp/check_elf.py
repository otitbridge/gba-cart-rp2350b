"""Run main from the linked self-made probe ELF and exercise its guards."""
import struct
import sys

from unicorn import UC_PROT_ALL
from unicorn.arm_const import UC_ARM_REG_SP, UC_ARM_REG_LR, UC_ARM_REG_R0, UC_ARM_REG_PC

from machine import FLASH, FLASH_BYTES, RETURN, Machine, check

machine = Machine(sys.argv[1])
cpu, sym, top = machine.cpu, machine.sym, machine.top
cpu.emu_start(sym['main'] | 1, 0, count=50_000_000)
state = struct.unpack('<8I', cpu.mem_read(sym['probe_result'], 32))
print('status, step, image_step, images, FNV1a, mixed, peak, counter', state)
check(state == (2, 11, 8, 3, 0x87d16dc5, 8820, 422600, 12), state)
checksum = 2166136261
for value in cpu.mem_read(0x2007d000, 12288):
    checksum = ((checksum ^ value) * 16777619) & 0xffffffff
check(checksum == state[4], 'public image')
print('observed stack bytes', machine.stack_used())

# Exercise the same binary's allocation guards, including inlined failures.
def call(name, arg=0, error=None):
    end = RETURN
    cpu.reg_write(UC_ARM_REG_SP, top)
    cpu.reg_write(UC_ARM_REG_LR, end | 1)
    cpu.reg_write(UC_ARM_REG_R0, arg)
    cpu.mem_write(sym['probe_result'], bytes(4))
    cpu.emu_start(sym[name] | 1, end, count=5_000_000)
    status = int.from_bytes(cpu.mem_read(sym['probe_result'], 4), 'little')
    check(status == (error or 0), (name, status, error))
    check((cpu.reg_read(UC_ARM_REG_PC) == end) == (error is None), name)


call('start')
call('start', error=12)
call('port_alloc_sram', 1, error=10)
call('stop')
call('stop')
call('port_alloc_free', sym['arena'], error=11)
print('lifetime guards PASS')
# Simulate an undersized pool during the first allocation of a new run.
cpu.mem_write(sym['active'], b'\x01')
cpu.mem_write(sym['count'], bytes(4))
cpu.mem_write(sym['used'], bytes(4))
call('port_alloc_sram', 422657, error=10)
print('size guard PASS')
# A HiROM header must stop at the ROM check and leave a readable record.
machine = Machine(sys.argv[1])
machine.cpu.mem_protect(FLASH, FLASH_BYTES, UC_PROT_ALL)
machine.cpu.mem_write(sym['probe_rom'] + 0x7fd5, b'\x21')
machine.cpu.emu_start(sym['main'] | 1, 0, count=5_000_000)
record = [machine.word(sym['probe_result'] + 4*i) for i in (8, 0, 9)]
check(record == [0x53464331, 34, 4], record)
print('error record PASS')
# The hardware would stack this frame and enter the handler through the vector table.
machine = Machine(sys.argv[1])
cpu = machine.cpu
check(machine.word(FLASH + 12) == sym['isr_hardfault'] | 1, 'fault vector')
cpu.mem_map(0xe000e000, 4096)
frame = [0, 0, 0, 0, 0, 0x10001235, 0x10005678, 0x01000000]
for address, value in ((0xe000ed28, 0x8200), (0xe000ed38, 0x11000000),
                       *((machine.top - 32 + 4*i, v) for i, v in enumerate(frame))):
    cpu.mem_write(address, value.to_bytes(4, 'little'))
cpu.reg_write(UC_ARM_REG_SP, machine.top - 32)
cpu.emu_start(sym['isr_hardfault'] | 1, 0, count=1000)
record = [machine.word(sym['probe_result'] + 4*i) for i in (0, 14, 15, 16, 17)]
check(record == [91, 0x10005678, 0x10001235, 0x8200, 0x11000000], record)
print('fault record PASS')
# JML $700000 sends the emulated CPU into save RAM: the core gives up, which is not an Arm fault.
machine = Machine(sys.argv[1])
machine.cpu.mem_protect(FLASH, FLASH_BYTES, UC_PROT_ALL)
machine.cpu.mem_write(sym['probe_rom'], bytes.fromhex('5c000070'))
machine.cpu.emu_start(sym['main'] | 1, 0, timeout=10_000_000, count=5_000_000)
record = [machine.word(sym['probe_result'] + 4*i) for i in (0, 9, 14, 15, 16, 17)]
check(record == [90, 9, 0, 0, 0, 0], record)
print('core exit record PASS')
