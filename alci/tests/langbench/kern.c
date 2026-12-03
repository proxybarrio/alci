/* langbench: the three kernels in C, as the desktop and Alci Write write
 * them (see main.c). Built with -O2, -Os, or -Os and the peephole pass. */
#include "lb.h"

#define VRAM ((unsigned char __far *)0xB8000000UL)

/* K1: one text cell on CGA 640x200, two colours: ctk-gfx comp_text (MONO)
   then blit_bytes (GFX_CGA), without the clipping */
static unsigned char mb[8];

void
k1_cell(unsigned char c, unsigned char fg, unsigned char cx, unsigned char cy)
{
  const unsigned char *g;
  unsigned char r;
  unsigned char __far *p;
  for(r = 0; r < 8; ++r) {
    mb[r] = -rowbg[r];
  }
  if(c != ' ') {
    if(c < 32 || c >= 128) {
      c = '?';
    }
    g = font8 + c * 8;
    if(fg == C_INK) {
      for(r = 0; r < 8; ++r) {
        mb[r] |= g[r];
      }
    } else {
      for(r = 0; r < 8; ++r) {
        mb[r] &= ~g[r];
      }
    }
  }
  p = VRAM + (unsigned short)(cy - 1) * 320 + cx;
  p[0]      = ~mb[0];
  p[0x2000] = ~mb[1];
  p[80]     = ~mb[2];
  p[0x2050] = ~mb[3];
  p[160]    = ~mb[4];
  p[0x20a0] = ~mb[5];
  p[240]    = ~mb[6];
  p[0x20f0] = ~mb[7];
}

/* K2: a proportional letter ORed into the canvas at pixel x, row y: the
   plain path of Alci Write's glyph1 (no style, no clipping by rows) */
void
k2_glyph(unsigned short x, unsigned short y, unsigned char c)
{
  unsigned short o, w, i, v;
  unsigned char r, n, s, xb;
  const unsigned char __far *row;
  unsigned char __far *q;
  o = offs[c - 32];
  w = offs[c - 31] - o;
  s = x & 7;
  row = strip;
  q = bm + y * WC;
  for(r = 0; r < FH; ++r, row += STRIDE, q += WC) {
    xb = x >> 3;
    for(i = 0; i < w && xb < WC; i += 8, ++xb) {
      unsigned short bit = o + i;
      unsigned char bb = (unsigned char)(((row[bit >> 3] << 8) | row[(bit >> 3) + 1])
                                         >> (8 - (bit & 7)));
      n = w - i < 8 ? w - i : 8;
      bb &= (unsigned char)(0xff << (8 - n));
      if(bb == 0) {
        continue;
      }
      v = ((unsigned short)bb << 8) >> s;
      q[xb] |= v >> 8;
      if((v & 0xff) && xb + 1 < WC) {
        q[xb + 1] |= (unsigned char)v;
      }
    }
  }
}

/* K3: a Z80 interpreter, the opcodes of the test loop only. Flags: S, Z
   and C as on the Z80 (H, P/V and N left out, the same in both builds) */
#define FS 0x80
#define FZ 0x40
#define FC 0x01
#define M(a) zm[(a) & 0x3ff]

void
z80_run(unsigned short n)
{
  unsigned char a = z.a, f = z.f;
  unsigned short bc = z.bc, de = z.de, hl = z.hl, pc = z.pc;
  while(n--) {
    unsigned char op = zm[pc++];
    switch(op) {
    case 0x01: bc = zm[pc] | (zm[pc + 1] << 8); pc += 2; break;
    case 0x11: de = zm[pc] | (zm[pc + 1] << 8); pc += 2; break;
    case 0x21: hl = zm[pc] | (zm[pc + 1] << 8); pc += 2; break;
    case 0x7e: a = M(hl); break;
    case 0x81: {
      unsigned short t = a + (bc & 0xff);
      a = t;
      f = (a & FS) | (a ? 0 : FZ) | (t >> 8);
      break;
    }
    case 0x12: M(de) = a; break;
    case 0x23: ++hl; break;
    case 0x13: ++de; break;
    case 0x0b: --bc; break;
    case 0x78: a = bc >> 8; break;
    case 0xb1: a |= bc; f = (a & FS) | (a ? 0 : FZ); break;
    case 0x20:
      if(!(f & FZ)) {
        pc += (signed char)zm[pc];
      }
      ++pc;
      break;
    case 0xc3: pc = zm[pc] | (zm[pc + 1] << 8); break;
    default: break;                     /* not in the test: a NOP */
    }
  }
  z.a = a; z.f = f; z.bc = bc; z.de = de; z.hl = hl; z.pc = pc;
}
