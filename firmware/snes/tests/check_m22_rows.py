"""Exercise the generated function, including vertical flips and partial tiles."""
from pathlib import Path
import subprocess
import sys
import tempfile

source = Path(sys.argv[1]).read_text()
start = source.index('static const uint8_t m22_window')
end = source.index('static uint8_t ConvertTile', start)
with tempfile.TemporaryDirectory() as tmp:
    c = Path(tmp)/'rows.c'
    c.write_text('''
#include <stdint.h>
#include <assert.h>
#define V_FLIP 0x8000
static struct { int PPL; } GFX = {256};
''' + source[start:end] + '''
int main(void) {
    int keep[224] = {0};
    for (int i = 0; i < 80; i++) keep[(int)((i+0.5)*224/80)] = 1;
    for (int y = 0; y < 224; y++)
    for (int start = 0; start < 8; start++)
    for (int n = 1; start+n <= 8 && y+n <= 224; n++)
    for (int flip = 0; flip < 2; flip++) {
        unsigned want = 0;
        for (int i = 0; i < n; i++)
            if (keep[y+i]) want |= 1u << (flip ? 7-start-i : start+i);
        assert(m22_rows(flip*V_FLIP, y*256+248, start*8, n) == want);
    }
    assert(m22_rows(0, 249, 0, 8) == 255);
    assert(m22_rows(0, -1, 0, 8) == 255);
    assert(m22_rows(0, 224*256, 0, 8) == 255);
    GFX.PPL = 512;
    assert(m22_rows(0, 0, 0, 8) == 255);
}
''')
    exe = Path(tmp)/'rows'
    subprocess.run(['clang', '-Wall', '-Wextra', '-Werror', '-fsanitize=address,undefined',
                    str(c), '-o', str(exe)], check=True)
    subprocess.run([str(exe)], check=True)
print('PASS M22 row masks, clipped spans, flips and fallback')
