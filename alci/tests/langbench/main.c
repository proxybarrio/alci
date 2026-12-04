/* langbench: the same three hot routines built four ways (C -O2, C -Os,
 * C -Os with the peephole pass, hand-written assembly), timed on MartyPC.
 *
 *   lb 0   startup only (the baseline subtracted from the others)
 *   lb m   CGA mode 6 and back to text (the baseline of lb 1)
 *   lb 1   desktop text cells, CGA 640x200 two colours (ctk-gfx comp_text
 *          and blit_bytes): 24 rows of 80 cells, 6 screens
 *   lb 2   proportional letters ORed into a 1-bit canvas at any x (the
 *          plain path of Alci Write's glyph1): 3000 letters
 *   lb 3   a small Z80 interpreter (the core of a ColecoVision emulator):
 *          60000 Z80 instructions of a copy loop
 *
 * Each run prints a checksum: the four builds must print the same ones.
 * The driver (this file) is always built with -Os; only the kernels change.
 */
#include <stdio.h>
#include <string.h>
#include "lb.h"
#ifdef A88_AUTO
unsigned a88_init(void);
#endif

unsigned char font8[128 * 8];
unsigned char rowbg[8];
unsigned short offs[97];
unsigned char strip_m[STRIDE * FH];
unsigned char canvas_m[WC * CANVH];
unsigned char __far *strip;
unsigned char __far *bm;
unsigned char zm[1024];
struct z80 z;

static unsigned short seed = 12345;
static unsigned char
rnd(void)
{
  seed = seed * 25173 + 13849;
  return seed >> 8;
}

static void
setmode(unsigned char m)
{
  unsigned short ax = m;
  __asm__ volatile ("push %%bp\n\tint $0x10\n\tpop %%bp" : "+a" (ax) : : "bx", "cx", "dx", "si", "di", "cc", "memory");
}

static const char text[] =
  "The quick brown fox jumps over the lazy dog. Alci Write draws "
  "proportional letters at any pixel, as geoWrite did on the C64. ";

static void
z80_load(void)
{
  /* LD HL,0100h; LD DE,0200h; LD BC,0080h;
     loop: LD A,(HL); ADD A,C; LD (DE),A; INC HL; INC DE; DEC BC;
           LD A,B; OR C; JR NZ,loop; JP 0000h */
  static const unsigned char prog[] = {
    0x21, 0x00, 0x01, 0x11, 0x00, 0x02, 0x01, 0x80, 0x00,
    0x7e, 0x81, 0x12, 0x23, 0x13, 0x0b, 0x78, 0xb1, 0x20, 0xf6,
    0xc3, 0x00, 0x00
  };
  unsigned short i;
  for(i = 0; i < sizeof(zm); ++i) {
    zm[i] = rnd();
  }
  memcpy(zm, prog, sizeof(prog));
  memset(&z, 0, sizeof(z));
}

int
main(int argc, char **argv)
{
  char k = argc > 1 ? argv[1][0] : '0';
#ifdef A88_AUTO
  a88_init();                           /* -mauto: the 186 build where it can run */
#endif
  unsigned short i, sum = 0;
  unsigned long ds;
  __asm__ ("mov %%ds,%0" : "=r" (i));
  ds = (unsigned long)i << 16;
  strip = (unsigned char __far *)(ds | (unsigned short)strip_m);
  bm = (unsigned char __far *)(ds | (unsigned short)canvas_m);
  for(i = 0; i < sizeof(font8); ++i) {
    font8[i] = rnd();
  }
  for(i = 0; i < 8; ++i) {
    rowbg[i] = i == 7 ? C_INK : C_PAPER;
  }
  offs[0] = 0;
  for(i = 0; i < 96; ++i) {
    offs[i + 1] = offs[i] + 3 + (rnd() % 5);    /* 3 to 7 pixels */
  }
  for(i = 0; i < sizeof(strip_m); ++i) {
    strip_m[i] = rnd();
  }
  switch(k) {
  case 'm':
    setmode(6);
    setmode(3);
    break;
  case '1': {
    unsigned char s, cx, cy;
    unsigned short n = 0;
    setmode(6);
    for(s = 0; s < 6; ++s) {
      for(cy = 1; cy < 25; ++cy) {
        for(cx = 0; cx < 80; ++cx) {
          k1_cell(text[n], (cx & 16) ? C_PAPER : C_INK, cx, cy);
          if(++n == sizeof(text) - 1) {
            n = 0;
          }
        }
      }
    }
    {
      unsigned char __far *v = (unsigned char __far *)0xB8000000UL;
      for(i = 0; i < 0x3f40; ++i) {
        sum = (sum << 1 | sum >> 15) ^ v[i];
      }
    }
    setmode(3);
    break;
  }
  case '2': {
    unsigned short x = 0, y = 0, n = 0;
    for(i = 0; i < 3000; ++i) {
      unsigned char c = text[n];
      if(++n == sizeof(text) - 1) {
        n = 0;
      }
      if(c > ' ') {
        k2_glyph(x, y, c);
      }
      x += offs[c - 31] - offs[c - 32];
      if(x > 440) {           /* every letter whole inside the row */
        x = 0;
        y += FH;
        if(y + FH > CANVH) {
          y = 0;
        }
      }
    }
    for(i = 0; i < sizeof(canvas_m); ++i) {
      sum = (sum << 1 | sum >> 15) ^ canvas_m[i];
    }
    break;
  }
  case '3':
    z80_load();
    z80_run(30000);
    z80_run(30000);
    for(i = 0; i < sizeof(zm); ++i) {
      sum = (sum << 1 | sum >> 15) ^ zm[i];
    }
    sum ^= z.a | (z.f << 8);
    sum += z.pc + z.bc + z.de + z.hl;
    break;
  }
  printf("lb %c %04x\n", k, sum);
  return 0;
}
