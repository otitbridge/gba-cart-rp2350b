/* Exercise the actual upstream renderers against an independent planar encoder. */
#include <stdio.h>
#include "tile.c"

static uint8_t vram[65536], flags[4096], depth[64];
static uint16_t screen[64], palette[256];
#ifdef reference
static uint32_t pixels[524288 / 4];
#else
static uint32_t pixels[64 / 4];
#endif

static int cases;
static int pattern(int x, int y, int seed, int bits)
{
    return seed ? (seed + 7*x + 11*y + x*y) & ((1 << bits)-1) : 0;
}

static void encode(int id, int seed, int bits)
{
    unsigned addr = (BG.TileAddress + (id << BG.TileShift)) & 65535;
    memset(vram + addr, 0, bits * 8);
    for (int y = 0; y < 8; y++)
        for (int x = 0; x < 8; x++)
            for (int b = 0; b < bits; b++)
                if (pattern(x,y,seed,bits) & (1 << b))
                    vram[addr + 16*(b/2) + 2*y + (b%2)] |= 128 >> x;
#ifdef reference
    memset(flags, 0, sizeof flags);
#endif
}

static void draw(int id, int seed, int bits, int flip, int left, int width)
{
    memset(screen, 0xff, sizeof screen);
    memset(depth, 0, sizeof depth);
    if (width == 8) DrawTile16(id | flip, 0, 0, 8);
    else DrawClippedTile16(id | flip, 0, left, width, 0, 8);
    for (int i = 0; i < 64; i++) {
        int x = i%8, y = i/8;
        int color = pattern((flip & H_FLIP) ? 7-x : x,
                            (flip & V_FLIP) ? 7-y : y, seed, bits);
        if (x < left || x >= left+width) color = 0;
        if (screen[i] != (color ? palette[color] : 65535) ||
            depth[i] != (color ? 1 : 0)) {
            fprintf(stderr, "case %d: bpp=%d flip=%x clip=%d/%d index=%d\n",
                    cases,bits,flip,left,width,i);
            exit(1);
        }
    }
    cases++;
}

#ifdef EDGE
/* A tile that straddles the buffer start or end, in every 256-pixel renderer.
 * AddressSanitizer fails if a masked pixel is looked up outside the arrays. */
static void edges(void)
{
    static uint8_t subdepth[64];
    static void (*const draws[])(uint32_t, int32_t, uint32_t, uint32_t, uint32_t, uint32_t) = {
        DrawClippedTile16, DrawClippedTile16Add, DrawClippedTile16Add1_2,
        DrawClippedTile16FixedAdd1_2, DrawClippedTile16Sub, DrawClippedTile16Sub1_2,
        DrawClippedTile16FixedSub1_2 };
    GFX.ZBuffer = depth;
    GFX.SubZBuffer = subdepth;
    GFX.Delta = 0;
    encode(0, 1, 8);
    for (unsigned d = 0; d < sizeof draws / sizeof *draws; d++)
        for (int f = 0; f < 4; f++)
            for (int cut = 1; cut < 8; cut++)
                for (int end = 0; end < 2; end++) {
                    memset(screen, 0xff, sizeof screen);
                    memset(depth, 0, sizeof depth);
                    int left = end ? 0 : cut, width = 8 - cut, first = end ? 56+cut : 0;
                    draws[d](f << 14, first - left, left, width, 0, 1);
                    for (int i = 0; i < 64; i++) {
                        int x = i - first + left, in = i >= first && i < first + width;
                        int color = in ? pattern(f & 1 ? 7-x : x, f & 2 ? 7 : 0, 1, 8) : 0;
                        if (screen[i] != (color ? palette[color] : 65535) ||
                            depth[i] != (color ? 1 : 0)) {
                            fprintf(stderr, "edge %u flip %d cut %d end %d index %d\n", d, f, cut, end, i);
                            exit(1);
                        }
                    }
                    cases++;
                }
    printf("PASS: %d edge cases\n", cases);
}
#endif

int main(void)
{
    Memory.VRAM = vram;
    BG.Buffer = (uint8_t *)pixels;
    BG.Buffered = flags;
    IPPU.ScreenColors = palette;
    GFX.S = (uint8_t *)screen;
    GFX.DB = depth;
    GFX.PPL = 8;
    GFX.Z1 = GFX.Z2 = 1;
    for (int i = 0; i < 256; i++) palette[i] = i + 32;
#ifdef EDGE
    BG.BitShift = 8;
    BG.Depth = 2;
    BG.TileShift = 6;
    edges();
    return 0;
#endif
    for (int b = 2; b <= 8; b *= 2) {
        BG.BitShift = b;
        BG.Depth = b == 2 ? 0 : b == 4 ? 1 : 2;
        BG.TileShift = 4 + BG.Depth;
        BG.TileAddress = 65536 - 2*b*8;
        encode(0, 1, b);
        encode(1, 2, b);
        for (int f = 0; f < 4; f++) {
            draw(0,1,b,f<<14,0,8);
            draw(1,2,b,f<<14,0,8);
            draw(0,1,b,f<<14,0,8);
            for (int l=0; l<8; l++)
                for (int w=1; w<=8-l; w++) draw(0,1,b,f<<14,l,w);
        }
        encode(0,3,b);
        draw(0,3,b,0,0,8);
        encode(0,0,b);
        draw(0,0,b,0,0,8);
    }
    printf("PASS: %d cases x 64 pixels, %zu scratch bytes\n", cases, sizeof pixels);
}
