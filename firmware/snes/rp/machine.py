"""Load the linked ELF into a Unicorn Cortex-M33. SDK startup and peripherals are not emulated."""
from elftools.elf.elffile import ELFFile
from unicorn import (Uc, UC_ARCH_ARM, UC_MODE_THUMB, UC_MODE_MCLASS,
                     UC_PROT_READ, UC_PROT_EXEC)
from unicorn.arm_const import (UC_CPU_ARM_CORTEX_M33, UC_ARM_REG_SP, UC_ARM_REG_LR,
                               UC_ARM_REG_PC, UC_ARM_REG_C1_C0_2)

FLASH, FLASH_BYTES = 0x10000000, 2**21
RETURN = FLASH + FLASH_BYTES - 4096   # unused flash, the return address of single calls


def check(condition, detail):
    if not condition:
        raise RuntimeError(detail)


class Machine:
    def __init__(self, path, **constants):
        """constants: 32-bit flash words to replace before the flash becomes read-only. None preserves the linked word."""
        self.cpu = cpu = Uc(UC_ARCH_ARM, UC_MODE_THUMB | UC_MODE_MCLASS)
        cpu.ctl_set_cpu_model(UC_CPU_ARM_CORTEX_M33)
        cpu.mem_map(FLASH, FLASH_BYTES)
        cpu.mem_map(0x20000000, 520*1024)
        with open(path, 'rb') as f:
            elf = ELFFile(f)
            for seg in elf.iter_segments():
                if seg['p_type'] == 'PT_LOAD' and seg['p_filesz']:
                    cpu.mem_write(seg['p_vaddr'], seg.data())
            self.sym = sym = {s.name: s['st_value'] for s in elf.get_section_by_name('.symtab').iter_symbols()
                              if s['st_shndx'] != 'SHN_UNDEF'}
        for name in ('main', 'S9xMainLoop', 'S9xUpdateScreen', 'APUExecute',
                     'S9xMixSamples', 's9x_port_strip_copyout', 'probe_rom'):
            if '__fast_cart' in sym and name in ('S9xMainLoop', 'S9xUpdateScreen', 'APUExecute'):
                check(sym['__hot_start'] <= sym[name] < sym['__hot_end'], name)
            else:
                check(FLASH <= sym[name] < FLASH + FLASH_BYTES, name)
        for name in ('malloc', 'fopen', 'fx_apfOpcodeTable', 'GSU', 'stdio_usb_init'):
            check(name not in sym, name)
        self.built = {name: self.word(sym[name]) for name in constants}
        for name, value in constants.items():
            check(FLASH <= sym[name] < FLASH + FLASH_BYTES, name)
            if value is not None:
                cpu.mem_write(sym[name], value.to_bytes(4, 'little'))
        cpu.mem_protect(FLASH, FLASH_BYTES, UC_PROT_READ | UC_PROT_EXEC)
        cpu.reg_write(UC_ARM_REG_C1_C0_2, 0xf00000)
        self.top, self.bottom = sym['__StackTop'], sym['__StackBottom']
        cpu.mem_write(self.bottom, b'\xa5'*(self.top-self.bottom))
        # Protect ring buffers, the public header and the unused Core 1 stack.
        if sym.get('cart_window') == 0x20078000:
            cpu.mem_protect(0x20077000, 2*4096, UC_PROT_READ)
        else:
            cpu.mem_protect(0x2007a000, 3*4096, UC_PROT_READ)
        cpu.mem_protect(0x20080000, 4096, UC_PROT_READ)
        cpu.reg_write(UC_ARM_REG_SP, self.top)
        # Code that runs before main. Only flash and SRAM exist here, so PSRAM use stops the run.
        for entry in range(sym['__init_array_start'], sym['__init_array_end'], 4):
            cpu.reg_write(UC_ARM_REG_LR, RETURN | 1)
            cpu.emu_start(self.word(entry) | 1, RETURN, count=1_000_000)
            check(cpu.reg_read(UC_ARM_REG_PC) == RETURN, 'constructor')

    def read(self, address, size):
        return bytes(self.cpu.mem_read(address, size))

    def word(self, address):
        return int.from_bytes(self.read(address, 4), 'little')

    def stack_used(self):
        """Deepest write below the top. The lowest 32 bytes must be untouched."""
        stack = self.read(self.bottom, self.top-self.bottom)
        check(stack[:32] == b'\xa5'*32, 'stack guard')
        return len(stack.lstrip(b'\xa5'))
