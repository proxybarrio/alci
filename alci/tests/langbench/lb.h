/* langbench: data shared by the driver and the kernels */
#define C_PAPER 0
#define C_INK 1
#define FH 12                   /* letter height */
#define STRIDE 90               /* font strip: bytes a pixel row */
#define WC 62                   /* canvas: bytes a pixel row (496 pixels) */
#define CANVH 120

extern unsigned char font8[128 * 8];
extern unsigned char rowbg[8];
extern unsigned short offs[97];
extern unsigned char __far *strip;
extern unsigned char __far *bm;
extern unsigned char zm[1024];

/* Z80 state; the field order is used by the assembly kernel */
struct z80 {
  unsigned char a, f;
  unsigned short bc, de, hl, pc;
};
extern struct z80 z;

void k1_cell(unsigned char c, unsigned char fg, unsigned char cx, unsigned char cy);
void k2_glyph(unsigned short x, unsigned short y, unsigned char c);
void z80_run(unsigned short n);
