"""Account for SRAM once by VMA, including NOLOAD reservations."""
from pathlib import Path
import re
import sys

from elftools.elf.elffile import ELFFile


def require(ok, reason):
    if not ok:
        raise ValueError(reason)


path = Path(sys.argv[1])
base = 0x20000000
with path.open('rb') as f:
    elf = ELFFile(f)
    symbols = {s.name: s['st_value'] for s in elf.get_section_by_name('.symtab').iter_symbols()}
    sections = sorted((s['sh_addr'], s['sh_size'], s.name, s['sh_type'])
                      for s in elf.iter_sections()
                      if s['sh_flags'] & 2 and s['sh_size'] and s['sh_addr'] >= base)
    flash = max(s['p_paddr'] + s['p_filesz'] for s in elf.iter_segments()
                if s['p_type'] == 'PT_LOAD' and s['p_filesz']) - 0x10000000

fixed = {
    '.ring0': (0x2007a000, 4096), '.ring1': (0x2007b000, 4096),
    '.public': (0x2007c000, 16384), '.stack1_dummy': (0x20080000, 4096),
    '.stack_dummy': (0x20081000, 4096),
}
wide = symbols.get('cart_window') == 0x20078000
if wide:
    del fixed['.ring1']
    fixed['.ring0'] = (0x20077000, 4096)
    fixed['.public'] = (0x20078000, 32768)
window = fixed['.public'][0]
if '__fast_cart' in symbols:
    for name in ('S9xMainLoop', 'APUExecute', 'S9xUpdateScreen', 'DrawTile16', 'S9xGetByte'):
        require(symbols['__hot_start'] <= symbols[name] < symbols['__hot_end'], name)
end = base
for start, size, name, kind in sections:
    require(start >= end and start+size <= base+520*1024, name)
    if name in fixed:
        require(fixed.pop(name) == (start, size) and kind == 'SHT_NOBITS', name)
    else:
        require(start == end, 'unaccounted gap before '+name)
    end = start+size
require(not fixed and symbols['image'] == window + 4096, 'fixed layout')
if 'bus_start' in symbols:
    require(symbols['cart_window'] == window and symbols['core1_stack'] == 0x20080000,
            'cartridge window or Core 1 stack')
    require(symbols['__hot_start'] <= symbols['prefetch'] < symbols['__hot_end'], 'prefetch outside SRAM')
    require(192 <= symbols['receiver_end'] - symbols['receiver_boot'] <= 0xf00, 'GBA boot size')
    require(0x10000000 <= symbols['receiver_boot'] < symbols['receiver_end'] <= 0x10000000 + flash,
            'GBA boot outside flash')
    if 'wide_finish' in symbols:
        require(sys.argv[2:] == ['--m21-board'] and wide and flash <= 0xb0000
                and 'flash_range_program' in symbols, 'detached M21 only')
    elif 'cart_check' in symbols:
        require('board_finish' in symbols and flash <= 0xb0000, 'M16 result slot')
        require(symbols['__cart_scratch'] == next(a for a, _, n, _ in sections if n == '.bus_reserve'),
                'M16 scratch')
    else:
        require('board_finish' not in symbols and 'flash_range_program' not in symbols, 'measurement firmware')
require(symbols['__StackOneBottom'] == 0x20080000 and symbols['__StackOneTop'] ==
        symbols['__StackBottom'] == 0x20081000 and symbols['__StackTop'] == end, 'stack')
sizes = {name: size for _, size, name, _ in sections}
hot = symbols['__hot_used']
borrow = 6144 if '__eight_rows' in symbols else 0
require(hot + sizes['.hot_reserve'] == 32768-borrow and sizes['.bus_reserve'] >= (2560 if wide else 14848), 'reserve')
require(symbols['__HeapLimit'] == symbols['__StackLimit'] ==
        next(a for a, _, n, _ in sections if n == '.hot_reserve'), 'heap limit')
# GNU ld input section sizes exclude inter-object padding. Charge padding to SDK.
core = 0
for line in Path(str(path)+'.map').read_text().splitlines():
    match = re.search(r'(0x[0-9a-f]+)\s+(0x[0-9a-f]+)\s+CMakeFiles/engine.dir/', line)
    if match and symbols['__hot_end'] <= int(match[1], 16) < symbols['__HeapLimit']:
        core += int(match[2], 16)
require(core >= 422656, 'missing engine objects')
main = sum(sizes.values()) - 8192
pixels = 19200 if wide else 12288
reserved = (sizes['.hot_reserve'] + sizes['.bus_reserve'] + sizes['.ring0'] +
            sizes.get('.ring1', 0) + sizes['.public'] - pixels)
actual = main - reserved
sdk = actual - core - hot - pixels
print('core, SDK incl. heap and padding, hot, image:', core, sdk, hot, pixels)
print('main actual, reserved, total, spare:', actual, reserved, main, 524288-main)
print('with both stacks:', main+8192)
print('flash image, of which ROM:', flash, symbols['probe_end'] - symbols['probe_rom'])
print('ROM at %#x-%#x, probe_result at %#x' % (symbols['probe_rom'], symbols['probe_end']-1, symbols['probe_result']))
require(sdk >= 0 and main <= 496*1024 and main+8192 <= 504*1024, 'budget')
require(524288-main >= 16*1024, 'unassigned SRAM')
require(base > symbols['probe_rom'] >= 0x10000000 and base > symbols['probe_end'], 'ROM outside flash')
require(not any('psram' in name.lower() and name != 'port_alloc_psram' for name in symbols), 'PSRAM code')
require(core <= 422*1024 + borrow, 'core budget')
require(sdk + sizes['.bus_reserve'] <= 18*1024, 'SDK and bus budget')
