"""Add the M9 read-only observation hooks to a throwaway source copy."""
from pathlib import Path
import sys

EXTERN = 'extern void m9_event(const char *, unsigned, unsigned);\n'
# (anchor that must occur exactly once, code, True to insert after it)
HOOKS = {
    'snes9x/src/cpuexec.c': [
        ('void __not_in_flash_func(S9xMainLoop)()\n', '#include "m9_trace.h"\n', False),
        ('      CPU.PCAtOpcodeStart = CPU.PC;\n', '      m9_op();\n', False),
        ('               S9xOpcode_NMI();\n', '               m9_event("nmi", 0, 0);\n', False),
        ('                     S9xOpcode_IRQ();\n', '                     m9_event("irq", 0, 0),\n', False),
    ],
    'snes9x/src/dma.c': [
        ('void S9xDoDMA(uint8_t Channel)\n{\n',
         '   m9_event("dma", Channel << 8 | DMA[Channel].BAddress, DMA[Channel].TransferBytes);\n', True),
        ('uint8_t S9xDoHDMA(uint8_t byte)\n{\n', '   m9_event("hdma", byte, 0);\n', True),
        ('void S9xStartHDMA(void)\n{\n', '   m9_event("hstart", Memory.FillRAM[0x420c], 0);\n', True),
        ('void S9xDoDMA(uint8_t Channel)\n', EXTERN, False),
    ],
    'snes9x/src/ppu.c': [
        ('void S9xSetPPU(uint8_t Byte, uint16_t Address)\n{\n',
         '   m9_event("ppu", Address, Byte);\n', True),
        ('void S9xSetPPU(uint8_t Byte, uint16_t Address)\n', EXTERN, False),
    ],
    'tools/host-harness/harness.c': [
        ('        S9xMainLoop();\n', '        m9_begin_step(frame);\n', False),
        ('        S9xMainLoop();\n', '        m9_end_step(frame);\n', True),
        ('int main(int argc, char **argv)\n', 'void m9_begin_step(int);\nvoid m9_end_step(int);\n', False),
    ],
}


def inject(root):
    for name, edits in HOOKS.items():
        path = Path(root)/name
        text = path.read_text()
        for anchor, code, after in edits:
            if text.count(anchor) != 1:
                raise SystemExit(f'{name}: anchor {anchor!r} found {text.count(anchor)} times')
            text = text.replace(anchor, anchor + code if after else code + anchor)
        path.write_text(text)


def make_skip_optional(root):
    """-DM9_NOSKIP=1 runs every CPU wait loop in full, 2 also every SPC700 wait loop."""
    cpu = 'Settings.Shutdown && CPU.PC == CPU.WaitAddress'
    for name, old, new, count in [
            ('cpuops.c', cpu, 'M9_NOSKIP < 1 && ' + cpu, 2),
            ('cpuops.c', '   CPU.PC--;\n   if (Settings.Shutdown)\n',
             '   CPU.PC--;\n   if (M9_NOSKIP < 1 && Settings.Shutdown)\n', 1),
            ('spc700.c', 'if (Settings.Shutdown &&', 'if (M9_NOSKIP < 2 && Settings.Shutdown &&', 1)]:
        path = Path(root)/'snes9x/src'/name
        text = path.read_text()
        if text.count(old) != count:
            raise SystemExit(f'{name}: {old!r} found {text.count(old)} times')
        path.write_text(text.replace(old, new))


if __name__ == '__main__':
    inject(sys.argv[1])
