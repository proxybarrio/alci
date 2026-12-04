/* langbench: the three kernels in C again, same results as kern.c, written
 * with the 8088 and gcc-ia16 in mind: the work hoisted out of the loops as
 * the assembly does it, bytes reached as bytes (no shifts by 8), the
 * pixel rows unrolled, the Z80's opcodes dispatched through a table of
 * labels (GNU C) instead of a switch. Plain C otherwise, no assembly. */
#include "lb.h"

#define VRAM ((unsigned char __far *)0xB8000000UL)

typedef union {
  unsigned short w;
  struct { unsigned char lo, hi; } b;
} w16;

/* K1 */
#define INK(r, off) p[off] = ~((unsigned char)-rowbg[r] | g[r])
#define PAP(r, off) p[off] = ~((unsigned char)-rowbg[r] & ~g[r])
#define SPC(r, off) p[off] = ~(unsigned char)-rowbg[r]

void
k1_cell(unsigned char c, unsigned char fg, unsigned char cx, unsigned char cy)
{
  const unsigned char *g;
  w16 o;
  unsigned char __far *p;
  o.b.hi = cy - 1;                      /* (cy - 1) * 256 */
  o.b.lo = 0;
  p = VRAM + o.w + (o.w >> 2) + cx;     /* * 320 */
  if(c == ' ') {
    SPC(0, 0); SPC(1, 0x2000); SPC(2, 80); SPC(3, 0x2050);
    SPC(4, 160); SPC(5, 0x20a0); SPC(6, 240); SPC(7, 0x20f0);
    return;
  }
  if((unsigned char)(c - 32) > 95) {
    c = '?';
  }
  g = font8 + ((unsigned short)c << 3);
  if(fg == C_INK) {
    INK(0, 0); INK(1, 0x2000); INK(2, 80); INK(3, 0x2050);
    INK(4, 160); INK(5, 0x20a0); INK(6, 240); INK(7, 0x20f0);
  } else {
    PAP(0, 0); PAP(1, 0x2000); PAP(2, 80); PAP(3, 0x2050);
    PAP(4, 160); PAP(5, 0x20a0); PAP(6, 240); PAP(7, 0x20f0);
  }
}

/* K2: as the assembly: the byte count, the last byte's mask and both
   shifts worked out once a letter; each source byte read with the next as
   a word, moved, masked, ORed in */
void
k2_glyph(unsigned short x, unsigned short y, unsigned char c)
{
  unsigned short o = offs[c - 32];
  unsigned char w = offs[c - 31] - o;
  unsigned char nb, lm, so, sx, r, k;
  const unsigned char __far *s;
  unsigned char __far *d;
  if(w == 0) {
    return;
  }
  nb = (w + 7) >> 3;
  lm = 0xff << (8 - (w - ((nb - 1) << 3)));
  so = o & 7;
  sx = x & 7;
  s = strip + (o >> 3);
  d = bm + y * WC + (x >> 3);
  for(r = FH; r; --r, s += STRIDE - nb, d += WC - nb) {
    for(k = nb; k; --k, ++s, ++d) {
      w16 v;
      v.b.hi = s[0];
      v.b.lo = s[1];
      v.w <<= so;
      if(k == 1) {
        v.b.hi &= lm;
      }
      if(v.b.hi) {
        v.b.lo = 0;
        v.w >>= sx;
        d[0] |= v.b.hi;
        d[1] |= v.b.lo;
      }
    }
  }
}

/* K3: the Z80 registers in locals, PC a pointer, a table of labels */
#define FS 0x80
#define FZ 0x40
#define M(a) zm[(a) & 0x3ff]
#define NEXT do { if(!--n) goto out; goto *t[*pc++]; } while(0)

void
z80_run(unsigned short n)
{
  static void *t[256];
  unsigned char a = z.a, f = z.f;
  w16 bc, de, hl;
  const unsigned char *pc = zm + z.pc;
  unsigned short i;
  if(!t[0]) {
    for(i = 0; i < 256; ++i) {
      t[i] = &&nop;
    }
    t[0x01] = &&op01; t[0x11] = &&op11; t[0x21] = &&op21; t[0x7e] = &&op7e;
    t[0x81] = &&op81; t[0x12] = &&op12; t[0x23] = &&op23; t[0x13] = &&op13;
    t[0x0b] = &&op0b; t[0x78] = &&op78; t[0xb1] = &&opb1; t[0x20] = &&op20;
    t[0xc3] = &&opc3;
  }
  bc.w = z.bc; de.w = z.de; hl.w = z.hl;
  ++n;
  NEXT;
op01: bc.b.lo = pc[0]; bc.b.hi = pc[1]; pc += 2; NEXT;
op11: de.b.lo = pc[0]; de.b.hi = pc[1]; pc += 2; NEXT;
op21: hl.b.lo = pc[0]; hl.b.hi = pc[1]; pc += 2; NEXT;
op7e: a = M(hl.w); NEXT;
op81: {
    unsigned char t0 = a;
    a += bc.b.lo;
    f = (a & FS) | (a ? 0 : FZ) | (a < t0);
    NEXT;
  }
op12: M(de.w) = a; NEXT;
op23: ++hl.w; NEXT;
op13: ++de.w; NEXT;
op0b: --bc.w; NEXT;
op78: a = bc.b.hi; NEXT;
opb1: a |= bc.b.lo; f = (a & FS) | (a ? 0 : FZ); NEXT;
op20: if(!(f & FZ)) {
    pc += (signed char)*pc;
  }
  ++pc;
  NEXT;
opc3: {
    w16 j;
    j.b.lo = pc[0];
    j.b.hi = pc[1];
    pc = zm + j.w;
    NEXT;
  }
nop: NEXT;
out:
  z.a = a; z.f = f; z.bc = bc.w; z.de = de.w; z.hl = hl.w; z.pc = pc - zm;
}
