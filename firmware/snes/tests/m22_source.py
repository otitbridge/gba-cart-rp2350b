"""Build-only copy of the M10 candidate. Never modify the pinned source."""
from pathlib import Path
import re
import shutil
import sys

src, dest = map(Path, sys.argv[1:3])
rows, prune = map(int, sys.argv[3:5])
assert rows in (4, 8) and prune in (0, 1, 2)
assert not dest.resolve().is_relative_to(src.resolve())
shutil.copytree(src, dest, dirs_exist_ok=True)
port = dest/'port.h'
text = port.read_text()
assert text.count('#define S9X_STRIP_ROWS 4') == 1
port.write_text(text.replace('#define S9X_STRIP_ROWS 4', f'#define S9X_STRIP_ROWS {rows}'))
tile = dest/'tile.h'
if prune:
    # Only omit writes to rows discarded by the 224 -> 80 sampler.
    # Preserve conversion, clipping, PPU events and line pointer increments.
    keep = {(2*y+1)*224//160 for y in range(80)}
    mask = ','.join(str(int(i in keep)) for i in range(224))
    source = tile.read_text()
    pattern = r'(for \(l = LineCount; l != 0; l--, bp [+-]= 8, Offset \+= GFX.PPL\).*?\n +\{ )'
    guard = 'if (GFX.PPL == 256 && (uint32_t)Offset < 224*256 && !m22_keep[(uint32_t)Offset >> 8]) continue; '
    source, count = re.subn(pattern, lambda m: m[1]+guard, source)
    assert count == 8
    tile.write_text('static const unsigned char m22_keep[224] = {'+mask+'};\n'+source)
if prune == 2:
    # Decode only the tile rows consumed by the two normal-width paths.
    # Other renderers (including mosaic) retain a full tile.
    windows = [sum(1 << i for i in range(8) if y+i in keep) for y in range(224)]
    reverse = [int(f'{x:08b}'[::-1], 2) for x in range(256)]
    table = lambda values: ','.join(map(str, values))
    helper = '''
static const uint8_t m22_window[224] = {WINDOWS};
static const uint8_t m22_reverse[256] = {REVERSE};
static inline unsigned m22_rows(uint32_t tile, uint32_t offset, unsigned start, unsigned count)
{
    unsigned first = start >> 3;
    if (GFX.PPL != 256 || offset >= 224*256 || start > 56 || (start & 7)
        || count > 8-first || (offset & 255) > 248) return 255;
    unsigned mask = (m22_window[offset >> 8] & ((1u << count)-1)) << first;
    return tile & V_FLIP ? m22_reverse[mask] : mask;
}
'''.replace('WINDOWS', table(windows)).replace('REVERSE', table(reverse))
    text = tile.read_text().replace('TILE_PREAMBLE_CODE()', 'TILE_PREAMBLE_CODE(rows)')
    tile.write_text(text.replace('ConvertTile(pCache, TileAddr)', 'ConvertTile(pCache, TileAddr, rows)'))
    c = dest/'tile.c'
    source = c.read_text().replace('static uint8_t ConvertTile(uint8_t* pCache, uint32_t TileAddr)',
                                   helper+'static uint8_t ConvertTile(uint8_t* pCache, uint32_t TileAddr, unsigned rows)')
    loop = 'for (line = 8; line != 0; line--, tp += 2)\n      {'
    assert source.count(loop) == 3
    source = source.replace(loop, '''for (; rows; rows &= rows - 1)
      {
         line = __builtin_ctz(rows);
         tp = &Memory.VRAM[TileAddr] + 2*line;
         p = (uint32_t*)pCache + 2*line;''')
    for name in ('DrawTile16', 'DrawClippedTile16'):
        i = source.index('void '+name+'(')
        source = source[:i]+source[i:].replace('TILE_PREAMBLE_CODE();',
            'TILE_PREAMBLE_CODE(m22_rows(Tile, Offset, StartLine, LineCount));', 1)
    c.write_text(source.replace('TILE_PREAMBLE_CODE();', 'TILE_PREAMBLE_CODE(255);'))
