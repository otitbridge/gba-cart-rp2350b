"""Build the subset used by the GBA UI from OFL DotGothic16."""
import sys
from PIL import Image, ImageFont

font = ImageFont.truetype(sys.argv[1], 13)
chars = [chr(0x3040 + i) for i in range(1, 87)] + list("ー、。　")
print("/* Generated from DotGothic16, see OFL.txt. */")
print("static const uint16_t voice_font[][12] = {")
for char in chars:
    mask = font.getmask(char, mode="L")
    glyph = Image.frombytes("L", mask.size, bytes(mask)) if all(mask.size) else Image.new("L", (12, 12))
    bounds = glyph.getbbox()
    if bounds:
        glyph = glyph.crop(bounds)
    cell = Image.new("L", (12, 12))
    cell.paste(glyph, ((12 - glyph.width)//2, (12 - glyph.height)//2))
    rows = [sum((cell.getpixel((x, y)) >= 100) << x for x in range(12)) for y in range(12)]
    print("    {" + ",".join(f"0x{row:03x}" for row in rows) + "},")
print("};")
