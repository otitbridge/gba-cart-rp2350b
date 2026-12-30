"""Inspect one 256-byte detached M21/M22 result, including M16 state signature."""
import struct
import sys
from pathlib import Path

page = int(sys.argv[2])
assert 0 <= page <= 13
stride = (3, 0, 4, 5, 6, 3, 3, 3, 3, 3, 3, 3, 3, 3)[page]
v = struct.unpack('<64I', Path(sys.argv[1]).read_bytes())
assert v[:5] == (0x21315742, page, stride, 7200, 0x4951949f), v
if page == 13:
    assert v[9] == 150000000
assert v[6] == (300000000 if page == 13 else 150000000) and v[7] and v[-1] == 0x454e4421
n = 7200//stride if stride else 0
assert v[8] == n
# M21 all-frame reference, computed by tests/m21_reference.py.
assert v[5] == {0: 0x811c9dc5, 3: 0xca2b0ebc, 4: 0xb96420ff,
                5: 0x82ffaa2b, 6: 0x4e183249}[stride]
print('page', page, 'stride', stride, 'elapsed', v[7], 'S', round(7.2e9/v[7], 3),
      'generated/s', round(n*1e6/v[7], 3), 'image signature', hex(v[5]))
if page not in (5, 10, 12, 13):
    # Only completed publications count; a refresh may be open at the cutoff.
    assert v[9] in (n, n+bool(stride)) and v[10:12] == (0, n)
    assert v[13] >= v[14] and v[12] and v[15]
    print('APU render(incl.copy) copy mix publish', v[12:17])
    for j, count in ((17, 7200-n), (27, n)):
        count0, total, *top = v[j:j+10]
        assert count0 == count and top == sorted(top, reverse=True) and sum(top) <= total
        if count:
            print('steps mean p99.9 max', count, round(total/count, 1), top[count//1000], top[0])
    assert sum(v[k] for k in (12,13,15,16)) <= v[18]+v[28] <= v[7]
