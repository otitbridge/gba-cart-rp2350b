/* M9 host diagnostics. Read-only observation of the emulated machine.
 * Included once by cpuexec.c in throwaway copies (see m9_inject.py). Never part of the core.
 *   M9_LOG=<file>  M9_FROM/M9_TO=<step>  events, and instructions when M9_OPS=1
 *   M9_PASS=<file> state at every entry of the main loop body ($00:8070)
 *   M9_DUMP=<prefix> M9_DUMP_AT=p<pass>|s<step>  raw WRAM at that pass or step end */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ppu.h"
#include "dma.h"

static FILE *m9_log, *m9_pass;
static int m9_step, m9_from, m9_to, m9_ops, m9_dump_pass = -1, m9_dump_step = -1;
static unsigned m9_passes;
static unsigned long long m9_lines;   /* scanlines since start: absolute time base */
static int m9_last_v;

static uint32_t m9_crc(uint32_t c, const uint8_t *p, size_t n)
{
   static uint32_t t[256];
   if (!t[1])
      for (unsigned i = 0; i < 256; i++) {
         uint32_t x = i;
         for (int b = 0; b < 8; b++) x = (x >> 1) ^ ((x & 1) ? 0xedb88320u : 0);
         t[i] = x;
      }
   c = ~c;
   while (n--) c = (c >> 8) ^ t[(c ^ *p++) & 255];
   return ~c;
}

static void m9_dump(char kind, unsigned n)
{
   char path[1024];
   snprintf(path, sizeof path, "%s.%c%u.wram", getenv("M9_DUMP"), kind, n);
   FILE *f = fopen(path, "wb");
   if (!f || fwrite(Memory.RAM, 1, 0x20000, f) != 0x20000 || fclose(f)) abort();
}

void m9_begin_step(int step)
{
   if (!step) {
      const char *e;
      if ((e = getenv("M9_LOG")) && !(m9_log = fopen(e, "w"))) abort();
      if ((e = getenv("M9_PASS")) && !(m9_pass = fopen(e, "w"))) abort();
      m9_from = (e = getenv("M9_FROM")) ? atoi(e) : 0;
      m9_to = (e = getenv("M9_TO")) ? atoi(e) : 1 << 30;
      m9_ops = getenv("M9_OPS") != NULL;
      if (getenv("M9_DUMP") && (e = getenv("M9_DUMP_AT"))) {
         if (*e == 'p') m9_dump_pass = atoi(e + 1);
         if (*e == 's') m9_dump_step = atoi(e + 1);
      }
      if (m9_pass)
         fputs("pass,step,line,v,cycles,frame13,mode100,a,x,y,s,d,db,wram,stack,vram,cgram,oam,ppu\n", m9_pass);
   }
   m9_step = step;
}

void m9_end_step(int step)
{
   if (step == m9_dump_step) m9_dump('s', step);
}

static int m9_on(void) { return m9_log && m9_step >= m9_from && m9_step <= m9_to; }

void m9_event(const char *what, unsigned a, unsigned b)
{
   if (m9_on())
      fprintf(m9_log, "%d %d %d %s %04x %02x pc=%02x%04x dma=%d\n", m9_step, (int)CPU.V_Counter,
              (int)CPU.Cycles, what, a, b, ICPU.Registers.PB,
              (unsigned)(CPU.PCAtOpcodeStart - CPU.PCBase) & 0xffff, CPU.InDMA);
}

void m9_op(void)
{
   const unsigned pc = (unsigned)(CPU.PC - CPU.PCBase) & 0xffff;
   /* A long DMA advances several lines between two instructions. */
   m9_lines += (unsigned)(CPU.V_Counter - m9_last_v + SNES_MAX_NTSC_VCOUNTER) % SNES_MAX_NTSC_VCOUNTER;
   m9_last_v = CPU.V_Counter;
   if (m9_ops && m9_on())
      fprintf(m9_log, "%d %d %d op %02x%04x %02x a=%04x x=%04x y=%04x s=%04x next=%d wait=%d ev=%d\n",
              m9_step, (int)CPU.V_Counter, (int)CPU.Cycles, ICPU.Registers.PB, pc, *CPU.PC,
              ICPU.Registers.A.W, ICPU.Registers.X.W, ICPU.Registers.Y.W, ICPU.Registers.S.W,
              (int)CPU.NextEvent, (int)CPU.WaitCounter, (int)CPU.WhichEvent);
   if (ICPU.Registers.PB == 0 && pc == 0x8070) {
      const unsigned s = ICPU.Registers.S.W;
      enum { STACK = 0x1c0 };   /* STACK..S is dead here; below it the page holds game variables */
      if (s >= 0x200 || s < STACK) abort();
      if ((int)m9_passes == m9_dump_pass) m9_dump('p', m9_passes);
      if (m9_pass)
         fprintf(m9_pass, "%u,%d,%llu,%d,%d,%02x,%02x,%04x,%04x,%04x,%04x,%04x,%02x,%08x,%08x,%08x,%08x,%08x,%08x\n",
              m9_passes, m9_step, m9_lines, (int)CPU.V_Counter, (int)CPU.Cycles,
              Memory.RAM[0x13], Memory.RAM[0x100], ICPU.Registers.A.W, ICPU.Registers.X.W,
              ICPU.Registers.Y.W, s, ICPU.Registers.D.W, ICPU.Registers.DB,
              m9_crc(m9_crc(0, Memory.RAM, STACK), Memory.RAM + s + 1, 0x20000 - s - 1),
              m9_crc(0, Memory.RAM + STACK, s + 1 - STACK),
              m9_crc(0, Memory.VRAM, 0x10000), m9_crc(0, (uint8_t *)PPU.CGDATA, sizeof PPU.CGDATA),
              m9_crc(0, PPU.OAMData, sizeof PPU.OAMData), m9_crc(0, Memory.FillRAM + 0x2100, 0x34));
      m9_passes++;
   }
}
