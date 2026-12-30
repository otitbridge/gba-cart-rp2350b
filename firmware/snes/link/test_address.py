"""Exercise the assembled PIO1 address path with synthetic /CS and /RD phases."""
from pathlib import Path
import re
import sys

source = Path(sys.argv[1]).read_text()
code = [int(word, 16) for word in re.findall(r'^\s+(0x[0-9a-f]{4}),', source, re.M)]
wide = '--wide' in sys.argv
bits, width, height = (14, 120, 80) if wide else (13, 96, 64)
words = 1 << bits
base = 0x20080000 - 2*words
assert len(code) == 23 and 'window_address_wrap_target 4' in source


def burst(address, count):
    pc, shifted, y, isr, osr = 4, 0, 0, 0, 0
    result = []
    for _ in range(32*count+32):
        op = code[pc]
        pc = pc+1 if pc+1 < len(code) else 4
        if op == 0xa0c1:
            isr = base >> (bits+1)
        elif op == 0x2014:
            if result:
                return result
        elif op == 0xa0e0:
            osr = address  # pins, /CS and /RD both low during dispatch
        elif op == 0xa0ea:
            osr = ~y & 0xffffffff
        elif op in (0x40e0 + bits, 0x4061):
            n = op & 31
            isr = (isr << n) | ((osr if n == bits else 0) & ((1 << n)-1))
            shifted += n
            if shifted == bits+1:
                result.append(isr)
                shifted = 0
        elif op == 0x6040 + bits:
            y = osr & (words-1)
        elif op == 0xa04a:
            y = ~y & 0xffffffff
        elif op == 0x607c:
            osr >>= 28
        elif op == 0x60a2:
            pc = osr & 3
        elif op == 0x2095:
            pass  # /RD rises
        elif op == 0x00c4:
            if len(result) == count:
                pc = op & 31  # /CS rises on last halfword
        elif op == 0x008c:
            if y:
                pc = op & 31
            y = (y-1) & 0xffffffff
        elif op < 32:
            pc = op
        else:
            raise ValueError(hex(op))
    raise TimeoutError(address)


for index in range(words):
    for mirror in (0, (1 << (24-bits))-1):
        seq = burst(index | mirror << bits, 3)
        assert seq == [base + 2*((index+i) % words) for i in range(3)]
for row in range(height):
    start = 2048 + row*width
    assert burst(start, width) == list(range(base+2*start, base+2*start+2*width, 2))
print(f"PASS PIO1: {words*2} start addresses, wrap and {height} row bursts")
