/* langbench: the a88 kernels against the C kernels on random inputs.
 * The C ones are linked with their names prefixed c_ and their outputs
 * renamed (bm_c, zm_c, z_c) by objcopy; both read the same tables, and
 * the outputs are compared after every call or group of calls.
 *
 *   lbr N   N rounds; prints the number of differences found
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "lb.h"

unsigned char font8[128 * 8];
unsigned char rowbg[8];
unsigned short offs[97];
unsigned char strip_m[STRIDE * FH + 2];
unsigned char canvas_m[WC * CANVH];
unsigned char canvas_c[WC * CANVH];
unsigned char __far *strip;
unsigned char __far *bm;
unsigned char __far *bm_c;
unsigned char zm[1024];
unsigned char zm_c[1024];
struct z80 z, z_c;          /* z_c, zm_c, canvas_c: the C kernels' (objcopy) */

void c_k1_cell(unsigned char c, unsigned char fg, unsigned char cx, unsigned char cy);
void c_k2_glyph(unsigned short x, unsigned short y, unsigned char c);
void c_z80_run(unsigned short n);
#ifdef A88_AUTO
unsigned a88_init(void);
#endif

static unsigned short seed = 4321;
static unsigned short
rnd(void)
{
  seed = seed * 25173 + 13849;
  return seed;
}

static void
setmode(unsigned char m)
{
  unsigned short ax = m;
  __asm__ volatile ("push %%bp\n\tint $0x10\n\tpop %%bp" : "+a" (ax) : : "bx", "cx", "dx", "si", "di", "cc", "memory");
}

int
main(int argc, char **argv)
{
  unsigned rounds = argc > 1 ? atoi(argv[1]) : 10, r, i, k, cpu;
  unsigned long n1 = 0, n2 = 0, n3 = 0;
  unsigned d1 = 0, d2 = 0, d3 = 0;
  unsigned short ds;
  unsigned char __far *v = (unsigned char __far *)0xB8000000UL;
  static const unsigned rowoff[8] = { 0, 0x2000, 80, 0x2050, 160, 0x20a0, 240, 0x20f0 };
  __asm__ ("mov %%ds,%0" : "=r" (ds));
  strip = (unsigned char __far *)(((unsigned long)ds << 16) | (unsigned short)strip_m);
  bm = (unsigned char __far *)(((unsigned long)ds << 16) | (unsigned short)canvas_m);
  bm_c = (unsigned char __far *)(((unsigned long)ds << 16) | (unsigned short)canvas_c);
#ifdef A88_AUTO
  cpu = a88_init() ? 186 : 8088;
#else
  cpu = 0;
#endif
  setmode(6);
  for(r = 0; r < rounds; ++r) {
    /* new tables each round: font, backgrounds, widths 0 to 9, strip */
    for(i = 0; i < sizeof(font8); ++i) font8[i] = rnd() >> 8;
    for(i = 0; i < 8; ++i) rowbg[i] = rnd() & 1;
    offs[0] = 0;
    for(i = 0; i < 96; ++i) offs[i + 1] = offs[i] + (rnd() >> 8) % 8;
    for(i = 0; i < sizeof(strip_m); ++i) strip_m[i] = rnd() >> 8;
    /* K1: every byte value, both colours, any column and row */
    for(k = 0; k < 200; ++k) {
      unsigned char c = rnd() >> 8, fg = rnd() & 1, cx = (rnd() >> 8) % 80, cy = 1 + (rnd() >> 8) % 25;
      unsigned char a[8], b[8];
      unsigned base = (cy - 1) * 320 + cx, j;
      c_k1_cell(c, fg, cx, cy);
      for(j = 0; j < 8; ++j) a[j] = v[base + rowoff[j]];
      for(j = 0; j < 8; ++j) v[base + rowoff[j]] = ~a[j];
      k1_cell(c, fg, cx, cy);
      for(j = 0; j < 8; ++j) b[j] = v[base + rowoff[j]];
      if(memcmp(a, b, 8)) ++d1;
      ++n1;
    }
    /* K2: letters at any pixel of the row, both canvases from the same start */
    for(i = 0; i < sizeof(canvas_m); ++i) canvas_m[i] = canvas_c[i] = (rnd() & 0x0f00) ? 0 : rnd() >> 8;
    for(k = 0; k < 150; ++k) {
      unsigned char c = 33 + (rnd() >> 8) % 95;
      unsigned short x = (rnd() >> 4) % 441, y = (rnd() >> 8) % (CANVH - FH + 1);
      c_k2_glyph(x, y, c);
      k2_glyph(x, y, c);
      ++n2;
    }
    if(memcmp(canvas_m, canvas_c, sizeof(canvas_m))) ++d2;
    /* K3: a Z80 memory of random bytes (any opcode), the two interpreters
       stepped side by side, one instruction at a time, their registers and
       memories compared after each; a PC past the memory's end is brought
       back inside for both */
    for(i = 0; i < sizeof(zm); ++i) zm[i] = rnd() >> 8;
    for(k = 0; k < 120; ++k) {          /* the 13 opcodes, thicker */
      static const unsigned char ops[] = { 0x01, 0x11, 0x21, 0x7e, 0x81, 0x12, 0x23, 0x13, 0x0b, 0x78, 0xb1, 0x20, 0xc3 };
      zm[(rnd() >> 6) % 1024] = ops[(rnd() >> 8) % 13];
    }
    memcpy(zm_c, zm, sizeof(zm));
    z.a = rnd(); z.f = rnd() & 0xc1; z.bc = rnd(); z.de = rnd(); z.hl = rnd(); z.pc = rnd() % 1000;
    z_c = z;
    for(k = 0; k < 1500; ++k) {
      if(z.pc > 1021) {
        z.pc %= 1000;
        z_c.pc = z.pc;
      }
      c_z80_run(1);
      z80_run(1);
      ++n3;
      if(memcmp(&z, &z_c, sizeof(z)) || memcmp(zm, zm_c, sizeof(zm))) {
        ++d3;
        z_c = z;
        memcpy(zm_c, zm, sizeof(zm));
      }
    }
  }
  setmode(3);
  printf("lbr: cells %lu/%u, letters %lu/%u, z80 %lu/%u, cpu %u\n",
         n1, d1, n2, d2, n3, d3, cpu);
  return 0;
}
