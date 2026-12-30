#include "dma.h"
#include "memmap.h"
#include "ppu.h"
#include "cpuexec.h"

#define VERIFY(x) do { if (!(x)) { fprintf(stderr, "M4 failed: %s\n", #x); abort(); } } while (0)

static size_t save_length(void)
{
    return Memory.SRAMSize ? Memory.SRAMMask + 1 : 0;
}

static void save_guard(bool init)
{
    for (size_t i = save_length(); i < SRAM_SIZE; ++i) {
        if (init) Memory.SRAM[i] = 0xa5;
        else VERIFY(Memory.SRAM[i] == 0xa5);
    }
}

static void test_save(void)
{
    size_t n = save_length();
    uint8_t *s = Memory.SRAM, *w = Memory.RAM;
    VERIFY(SRAM_SIZE == 8192);
    if (getenv("M4_PC")) S9xSetPCBase(0x707fff);
    VERIFY(!GetBasePointer(0x707fff) && !S9xGetMemPointer(0x707fff));
    if (!n) {
        VERIFY((intptr_t)Memory.Map[0x700] == MAP_NONE);
        S9xSetWord(0x1234, 0x700001);
    } else {
        for (size_t i = 0; i < n; ++i) VERIFY(s[i] == (uint8_t)i);
        S9xSetWord(0x3412, 0x700000 + n - 1);
        VERIFY(s[n-1] == 0x12 && s[0] == 0x34);
        VERIFY(S9xGetWord(0xf00000 + n - 1) == 0x3412);
        S9xSetByte(0x56, 0x710001 + n);
        VERIFY(S9xGetByte(0xfe0001) == 0x56);

        CPU.NextEvent = 1000000;
        for (int k = 0; k < 4; ++k) {
            DMA[0] = (SDMA){.ABank=0x70, .AAddress=k == 1 ? n : n-1,
                .TransferBytes=2, .BAddress=0x80, .AAddressDecrement=k == 1,
                .AAddressFixed=k == 2, .TransferDirection=k == 3};
            PPU.WRAM = 0;
            w[0] = 0xab;
            w[1] = 0xcd;
            S9xDoDMA(0);
            if (k == 3) VERIFY(s[n-1] == 0xab && s[0] == 0xcd);
            else {
                VERIFY(w[0] == (k == 1 ? 0x34 : 0x12));
                VERIFY(w[1] == (k ? 0x12 : 0x34));
            }
        }
        for (int indirect = 0; indirect <= 1; ++indirect) {
            DMA[0] = (SDMA){.ABank=indirect ? 0x7e : 0x70,
                .AAddress=indirect ? 256 : n-2, .BAddress=0x80,
                .TransferMode=2, .HDMAIndirectAddressing=indirect};
            w[256] = s[n-2] = 0x82;
            w[257] = (uint8_t)(n-1);
            w[258] = (n-1) >> 8;
            w[259] = s[3] = 0;
            s[1] = 0xef;
            s[2] = 0x42;
            PPU.WRAM = 0;
            memset(w, 0, 4);
            Memory.FillRAM[0x420c] = 1;
            Memory.FillRAM[0x4307] = 0x70;
            S9xStartHDMA();
            VERIFY(S9xDoHDMA(1) == 1);
            VERIFY(S9xDoHDMA(1) == 1);
            VERIFY(!S9xDoHDMA(1));
            VERIFY(!memcmp(w, "\xab\xcd\xef\x42", 4));
        }
        for (size_t i = 0; i < n; ++i) s[i] = (uint8_t)(i ^ 0x55);
    }
    S9xReset();
    save_guard(false);
    for (size_t i = 0; i < n; ++i) VERIFY(s[i] == (uint8_t)(i ^ 0x55));
    puts("M4 PASS");
}
#undef VERIFY
