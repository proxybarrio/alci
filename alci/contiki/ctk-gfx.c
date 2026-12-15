/*
 * CTK drawing layer for ELKS/Alci, one source for every screen type (task D7):
 * CGA 640x200 two colours, CGA 320x200 four colours, EGA 640x350, VGA 640x480
 * and MCGA 320x200. One program is built per screen type (gfx.h).
 *
 * The screen is a grid of cells, 8 pixels wide and GFX_CH high, as in the
 * Commodore 64 "hires" driver of Contiki 1.x (contiki-c64/ctk/ctk-hires.c,
 * Copyright (c) 2002-2004, Adam Dunkels, BSD 3-clause), whose structure this
 * file keeps. Each cell is composed in a small buffer of colour indices, then
 * written to video memory by the routine of the screen type. Two styles:
 * on two-colour screens the finish comes from shape (striped title bar with
 * the title on a plain plate, close box on the left, solid shadow, corners
 * cut by one pixel); on colour screens a two-tone or graded title bar with a
 * light line after the title, a stepped or soft shadow and an etched look.
 *
 * Copyright (c) 2002-2004, Adam Dunkels (original C64 driver).
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the conditions of the
 * BSD 3-clause licence in the Contiki 1.x sources are met.
 */

#include "ctk.h"
#include "ctk-draw.h"
#include "gfx.h"
#include "font8x8.h"
#if defined(GFX_CGA) || defined(GFX_CGA4) || GFX_CH == 8
#include "font-bar.h"
#endif
#if defined(GFX_MONO) && GFX_CH == 14
#include "font-tall14.h"
#elif defined(GFX_MONO) && GFX_CH == 16
#include "font-tall16.h"
#endif

#include <string.h>
#include <time.h>
#include <stdlib.h>
#include <sys/ioctl.h>
#include <linuxmt/ntty.h>

#define SW GFX_SW
#define SH GFX_SH
#define CH GFX_CH

unsigned char ctk_draw_windowborder_height = 1;
unsigned char ctk_draw_windowborder_width = 1;
unsigned char ctk_draw_windowtitle_height = 1;

/*---------------------------------------------------------------------------*/
/* Colours of each screen type. Roles: paper and ink of windows, title bars
   (top and bottom half, active and inactive), light line on the bar, frame,
   shadow, etched lines, focus ring, links. */
#if defined(GFX_MONO)
#define MONO 1
enum { C_PAPER = 0, C_INK = 1 };
#define C_EDGE_A C_INK
#define C_EDGE_I C_INK
#elif defined(GFX_CGA4)
/* palette 1, high intensity: 0 black, 1 cyan, 2 magenta, 3 white */
enum { C_PAPER = 0, C_INK = 3, C_BAR_AT = 2, C_BAR_AB = 2, C_BAR_IT = 0,
       C_BAR_IB = 0, C_HL = 3, C_EDGE_A = 1, C_EDGE_I = 1, C_SH1 = 2,
       C_SH2 = 2, C_ETCH0 = 1, C_ETCH1 = 0, C_RING = 1, C_TITLE_A = 3,
       C_TITLE_I = 3, C_LINK = 1, C_STATUS = 0, C_DIM = 1 };
#elif defined(GFX_EGA)
/* the 16 colours of the EGA icon set (icons/out/ega640x350-16col.ais) */
enum { C_INK = 0, C_PAPER = 1, C_HL = 2, C_BAR_AT = 3, C_BAR_AB = 4,
       C_BAR_IT = 1, C_BAR_IB = 6, C_EDGE_A = 15, C_EDGE_I = 7, C_SH1 = 7,
       C_SH2 = 6, C_ETCH0 = 7, C_ETCH1 = 1, C_RING = 2, C_TITLE_A = 1,
       C_TITLE_I = 0, C_LINK = 4, C_STATUS = 1, C_DIM = 7, C_GREY = 6 };
static const unsigned char pal16[16][3] = {
  {0,0,0},{255,255,255},{170,170,255},{85,85,255},{0,0,255},{255,255,0},
  {170,170,170},{85,85,85},{255,255,170},{0,255,0},{85,170,255},{0,255,255},
  {255,0,255},{255,170,0},{85,85,170},{0,0,85}};
#elif defined(GFX_VGA)
/* the 16 colours of the VGA icon set (icons/out/vga640-16col.ais) */
enum { C_INK = 0, C_PAPER = 1, C_HL = 3, C_BAR_AT = 14, C_BAR_AB = 6,
       C_BAR_IT = 1, C_BAR_IB = 15, C_EDGE_A = 6, C_EDGE_I = 7, C_SH1 = 7,
       C_SH2 = 15, C_ETCH0 = 15, C_ETCH1 = 1, C_RING = 4, C_TITLE_A = 1,
       C_TITLE_I = 0, C_LINK = 14, C_STATUS = 1, C_DIM = 7, C_GREY = 15,
       C_TINT = 3 };
static const unsigned char pal16[16][3] = {
  {0,0,0},{250,251,252},{251,248,222},{208,214,249},{160,168,226},
  {92,123,190},{12,40,110},{58,64,80},{252,230,148},{245,205,30},
  {110,236,20},{190,248,135},{222,80,164},{240,200,232},{25,110,236},
  {170,176,192}};
#elif defined(GFX_TANDY)
/* the 16 standard colours (Tandy 1000 and PCjr keep them in mode 9), as on
   the theme trial: grey desktop, blue two-tone bar, white windows with a
   black frame, shadow in two greys */
enum { C_INK = 0, C_PAPER = 15, C_HL = 11, C_BAR_AT = 9, C_BAR_AB = 1,
       C_BAR_IT = 7, C_BAR_IB = 7, C_EDGE_A = 0, C_EDGE_I = 8, C_SH1 = 8,
       C_SH2 = 0, C_ETCH0 = 8, C_ETCH1 = 15, C_RING = 14, C_TITLE_A = 15,
       C_TITLE_I = 0, C_LINK = 1, C_STATUS = 15, C_DIM = 8, C_GREY = 7 };
#elif defined(GFX_MCGA)
/* own palette: fixed colours, graded bars (8 rows), a graded desktop with
   two darker copies for the soft shadow, icons from 200 */
enum { C_INK = 2, C_PAPER = 1, C_HL = 3, C_EDGE_A = 4, C_EDGE_I = 5,
       C_ETCH0 = 6, C_ETCH1 = 1, C_RING = 7, C_TITLE_A = 1, C_TITLE_I = 2,
       C_LINK = 8, C_STATUS = 9, C_DIM = 6, C_SHBASE = 10,
       C_BAR_A = 16, C_BAR_I = 24, C_DESK = 32, C_DESK_SH1 = 64,
       C_DESK_SH2 = 96, DESK_STEPS = 32 };
#define C_SH1 C_DESK_SH1
#define C_SH2 C_DESK_SH2
#define C_BAR_AT (C_BAR_A + 1)
#define C_BAR_AB (C_BAR_A + 6)
#define C_BAR_IT (C_BAR_I + 1)
#define C_BAR_IB (C_BAR_I + 6)
static const unsigned char fixed[11][3] = {
  {0,0,0},{255,255,255},{27,42,68},{185,210,245},{29,53,97},{142,155,176},
  {154,168,189},{169,196,238},{29,82,168},{247,249,252},{26,40,64}};
static const unsigned char bar_a[4][3] = {{74,130,214},{47,102,190},{29,82,168},{17,63,135}};
static const unsigned char bar_i[4][3] = {{244,246,250},{230,234,241},{219,225,234},{207,214,225}};
static const unsigned char desk_rgb[2][3] = {{238,242,248},{206,216,232}};
#endif

#if defined(MONO)
#define C_SEL_FG C_PAPER
#define C_SEPLINE C_INK
#else
#define C_SEL_FG C_TITLE_A
#define C_SEPLINE C_DIM
#endif

/* Shadow width and height in pixels, inside the window's own border cells */
#if defined(GFX_LCD)
#define SHX 2                   /* wider pixels than on the CRT */
#define SHY 1
#elif defined(MONO) && CH == 8
#define SHX 3
#define SHY 1
#elif defined(MONO)
#define SHX 2
#define SHY 2
#elif CH == 8
#define SHX 3
#define SHY 2
#else
#define SHX 4
#define SHY 4
#endif
#define FX 3                    /* the frame runs in pixel column 3 of the border cells */

/* Lines along the active title bar on CGA, in one text row: thin lines at
   the same distance, one pixel row apart, as on the bars of the trials.
   CGA_BAR 2: the frame runs in the last pixel row of the cell row above the
     title (drawn over what is there; under the menu bar its line serves);
     the bar keeps rows 0-7: lines on rows 1, 3, 5, the line under the bar
     on row 7: five lines in all.
   CGA_BAR 1: all inside the title row: frame on row 0, lines on rows 2 and
     4, the line under the bar on row 6, a white row 7: four lines.
   The window layout of Contiki is not changed. */
#ifndef CGA4_BTN
#define CGA4_BTN 2                      /* four colours: 0 brackets, 1 box, 2 box and small font (chosen) */
#endif
#ifndef CGA_BAR
#define CGA_BAR 2
#endif
#define BAR_ABOVE 5                     /* (not used: kept for the record) */
#if defined(GFX_MONO) && GFX_CH > 8
/* Tall cells: all in the title row, as on the trials: frame on row 0, lines
   on every other row from 2 to CH-3, the line under the bar on row CH-1,
   the close box from row 2 to row CH-3 */
#undef CGA_BAR
#define CGA_BAR 1
#define BAR_SEP (GFX_CH - 1)
#define BOX_T 2
#define bar_lines(r) ((r) >= 2 && (r) <= GFX_CH - 3 && !((r) & 1))
#define BOX_B (GFX_CH - 3)
#elif CGA_BAR == 2
#define BAR_SEP 7
#define BOX_T 1
#if defined(GFX_MONO)
#define BOX_B 5                         /* (ALCI) clear of the line under the bar */
#endif
static const unsigned char bar_one[8] = {0, 1, 0, 1, 0, 1, 0, 0};
#define bar_lines(r) bar_one[r]
#else
#define BAR_SEP 6
#define BOX_T 1
static const unsigned char bar_one[8] = {0, 0, 1, 0, 1, 0, 0, 0};
#define bar_lines(r) bar_one[r]
#endif
#ifndef BOX_B
#define BOX_B (GFX_CH - 2)
#endif
static unsigned char gabove;            /* pixel rows of the bar above the title row */
#if defined(GFX_TANDY) || defined(GFX_EGA) || defined(GFX_VGA)
#define PL16 1                          /* 16 colours composed in four bit planes */
#endif

/*---------------------------------------------------------------------------*/
/* Low level: BIOS, ports, video memory */
static void
bios10(unsigned short ax, unsigned short bx)
{
  __asm__ volatile ("push %%bp\n\tint $0x10\n\tpop %%bp"
                    : "+a" (ax), "+b" (bx)
                    : : "cx", "dx", "si", "di", "memory", "cc");
}
static void
outb(unsigned short port, unsigned char v)
{
  /* "memory": video memory writes must not move across a register write */
  /* (v as a word: ia16-gcc may put a byte operand of "a" in AH) */
  __asm__ volatile ("outb %%al,%%dx" : : "a" ((unsigned short)v), "d" (port) : "memory");
}
#if defined(GFX_EGA) || defined(GFX_VGA)
/* index in the low byte, data in the high byte: both registers at once */
static void
outw(unsigned short port, unsigned short v)
{
  __asm__ volatile ("outw %%ax,%%dx" : : "a" (v), "d" (port) : "memory");
}
#endif

/* cells not to write (ctk_gfx_skip): a window just moved while the icons
   round it are drawn again, or its title bar, copied with it, while the
   frame is drawn; x1 .. x2 - 1, y1 .. y2 - 1, empty most of the time */
static unsigned char skx1, skx2, sky1, sky2;
#define SKIP(cx, cy) ((cx) >= skx1 && (cx) < skx2 && (cy) >= sky1 && (cy) < sky2)

/* (ALCI) cells the desktop is not cleared in (ctk_draw_clear) because an
   icon or a window is drawn whole over them right after: what was there
   stays until then, instead of a blank (ctk_gfx_hold_*); a bit a cell */
#define KEEPW ((SW + 7) / 8)
static unsigned char keepm[SH][KEEPW], keep_any;
#define KEPT(cx, cy) (keepm[cy][(cx) >> 3] & (0x80 >> ((cx) & 7)))
/* the runs of cells of row cy not kept, worked out once a row: start,
   end pairs in krun, nkrun of them; 0xff: none kept, the whole row */
static unsigned char krun[SW + 1], nkrun, krow = 0xff;
static unsigned char khold1, khold2 = SH;   /* the rows being cleared */
static unsigned char
keep_runs(unsigned char cy)
{
  const unsigned char *m = keepm[cy];
  unsigned char i, any = 0, x, in = 0;
  krow = cy;
  for(i = 0; i < KEEPW; ++i) {
    any |= m[i];
  }
  if(!any) {
    return nkrun = 0xff;
  }
  /* a byte at a time: 0 and ff whole, the others bit by bit */
  nkrun = 0;
  for(i = 0, x = 0; i < KEEPW; ++i) {
    unsigned char v = m[i], bit;
    if(v == 0 || v == 0xff) {
      if(!v != in) {                    /* a run starts (v 0) or ends */
        if(in) {
          krun[2 * nkrun + 1] = x;
          ++nkrun;
        } else {
          krun[2 * nkrun] = x;
        }
        in = !v;
      }
      x += 8;
      continue;
    }
    for(bit = 0x80; bit; bit >>= 1, ++x) {
      if(!(v & bit) != in) {
        if(in) {
          krun[2 * nkrun + 1] = x;
          ++nkrun;
        } else {
          krun[2 * nkrun] = x;
        }
        in = !in;
      }
    }
  }
  if(x > SW) {
    x = SW;
  }
  if(in && krun[2 * nkrun] < x) {
    krun[2 * nkrun + 1] = x;
    ++nkrun;
  }
  return nkrun;
}
#define KRUNS(cy) ((cy) == krow ? nkrun : keep_runs(cy))
#define KEPT_RUNS(cy, a, b, ...) do { \
    unsigned char kn_ = KRUNS(cy), ki_; \
    for(ki_ = 0; ki_ < kn_; ++ki_) { \
      unsigned char a = krun[2 * ki_], b = krun[2 * ki_ + 1]; \
      __VA_ARGS__; \
    } \
  } while(0)

/* (ALCI) The bar at the bottom: CTK keeps its menu bar on row 0, and the
   screen shows logical row 0 on the last row and rows 1.. from the top.
   PCY maps a cell row, PY a pixel row; DESK_END is the row after the
   desktop (the status bar's, or the screen's end). */
unsigned char ctk_gfx_bar = 1;
#define PCY(cy) (ctk_gfx_bar ? ((cy) ? (cy) - 1 : SH - 1) : (cy))
#define PY(Y) (ctk_gfx_bar ? ((Y) >= CH ? (Y) - CH : (Y) + (SH - 1) * CH) : (Y))
#define DESK_END (ctk_gfx_bar ? SH : SH - 1)

#if defined(GFX_CGA) || defined(GFX_CGA4) || defined(GFX_ATT) || defined(GFX_TANDY)
#define VRAM ((unsigned char __far *)0xB8000000UL)
#elif defined(GFX_HERC)
#define VRAM ((unsigned char __far *)0xB0000000UL)
#else
#define VRAM ((volatile unsigned char __far *)0xA0000000UL)
#endif

/* The cell being composed: one colour index per pixel */
static unsigned char pix[CH][8];

#if defined(MONO)
/* Two colours: cells are also kept as bytes, one per row, 1 = ink, so that
   the frequent cells (desktop, text, buttons) skip the pixel buffer */
static unsigned char mb[CH];
#if defined(GFX_INVERT)
#define INK(v) (v)                      /* ink lit, paper dark */
#else
#define INK(v) (~(v))                   /* black ink on white */
#endif

static void
blit_bytes(unsigned char cx, unsigned char cy, const unsigned char *b)
{
  unsigned char __far *p;
  if(SKIP(cx, cy)) {
    return;
  }
  if(cx >= SW || cy >= SH) {
    return;
  }
  cy = PCY(cy);
#if defined(GFX_LCD)
  /* a pixel set is dark on the LCD: the bytes as they are */
  p = VRAM + (unsigned short)cy * 320 + cx;
  p[0]      = b[0];
  p[0x2000] = b[1];
  p[80]     = b[2];
  p[0x2050] = b[3];
  p[160]    = b[4];
  p[0x20a0] = b[5];
  p[240]    = b[6];
  p[0x20f0] = b[7];
#elif defined(GFX_CGA)
  p = VRAM + (unsigned short)cy * 320 + cx;
  p[0]      = ~b[0];
  p[0x2000] = ~b[1];
  p[80]     = ~b[2];
  p[0x2050] = ~b[3];
  p[160]    = ~b[4];
  p[0x20a0] = ~b[5];
  p[240]    = ~b[6];
  p[0x20f0] = ~b[7];
#elif defined(GFX_HERC)
  /* four banks of 8K: pixel row Y is in bank Y & 3, line Y >> 2 of 90
     bytes; a cell row of 14 starts on a line in bank 0 or bank 2 */
  {
    unsigned short Y0 = (unsigned short)cy * CH;
    p = VRAM + (Y0 >> 2) * 90 + cx;
    if(Y0 & 2) {
      p[0x4000] = b[0];
      p[0x6000] = b[1];
      p[0x005a] = b[2];
      p[0x205a] = b[3];
      p[0x405a] = b[4];
      p[0x605a] = b[5];
      p[0x00b4] = b[6];
      p[0x20b4] = b[7];
      p[0x40b4] = b[8];
      p[0x60b4] = b[9];
      p[0x010e] = b[10];
      p[0x210e] = b[11];
      p[0x410e] = b[12];
      p[0x610e] = b[13];
    } else {
      p[0x0000] = b[0];
      p[0x2000] = b[1];
      p[0x4000] = b[2];
      p[0x6000] = b[3];
      p[0x005a] = b[4];
      p[0x205a] = b[5];
      p[0x405a] = b[6];
      p[0x605a] = b[7];
      p[0x00b4] = b[8];
      p[0x20b4] = b[9];
      p[0x40b4] = b[10];
      p[0x60b4] = b[11];
      p[0x010e] = b[12];
      p[0x210e] = b[13];
    }
  }
#elif defined(GFX_ATT)
  /* four banks of 8K: pixel row Y in bank Y & 3, line Y >> 2 of 80 bytes;
     cell rows of 16 start in bank 0 */
  p = VRAM + (unsigned short)cy * (4 * 80) + cx;
    p[0x0000] = ~b[0];
    p[0x2000] = ~b[1];
    p[0x4000] = ~b[2];
    p[0x6000] = ~b[3];
    p[0x0050] = ~b[4];
    p[0x2050] = ~b[5];
    p[0x4050] = ~b[6];
    p[0x6050] = ~b[7];
    p[0x00a0] = ~b[8];
    p[0x20a0] = ~b[9];
    p[0x40a0] = ~b[10];
    p[0x60a0] = ~b[11];
    p[0x00f0] = ~b[12];
    p[0x20f0] = ~b[13];
    p[0x40f0] = ~b[14];
    p[0x60f0] = ~b[15];
#else
  /* EGA and VGA, one plane or all planes alike: rows of 80 bytes */
  p = VRAM + (unsigned short)cy * (CH * 80) + cx;
  p[0] = ~b[0];
  p[80] = ~b[1];
  p[160] = ~b[2];
  p[240] = ~b[3];
  p[320] = ~b[4];
  p[400] = ~b[5];
  p[480] = ~b[6];
  p[560] = ~b[7];
  p[640] = ~b[8];
  p[720] = ~b[9];
  p[800] = ~b[10];
  p[880] = ~b[11];
  p[960] = ~b[12];
  p[1040] = ~b[13];
#if CH == 16
  p[1120] = ~b[14];
  p[1200] = ~b[15];
#endif
#endif
}
/* the pixel buffer packed into mb; (ALCI) in assembly: NEG sets the carry for a pixel that is not paper
   (C_PAPER is 0), RCL shifts it in; the first pixel ends in bit 7. Three
   times faster than the C loop, 1.4 times the C unrolled (langbench). */
static void
pack(void)
{
  unsigned short n = CH, si = (unsigned short)pix, di = (unsigned short)mb;
  __asm__ volatile ("push %%es\n\tpush %%ds\n\tpop %%es\n\tcld\n"
                    "1:\tlodsb\n\tneg %%al\n\trcl $1,%%ah\n\t"
                    "lodsb\n\tneg %%al\n\trcl $1,%%ah\n\t"
                    "lodsb\n\tneg %%al\n\trcl $1,%%ah\n\t"
                    "lodsb\n\tneg %%al\n\trcl $1,%%ah\n\t"
                    "lodsb\n\tneg %%al\n\trcl $1,%%ah\n\t"
                    "lodsb\n\tneg %%al\n\trcl $1,%%ah\n\t"
                    "lodsb\n\tneg %%al\n\trcl $1,%%ah\n\t"
                    "lodsb\n\tneg %%al\n\trcl $1,%%ah\n\t"
                    "mov %%ah,%%al\n\tstosb\n\tloop 1b\n\tpop %%es"
                    : "+S" (si), "+D" (di), "+c" (n)
                    : : "ax", "memory", "cc");
}
#define blit_again(cx, cy) blit_bytes(cx, cy, mb)
#elif defined(GFX_CGA4)
/* four colours: the last cell written, packed, 2 bytes a row */
static unsigned char cb4[16];
static void
write4(unsigned char cx, unsigned char cy)
{
  unsigned char r;
  unsigned char __far *p;
  if(SKIP(cx, cy)) {
    return;
  }
  if(cx >= SW || cy >= SH) {
    return;
  }
  cy = PCY(cy);
  p = VRAM + (unsigned short)cy * 320 + cx * 2;
  (void)r;
#if defined(GFX_TANDY4)
  /* four banks of 8K, lines of 160 bytes; two bytes for eight pixels: the
     low bit of each, then the high bit */
  p[0] = cb4[0];        p[1] = cb4[1];
  p[0x2000] = cb4[2];   p[0x2001] = cb4[3];
  p[0x4000] = cb4[4];   p[0x4001] = cb4[5];
  p[0x6000] = cb4[6];   p[0x6001] = cb4[7];
  p[160] = cb4[8];      p[161] = cb4[9];
  p[0x20a0] = cb4[10];  p[0x20a1] = cb4[11];
  p[0x40a0] = cb4[12];  p[0x40a1] = cb4[13];
  p[0x60a0] = cb4[14];  p[0x60a1] = cb4[15];
  return;
#endif
  p[0] = cb4[0];        p[1] = cb4[1];
  p[0x2000] = cb4[2];   p[0x2001] = cb4[3];
  p[80] = cb4[4];       p[81] = cb4[5];
  p[0x2050] = cb4[6];   p[0x2051] = cb4[7];
  p[160] = cb4[8];      p[161] = cb4[9];
  p[0x20a0] = cb4[10];  p[0x20a1] = cb4[11];
  p[240] = cb4[12];     p[241] = cb4[13];
  p[0x20f0] = cb4[14];  p[0x20f1] = cb4[15];
}
#define blit_again(cx, cy) write4(cx, cy)
/* Cells composed as two bit planes a row (bit 1 and bit 0 of the colour,
   most significant bit = leftmost pixel), then spread into the 2-bit
   pixels of cb4: a byte operation does eight pixels */
static unsigned char P1[8], P0[8];
#define FILL(m, c) do { unsigned char m_ = (m); \
    p1 = ((c) & 2) ? (p1 | m_) : (p1 & ~m_); \
    p0 = ((c) & 1) ? (p0 | m_) : (p0 & ~m_); } while(0)
/* the planes into the 2-bit pixels of cb4 */
/* A byte of a plane spread over the even bits of a word, its two bytes
   swapped so that a word store puts the left pixels first. Spread bits
   stay inside their byte when shifted by one, so the same table serves the
   high plane, shifted. */
static const unsigned short spread16[256] = {
  0x0000, 0x0100, 0x0400, 0x0500, 0x1000, 0x1100, 0x1400, 0x1500,
  0x4000, 0x4100, 0x4400, 0x4500, 0x5000, 0x5100, 0x5400, 0x5500,
  0x0001, 0x0101, 0x0401, 0x0501, 0x1001, 0x1101, 0x1401, 0x1501,
  0x4001, 0x4101, 0x4401, 0x4501, 0x5001, 0x5101, 0x5401, 0x5501,
  0x0004, 0x0104, 0x0404, 0x0504, 0x1004, 0x1104, 0x1404, 0x1504,
  0x4004, 0x4104, 0x4404, 0x4504, 0x5004, 0x5104, 0x5404, 0x5504,
  0x0005, 0x0105, 0x0405, 0x0505, 0x1005, 0x1105, 0x1405, 0x1505,
  0x4005, 0x4105, 0x4405, 0x4505, 0x5005, 0x5105, 0x5405, 0x5505,
  0x0010, 0x0110, 0x0410, 0x0510, 0x1010, 0x1110, 0x1410, 0x1510,
  0x4010, 0x4110, 0x4410, 0x4510, 0x5010, 0x5110, 0x5410, 0x5510,
  0x0011, 0x0111, 0x0411, 0x0511, 0x1011, 0x1111, 0x1411, 0x1511,
  0x4011, 0x4111, 0x4411, 0x4511, 0x5011, 0x5111, 0x5411, 0x5511,
  0x0014, 0x0114, 0x0414, 0x0514, 0x1014, 0x1114, 0x1414, 0x1514,
  0x4014, 0x4114, 0x4414, 0x4514, 0x5014, 0x5114, 0x5414, 0x5514,
  0x0015, 0x0115, 0x0415, 0x0515, 0x1015, 0x1115, 0x1415, 0x1515,
  0x4015, 0x4115, 0x4415, 0x4515, 0x5015, 0x5115, 0x5415, 0x5515,
  0x0040, 0x0140, 0x0440, 0x0540, 0x1040, 0x1140, 0x1440, 0x1540,
  0x4040, 0x4140, 0x4440, 0x4540, 0x5040, 0x5140, 0x5440, 0x5540,
  0x0041, 0x0141, 0x0441, 0x0541, 0x1041, 0x1141, 0x1441, 0x1541,
  0x4041, 0x4141, 0x4441, 0x4541, 0x5041, 0x5141, 0x5441, 0x5541,
  0x0044, 0x0144, 0x0444, 0x0544, 0x1044, 0x1144, 0x1444, 0x1544,
  0x4044, 0x4144, 0x4444, 0x4544, 0x5044, 0x5144, 0x5444, 0x5544,
  0x0045, 0x0145, 0x0445, 0x0545, 0x1045, 0x1145, 0x1445, 0x1545,
  0x4045, 0x4145, 0x4445, 0x4545, 0x5045, 0x5145, 0x5445, 0x5545,
  0x0050, 0x0150, 0x0450, 0x0550, 0x1050, 0x1150, 0x1450, 0x1550,
  0x4050, 0x4150, 0x4450, 0x4550, 0x5050, 0x5150, 0x5450, 0x5550,
  0x0051, 0x0151, 0x0451, 0x0551, 0x1051, 0x1151, 0x1451, 0x1551,
  0x4051, 0x4151, 0x4451, 0x4551, 0x5051, 0x5151, 0x5451, 0x5551,
  0x0054, 0x0154, 0x0454, 0x0554, 0x1054, 0x1154, 0x1454, 0x1554,
  0x4054, 0x4154, 0x4454, 0x4554, 0x5054, 0x5154, 0x5454, 0x5554,
  0x0055, 0x0155, 0x0455, 0x0555, 0x1055, 0x1155, 0x1455, 0x1555,
  0x4055, 0x4155, 0x4455, 0x4555, 0x5055, 0x5155, 0x5455, 0x5555
};
#define PLANE_ROW(r) ((unsigned short *)cb4)[r] = \
  (spread16[P1[r]] << 1) | spread16[P0[r]]
static void
planes4(void)
{
#if defined(GFX_TANDY4)
  unsigned char r;
  for(r = 0; r < 8; ++r) {
    cb4[2 * r] = P0[r];                 /* video memory keeps the planes */
    cb4[2 * r + 1] = P1[r];
  }
  return;
#endif
  PLANE_ROW(0); PLANE_ROW(1); PLANE_ROW(2); PLANE_ROW(3);
  PLANE_ROW(4); PLANE_ROW(5); PLANE_ROW(6); PLANE_ROW(7);
}
#define blit_planes(cx, cy) do { planes4(); write4(cx, cy); } while(0)
#elif defined(GFX_TANDY)
/* 16 colours: cells composed as four bit planes a row (most significant
   bit = leftmost pixel), filled by masks, then packed into the 4-bit
   pixels of cb4 (4 bytes a row, left pixel in the high nibble) by tables */
static unsigned char cb4[32];
static unsigned char P0[8], P1[8], P2[8], P3[8];
#define FILL16(m, c) do { unsigned char m_ = (m); \
    q0 = ((c) & 1) ? (q0 | m_) : (q0 & ~m_); \
    q1 = ((c) & 2) ? (q1 | m_) : (q1 & ~m_); \
    q2 = ((c) & 4) ? (q2 | m_) : (q2 & ~m_); \
    q3 = ((c) & 8) ? (q3 | m_) : (q3 & ~m_); } while(0)
static void
write4(unsigned char cx, unsigned char cy)
{
  /* four banks of 8K, pixel row Y in bank Y & 3, line Y >> 2 of 160 bytes */
  unsigned short __far *p = (unsigned short __far *)(VRAM + (unsigned short)PCY(cy) * 320 + cx * 4);
  const unsigned short *s = (const unsigned short *)cb4;
  if(SKIP(cx, cy)) {
    return;
  }
  if(cx >= SW || cy >= SH) {
    return;
  }
  p[0] = s[0];          p[1] = s[1];
  p[0x1000] = s[2];     p[0x1001] = s[3];
  p[0x2000] = s[4];     p[0x2001] = s[5];
  p[0x3000] = s[6];     p[0x3001] = s[7];
  p[80] = s[8];         p[81] = s[9];
  p[0x1050] = s[10];    p[0x1051] = s[11];
  p[0x2050] = s[12];    p[0x2051] = s[13];
  p[0x3050] = s[14];    p[0x3051] = s[15];
}
#define blit_again(cx, cy) write4(cx, cy)
/* a plane byte spread over the nibbles: pixels 0-3 and pixels 4-7, as the
   two words of a row */
static const unsigned short nib_hi[256] = {
  0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000,
  0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000,
  0x0100, 0x0100, 0x0100, 0x0100, 0x0100, 0x0100, 0x0100, 0x0100,
  0x0100, 0x0100, 0x0100, 0x0100, 0x0100, 0x0100, 0x0100, 0x0100,
  0x1000, 0x1000, 0x1000, 0x1000, 0x1000, 0x1000, 0x1000, 0x1000,
  0x1000, 0x1000, 0x1000, 0x1000, 0x1000, 0x1000, 0x1000, 0x1000,
  0x1100, 0x1100, 0x1100, 0x1100, 0x1100, 0x1100, 0x1100, 0x1100,
  0x1100, 0x1100, 0x1100, 0x1100, 0x1100, 0x1100, 0x1100, 0x1100,
  0x0001, 0x0001, 0x0001, 0x0001, 0x0001, 0x0001, 0x0001, 0x0001,
  0x0001, 0x0001, 0x0001, 0x0001, 0x0001, 0x0001, 0x0001, 0x0001,
  0x0101, 0x0101, 0x0101, 0x0101, 0x0101, 0x0101, 0x0101, 0x0101,
  0x0101, 0x0101, 0x0101, 0x0101, 0x0101, 0x0101, 0x0101, 0x0101,
  0x1001, 0x1001, 0x1001, 0x1001, 0x1001, 0x1001, 0x1001, 0x1001,
  0x1001, 0x1001, 0x1001, 0x1001, 0x1001, 0x1001, 0x1001, 0x1001,
  0x1101, 0x1101, 0x1101, 0x1101, 0x1101, 0x1101, 0x1101, 0x1101,
  0x1101, 0x1101, 0x1101, 0x1101, 0x1101, 0x1101, 0x1101, 0x1101,
  0x0010, 0x0010, 0x0010, 0x0010, 0x0010, 0x0010, 0x0010, 0x0010,
  0x0010, 0x0010, 0x0010, 0x0010, 0x0010, 0x0010, 0x0010, 0x0010,
  0x0110, 0x0110, 0x0110, 0x0110, 0x0110, 0x0110, 0x0110, 0x0110,
  0x0110, 0x0110, 0x0110, 0x0110, 0x0110, 0x0110, 0x0110, 0x0110,
  0x1010, 0x1010, 0x1010, 0x1010, 0x1010, 0x1010, 0x1010, 0x1010,
  0x1010, 0x1010, 0x1010, 0x1010, 0x1010, 0x1010, 0x1010, 0x1010,
  0x1110, 0x1110, 0x1110, 0x1110, 0x1110, 0x1110, 0x1110, 0x1110,
  0x1110, 0x1110, 0x1110, 0x1110, 0x1110, 0x1110, 0x1110, 0x1110,
  0x0011, 0x0011, 0x0011, 0x0011, 0x0011, 0x0011, 0x0011, 0x0011,
  0x0011, 0x0011, 0x0011, 0x0011, 0x0011, 0x0011, 0x0011, 0x0011,
  0x0111, 0x0111, 0x0111, 0x0111, 0x0111, 0x0111, 0x0111, 0x0111,
  0x0111, 0x0111, 0x0111, 0x0111, 0x0111, 0x0111, 0x0111, 0x0111,
  0x1011, 0x1011, 0x1011, 0x1011, 0x1011, 0x1011, 0x1011, 0x1011,
  0x1011, 0x1011, 0x1011, 0x1011, 0x1011, 0x1011, 0x1011, 0x1011,
  0x1111, 0x1111, 0x1111, 0x1111, 0x1111, 0x1111, 0x1111, 0x1111,
  0x1111, 0x1111, 0x1111, 0x1111, 0x1111, 0x1111, 0x1111, 0x1111
};
static const unsigned short nib_lo[256] = {
  0x0000, 0x0100, 0x1000, 0x1100, 0x0001, 0x0101, 0x1001, 0x1101,
  0x0010, 0x0110, 0x1010, 0x1110, 0x0011, 0x0111, 0x1011, 0x1111,
  0x0000, 0x0100, 0x1000, 0x1100, 0x0001, 0x0101, 0x1001, 0x1101,
  0x0010, 0x0110, 0x1010, 0x1110, 0x0011, 0x0111, 0x1011, 0x1111,
  0x0000, 0x0100, 0x1000, 0x1100, 0x0001, 0x0101, 0x1001, 0x1101,
  0x0010, 0x0110, 0x1010, 0x1110, 0x0011, 0x0111, 0x1011, 0x1111,
  0x0000, 0x0100, 0x1000, 0x1100, 0x0001, 0x0101, 0x1001, 0x1101,
  0x0010, 0x0110, 0x1010, 0x1110, 0x0011, 0x0111, 0x1011, 0x1111,
  0x0000, 0x0100, 0x1000, 0x1100, 0x0001, 0x0101, 0x1001, 0x1101,
  0x0010, 0x0110, 0x1010, 0x1110, 0x0011, 0x0111, 0x1011, 0x1111,
  0x0000, 0x0100, 0x1000, 0x1100, 0x0001, 0x0101, 0x1001, 0x1101,
  0x0010, 0x0110, 0x1010, 0x1110, 0x0011, 0x0111, 0x1011, 0x1111,
  0x0000, 0x0100, 0x1000, 0x1100, 0x0001, 0x0101, 0x1001, 0x1101,
  0x0010, 0x0110, 0x1010, 0x1110, 0x0011, 0x0111, 0x1011, 0x1111,
  0x0000, 0x0100, 0x1000, 0x1100, 0x0001, 0x0101, 0x1001, 0x1101,
  0x0010, 0x0110, 0x1010, 0x1110, 0x0011, 0x0111, 0x1011, 0x1111,
  0x0000, 0x0100, 0x1000, 0x1100, 0x0001, 0x0101, 0x1001, 0x1101,
  0x0010, 0x0110, 0x1010, 0x1110, 0x0011, 0x0111, 0x1011, 0x1111,
  0x0000, 0x0100, 0x1000, 0x1100, 0x0001, 0x0101, 0x1001, 0x1101,
  0x0010, 0x0110, 0x1010, 0x1110, 0x0011, 0x0111, 0x1011, 0x1111,
  0x0000, 0x0100, 0x1000, 0x1100, 0x0001, 0x0101, 0x1001, 0x1101,
  0x0010, 0x0110, 0x1010, 0x1110, 0x0011, 0x0111, 0x1011, 0x1111,
  0x0000, 0x0100, 0x1000, 0x1100, 0x0001, 0x0101, 0x1001, 0x1101,
  0x0010, 0x0110, 0x1010, 0x1110, 0x0011, 0x0111, 0x1011, 0x1111,
  0x0000, 0x0100, 0x1000, 0x1100, 0x0001, 0x0101, 0x1001, 0x1101,
  0x0010, 0x0110, 0x1010, 0x1110, 0x0011, 0x0111, 0x1011, 0x1111,
  0x0000, 0x0100, 0x1000, 0x1100, 0x0001, 0x0101, 0x1001, 0x1101,
  0x0010, 0x0110, 0x1010, 0x1110, 0x0011, 0x0111, 0x1011, 0x1111,
  0x0000, 0x0100, 0x1000, 0x1100, 0x0001, 0x0101, 0x1001, 0x1101,
  0x0010, 0x0110, 0x1010, 0x1110, 0x0011, 0x0111, 0x1011, 0x1111,
  0x0000, 0x0100, 0x1000, 0x1100, 0x0001, 0x0101, 0x1001, 0x1101,
  0x0010, 0x0110, 0x1010, 0x1110, 0x0011, 0x0111, 0x1011, 0x1111
};
static void
planes4(void)
{
  unsigned char r;
  unsigned short *o = (unsigned short *)cb4;
  for(r = 0; r < 8; ++r) {
    unsigned char a = P0[r], b = P1[r], c = P2[r], d = P3[r];
    *o++ = nib_hi[a] | (nib_hi[b] << 1) | (nib_hi[c] << 2) | (nib_hi[d] << 3);
    *o++ = nib_lo[a] | (nib_lo[b] << 1) | (nib_lo[c] << 2) | (nib_lo[d] << 3);
  }
}
#define blit_planes(cx, cy) do { planes4(); write4(cx, cy); } while(0)
#elif defined(GFX_EGA) || defined(GFX_VGA)
/* 16 colours on EGA and VGA: cells composed as four bit planes a row
   (most significant bit = leftmost pixel), as the video memory keeps them,
   and written a plane at a time (map mask, write mode 0) */
static unsigned char cb4[4 * CH];
#define P0 (cb4)
#define P1 (cb4 + CH)
#define P2 (cb4 + 2 * CH)
#define P3 (cb4 + 3 * CH)
#define FILL16(m, c) do { unsigned char m_ = (m); \
    q0 = ((c) & 1) ? (q0 | m_) : (q0 & ~m_); \
    q1 = ((c) & 2) ? (q1 | m_) : (q1 & ~m_); \
    q2 = ((c) & 4) ? (q2 | m_) : (q2 & ~m_); \
    q3 = ((c) & 8) ? (q3 | m_) : (q3 & ~m_); } while(0)
#define PLANE_ROWS(p, s) do { \
    p[0] = s[0]; p[80] = s[1]; p[160] = s[2]; p[240] = s[3]; \
    p[320] = s[4]; p[400] = s[5]; p[480] = s[6]; p[560] = s[7]; \
    p[640] = s[8]; p[720] = s[9]; p[800] = s[10]; p[880] = s[11]; \
    p[960] = s[12]; p[1040] = s[13]; \
    if(CH == 16) { p[1120] = s[14]; p[1200] = s[15]; } } while(0)
static void
write4(unsigned char cx, unsigned char cy)
{
  /* the sequencer index stays on the map mask (2): one OUT a plane, then
     the CH bytes of the plane down the cell, a movsb and a step of a line
     each */
  unsigned short off = (unsigned short)PCY(cy) * (CH * 80) + cx;
  const unsigned char *src = cb4;
  if(SKIP(cx, cy)) {
    return;
  }
  if(cx >= SW || cy >= SH) {
    return;
  }
  __asm__ volatile ("push %%es\n\t"
                    "mov $0xa000,%%ax\n\tmov %%ax,%%es\n\t"
                    "mov $0x3c5,%%dx\n\tcld\n\t"
                    "mov $1,%%al\n\tout %%al,%%dx\n\tmov %%bx,%%di\n\t"
                    ".rept %c[ch]\n\tmovsb\n\tadd $79,%%di\n\t.endr\n\t"
                    "mov $2,%%al\n\tout %%al,%%dx\n\tmov %%bx,%%di\n\t"
                    ".rept %c[ch]\n\tmovsb\n\tadd $79,%%di\n\t.endr\n\t"
                    "mov $4,%%al\n\tout %%al,%%dx\n\tmov %%bx,%%di\n\t"
                    ".rept %c[ch]\n\tmovsb\n\tadd $79,%%di\n\t.endr\n\t"
                    "mov $8,%%al\n\tout %%al,%%dx\n\tmov %%bx,%%di\n\t"
                    ".rept %c[ch]\n\tmovsb\n\tadd $79,%%di\n\t.endr\n\t"
                    "mov $15,%%al\n\tout %%al,%%dx\n\t"
                    "pop %%es"
                    : "+S" (src)
                    : "b" (off), [ch] "i" (CH)
                    : "ax", "dx", "di", "memory", "cc");
}
#define blit_again(cx, cy) write4(cx, cy)
#define planes4() do { } while(0)
/* n bytes of v from offset off of the video segment, in the planes enabled */
static void vset(unsigned short off, unsigned char v, unsigned short n);
/* a pixel row of n cells, the four plane bytes q the same in every cell:
   planes all on or all off by set/reset, the others a pass for each
   different byte */
static void
vrow(unsigned short off, const unsigned char *q, unsigned short n)
{
  unsigned char k, e = 0, sr = 0, done;
  for(k = 0; k < 4; ++k) {
    if(q[k] == 0 || q[k] == 0xff) {
      e |= 1 << k;
      if(q[k]) {
        sr |= 1 << k;
      }
    }
  }
  outw(0x3ce, (unsigned short)sr << 8);          /* set/reset */
  outw(0x3ce, ((unsigned short)e << 8) | 1);     /* enable set/reset */
  done = e;
  if(e == 0x0f) {
    vset(off, 0, n);
  }
  for(k = 0; k < 4; ++k) {
    if(!(done & (1 << k))) {
      unsigned char j, m = 1 << k;
      for(j = k + 1; j < 4; ++j) {
        if(!(done & (1 << j)) && q[j] == q[k]) {
          m |= 1 << j;
        }
      }
      outb(0x3c5, m | e);               /* the set/reset planes come along */
      vset(off, q[k], n);
      done |= m;
      e = 0;
    }
  }
  outw(0x3ce, 1);
  outb(0x3c5, 0x0f);
}
/* rows pixel rows from offset off, each step bytes after the one before,
   as vrow draws one: for a block of the desktop */
static void vset_rows(unsigned short off, unsigned char v, unsigned short n,
                      unsigned short rows, unsigned short step);
static void
vrows(unsigned short off, const unsigned char *q, unsigned short n,
      unsigned short rows, unsigned short step)
{
  unsigned char k, e = 0, sr = 0, done;
  for(k = 0; k < 4; ++k) {
    if(q[k] == 0 || q[k] == 0xff) {
      e |= 1 << k;
      if(q[k]) {
        sr |= 1 << k;
      }
    }
  }
  outw(0x3ce, (unsigned short)sr << 8);
  outw(0x3ce, ((unsigned short)e << 8) | 1);
  done = e;
  if(e == 0x0f) {
    vset_rows(off, 0, n, rows, step);
  }
  for(k = 0; k < 4; ++k) {
    if(!(done & (1 << k))) {
      unsigned char j, m = 1 << k;
      for(j = k + 1; j < 4; ++j) {
        if(!(done & (1 << j)) && q[j] == q[k]) {
          m |= 1 << j;
        }
      }
      outb(0x3c5, m | e);
      vset_rows(off, q[k], n, rows, step);
      done |= m;
      e = 0;
    }
  }
  outw(0x3ce, 1);
  outb(0x3c5, 0x0f);
}
static void
vset_rows(unsigned short off, unsigned char v, unsigned short n,
          unsigned short rows, unsigned short step)
{
  if(rows == 0) {
    return;
  }
  step -= n;
  __asm__ volatile ("push %%es\n\tpush %%ax\n\tmov $0xa000,%%ax\n\t"
                    "mov %%ax,%%es\n\tpop %%ax\n\tcld\n"
                    "1:\tmov %%bx,%%cx\n\trep stosb\n\tadd %%si,%%di\n\t"
                    "dec %%dx\n\tjnz 1b\n\tpop %%es"
                    : "+D" (off), "+d" (rows)
                    : "a" ((unsigned short)v), "b" (n), "S" (step)
                    : "cx", "memory", "cc");
}
static void
vset(unsigned short off, unsigned char v, unsigned short n)
{
  __asm__ volatile ("push %%es\n\tmov %%dx,%%es\n\tcld\n\trep stosb\n\tpop %%es"
                    : "+D" (off), "+c" (n)
                    : "a" ((unsigned short)v), "d" (0xa000)
                    : "memory", "cc");
}
#define blit_planes(cx, cy) write4(cx, cy)
#else
#define blit_again(cx, cy) blit(cx, cy)
#endif

static void
blit(unsigned char cx, unsigned char cy)
{
  unsigned char r, c;
  if(SKIP(cx, cy)) {
    return;
  }
  if(cx >= SW || cy >= SH) {
    return;
  }
#if defined(MONO)
  (void)r; (void)c;
  pack();
  blit_bytes(cx, cy, mb);
#elif defined(GFX_TANDY4)
  for(r = 0; r < 8; ++r) {
    unsigned char lo = 0, hi = 0;
    for(c = 0; c < 8; ++c) {
      lo = (lo << 1) | (pix[r][c] & 1);
      hi = (hi << 1) | (pix[r][c] >> 1);
    }
    cb4[2 * r] = lo;
    cb4[2 * r + 1] = hi;
  }
  write4(cx, cy);
#elif defined(GFX_CGA4)
  for(r = 0; r < 8; ++r) {
    const unsigned char *q = pix[r];
    cb4[2 * r] = (q[0] << 6) | (q[1] << 4) | (q[2] << 2) | q[3];
    cb4[2 * r + 1] = (q[4] << 6) | (q[5] << 4) | (q[6] << 2) | q[7];
  }
  (void)c;
  write4(cx, cy);
#elif defined(GFX_TANDY)
  /* 4 bits a pixel, left pixel in the high nibble; four banks of 8K,
     pixel row Y in bank Y & 3, line Y >> 2 of 160 bytes */
  for(r = 0; r < 8; ++r) {
    const unsigned char *s = pix[r];
    unsigned char *o = cb4 + 4 * r;
    o[0] = (s[0] << 4) | s[1];
    o[1] = (s[2] << 4) | s[3];
    o[2] = (s[4] << 4) | s[5];
    o[3] = (s[6] << 4) | s[7];
  }
  (void)c;
  write4(cx, cy);
#elif defined(GFX_MCGA)
  {
    /* eight rows of eight bytes: four word moves and a step of a line */
    unsigned short off = (unsigned short)PCY(cy) * (8 * 320) + cx * 8;
    const unsigned char *src = pix[0];
    (void)r; (void)c;
    __asm__ volatile ("push %%es\n\tmov $0xa000,%%ax\n\tmov %%ax,%%es\n\tcld\n\t"
                      ".rept 8\n\tmovsw\n\tmovsw\n\tmovsw\n\tmovsw\n\tadd $312,%%di\n\t.endr\n\t"
                      "pop %%es"
                      : "+S" (src), "+D" (off)
                      : : "ax", "memory", "cc");
  }
#else
  /* EGA and VGA: the pixels into the four planes */
  for(r = 0; r < CH; ++r) {
    const unsigned char *s = pix[r];
    unsigned char q0 = 0, q1 = 0, q2 = 0, q3 = 0, m = 0x80;
    for(c = 0; c < 8; ++c, m >>= 1) {
      unsigned char v = s[c];
      if(v & 1) {
        q0 |= m;
      }
      if(v & 2) {
        q1 |= m;
      }
      if(v & 4) {
        q2 |= m;
      }
      if(v & 8) {
        q3 |= m;
      }
    }
    P0[r] = q0; P1[r] = q1; P2[r] = q2; P3[r] = q3;
  }
  write4(cx, cy);
#endif
}
/*---------------------------------------------------------------------------*/
/* Fonts: 8x8 for 8-pixel cells, the small bar font, the BIOS font otherwise */
#if CH > 8 && !defined(MONO)
static unsigned char bfont[96][CH];
static void
load_bios_font(void)
{
  unsigned short seg, off, bx = CH == 14 ? 0x0200 : 0x0600;
  unsigned char i, r;
  const unsigned char __far *f;
  /* (BX is an output too: a video BIOS may change it) */
  __asm__ volatile ("push %%bp\n\tpush %%es\n\tint $0x10\n\tmov %%es,%%ax\n\t"
                    "mov %%bp,%%dx\n\tpop %%es\n\tpop %%bp"
                    : "=a" (seg), "=d" (off), "+b" (bx)
                    : "a" (0x1130)
                    : "cx", "si", "di", "memory", "cc");
  f = (const unsigned char __far *)(((unsigned long)seg << 16) | off);
  for(i = 0; i < 96; ++i) {
    for(r = 0; r < CH; ++r) {
      bfont[i][r] = f[(unsigned short)(i + 32) * CH + r];
    }
  }
  /* 127: a folder (files.c), in place of the BIOS's house: a tab, then
     a box as high as the small letters */
  for(r = 0; r < CH; ++r) {
    unsigned char t = CH / 2 - 2, e = t + (CH > 14 ? 6 : 5);
    bfont[95][r] = r == t ? 0x70 : r == t + 1 || r == e ? 0xfe :
      r > t + 1 && r < e ? 0x82 : 0;
  }
}
#endif

static unsigned char barfont;   /* 1: bar text (small font on 8-pixel cells) */
/* (ALCI) two colours: the small font a row lower on the bar at the
   bottom, a free pixel row between it and the bar's line (its letters
   reach row 6, the bar's row 7 is free) */
#if defined(MONO) && CH == 8
static unsigned char cursy;             /* (the text cursor's row: below) */
#define BARLOW (barfont == 1 && ctk_gfx_bar && cursy == 0)
#else
#define BARLOW 0
#endif
/* (ALCI) a picture's cell drawn as a letter: code 0x80 is these rows */
static const unsigned char *bitrows;
/* (ALCI, D8) the part of a bitmap widget to draw (ctk_gfx_bitmap_part) */
static struct ctk_widget *part_w;
/* (ALCI, D8) a bitmap widget whose pixels are in rows, the whole width one
   row after the other (ctk_gfx_bitmap_rows), not cell after cell */
static struct ctk_widget *rows_w;
static unsigned char part_x1, part_y1, part_x2, part_y2, widget_alone;
static unsigned short part_r1, part_r2 = 0xffff;   /* (its pixel rows: ctk_gfx_bitmap_px) */

static const unsigned char *
glyph(unsigned char c)
{
  if(c == 0x80 && bitrows != NULL) {
    return bitrows;
  }
  if(c < 32 || c >= 128) {
    c = '?';
  }
#if CH > 8 && defined(MONO)
  /* tall cells on two colours: Clean Bold, one row lower in the bars */
  return font_tall[c - 32] + (barfont ? 0 : 1);
#elif CH > 8
  return bfont[c - 32];
#else
#if defined(MONO)
  /* two colours: the small Clean 6x6 font in the bars, as on the approved
     trial; the 8x8 font in the windows (four colours: 8x8 everywhere) */
  if(BARLOW) {
    /* a row lower (the font's rows 0 and 7 are empty) */
    static unsigned char low[8];
    memcpy(low + 1, font_bar[c - 32], 7);
    return low;
  }
  if(barfont) {
    return font_bar[c - 32];
  }
#elif defined(GFX_CGA4) && CGA4_BTN == 2
  if(barfont == 2) {
    return font_bar[c - 32];
  }
#endif
  return font8x8[c];
#endif
}
/*---------------------------------------------------------------------------*/
/* Composing a cell */
static unsigned char rowbg[CH];         /* background colour of each pixel row */
#if defined(GFX_EGA) || defined(GFX_VGA)
/* the text cell last composed: its row colours and colour, and as planes
   its background and the background xor the colour */
static unsigned char tc_bg[CH], tc_fg = 0xff, tc_bd[8 * CH];
#endif

static void
rows_solid(unsigned char col)
{
  memset(rowbg, col, CH);
}
/* Bar rows: top half and bottom half, a light first row on graded bars */
static void
rows_bar(unsigned char active)
{
  unsigned char r;
  for(r = 0; r < CH; ++r) {
#if defined(MONO)
    rowbg[r] = C_PAPER;
#elif defined(GFX_MCGA)
    rowbg[r] = (active ? C_BAR_A : C_BAR_I) + r;
#else
    rowbg[r] = r < CH / 2 ? (active ? C_BAR_AT : C_BAR_IT) : (active ? C_BAR_AB : C_BAR_IB);
#endif
  }
}
static void
pix_rows(void)
{
  unsigned char r;
  for(r = 0; r < CH; ++r) {
    memset(pix[r], rowbg[r], 8);
  }
}
static void
pix_glyph(unsigned char c, unsigned char fg)
{
  const unsigned char *g = glyph(c);
  unsigned char r, x, rows = CH;
  for(r = 0; r < rows; ++r) {
    unsigned char b = g[r];
    for(x = 0; x < 8; ++x) {
      if(b & (0x80 >> x)) {
        pix[r][x] = fg;
      }
    }
  }
}
static void
pix_hline(unsigned char r, unsigned char x0, unsigned char x1, unsigned char col)
{
  for(; x0 <= x1; ++x0) {
    pix[r][x0] = col;
  }
}
static void
pix_vline(unsigned char x, unsigned char r0, unsigned char r1, unsigned char col)
{
  for(; r0 <= r1; ++r0) {
    pix[r0][x] = col;
  }
}
/*---------------------------------------------------------------------------*/
/* Desktop */
#if defined(MONO)
#if defined(GFX_HERC)
/* Hercules: plain black by default; light dots on its narrow pixels read
   as a grey weave */
unsigned char ctk_cga_wallpaper = 3;
#else
unsigned char ctk_cga_wallpaper;
#endif
static const char * const wallpaper_names[4] = {"dots", "pairs", "slash", "none"};
static const unsigned char wallpapers[4][8] = {
  {0x00,0x00,0x10,0x00,0x00,0x00,0x01,0x00},
  {0x00,0x00,0x18,0x00,0x00,0x00,0x81,0x00},
  {0x00,0x10,0x20,0x00,0x00,0x01,0x02,0x00},
  {0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00}};
static const unsigned char *wall;
#else
unsigned char ctk_cga_wallpaper;
static const char * const wallpaper_names[1] = {"default"};
#endif

unsigned char
ctk_cga_wallpaper_find(const char *name)
{
  unsigned char i;
  for(i = 0; i < sizeof(wallpaper_names) / sizeof(wallpaper_names[0]); ++i) {
    if(strcmp(wallpaper_names[i], name) == 0) {
      return i;
    }
  }
  return 255;
}

/* x of the etched line beside the icon column, in pixels */
#define SEP_X ((SW - CTK_ICONX_FROM_RIGHT - (GFX_ICON_COLS - 1) * (CTK_ICONX_FROM_RIGHT + 4) - GFX_SEP_GAP) * 8 + 3)

static unsigned char desk_nosep;        /* 1: leave out the icon column line */
#if defined(GFX_MCGA)
/* the colour of each pixel row of the graded desktop, worked out at start:
   C_DESK + Y * DESK_STEPS / (SH * CH) */
static unsigned char mdesk[SH * CH];
static void
mdesk_init(void)
{
  unsigned short y;
  for(y = 0; y < SH * CH; ++y) {
    mdesk[y] = C_DESK + (unsigned char)(y * DESK_STEPS / (SH * CH));
  }
}
#endif
/* Y * 5 / (SH * CH), the band of the 16-colour desktop, without dividing:
   band k starts at the first Y with Y * 5 >= k * SH * CH */
#define DESK_B(k) (((k) * SH * CH + 4) / 5)
#define DESK_BAND(Y) ((Y) < DESK_B(2) ? ((Y) < DESK_B(1) ? 0 : 1) : \
  (Y) < DESK_B(3) ? 2 : (Y) < DESK_B(4) ? 3 : 4)

static unsigned char
desk(unsigned short X, unsigned short Y)
{
#if CH == 8 && !defined(MONO)
  if(Y == DESK_END * CH - 1) {
    return C_ETCH0;                     /* line over the status bar */
  }
#endif
  if(!desk_nosep && Y >= CH + CH / 2 && Y < DESK_END * CH - CH / 2) {
    if(X == SEP_X) {
#if defined(MONO)
      return C_INK;
#else
      return C_ETCH0;
#endif
    }
#if !defined(MONO)
    if(X == SEP_X + 1) {
      return C_ETCH1;
    }
#endif
  }
#if defined(MONO)
  return (wall[Y & 7] & (0x80 >> (X & 7))) ? C_INK : C_PAPER;
#elif defined(GFX_CGA4)
  return 0;
#elif defined(GFX_MCGA)
  return mdesk[Y];
#elif defined(GFX_TANDY)
  (void)X; (void)Y;
  return C_GREY;
#else
  {
    /* white above, a fine checker of white and grey across the middle,
       grey below: the stepped shading of the 16-colour cards */
    unsigned char band = DESK_BAND(Y);
    if(band < 2) {
      return C_PAPER;
    }
    if(band < 4) {
      return ((X ^ Y) & 1) ? C_GREY : C_PAPER;
    }
    return C_GREY;
  }
#endif
}
#if defined(GFX_EGA) || defined(GFX_VGA)
/* desk() for the 8 pixels of a cell row, as four plane bytes: white above,
   the checker of white and grey across the middle (grey on odd X ^ Y),
   grey below, and the etched line of the icon column */
/* the four rows of the desktop as plane bytes: white, grey, the checker
   on an even row and on an odd one (grey on odd X ^ Y), set at start */
static unsigned char dpat[4][4];
#define DESKQ(Y) (DESK_BAND(Y) < 2 ? 0 : DESK_BAND(Y) >= 4 ? 1 : 2 + ((Y) & 1))
static unsigned char deskrow[SH * CH][4];       /* dpat of each pixel row */
static unsigned short expw[16][4];      /* colour -> plane words, 0 or 0xffff */
static void
desk_patterns(void)
{
  unsigned char k, c;
  for(c = 0; c < 16; ++c) {
    for(k = 0; k < 4; ++k) {
      expw[c][k] = (c >> k) & 1 ? 0xffff : 0;
    }
  }
  for(k = 0; k < 4; ++k) {
    unsigned char w = (C_PAPER >> k) & 1 ? 0xff : 0, g = (C_GREY >> k) & 1 ? 0xff : 0;
    dpat[0][k] = w;
    dpat[1][k] = g;
    dpat[2][k] = (g & ~0xaa) | (w & 0xaa);      /* even Y: grey on odd X */
    dpat[3][k] = (g & ~0x55) | (w & 0x55);
  }
  {
    unsigned short y;
    for(y = 0; y < SH * CH; ++y) {
      memcpy(deskrow[y], dpat[DESKQ(y)], 4);
    }
  }
}
static void
desk16(unsigned char cx, unsigned short Y, unsigned char *q)
{
  const unsigned char *d = deskrow[Y];
  q[0] = d[0]; q[1] = d[1]; q[2] = d[2]; q[3] = d[3];
  if(cx == SEP_X / 8 && !desk_nosep && Y >= CH + CH / 2 && Y < DESK_END * CH - CH / 2) {
    unsigned char q0 = q[0], q1 = q[1], q2 = q[2], q3 = q[3];
    FILL16(0x80 >> (SEP_X & 7), C_ETCH0);
    if(cx == (SEP_X + 1) / 8) {
      FILL16(0x80 >> ((SEP_X + 1) & 7), C_ETCH1);
    }
    q[0] = q0; q[1] = q1; q[2] = q2; q[3] = q3;
  }
}
#endif
/* The desktop under a shadow: one or two steps darker */
static unsigned char
shade(unsigned short X, unsigned short Y, unsigned char step)
{
#if defined(MONO)
  return C_INK;
#elif defined(GFX_MCGA)
  unsigned char d = desk(X, Y);
  if(d < C_DESK || d >= C_DESK + DESK_STEPS) {
    d = C_DESK + DESK_STEPS - 1;
  }
  return d + (step == 1 ? C_DESK_SH1 - C_DESK : C_DESK_SH2 - C_DESK);
#elif defined(GFX_CGA4)
  return ((X ^ Y) & 1) ? C_SH1 : desk(X, Y);
#else
  return step == 1 ? C_SH1 : C_SH2;
#endif
}

static void
desk_cell(unsigned char cx, unsigned char cy)
{
  unsigned char r, c;
#if defined(MONO)
  /* the wallpaper bytes, and the icon column line where it runs */
  unsigned short Y = cy * CH;
  for(r = 0; r < CH; ++r) {
    mb[r] = (cy == SH - 2 && r == CH - 1) ? 0xff : wall[(Y + r) & 7];   /* line over the status bar */
    if(cx == SEP_X / 8 && Y + r >= CH + CH / 2 && Y + r < DESK_END * CH - CH / 2) {
      mb[r] |= 0x80 >> (SEP_X & 7);
    }
  }
  (void)c;
  blit_bytes(cx, cy, mb);
#elif defined(GFX_TANDY)
  /* grey, with the icon column line (dark grey then white) and the dark
     line over the status bar */
  unsigned short Y = cy * CH;
  unsigned char m0 = 0, m1 = 0;
  (void)c;
  if(!desk_nosep) {
    m0 = cx == SEP_X / 8 ? 0x80 >> (SEP_X & 7) : 0;
    m1 = cx == (SEP_X + 1) / 8 ? 0x80 >> ((SEP_X + 1) & 7) : 0;
  }
  for(r = 0; r < 8; ++r) {
    unsigned char q0 = 0xff, q1 = 0xff, q2 = 0xff, q3 = 0;
    if(Y + r == DESK_END * CH - 1) {
      FILL16(0xff, C_ETCH0);
    } else if(Y + r >= CH + CH / 2 && Y + r < DESK_END * CH - CH / 2) {
      FILL16(m0, C_ETCH0);
      FILL16(m1, C_ETCH1);
    }
    P0[r] = q0; P1[r] = q1; P2[r] = q2; P3[r] = q3;
  }
  blit_planes(cx, cy);
#elif defined(GFX_CGA4)
  /* black, with the icon column line (cyan then black) and the cyan line
     over the status bar */
  unsigned short Y = cy * CH;
  unsigned char m = (cx == SEP_X / 8 && !desk_nosep) ? 0x80 >> (SEP_X & 7) : 0;
  (void)c;
  for(r = 0; r < 8; ++r) {
    unsigned char v = 0;
    if(Y + r == DESK_END * CH - 1) {
      v = 0xff;
    } else if(Y + r >= CH + CH / 2 && Y + r < DESK_END * CH - CH / 2) {
      v = m;
    }
    P1[r] = 0;
    P0[r] = v;
  }
  blit_planes(cx, cy);
#elif defined(GFX_EGA) || defined(GFX_VGA)
  unsigned char q[4];
  (void)c;
  for(r = 0; r < CH; ++r) {
    desk16(cx, cy * CH + r, q);
    P0[r] = q[0]; P1[r] = q[1]; P2[r] = q[2]; P3[r] = q[3];
  }
  blit_planes(cx, cy);
#elif defined(GFX_MCGA)
  /* one colour a row but by the icon column line */
  unsigned short X = cx * 8, Y = cy * CH;
  for(r = 0; r < CH; ++r) {
    unsigned short y = Y + r;
    memset(pix[r], desk(X, y), 8);
    if(cx == SEP_X / 8 && !desk_nosep && y >= CH + CH / 2 && y < DESK_END * CH - CH / 2) {
      pix[r][SEP_X & 7] = C_ETCH0;
      pix[r][(SEP_X + 1) & 7] = C_ETCH1;     /* (in the same cell) */
    }
  }
  (void)c;
  blit(cx, cy);
#else
  unsigned short X = cx * 8, Y = cy * CH;
  if(cx == SEP_X / 8 && !desk_nosep) {
    for(r = 0; r < CH; ++r) {
      for(c = 0; c < 8; ++c) {
        pix[r][c] = desk(X + c, Y + r);
      }
    }
  } else {
    /* away from the icon column line the desktop changes only from row to
       row, and between even and odd pixels (the checker) */
    for(r = 0; r < CH; ++r) {
      unsigned char a = desk(X, Y + r), b = desk(X + 1, Y + r);
      for(c = 0; c < 8; c += 2) {
        pix[r][c] = a;
        pix[r][c + 1] = b;
      }
    }
  }
  blit(cx, cy);
#endif
}
/*---------------------------------------------------------------------------*/
/* Windows. Geometry of the window being drawn, in pixels: frame from L to R
   and from T to B, title bar under T, shadow to the right and below. */
static unsigned short gL, gR, gT, gB;
static unsigned char gx, gxr, gy, gyb, gactive, gkf_title, gkf_close;
static unsigned char gfresh;            /* widgets drawn right after borders */
static const char *gtitle;
static unsigned char gtitlelen;
static unsigned short gtx0;             /* first pixel of the title text */
static unsigned char gn;                /* letters shown */
static char gstr[48];                   /* "/// title", cut to the room there is */
#define ADV 8                           /* pixels a letter in titles */
static unsigned short ggloss0, ggloss1; /* light line on the bar */
static unsigned short gbox0, gbox1;     /* close box */

#if defined(GFX_EGA) || defined(GFX_VGA)
/* plain cells of the title bar, composed once for each window drawn
   (title_cell); set_geom forgets them */
static unsigned char bar_keep[2][4 * CH], bar_ok;
#endif
static void
set_geom(unsigned char x, unsigned char y, unsigned char w, unsigned char h,
         unsigned char active, const char *title, unsigned char titlelen)
{
  gx = x; gxr = x + w + 1; gy = y; gyb = y + h + 1;
#if defined(GFX_EGA) || defined(GFX_VGA)
  bar_ok = 0;
#endif
  gabove = (CGA_BAR == 2 && y >= 2) ? 1 : 0;
  gL = x * 8 + FX;
  gR = gxr * 8 + FX;
  gT = y * CH;
  gB = gyb * CH + CH - 1 - SHY;
  gactive = active;
  gtitle = title;
  gtitlelen = titlelen;
#if defined(MONO)
  /* close box on the left (cells x+1, x+2), title centred on a plate */
#if CH == 8
  gbox0 = (x + 1) * 8 + 3;              /* (ALCI) a pixel narrower each side */
  gbox1 = (x + 2) * 8 + 4;
#else
  gbox0 = (x + 1) * 8 + 2;
  gbox1 = (x + 2) * 8 + 5;
#endif
  {
    unsigned short lo = gbox1 + 10, hi = gR - 8, room = hi > lo ? (hi - lo) / ADV : 0;
    gn = titlelen < room ? titlelen : room;
    memcpy(gstr, title, gn);
    gtx0 = lo + ((hi - lo) - gn * ADV) / 2;
  }
#else
  /* "/// title" on the left, close box on the right (cells xr-2, xr-1) */
  gbox0 = (gxr - 2) * 8 + 2;
  gbox1 = (gxr - 1) * 8 + 4;
#if defined(GFX_CGA4)
  gtx0 = gL + 13;                       /* a few lines before the title */
#else
  gtx0 = gL + 5;
#endif
  {
    unsigned short room = gbox0 > gtx0 + 6 ? (gbox0 - 6 - gtx0) / ADV : 0;
#if defined(GFX_CGA4)
    unsigned char pre = 0;              /* the lines already mark the bar */
#else
    unsigned char pre = (titlelen + 4 <= room && titlelen + 4 < sizeof(gstr)) ? 4 : 0;
#endif
    memcpy(gstr, "/// ", pre);
    gn = titlelen + pre < room ? titlelen + pre : room;
    if(gn > sizeof(gstr)) {
      gn = sizeof(gstr);
    }
    memcpy(gstr + pre, title, gn > pre ? gn - pre : 0);
  }
  ggloss0 = gtx0 + gn * ADV + 3;
  ggloss1 = gbox0 - 4;
#endif
}

/* Colour of one pixel of the window frame, title row and shadow (not the
   title text). */
static unsigned char
wpx(unsigned short X, unsigned short Y)
{
  unsigned char edge = gactive ? C_EDGE_A : C_EDGE_I;
  if(X >= gL && X <= gR && Y >= gT && Y <= gB) {
    unsigned char ex = (X == gL || X == gR), ey = (Y == gT || Y == gB);
    if(ex && ey) {
      goto outside;                     /* corners cut by one pixel */
    }
#if CH == 8
    /* on 8-pixel cells the bar fills the top row too: the letters need all
       of rows 0-6, and nothing must run through them */
    if(Y == gT) {
      ex = 0;
      ey = 0;
      if(X != gL && X != gR) {
        goto bar;
      }
    }
#endif
#if defined(GFX_CGA4)
    /* double frame, thick outside and thin inside, as on the CGA theme P1 */
    if(Y >= gT + CH) {
      if(X <= gL + 1 || X >= gR - 1 || Y == gB) {
        return edge;
      }
      if(((X == gL + 3 || X == gR - 3) && Y <= gB - 2) ||
         (Y == gB - 2 && X >= gL + 3 && X <= gR - 3)) {
        return edge;
      }
      return C_PAPER;
    }
    if(ex) {
      goto bar;                         /* the bar covers the frame */
    }
#endif
    if(ex || ey) {
      return edge;
    }
    if(Y >= gT + CH) {
      return C_PAPER;
    }
bar:
    {
      unsigned char r = Y - gT;
#if defined(GFX_CGA4)
      if(r >= BAR_SEP) {
        unsigned char onplate = gn && X + 4 >= gtx0 && X <= gtx0 + gn * ADV + 3;
        if(X <= gL + 1 || X >= gR - 1 || (r == BAR_SEP && !(onplate && BAR_SEP < CH - 1))) {
          return edge;                  /* line under the bar */
        }
        return C_PAPER;
      }
#endif
      if(r == CH - 1) {
        return edge;                    /* line under the bar */
      }
#if defined(MONO)
      if(X >= gbox0 && X <= gbox1 && r >= BOX_T && r <= BOX_B && gactive) {
        unsigned char bx = (X == gbox0 || X == gbox1), by = (r == BOX_T || r == BOX_B);
        if(gkf_close) {
          return (bx && by) ? C_PAPER : C_INK;
        }
        return (bx || by) && !(bx && by) ? C_INK : C_PAPER;
      }
      if(gactive && (r == 2 || r == 4) && X >= gbox1 + 4 && X <= gR - 3) {
        /* stripes right of the close box, except on the title plate */
        if(gn && X + 6 >= gtx0 && X < gtx0 + gn * ADV + 5) {
          return C_PAPER;
        }
        return C_INK;
      }
      return C_PAPER;
#else
      if(X >= gbox0 && X <= gbox1 && r >= BOX_T && r <= BOX_B) {
        unsigned char bx = (X == gbox0 || X == gbox1), by = (r == BOX_T || r == BOX_B);
        if(bx || by) {
          return gkf_close ? C_RING : (gactive ? C_HL : C_EDGE_I);
        }
        {
          /* the cross */
          short cx = (short)X - (short)((gbox0 + gbox1) / 2);
          short cy = (short)r - (short)((CH - 1) / 2);
          short a = (CH == 8) ? 2 : 3;
          if(cx >= -a && cx <= a && (cx == cy || cx == -cy || (CH > 8 && (cx == cy + 1 || cx == -cy + 1)))) {
            return gactive ? C_TITLE_A : C_INK;
          }
        }
        return gactive ? C_BAR_AB : C_PAPER;
      }
#if defined(GFX_CGA4)
      /* as on two colours: thin magenta lines along the active bar (rows
         1, 3, 5) on black, the title on a plain plate */
      {
        unsigned char onplate = gn && X + 4 >= gtx0 && X <= gtx0 + gn * ADV + 3;
        if(X <= gL + 1 || X >= gR - 1 || (CGA_BAR == 1 && r == 0)) {
          return edge;                  /* the double frame goes round the bar */
        }
        if(gactive && bar_lines(r) && !onplate && X >= gL + 3 && X <= gR - 3) {
          return C_BAR_AT;
        }
      }
      return C_PAPER;
#endif
      if(r == 1 && X >= ggloss0 && X <= ggloss1) {
        return gactive ? C_HL : C_ETCH1;
      }
#if defined(GFX_MCGA)
      return (gactive ? C_BAR_A : C_BAR_I) + r;
#else
      return r < CH / 2 ? (gactive ? C_BAR_AT : C_BAR_IT) : (gactive ? C_BAR_AB : C_BAR_IB);
#endif
#endif
    }
  }
outside:
#if defined(MONO)
  /* solid shadow: SHX pixels to the right, SHY rows below */
  if(X > gR && X <= gR + SHX && Y >= gT + SHY + 1 && Y <= gB + SHY) {
    return C_INK;
  }
  if(Y > gB && Y <= gB + SHY && X >= gL + SHX && X <= gR + SHX - 1) {
    return C_INK;
  }
#else
  if(X >= gL + 2 && X <= gR + SHX && Y + gabove >= gT + 2 && Y <= gB + SHY &&
     (X > gR || Y > gB)) {
    /* two steps: dark next to the window, lighter further out */
    if(X <= gR + SHX / 2 && Y <= gB + SHY / 2 && X >= gL + 1 + SHX / 2 && Y >= gT + 1 + SHY / 2) {
      return shade(X, Y, 1);
    }
    if(!(X == gR + SHX && Y == gB + SHY)) {
      return shade(X, Y, 2);
    }
  }
#endif
  return desk(X, Y);
}

#if defined(MONO) || defined(GFX_CGA4) || defined(PL16) || defined(GFX_MCGA)
/* Bits of a cell (most significant = leftmost) for the pixels X0..X0+7 that
   fall in [a, b] */
static const unsigned char span_lo[8] = {
  0xff, 0x7f, 0x3f, 0x1f, 0x0f, 0x07, 0x03, 0x01
};
static const unsigned char span_hi[8] = {
  0x80, 0xc0, 0xe0, 0xf0, 0xf8, 0xfc, 0xfe, 0xff
};
static unsigned char
span(unsigned short X0, unsigned short a, unsigned short b)
{
  unsigned char lo, hi;
  if(b < a || b < X0 || a > X0 + 7) {
    return 0;
  }
  lo = a > X0 ? a - X0 : 0;
  hi = b < X0 + 7 ? b - X0 : 7;
  return span_lo[lo] & span_hi[hi];
}
/* span() with the common cases, a cell wholly out of or inside [a, b], done
   in line */
#define SPAN(X0, a, b) ((b) < (X0) || (a) > (X0) + 7 ? 0 : \
  ((a) <= (X0) && (b) >= (X0) + 7 && (a) <= (b)) ? 0xff : span(X0, a, b))
#endif
#if defined(MONO)
/* Masks for the rows of a cell, as span() for the pixels: the top bit is
   row 0 */
#if CH == 8
typedef unsigned char rmask_t;
#define RSPAN(Y0, a, b) SPAN(Y0, a, b)
#define RBIT0 0x80
#else
typedef unsigned short rmask_t;
#define RBIT0 0x8000
static rmask_t
RSPAN(unsigned short Y0, unsigned short a, unsigned short b)
{
  unsigned char lo, hi;
  if(b < a || b < Y0 || a > Y0 + CH - 1) {
    return 0;
  }
  lo = a > Y0 ? a - Y0 : 0;
  hi = b < Y0 + CH - 1 ? b - Y0 : CH - 1;
  return (0xffffu >> lo) & (unsigned short)(0xffffu << (15 - hi));
}
#endif
/* The window cell on two colours, a row at a time, into mb. The masks
   along the cell do not change from row to row, so they are worked out
   once a cell. */
static void
wcell_make(unsigned char cx, unsigned char cy)
{
  unsigned char r;
  unsigned short X0 = cx * 8, Y0 = cy * CH;
  unsigned char m_shr, m_shb, plate, m_cut, m_in, m_edge, m_sep, m_lines,
    m_boxin, m_boxside, m_box, m_desk;
  rmask_t rm_desk, rm_shr, rm_shb, rm_cut, rm_win, bit;
  short d;
  m_shr = SPAN(X0, gR + 1, gR + SHX);
  m_shb = SPAN(X0, gL + SHX, gR + SHX - 1);
  m_cut = SPAN(X0, gL + 1, gR - 1);
  m_in = SPAN(X0, gL, gR);
  m_edge = SPAN(X0, gL, gL) | SPAN(X0, gR, gR);
  m_sep = m_lines = m_boxin = m_boxside = m_box = 0;
  if(Y0 <= gT + BAR_SEP && Y0 + CH - 1 >= gT) {
    /* the cell has rows of the title bar */
    plate = gn ? SPAN(X0, gtx0 - 4, gtx0 + gn * ADV + 3) : 0;
    m_sep = m_cut & (BAR_SEP < CH - 1 ? ~plate : 0xff);
    if(gactive) {
      m_lines = SPAN(X0, gbox1 + 4, gR - 2) & ~plate;
      m_boxin = SPAN(X0, gbox0 + 1, gbox1 - 1);
      m_boxside = SPAN(X0, gbox0, gbox0) | SPAN(X0, gbox1, gbox1);
      m_box = gkf_close ? SPAN(X0, gbox0, gbox1) : 0;
    }
  }
  m_desk = cx == SEP_X / 8 ? 0x80 >> (SEP_X & 7) : 0;
  rm_desk = m_desk ? RSPAN(Y0, CH + CH / 2, DESK_END * CH - CH / 2 - 1) : 0;
  rm_shr = RSPAN(Y0, gT + SHY + 1 - gabove, gB + SHY);
  rm_shb = RSPAN(Y0, gB + 1, gB + SHY);
  rm_cut = RSPAN(Y0, gB, gB) | (CGA_BAR == 1 ? RSPAN(Y0, gT, gT) : 0);
  rm_win = RSPAN(Y0, gT, gB) & ~rm_cut;
  d = (short)Y0 - (short)gT;            /* bar row of pixel row 0 */
  for(r = 0, bit = RBIT0; r < CH; ++r, bit >>= 1) {
    unsigned char v = wall[(Y0 + r) & 7];
    if(cy == SH - 2 && r == CH - 1) {
      v = 0xff;                         /* line over the status bar */
    }
    if(rm_desk & bit) {
      v |= m_desk;
    }
    /* shadow */
    if(rm_shr & bit) {
      v |= m_shr;
    }
    if(rm_shb & bit) {
      v |= m_shb;
    }
    if(rm_cut & bit) {
      v |= m_cut;                       /* corners cut */
    } else if(rm_win & bit) {
      short rr = d + r;
      v = (v & ~m_in) | m_edge;
      if(rr == BAR_SEP) {
        /* line under the bar; on 8-pixel cells with the frame inside the
           title row, the title plate opens it, as the letters reach it */
        v |= m_sep;
      } else if(rr < BAR_SEP && gactive) {
        /* lines along the bar, with plates for the close box and the
           title */
        if(bar_lines(rr)) {
          v |= m_lines;
        }
        if(rr == BOX_T || rr == BOX_B) {
          v |= m_boxin;
        } else if(rr > BOX_T && rr < BOX_B) {
          v |= m_boxside | m_box;
        }
      }
    }
    mb[r] = v;
  }
}
/* A cell of the title row between the sides of the frame: the frame when
   it is in this row, the bar rows, then the line under it; nothing of the
   desktop shows */
static void
bar_cell(unsigned short X0)
{
  unsigned char r, plate, m_lines = 0, m_boxin = 0, m_boxside = 0;
  plate = gn ? SPAN(X0, gtx0 - 4, gtx0 + gn * ADV + 3) : 0;
  if(gactive) {
    m_lines = SPAN(X0, gbox1 + 4, gR - 2) & ~plate;
    m_boxin = SPAN(X0, gbox0 + 1, gbox1 - 1);
    m_boxside = SPAN(X0, gbox0, gbox0) | SPAN(X0, gbox1, gbox1) |
      (gkf_close ? SPAN(X0, gbox0, gbox1) : 0);
  }
  for(r = 0; r < BAR_SEP; ++r) {
    unsigned char v = bar_lines(r) ? m_lines : 0;
    if(r == BOX_T || r == BOX_B) {
      v |= m_boxin;
    } else if(r > BOX_T && r < BOX_B) {
      v |= m_boxside;
    }
    mb[r] = v;
  }
  if(CGA_BAR == 1) {
    mb[0] = 0xff;                       /* the frame */
  }
  mb[BAR_SEP] = BAR_SEP < CH - 1 ? ~plate : 0xff;
  for(r = BAR_SEP + 1; r < CH; ++r) {
    mb[r] = 0;
  }
}
#define wcell_done() do { } while(0)
#elif defined(GFX_CGA4) && CGA_BAR == 2
/* Four colours: the window cell in the bit planes, filled by masks as on
   two colours */
static void
wcell_make(unsigned char cx, unsigned char cy)
{
  unsigned char r, p1, p0;
  unsigned short X0 = cx * 8, Y0 = cy * CH;
  unsigned char m_sep1, m_sep0, m_shr, m_shb, m_far, m_win, m_cut, m_e2, m_e3,
    m_e3row, plate = 0, m_lines = 0, m_box = 0, m_boxside = 0, boxcol, mid;
  m_sep1 = desk_nosep ? 0 : SPAN(X0, SEP_X, SEP_X);
  m_sep0 = desk_nosep ? 0 : SPAN(X0, SEP_X + 1, SEP_X + 1);
  m_shr = SPAN(X0, gR + 1, gR + SHX);
  m_shb = SPAN(X0, gL + 2, gR + SHX);
  m_far = SPAN(X0, gR + SHX, gR + SHX);
  m_win = SPAN(X0, gL, gR);
  m_cut = SPAN(X0, gL + 1, gR - 1);
  m_e2 = SPAN(X0, gL, gL + 1) | SPAN(X0, gR - 1, gR);
  m_e3 = SPAN(X0, gL + 3, gL + 3) | SPAN(X0, gR - 3, gR - 3);
  m_e3row = SPAN(X0, gL + 3, gR - 3);
  if(Y0 <= gT + CH - 1 && Y0 + 7 >= gT) {
    /* the cell has rows of the title bar */
    plate = gn ? SPAN(X0, gtx0 - 4, gtx0 + gn * ADV + 3) : 0;
    m_lines = gactive ? m_e3row & ~plate : 0;
    m_box = SPAN(X0, gbox0, gbox1);
    m_boxside = SPAN(X0, gbox0, gbox0) | SPAN(X0, gbox1, gbox1);
  }
  boxcol = gkf_close ? C_RING : (gactive ? C_HL : C_EDGE_I);
  mid = (gbox0 + gbox1) / 2 - X0;       /* cross centre, if in this cell */
  for(r = 0; r < 8; ++r) {
    unsigned short Y = Y0 + r;
    p1 = p0 = 0;
    if(Y == DESK_END * CH - 1) {
      p0 = 0xff;                        /* line over the status bar */
    }
    if(Y >= CH + CH / 2 && Y < DESK_END * CH - CH / 2) {
      FILL(m_sep1, C_ETCH0);
      FILL(m_sep0, C_ETCH1);
    }
    /* shadow: a checker of magenta over the desktop */
    if(Y + gabove >= gT + 2 && Y <= gB + SHY) {
      unsigned char sm = Y > gB ? m_shb : m_shr;
      if(Y == gB + SHY) {
        sm &= ~m_far;
      }
      FILL(sm & ((Y & 1) ? 0xaa : 0x55), C_SH1);
    }
    if(Y >= gT && Y <= gB) {
      unsigned char wm = (Y == gT || Y == gB) ? m_cut : m_win, rr = Y - gT;
      if(Y >= gT + CH) {
        /* double frame, thick outside and thin inside */
        if(Y == gB) {
          FILL(wm, C_EDGE_A);
        } else {
          FILL(wm, C_PAPER);
          FILL(m_e2, C_EDGE_A);
          if(Y <= gB - 2) {
            FILL(m_e3, C_EDGE_A);
          }
          if(Y == gB - 2) {
            FILL(m_e3row, C_EDGE_A);
          }
        }
      } else if(rr == CH - 1) {
        FILL(wm, C_EDGE_A);             /* line under the bar */
      } else {
        FILL(wm, C_PAPER);
        FILL(wm & m_e2, C_EDGE_A);
        if(bar_lines(rr)) {
          FILL(m_lines, C_BAR_AT);
        }
        if(m_box && rr >= 1 && rr <= CH - 2) {
          if(rr == 1 || rr == CH - 2) {
            FILL(m_box, boxcol);
          } else {
            /* the cross: pixels mid - d and mid + d, d = rr - 3 */
            signed char d = rr - (CH - 1) / 2, a = mid - d, b = mid + d;
            unsigned char cm = 0;
            if(a >= 0 && a < 8) {
              cm |= 0x80 >> a;
            }
            if(b >= 0 && b < 8) {
              cm |= 0x80 >> b;
            }
            FILL(m_box, gactive ? C_BAR_AB : C_PAPER);
            FILL(m_boxside, boxcol);
            FILL(cm & m_box, gactive ? C_TITLE_A : C_INK);
          }
        }
      }
    }
    P1[r] = p1;
    P0[r] = p0;
  }
}
#define wcell_done() do { } while(0)
#elif defined(GFX_TANDY)
/* 16 colours, the colour style of wpx() with masks: four planes a row */
static void
wcell_make(unsigned char cx, unsigned char cy)
{
  unsigned char r, q0, q1, q2, q3, edge = gactive ? C_EDGE_A : C_EDGE_I;
  unsigned short X0 = cx * 8, Y0 = cy * CH;
  unsigned char m_sep0, m_sep1, m_win, m_cut, m_ends, m_shr, m_shr1, m_shb,
    m_shb1, m_far, m_box, m_boxside, m_gloss, boxcol, top, bot;
  signed char mid;
  m_sep0 = desk_nosep ? 0 : SPAN(X0, SEP_X, SEP_X);
  m_sep1 = desk_nosep ? 0 : SPAN(X0, SEP_X + 1, SEP_X + 1);
  m_win = SPAN(X0, gL, gR);
  m_cut = SPAN(X0, gL + 1, gR - 1);
  m_ends = SPAN(X0, gL, gL) | SPAN(X0, gR, gR);
  m_shr = SPAN(X0, gR + 1, gR + SHX);
  m_shr1 = SPAN(X0, gR + 1, gR + SHX / 2);
  m_shb = SPAN(X0, gL + 2, gR + SHX);
  m_shb1 = SPAN(X0, gL + 2, gR + SHX / 2);
  m_far = SPAN(X0, gR + SHX, gR + SHX);
  m_box = SPAN(X0, gbox0, gbox1);
  m_boxside = SPAN(X0, gbox0, gbox0) | SPAN(X0, gbox1, gbox1);
  m_gloss = SPAN(X0, ggloss0, ggloss1);
  boxcol = gkf_close ? C_RING : (gactive ? C_HL : C_EDGE_I);
  mid = (signed char)((gbox0 + gbox1) / 2 - X0);
  top = gactive ? C_BAR_AT : C_BAR_IT;
  bot = gactive ? C_BAR_AB : C_BAR_IB;
  for(r = 0; r < 8; ++r) {
    unsigned short Y = Y0 + r;
    /* the desktop: grey, the icon column line, the line over the status bar */
    q0 = q1 = q2 = 0xff;                /* C_GREY = 7 */
    q3 = 0;
    if(Y == DESK_END * CH - 1) {
      FILL16(0xff, C_ETCH0);
    } else if(Y >= CH + CH / 2 && Y < DESK_END * CH - CH / 2) {
      FILL16(m_sep0, C_ETCH0);
      FILL16(m_sep1, C_ETCH1);
    }
    /* shadow in two steps: dark next to the window, lighter further out */
    if(Y + gabove >= gT + 2 && Y <= gB + SHY) {
      if(Y <= gB) {
        unsigned char in = (Y >= gT + 1 + SHY / 2) ? m_shr1 : 0;
        FILL16(m_shr & ~in, C_SH2);
        FILL16(in, C_SH1);
      } else {
        unsigned char in = (Y <= gB + SHY / 2) ? m_shb1 : 0;
        FILL16(m_shb & ~in & (Y == gB + SHY ? ~m_far : 0xff), C_SH2);
        FILL16(in, C_SH1);
      }
    }
    if(Y >= gT && Y <= gB) {
      unsigned char rr = Y - gT;
      if(Y == gB) {
        FILL16(m_cut, edge);
      } else if(rr >= CH) {
        FILL16(m_win, C_PAPER);
        FILL16(m_ends, edge);
      } else {
        unsigned char in = m_cut;
        if(rr != 0) {
          FILL16(m_ends, edge);
        }
        if(rr == CH - 1) {
          FILL16(in, edge);             /* line under the bar */
        } else {
          FILL16(in, rr < CH / 2 ? top : bot);
          if(rr == 1) {
            FILL16(in & m_gloss, gactive ? C_HL : C_ETCH1);
          }
          if(m_box && rr >= 1 && rr <= CH - 2) {
            if(rr == 1 || rr == CH - 2) {
              FILL16(m_box, boxcol);
            } else {
              signed char d = rr - (CH - 1) / 2, a = mid - d, b = mid + d;
              unsigned char cm = 0;
              if(a >= 0 && a < 8) {
                cm |= 0x80 >> a;
              }
              if(b >= 0 && b < 8) {
                cm |= 0x80 >> b;
              }
              FILL16(m_box, gactive ? C_BAR_AB : C_PAPER);
              FILL16(m_boxside, boxcol);
              FILL16(cm & m_box, gactive ? C_TITLE_A : C_INK);
            }
          }
        }
      }
    }
    P0[r] = q0; P1[r] = q1; P2[r] = q2; P3[r] = q3;
  }
}
#define wcell_done() do { } while(0)
#elif defined(GFX_MCGA)
/* bytes of a pixel row of pix where the mask has bits */
static void
fillm(unsigned char *row, unsigned char m, unsigned char col)
{
  unsigned char c;
  for(c = 0; m; ++c, m <<= 1) {
    if(m & 0x80) {
      row[c] = col;
    }
  }
}
/* wpx() for a whole cell, a row at a time, with masks: the desktop, the
   shadow in two steps (darker copies of the desktop colours), the frame
   with its corners cut, the graded bar with its light line and the close
   box */
static void
wcell_make(unsigned char cx, unsigned char cy)
{
  unsigned char r, edge = gactive ? C_EDGE_A : C_EDGE_I;
  unsigned short X0 = cx * 8, Y0 = cy * CH;
  unsigned char m_win, m_in, m_ends, m_shr, m_shb, m_s1x, m_far, m_box,
    m_boxside, m_boxin, m_gloss, m_sep0, m_sep1, boxcol, bar;
  short mid;
  m_win = SPAN(X0, gL, gR);
  m_in = SPAN(X0, gL + 1, gR - 1);
  m_ends = m_win & ~m_in;
  m_shr = SPAN(X0, gR + 1, gR + SHX);
  m_shb = SPAN(X0, gL + 2, gR + SHX);
  m_s1x = SPAN(X0, gL + 1 + SHX / 2, gR + SHX / 2);
  m_far = SPAN(X0, gR + SHX, gR + SHX);
  m_box = SPAN(X0, gbox0, gbox1);
  m_boxside = SPAN(X0, gbox0, gbox0) | SPAN(X0, gbox1, gbox1);
  m_boxin = SPAN(X0, gbox0 + 1, gbox1 - 1);
  m_gloss = SPAN(X0, ggloss0, ggloss1);
  m_sep0 = desk_nosep ? 0 : SPAN(X0, SEP_X, SEP_X);
  m_sep1 = desk_nosep ? 0 : SPAN(X0, SEP_X + 1, SEP_X + 1);
  boxcol = gkf_close ? C_RING : (gactive ? C_HL : C_EDGE_I);
  bar = gactive ? C_BAR_A : C_BAR_I;
  mid = (short)((gbox0 + gbox1) / 2) - (short)X0;
  for(r = 0; r < CH; ++r) {
    unsigned short Y = Y0 + r;
    unsigned char *row = pix[r], d = mdesk[Y], seprow;
    /* the desktop: the colour of the row, the line over the status bar,
       the icon column line */
    seprow = Y >= CH + CH / 2 && Y < DESK_END * CH - CH / 2;
    if(Y == DESK_END * CH - 1) {
      memset(row, C_ETCH0, 8);
    } else {
      memset(row, d, 8);
      if(seprow) {
        fillm(row, m_sep0, C_ETCH0);
        fillm(row, m_sep1, C_ETCH1);
      }
    }
    if(Y + gabove >= gT + 2 && Y <= gB + SHY) {
      unsigned char sm = Y <= gB ? m_shr : m_shb;
      unsigned char s1 = (Y >= gT + 1 + SHY / 2 && Y <= gB + SHY / 2) ? (sm & m_s1x) : 0;
      unsigned char s2 = sm & ~s1, sp;
      if(Y == gB + SHY) {
        s2 &= ~m_far;
      }
      /* shade(): one or two steps darker; where the desktop is not a
         desktop colour (the lines), the last desktop colour darkened */
      sp = (Y == DESK_END * CH - 1) ? 0xff : (seprow ? (m_sep0 | m_sep1) : 0);
      fillm(row, s2 & ~sp, d + (C_DESK_SH2 - C_DESK));
      fillm(row, s1 & ~sp, d + (C_DESK_SH1 - C_DESK));
      fillm(row, s2 & sp, C_DESK + DESK_STEPS - 1 + (C_DESK_SH2 - C_DESK));
      fillm(row, s1 & sp, C_DESK + DESK_STEPS - 1 + (C_DESK_SH1 - C_DESK));
    }
    if(Y >= gT && Y <= gB) {
      unsigned short rr = Y - gT;
      if(Y == gT) {
        /* on 8-pixel cells the bar fills the top row too (the close box
           starts at row 1) */
        fillm(row, m_in, bar);
      } else if(Y == gB) {
        fillm(row, m_in, edge);
      } else {
        fillm(row, m_ends, edge);
        if(rr >= CH) {
          fillm(row, m_in, C_PAPER);
        } else if(rr == CH - 1) {
          fillm(row, m_in, edge);       /* line under the bar */
        } else {
          fillm(row, m_in, bar + rr);
          if(rr == 1) {
            fillm(row, m_gloss, gactive ? C_HL : C_ETCH1);
          }
          if(m_box && rr >= 1 && rr <= CH - 2) {
            if(rr == 1 || rr == CH - 2) {
              fillm(row, m_box, boxcol);
            } else {
              short cyy = (short)rr - (short)((CH - 1) / 2), d1 = cyy, d2 = -cyy;
              unsigned char cm = 0;
              if(d1 >= -2 && d1 <= 2 && mid + d1 >= 0 && mid + d1 < 8) {
                cm |= 0x80 >> (mid + d1);
              }
              if(d2 >= -2 && d2 <= 2 && mid + d2 >= 0 && mid + d2 < 8) {
                cm |= 0x80 >> (mid + d2);
              }
              fillm(row, m_boxin, gactive ? C_BAR_AB : C_PAPER);
              fillm(row, m_boxside, boxcol);
              fillm(row, cm & m_box, gactive ? C_TITLE_A : C_INK);
            }
          }
        }
      }
    }
  }
}
#define wcell_done() do { } while(0)
#elif defined(GFX_EGA) || defined(GFX_VGA)
/* wpx() for a whole cell, a row at a time, with masks into the four
   planes: the desktop, the shadow in two steps, the frame with its corners
   cut, the bar in two halves with its light line and the close box */
static void
wcell_make(unsigned char cx, unsigned char cy)
{
  unsigned char r, q0, q1, q2, q3, q[4], edge = gactive ? C_EDGE_A : C_EDGE_I;
  unsigned short X0 = cx * 8, Y0 = cy * CH;
  unsigned char m_win, m_in, m_ends, m_shr, m_shb, m_s1x, m_far, m_box,
    m_boxside, m_boxin, m_gloss, boxcol, top, bot;
  short mid;
  m_win = SPAN(X0, gL, gR);
  m_in = SPAN(X0, gL + 1, gR - 1);
  m_ends = m_win & ~m_in;
  m_shr = SPAN(X0, gR + 1, gR + SHX);
  m_shb = SPAN(X0, gL + 2, gR + SHX);
  m_s1x = SPAN(X0, gL + 1 + SHX / 2, gR + SHX / 2);
  m_far = SPAN(X0, gR + SHX, gR + SHX);
  m_box = SPAN(X0, gbox0, gbox1);
  m_boxside = SPAN(X0, gbox0, gbox0) | SPAN(X0, gbox1, gbox1);
  m_boxin = SPAN(X0, gbox0 + 1, gbox1 - 1);
  m_gloss = SPAN(X0, ggloss0, ggloss1);
  boxcol = gkf_close ? C_RING : (gactive ? C_HL : C_EDGE_I);
  top = gactive ? C_BAR_AT : C_BAR_IT;
  bot = gactive ? C_BAR_AB : C_BAR_IB;
  mid = (short)((gbox0 + gbox1) / 2) - (short)X0;
  for(r = 0; r < CH; ++r) {
    unsigned short Y = Y0 + r;
    desk16(cx, Y, q);
    q0 = q[0]; q1 = q[1]; q2 = q[2]; q3 = q[3];
    if(Y + gabove >= gT + 2 && Y <= gB + SHY) {
      unsigned char sm = Y <= gB ? m_shr : m_shb;
      unsigned char s1 = (Y >= gT + 1 + SHY / 2 && Y <= gB + SHY / 2) ? (sm & m_s1x) : 0;
      unsigned char s2 = sm & ~s1;
      if(Y == gB + SHY) {
        s2 &= ~m_far;
      }
      FILL16(s2, C_SH2);
      FILL16(s1, C_SH1);
    }
    if(Y >= gT && Y <= gB) {
      unsigned short rr = Y - gT;
      if(Y == gT || Y == gB) {
        FILL16(m_in, edge);             /* the corners stay outside */
      } else {
        FILL16(m_ends, edge);
        if(rr >= CH) {
          FILL16(m_in, C_PAPER);
        } else if(rr == CH - 1) {
          FILL16(m_in, edge);           /* line under the bar */
        } else {
          FILL16(m_in, rr < CH / 2 ? top : bot);
          if(rr == 1) {
            FILL16(m_gloss, gactive ? C_HL : C_ETCH1);
          }
          if(m_box) {
            if(rr == 1 || rr == CH - 2) {
              FILL16(m_box, boxcol);
            } else {
              /* the cross: pixels mid + d for d = cy, -cy, cy + 1, -cy + 1
                 within 3 of the middle */
              short cyy = (short)rr - (short)((CH - 1) / 2), d[4];
              unsigned char k, cm = 0;
              d[0] = cyy; d[1] = -cyy; d[2] = cyy + 1; d[3] = 1 - cyy;
              for(k = 0; k < 4; ++k) {
                if(d[k] >= -3 && d[k] <= 3) {
                  short x = mid + d[k];
                  if(x >= 0 && x < 8) {
                    cm |= 0x80 >> x;
                  }
                }
              }
              FILL16(m_boxin, gactive ? C_BAR_AB : C_PAPER);
              FILL16(m_boxside, boxcol);
              FILL16(cm & m_box, gactive ? C_TITLE_A : C_INK);
            }
          }
        }
      }
    }
    P0[r] = q0; P1[r] = q1; P2[r] = q2; P3[r] = q3;
  }
}
#define wcell_done() do { } while(0)
#else
static void
wcell_make(unsigned char cx, unsigned char cy)
{
  unsigned char r, c;
  unsigned short X = cx * 8, Y = cy * CH;
  for(r = 0; r < CH; ++r) {
    for(c = 0; c < 8; ++c) {
      pix[r][c] = wpx(X + c, Y + r);
    }
  }
}
#endif
/* Window cells composed lately, kept with what they were composed from (the
   cell, the window's place and size, its look, the title's length, the
   icon column line), so that a frame drawn again, as at every Alt-Tab,
   copies them instead of composing them pixel row by pixel row */
#if defined(MONO) || defined(GFX_EGA) || defined(GFX_VGA)
#if defined(MONO)
#define WC_BUF mb
#define WC_SIZE CH
#define WC_N 80
#else
#define WC_BUF cb4
#define WC_SIZE (4 * CH)
#define WC_N 80
#endif
struct wc_entry {
  unsigned char cx, cy, gx, gxr, gy, gyb, look, gn;
  unsigned char data[WC_SIZE];
};
static struct wc_entry wc_keep[WC_N];
static unsigned char wc_next, wc_used;
static void
wcell(unsigned char cx, unsigned char cy)
{
  unsigned char i, look = (gactive ? 1 : 0) | (gkf_close ? 2 : 0) |
                          (desk_nosep ? 4 : 0) | (gabove << 3);
  struct wc_entry *e = wc_keep;
  for(i = 0; i < wc_used; ++i, ++e) {
    if(e->cx == cx && e->cy == cy && e->gx == gx && e->gxr == gxr &&
       e->gy == gy && e->gyb == gyb && e->look == look && e->gn == gn) {
      memcpy(WC_BUF, e->data, WC_SIZE);
      return;
    }
  }
  wcell_make(cx, cy);
  e = &wc_keep[wc_next];
  e->cx = cx; e->cy = cy; e->gx = gx; e->gxr = gxr;
  e->gy = gy; e->gyb = gyb; e->look = look; e->gn = gn;
  memcpy(e->data, WC_BUF, WC_SIZE);
  if(++wc_next == WC_N) {
    wc_next = 0;
  }
  if(wc_used < WC_N) {
    ++wc_used;
  }
}
#else
#define wcell(cx, cy) wcell_make(cx, cy)
#endif

/* One cell of the title row: frame, bar, then the title letters, placed
   by pixel (6 pixels a letter in the bar font) so that titles fit */
static void
title_cell(unsigned char cx)
{
  unsigned char c, r, fg;
  unsigned short X0 = cx * 8;
#if defined(MONO)
  if(cx > gx && cx < gxr) {
    bar_cell(X0);                       /* wholly inside the frame */
  } else
#elif defined(GFX_EGA) || defined(GFX_VGA)
  {
    /* a cell of the bar clear of its ends, the close box and the edges of
       the light line looks the same wherever it is: composed once a
       window, for the cells under the title (with the line or without) */
    unsigned short X1 = X0 + 7;
    if(X0 > gL && X1 < gR && cx != SEP_X / 8 &&
       !(X1 >= gbox0 - 1 && X0 <= gbox1 + 1) &&
       ((X0 >= ggloss0 && X1 <= ggloss1) || X1 < ggloss0 || X0 > ggloss1)) {
      unsigned char v = X0 >= ggloss0 && X1 <= ggloss1;
      if(bar_ok & (1 << v)) {
        memcpy(cb4, bar_keep[v], 4 * CH);
      } else {
        wcell(cx, gy);
        memcpy(bar_keep[v], cb4, 4 * CH);
        bar_ok |= 1 << v;
      }
    } else {
      wcell(cx, gy);
    }
  }
  if(0)
#endif
  wcell(cx, gy);
#if defined(MONO)
  fg = C_INK;
  if(gkf_title && gn) {
    /* focus on the title: the plate turns black */
    unsigned char m = span(X0, gtx0 > 5 ? gtx0 - 5 : 0, gtx0 + gn * ADV + 3);
    for(r = 1; r < CH - 1; ++r) {
      mb[r] |= m;
    }
    fg = C_PAPER;
  }
#else
  fg = gkf_title ? C_RING : (gactive ? C_TITLE_A : C_TITLE_I);
#endif
#if defined(MONO) || (defined(GFX_CGA4) && CGA_BAR == 2) || defined(PL16)
  {
    /* letters are 8 pixels wide: the cell takes bytes from at most two of
       them, shifted */
    short d = (short)X0 - (short)gtx0;
    unsigned char sh = d & 7;
    short k = (d + 8) / 8 - 1;          /* the letter under pixel X0 */
    const unsigned char *g0 = NULL, *g1 = NULL;
    (void)c;
    if(d <= -8 || d >= (short)(gn * ADV)) {
      return;
    }
    barfont = 1;
    if(k >= 0) {
      g0 = glyph(gstr[k]);
    }
    if(sh && k + 1 < gn) {
      g1 = glyph(gstr[k + 1]);
    }
    barfont = 0;
    for(r = 0; r < CH - 1; ++r) {
      unsigned char b = 0;
      if(g0) {
        b = g0[r] << sh;
      }
      if(g1) {
        b |= g1[r] >> (8 - sh);
      }
#if defined(MONO)
      if(fg == C_INK) {
        mb[r] |= b;
      } else {
        mb[r] &= ~b;
      }
#elif defined(PL16)
      {
        unsigned char q0 = P0[r], q1 = P1[r], q2 = P2[r], q3 = P3[r];
        FILL16(b, fg);
        P0[r] = q0; P1[r] = q1; P2[r] = q2; P3[r] = q3;
      }
#else
      {
        unsigned char p1 = P1[r], p0 = P0[r];
        FILL(b, fg);
        P1[r] = p1;
        P0[r] = p0;
      }
#endif
    }
  }
#else
  barfont = 1;
  for(c = 0; c < 8; ++c) {
    unsigned short X = X0 + c;
    if(X >= gtx0 && X < gtx0 + gn * ADV) {
      unsigned char k = (X - gtx0) / ADV, col = (X - gtx0) % ADV;
      const unsigned char *g = glyph(gstr[k]);
      if(ADV == 6) {
        ++col;                          /* the bar font starts in column 1 */
      }
      for(r = 0; r < CH - 1; ++r) {
        if(g[r] & (0x80 >> col)) {
          pix[r][c] = fg;
        }
      }
    }
  }
  barfont = 0;
#endif
}

/* Cells of a window row that are alike (the middle of the title bar, of the
   lower border) are composed once and copied: kind of a title cell, 0 if it
   has something of its own */
static unsigned char
title_kind(unsigned char cx)
{
  unsigned short X0 = cx * 8, X1 = X0 + 7;
  if(X0 <= gL || X1 >= gR || cx == SEP_X / 8) {
    return 0;
  }
#if defined(MONO)
  if(X1 + 3 >= gbox0 && X0 <= gbox1 + 4) {
    return 0;
  }
  if(X0 < gbox0) {
    return 0;
  }
  if(gn && X1 + 6 >= gtx0 && X0 < gtx0 + gn * ADV + 5) {
    return 0;
  }
  return 1;
#else
  if(X1 >= gbox0 - 1 && X0 <= gbox1 + 1) {
    return 0;
  }
  if(X1 >= gtx0 && X0 < gtx0 + gn * ADV) {
    return 0;
  }
  if(X0 >= ggloss0 && X1 <= ggloss1) {
    return 1;
  }
  if(X1 < ggloss0 || X0 > ggloss1) {
    return 2;
  }
  return 0;
#endif
}
#if defined(MONO)
static unsigned char cache[2][CH];
#define SAVE(k) memcpy(cache[k], mb, CH)
#define PUT(k, cx, cy) blit_bytes(cx, cy, cache[k])
#elif (defined(GFX_CGA4) && CGA_BAR == 2) || defined(PL16)
static unsigned char cache[2][sizeof(cb4)];
#define SAVE(k) do { planes4(); memcpy(cache[k], cb4, sizeof(cb4)); } while(0)
#define PUT(k, cx, cy) do { memcpy(cb4, cache[k], sizeof(cb4)); write4(cx, cy); } while(0)
#else
static unsigned char cache[2][CH][8];
#define SAVE(k) memcpy(cache[k], pix, sizeof(pix))
#define PUT(k, cx, cy) do { memcpy(pix, cache[k], sizeof(pix)); blit(cx, cy); } while(0)
#endif
/* n cells from cx of row cy, all the kept cell k: on two colours, EGA and
   VGA each pixel row of them is one value, filled across (planes of one
   colour in a single write on EGA and VGA); elsewhere cell by cell */
static unsigned short ptr_row(unsigned short Y);
#if defined(GFX_EGA) || defined(GFX_VGA)
static void vrow(unsigned short off, const unsigned char *q, unsigned short n);
#endif
static void
put_run(unsigned char k, unsigned char cx, unsigned char cy, unsigned char n)
{
#if defined(MONO) || defined(GFX_EGA) || defined(GFX_VGA)
  if(n > 1 && skx1 >= skx2 && cx + n <= SW && cy < SH) {
    unsigned char r;
    for(r = 0; r < CH; ++r) {
      unsigned short off = ptr_row((unsigned short)cy * CH + r) + cx;
#if defined(MONO)
      unsigned char v = cache[k][r];
      unsigned short cnt = n;
#if (defined(GFX_CGA) && !defined(GFX_LCD)) || (!defined(GFX_CGA) && !defined(GFX_HERC))
      v = ~v;
#endif
      __asm__ volatile ("push %%es\n\tmov %%dx,%%es\n\tcld\n\trep stosb\n\tpop %%es"
                        : "+D" (off), "+c" (cnt)
                        : "a" ((unsigned short)v),
                          "d" ((unsigned short)((unsigned long)VRAM >> 16))
                        : "memory", "cc");
#else
      unsigned char q[4];
      q[0] = cache[k][r];
      q[1] = cache[k][CH + r];
      q[2] = cache[k][2 * CH + r];
      q[3] = cache[k][3 * CH + r];
      vrow(off, q, n);
#endif
    }
    return;
  }
#endif
  while(n--) {
    PUT(k, cx, cy);
    ++cx;
  }
}

#if defined(MONO) || defined(GFX_CGA4)
/* The part of the bar above the title row: the last gabove pixel rows of
   the cell row above, written into video memory over what is there */
static void
top_line(void)
{
  unsigned char i, k;
  if(gy == 0) {
    return;
  }
  for(k = 8 - gabove; k < 8; ++k) {
    /* k: pixel row in the cell row above; d: rows from the top of the bar */
    unsigned char d = k - (8 - gabove);
#if defined(GFX_TANDY4)
    unsigned char __far *row = VRAM + (unsigned short)PCY(gy - 1) * 320 +
      ((unsigned short)(k & 3) << 13) + (k >> 2) * 160;
#else
    unsigned char __far *row = VRAM + (unsigned short)PCY(gy - 1) * 320 +
      ((k & 1) ? 0x2000 : 0) + (k >> 1) * 80;
#endif
    unsigned char stripe = gactive && gabove == BAR_ABOVE && d == 2;
    unsigned char shadow = d >= SHY + 1;
    for(i = gx; i <= gxr; ++i) {
      unsigned short X0 = i * 8;
#if defined(MONO)
      unsigned char ink, area = SPAN(X0, gL, gR + (shadow ? SHX : 0));
      if(d == 0) {
        ink = SPAN(X0, gL + 1, gR - 1);           /* frame, corners cut */
        area = SPAN(X0, gL + 1, gR - 1);
      } else {
        ink = SPAN(X0, gL, gL) | SPAN(X0, gR, gR);
        if(stripe) {
          ink |= SPAN(X0, gL + 2, gR - 2);
        }
        if(shadow) {
          ink |= SPAN(X0, gR + 1, gR + SHX);
        }
      }
      row[i] = (row[i] | area) & ~ink;            /* ink is 0 on the screen */
#else
      unsigned char c;
      for(c = 0; c < 8; ++c) {
        unsigned short X = X0 + c;
        unsigned char col = 255, e = gactive ? C_EDGE_A : C_EDGE_I;
        if(d == 0) {
          if(X >= gL + 1 && X <= gR - 1) {
            col = e;
          }
        } else if(X >= gL && X <= gR) {
          col = (X <= gL + 1 || X >= gR - 1) ? e :
                (stripe && X >= gL + 3 && X <= gR - 3) ? C_BAR_AT : C_PAPER;
        } else if(shadow && X > gR && X <= gR + SHX) {
          if(((X ^ (k + (gy - 1) * 8)) & 1) == 0) {
            col = C_SH1;
          }
        }
        if(col != 255) {
#if defined(GFX_TANDY4)
          /* the low bit of the eight pixels, then the high bit */
          unsigned char __far *b = row + i * 2;
          unsigned char m = 0x80 >> c;
          b[0] = (col & 1) ? (b[0] | m) : (b[0] & ~m);
          b[1] = (col & 2) ? (b[1] | m) : (b[1] & ~m);
#else
          unsigned char __far *b = row + i * 2 + (c >> 2);
          unsigned char sh = 6 - 2 * (c & 3);
          *b = (*b & ~(3 << sh)) | (col << sh);
#endif
        }
      }
#endif
    }
  }
}
#endif

/* a composed window cell to the screen */
#if defined(MONO)
#define BLITW(cx, cy) blit_bytes(cx, cy, mb)
#elif (defined(GFX_CGA4) && CGA_BAR == 2) || defined(PL16)
#define BLITW(cx, cy) blit_planes(cx, cy)
#else
#define BLITW(cx, cy) blit(cx, cy)
#endif

/* the title row from cell x0 to x1 */
static void
title_row(unsigned char x0, unsigned char x1)
{
  unsigned char i, k, n, have = 0;
  for(i = x0; i <= x1; ) {
    if(SKIP(i, gy)) {
      ++i;
      continue;                         /* copied with the window */
    }
    k = title_kind(i);
    if(k) {
      if(!(have & k)) {
        title_cell(i);
        SAVE(k - 1);
        have |= k;
      }
      for(n = 1; i + n <= x1 && !SKIP(i + n, gy) && title_kind(i + n) == k; ++n);
      put_run(k - 1, i, gy, n);
      i += n;
    } else {
      title_cell(i);
      BLITW(i, gy);
      ++i;
    }
  }
}

#if !defined(MONO) && !defined(GFX_CGA4)
/* 1 when the desktop has the same pixel rows in cell rows a and b (away
   from the icon column line): a side cell of a window composed for one
   serves the other */
static unsigned char
desk_rows_same(unsigned char a, unsigned char b)
{
#if defined(GFX_EGA) || defined(GFX_VGA)
  /* a cell row's pattern rows as a number, worked out once: the pattern of
     its first row when it is all in one shading band (the checker repeats
     every two rows and CH is even), its row number plus 16 if a band
     changes inside it */
  static unsigned char key[SH], known;
  if(!known) {
    unsigned char r, i;
    for(r = 0; r < SH; ++r) {
      unsigned short y = (unsigned short)r * CH;
      key[r] = DESKQ(y);
      for(i = 1; i < CH; ++i) {
        if(DESK_BAND(y + i) != DESK_BAND(y)) {
          key[r] = r + 16;
        }
      }
    }
    known = 1;
  }
  return key[a] == key[b];
#elif defined(GFX_MCGA)
  unsigned char i;
  unsigned short ya = (unsigned short)a * CH, yb = (unsigned short)b * CH;
  for(i = 0; i < CH; ++i) {
    if(mdesk[ya + i] != mdesk[yb + i]) {
      return 0;
    }
  }
  return 1;
#else
  (void)a; (void)b;
  return 1;                             /* one colour */
#endif
}
#endif
static void
draw_windowborders(unsigned char x, unsigned char y, unsigned char w,
                   unsigned char h, unsigned char clipy1,
                   unsigned char clipy2, unsigned char focus,
                   const char *title, unsigned char titlelen)
{
  unsigned char i, r;
  set_geom(x, y, w, h, (focus & (CTK_FOCUS_WINDOW | CTK_FOCUS_DIALOG)) != 0,
           title, titlelen);
  gkf_title = gkf_close = 0;
  if(y >= clipy1 && y < clipy2) {
    title_row(gx, gxr);
#if defined(MONO) || defined(GFX_CGA4)
    top_line();
#endif
  }
  /* the side cells of the middle rows are alike: compose each once and copy
     it down, again only where the desktop under the shadow changes */
  {
    unsigned char lpix[CH][8], rpix[CH][8], key = 255;
#if !defined(MONO) && !defined(GFX_CGA4)
    unsigned char krow = 255;
#endif
    for(r = y + 1; r < gyb; ++r) {
      if(r < clipy1 || r >= clipy2) {
        continue;
      }
#if defined(MONO) || defined(GFX_CGA4)
      if(key == 255 || r == 1 || r == 2 || r >= SH - 3 ||
         gx == SEP_X / 8 || gxr == SEP_X / 8 ||
         (CH & 7 && ((r * CH) & 7) != key)) {
        /* (cells of 14 rows meet the 8-row wallpaper at another row each
           time: key keeps the row it starts at) */
#else
      if(krow == 255 ||
#if !defined(GFX_EGA) && !defined(GFX_VGA)
         r == 1 || r == 2 || r >= SH - 3 ||
#endif
         gx == SEP_X / 8 || gxr == SEP_X / 8 || !desk_rows_same(r, krow)) {
        /* (the desktop under the shadow: the same pixel rows as the cell
           composed last, or compose again) */
        krow = r;
#endif
        key = (r * CH) & 7;
        wcell(gx, r);
#if defined(MONO)
        memcpy(lpix[0], mb, CH);
#elif (defined(GFX_CGA4) && CGA_BAR == 2) || defined(PL16)
        planes4();
        memcpy(lpix[0], cb4, sizeof(cb4));
#else
        memcpy(lpix, pix, sizeof(pix));
#endif
        wcell(gxr, r);
#if defined(MONO)
        memcpy(rpix[0], mb, CH);
#elif (defined(GFX_CGA4) && CGA_BAR == 2) || defined(PL16)
        planes4();
        memcpy(rpix[0], cb4, sizeof(cb4));
#else
        memcpy(rpix, pix, sizeof(pix));
#endif
      }
#if defined(MONO)
      blit_bytes(gx, r, lpix[0]);
      blit_bytes(gxr, r, rpix[0]);
#elif (defined(GFX_CGA4) && CGA_BAR == 2) || defined(PL16)
      memcpy(cb4, lpix[0], sizeof(cb4));
      write4(gx, r);
      memcpy(cb4, rpix[0], sizeof(cb4));
      write4(gxr, r);
#else
      memcpy(pix, lpix, sizeof(pix));
      blit(gx, r);
      memcpy(pix, rpix, sizeof(pix));
      blit(gxr, r);
#endif
    }
  }
  if(gyb >= clipy1 && gyb < clipy2) {
    unsigned char have = 0;
    for(i = gx; i <= gxr; ++i) {
      unsigned short X0 = i * 8;
      if(X0 >= gL + SHX + 2 && X0 + 7 < gR && i != SEP_X / 8) {
        unsigned char n = 1;
        if(!have) {
          wcell(i, gyb);
          SAVE(0);
          have = 1;
        }
        while(i + n <= gxr && (i + n) * 8 + 7 < gR && i + n != SEP_X / 8) {
          ++n;
        }
        put_run(0, i, gyb, n);
        i += n - 1;
      } else {
        wcell(i, gyb);
        BLITW(i, gyb);
      }
    }
  }
}
/*---------------------------------------------------------------------------*/
/* Text in windows */
static unsigned char cursx, cursy;
#define gotoxy(x, y) do { cursx = (x); cursy = (y); } while(0)

/* a letter on the row colours of rowbg, into mb (two colours) or pix */
static void
comp_text(unsigned char c, unsigned char fg)
{
#if defined(MONO)
  const unsigned char *g;
  unsigned char r;
  for(r = 0; r < CH; ++r) {
    mb[r] = -rowbg[r];                  /* C_INK is 1: 0xff, C_PAPER 0 */
  }
  if(c == ' ') {
    return;
  }
  g = glyph(c);
  if(fg == C_INK) {
    for(r = 0; r < CH; ++r) {
      mb[r] |= g[r];
    }
  } else {
    for(r = 0; r < CH; ++r) {
      mb[r] &= ~g[r];
    }
  }
#elif defined(GFX_EGA) || defined(GFX_VGA)
  /* each plane: the background bit where the letter has none, the
     colour bit where it has */
  /* plane k: the background b, with the letter's bits turned to the
     colour: b ^ (d & m), d = b ^ colour. b and d of the whole cell are
     kept for the last row colours and colour (they change seldom along a
     line of text); a space is b, a letter goes through a loop in
     assembly, two rows at a time, four planes, with word operations */
  unsigned char eq;
  {
    const unsigned char *a = rowbg, *b = tc_bg;
    unsigned short n = CH;
    __asm__ volatile ("push %%es\n\tpush %%ds\n\tpop %%es\n\tcld\n\t"
                      "repe cmpsb\n\tmov $0,%%al\n\tjne 1f\n\tinc %%al\n"
                      "1:\tpop %%es"
                      : "=a" (eq), "+S" (a), "+D" (b), "+c" (n)
                      : : "memory", "cc");
  }
  if(!eq || fg != tc_fg) {
    unsigned char r, k;
    memcpy(tc_bg, rowbg, CH);
    tc_fg = fg;
    for(k = 0; k < 4; ++k) {
      unsigned char f = (fg >> k) & 1 ? 0xff : 0;
      for(r = 0; r < CH; ++r) {
        unsigned char b = (rowbg[r] >> k) & 1 ? 0xff : 0;
        tc_bd[k * CH + r] = b;
        tc_bd[(4 + k) * CH + r] = b ^ f;
      }
    }
  }
  if(c == ' ') {
    memcpy(cb4, tc_bd, 4 * CH);
  } else {
    const unsigned char *g = glyph(c);
    const unsigned char *bd = tc_bd;
    unsigned char *op = cb4;
    unsigned short n = CH / 2;
    __asm__ volatile ("cld\n"
                      "1:\tlodsw\n\t"
                      "mov %%ax,%%dx\n\tand %c[d0](%%bx),%%dx\n\txor (%%bx),%%dx\n\tmov %%dx,(%%di)\n\t"
                      "mov %%ax,%%dx\n\tand %c[d1](%%bx),%%dx\n\txor %c[c1](%%bx),%%dx\n\tmov %%dx,%c[c1](%%di)\n\t"
                      "mov %%ax,%%dx\n\tand %c[d2](%%bx),%%dx\n\txor %c[c2](%%bx),%%dx\n\tmov %%dx,%c[c2](%%di)\n\t"
                      "and %c[d3](%%bx),%%ax\n\txor %c[c3](%%bx),%%ax\n\tmov %%ax,%c[c3](%%di)\n\t"
                      "add $2,%%bx\n\tadd $2,%%di\n\tloop 1b"
                      : "+S" (g), "+D" (op), "+c" (n), "+b" (bd)
                      : [c1] "i" (CH), [c2] "i" (2 * CH), [c3] "i" (3 * CH),
                        [d0] "i" (4 * CH), [d1] "i" (5 * CH), [d2] "i" (6 * CH), [d3] "i" (7 * CH)
                      : "ax", "dx", "memory", "cc");
  }
#elif defined(PL16)
  unsigned char r;
  const unsigned char *g = c != ' ' ? glyph(c) : NULL;
  for(r = 0; r < CH; ++r) {
    unsigned char bg = rowbg[r];
    unsigned char q0 = (bg & 1) ? 0xff : 0, q1 = (bg & 2) ? 0xff : 0,
      q2 = (bg & 4) ? 0xff : 0, q3 = (bg & 8) ? 0xff : 0;
    if(g) {
      FILL16(g[r], fg);
    }
    P0[r] = q0; P1[r] = q1; P2[r] = q2; P3[r] = q3;
  }
#elif defined(GFX_CGA4)
  unsigned char r;
  const unsigned char *g = c != ' ' ? glyph(c) : NULL;
  for(r = 0; r < 8; ++r) {
    unsigned char bg = rowbg[r], p1 = (bg & 2) ? 0xff : 0, p0 = (bg & 1) ? 0xff : 0;
    if(g) {
      unsigned char m = g[r];
      p1 = (fg & 2) ? (p1 | m) : (p1 & ~m);
      p0 = (fg & 1) ? (p0 | m) : (p0 & ~m);
    }
    P1[r] = p1;
    P0[r] = p0;
  }
#else
  pix_rows();
  if(c != ' ') {
    pix_glyph(c, fg);
  }
#endif
}
#if defined(MONO)
#define BLITC(cx, cy) blit_bytes(cx, cy, mb)
#elif defined(GFX_CGA4) || defined(PL16)
#define BLITC(cx, cy) blit_planes(cx, cy)
#else
#define BLITC(cx, cy) blit(cx, cy)
#endif
static void
text_cell(unsigned char c, unsigned char fg)
{
  comp_text(c, fg);
  BLITC(cursx++, cursy);
}
#if defined(MONO) || defined(GFX_EGA) || defined(GFX_VGA)
/* A run of letters on one background (all rows of rowbg alike), straight
   to video memory: on two colours each pixel row of a letter is the
   background byte with the glyph or-ed in or cleared; on EGA and VGA the
   planes where letter and background differ take the glyph or its
   inverse, a write for each group of planes, the others are filled.
   The same pixels as text_cell gives, letter by letter. */
static const unsigned char no_glyph[CH + 1];
static unsigned short ptr_row(unsigned short Y);
#if defined(GFX_EGA) || defined(GFX_VGA)
static void vrows(unsigned short off, const unsigned char *q, unsigned short n,
                  unsigned short rows, unsigned short step);
#endif
static unsigned char
text_run(const char *s, unsigned char n, unsigned char fg)
{
#if defined(MONO)
  unsigned char k;
#endif
  unsigned char r;
  unsigned short seg = (unsigned short)((unsigned long)VRAM >> 16);
  if(BARLOW) {
    return 0;                           /* (the font a row lower: cell by cell) */
  }
  for(r = 1; r < CH; ++r) {
    if(rowbg[r] != rowbg[0]) {
      return 0;                         /* bars and boxes: cell by cell */
    }
  }
#if defined(MONO)
  {
    unsigned short rowoff[CH];
    unsigned char a = -rowbg[0], orop = fg == C_INK;
#if (defined(GFX_CGA) && !defined(GFX_LCD)) || (!defined(GFX_CGA) && !defined(GFX_HERC))
    a = ~a;                             /* the bytes go to the screen inverted */
    orop = !orop;
#endif
#if defined(GFX_CGA) && CH == 8
    {
      /* CGA: the eight rows of a cell at fixed places, the glyph found in
         the font in the loop; all in one piece of assembly */
      const unsigned char *fb = barfont ? font_bar[0] - 32 * 8 : font8x8[0];
      unsigned short di = (unsigned short)PCY(cursy) * 320 + cursx, cnt = n;
      unsigned short aw = (unsigned short)a << 8;  /* AL is used: in and out */
      const char *sp = s;
#define CGA_ROWS(op) \
      "push %%es\n\tmov %[seg],%%es\n\tcld\n" \
      "1:\tlodsb\n\tcmp $32,%%al\n\tjb 2f\n\tcmp $127,%%al\n\tjbe 3f\n" \
      "2:\tmov $63,%%al\n" \
      "3:\tmov %%al,%%bl\n\txor %%bh,%%bh\n\tshl %%bx\n\tshl %%bx\n\tshl %%bx\n\tadd %%dx,%%bx\n\t" \
      ".irp r,0,1,2,3,4,5,6,7\n\tmov \\r(%%bx),%%al\n\t" op "\n\t" \
      "mov %%al,%%es:((\\r & 1) * 0x2000 + (\\r >> 1) * 80)(%%di)\n\t.endr\n\t" \
      "inc %%di\n\tloop 1b\n\tpop %%es"
      if(orop) {
        __asm__ volatile (CGA_ROWS("or %%ah,%%al")
                          : "+S" (sp), "+D" (di), "+c" (cnt), "+a" (aw)
                          : "d" (fb), [seg] "m" (seg)
                          : "bx", "memory", "cc");
      } else {
        __asm__ volatile (CGA_ROWS("not %%al\n\tand %%ah,%%al")
                          : "+S" (sp), "+D" (di), "+c" (cnt), "+a" (aw)
                          : "d" (fb), [seg] "m" (seg)
                          : "bx", "memory", "cc");
      }
#undef CGA_ROWS
      cursx += n;
      return 1;
    }
#endif
    for(r = 0; r < CH; ++r) {
      rowoff[r] = ptr_row((unsigned short)cursy * CH + r) + cursx;
    }
    for(k = 0; k < n; ++k) {
      unsigned char c = (unsigned char)s[k];
      const unsigned char *g = c == ' ' ? no_glyph : glyph(c);
      const unsigned short *t = rowoff;
      unsigned short cnt = CH, kw = k, aw = (unsigned short)a << 8;
      if(orop) {
        __asm__ volatile ("push %%es\n\tmov %%dx,%%es\n\tcld\n"
                          "1:\tlodsb\n\tor %%ah,%%al\n\tmov (%%bx),%%di\n\t"
                          "add %[k],%%di\n\tmov %%al,%%es:(%%di)\n\t"
                          "add $2,%%bx\n\tloop 1b\n\tpop %%es"
                          : "+S" (g), "+b" (t), "+c" (cnt), "+a" (aw)
                          : "d" (seg), [k] "m" (kw)
                          : "di", "memory", "cc");
      } else {
        __asm__ volatile ("push %%es\n\tmov %%dx,%%es\n\tcld\n"
                          "1:\tlodsb\n\tnot %%al\n\tand %%ah,%%al\n\tmov (%%bx),%%di\n\t"
                          "add %[k],%%di\n\tmov %%al,%%es:(%%di)\n\t"
                          "add $2,%%bx\n\tloop 1b\n\tpop %%es"
                          : "+S" (g), "+b" (t), "+c" (cnt), "+a" (aw)
                          : "d" (seg), [k] "m" (kw)
                          : "di", "memory", "cc");
      }
    }
  }
#else
  {
    /* plane p of a cell: background bit b, letter bit f: b == f a fill;
       b 0, f 1 the glyph; b 1, f 0 its inverse */
    unsigned char q[4], gm = 0, nm = 0, p, bg = rowbg[0];
    unsigned short off0 = ptr_row((unsigned short)cursy * CH) + cursx;
    for(p = 0; p < 4; ++p) {
      unsigned char b = (bg >> p) & 1, f = (fg >> p) & 1;
      q[p] = b ? 0xff : 0;
      if(!b && f) {
        gm |= 1 << p;
      } else if(b && !f) {
        nm |= 1 << p;
      }
    }
    if((gm | nm) != 0x0f) {
      vrows(off0, q, n, CH, 80);        /* the planes the letters leave alone */
    }
    for(p = 0; p < 2; ++p) {
      unsigned char m = p ? nm : gm;
      if(!m) {
        continue;
      }
      outb(0x3c5, m);                   /* map mask (the index stays on 2) */
      {
        /* each letter: its glyph found in bfont, CH rows of 80 bytes */
        const unsigned char *fb = bfont[0];
        const char *sp = s;
        unsigned short di = off0, cnt = n;
#define EGA_ROWS(op) \
        "push %%es\n\tmov %[seg],%%es\n\tcld\n" \
        "1:\tlodsb\n\tcmp $32,%%al\n\tjb 2f\n\tcmp $127,%%al\n\tjbe 3f\n" \
        "2:\tmov $63,%%al\n" \
        "3:\tsub $32,%%al\n\tmov %[ch],%%bl\n\tmul %%bl\n\tmov %%ax,%%bx\n\tadd %%dx,%%bx\n\t" \
        ".set alci_r,0\n\t.rept %c[ch]\n\tmov alci_r(%%bx),%%al\n\t" op "\n\t" \
        "mov %%al,%%es:(alci_r*80)(%%di)\n\t.set alci_r,alci_r+1\n\t.endr\n\t" \
        "inc %%di\n\tdec %%cx\n\tjz 4f\n\tjmp 1b\n4:\tpop %%es"
        if(!p) {
          __asm__ volatile (EGA_ROWS("")
                            : "+S" (sp), "+D" (di), "+c" (cnt)
                            : "d" (fb), [seg] "m" (seg), [ch] "i" (CH)
                            : "ax", "bx", "memory", "cc");
        } else {
          __asm__ volatile (EGA_ROWS("not %%al")
                            : "+S" (sp), "+D" (di), "+c" (cnt)
                            : "d" (fb), [seg] "m" (seg), [ch] "i" (CH)
                            : "ax", "bx", "memory", "cc");
        }
#undef EGA_ROWS
      }
    }
    outb(0x3c5, 0x0f);
  }
#endif
  cursx += n;
  return 1;
}
#endif
static void blank(unsigned char len);
static void
text(const char *s, unsigned char len, unsigned char fg)
{
#if defined(MONO) || defined(GFX_EGA) || defined(GFX_VGA)
  const char *s0 = s;
  if(skx1 >= skx2 && cursy < SH && cursx < SW && len > 1) {
    unsigned char n = 0;
    while(n < len && s[n] && cursx + n < SW) {
      ++n;
    }
    {
      /* trailing spaces (the rest of an editor or shell line) are filled
         as a blank: the same pixels, the space cell kept */
      unsigned char t = n;
      while(t > 0 && s[t - 1] == ' ') {
        --t;
      }
      if(n - t > 1) {
        if(t > 1 && text_run(s, t - 1, fg)) {
          s += t - 1;
          len -= t - 1;
          t = 1;
        }
        while(t--) {
          text_cell((unsigned char)*s++, fg);
          --len;
        }
        blank(n - (s - s0));
        return;
      }
    }
    if(n > 1 && text_run(s, n - 1, fg)) {
      /* the last letter as before, so the cell kept (mb, cb4) is the same */
      s += n - 1;
      len -= n - 1;
    }
  }
#endif
  while(len-- && *s) {
    text_cell((unsigned char)*s++, fg);
  }
}
/* a label's text: a character with the top bit set is shown as a cursor
   (the editor's), drawn as the cursor of a text entry */
static void
label_text(const char *s, unsigned char len)
{
  while(len && *s) {
    unsigned char k = 0;
    while(k < len && s[k] && !((unsigned char)s[k] & 0x80)) {
      ++k;
    }
    if(k) {
      text(s, k, C_INK);
      s += k;
      len -= k;
    }
    if(len && *s) {
      rows_solid(C_INK);
#if !defined(MONO)
      rows_bar(1);
#endif
#if defined(MONO)
      text_cell((unsigned char)*s & 0x7f, C_PAPER);
#else
      text_cell((unsigned char)*s & 0x7f, C_TITLE_A);
#endif
      rows_solid(C_PAPER);
      ++s;
      --len;
    }
  }
}
static unsigned short ptr_row(unsigned short Y);
#if defined(GFX_EGA) || defined(GFX_VGA)
static void vrow(unsigned short off, const unsigned char *q, unsigned short n);
static void vrows(unsigned short off, const unsigned char *q, unsigned short n,
                  unsigned short rows, unsigned short step);
#endif
static void
blank(unsigned char len)
{
  if(len == 0) {
    return;
  }
#if defined(MONO) || defined(GFX_EGA) || defined(GFX_VGA)
  /* the cells are alike: each pixel row of them is one value, filled across
     (with nothing to leave out, ctk_gfx_skip); on EGA and VGA a plain
     background is one block for all the rows. The cell composed is kept
     for whoever draws it again (blit_again). */
  if(skx1 >= skx2 && cursx + len <= SW && cursy < SH) {
    unsigned char r;
    comp_text(' ', C_INK);
#if defined(GFX_EGA) || defined(GFX_VGA)
    for(r = 1; r < CH && rowbg[r] == rowbg[0]; ++r);
    if(r == CH) {
      unsigned char q[4];
      q[0] = cb4[0];
      q[1] = cb4[CH];
      q[2] = cb4[2 * CH];
      q[3] = cb4[3 * CH];
      vrows(ptr_row((unsigned short)cursy * CH) + cursx, q, len, CH, 80);
      cursx += len;
      return;
    }
#endif
    for(r = 0; r < CH; ++r) {
      unsigned short off = ptr_row((unsigned short)cursy * CH + r) + cursx;
#if defined(MONO)
      unsigned char v = mb[r];
      unsigned short n = len;
#if (defined(GFX_CGA) && !defined(GFX_LCD)) || (!defined(GFX_CGA) && !defined(GFX_HERC))
      v = ~v;
#endif
      __asm__ volatile ("push %%es\n\tmov %%dx,%%es\n\tcld\n\trep stosb\n\tpop %%es"
                        : "+D" (off), "+c" (n)
                        : "a" ((unsigned short)v),
                          "d" ((unsigned short)((unsigned long)VRAM >> 16))
                        : "memory", "cc");
#else
      unsigned char q[4];
      q[0] = cb4[r];
      q[1] = cb4[CH + r];
      q[2] = cb4[2 * CH + r];
      q[3] = cb4[3 * CH + r];
      vrow(off, q, len);
#endif
    }
    cursx += len;
    return;
  }
#endif
  text_cell(' ', C_INK);
  while(--len) {
    blit_again(cursx++, cursy);
  }
}
/*---------------------------------------------------------------------------*/
/* BIOS video mode, from user space: ELKS runs in real mode. */
static void
set_mode(unsigned char mode)
{
  bios10(mode, 0);
}
/* the BIOS video mode at start, given back at the end */
static unsigned char
get_mode(void)
{
  unsigned short ax = 0x0f00, bx = 0;
  __asm__ volatile ("push %%bp\n\tint $0x10\n\tpop %%bp"
                    : "+a" (ax), "+b" (bx)
                    : : "cx", "dx", "si", "di", "memory", "cc");
  return ax & 0x7f;
}
static unsigned char start_mode = 3;

#if defined(GFX_HERC)
/* Hercules graphics: no BIOS mode, the 6845 is programmed here (values of
   the Hercules technical reference, as in the nano-X driver of ELKS) */
static void
crtc(const unsigned char *v, unsigned char n)
{
  unsigned char i;
  for(i = 0; i < n; ++i) {
    outb(0x3b4, i);
    outb(0x3b5, v[i]);
  }
}
static const unsigned char herc_gfx[10] = {
  0x35, 0x2d, 0x2e, 0x07, 0x5b, 0x02, 0x57, 0x57, 0x02, 0x03
};
static const unsigned char herc_txt[12] = {
  0x61, 0x50, 0x52, 0x0f, 0x19, 0x06, 0x19, 0x19, 0x02, 0x0d, 0x0b, 0x0c
};
static void
herc_graphics(void)
{
  unsigned short i;
  outb(0x3bf, 3);                       /* allow graphics, both pages */
  outb(0x3b8, 0x02);                    /* graphics, video off */
  crtc(herc_gfx, 10);
  for(i = 0; i < 0x8000; ++i) {
    VRAM[i] = 0;                        /* page 0, black */
  }
  outb(0x3b8, 0x0a);                    /* graphics, video on, page 0 */
}
#endif

void
ctk_cga_exit(void)
{
#if defined(GFX_HERC)
  outb(0x3b8, 0);
  outb(0x3bf, 0);
  crtc(herc_txt, 12);
  set_mode(7);
#else
  set_mode(start_mode);
#endif
  ioctl(0, DCREL_GRAPH, 0);
}

#if defined(GFX_MCGA) || defined(GFX_VGA)
static void
dac(unsigned char i, const unsigned char *rgb)
{
  outb(0x3c8, i);
  outb(0x3c9, rgb[0] >> 2);
  outb(0x3c9, rgb[1] >> 2);
  outb(0x3c9, rgb[2] >> 2);
}
#endif
#if defined(GFX_MCGA)
#define GFX_PALETTE_ONLY
#include "gfx-icons.h"
static void
mix(unsigned char *o, const unsigned char *a, const unsigned char *b,
    unsigned char t, unsigned char n)
{
  unsigned char k;
  for(k = 0; k < 3; ++k) {
    o[k] = (unsigned char)((a[k] * (unsigned short)(n - t) + b[k] * (unsigned short)t) / n);
  }
}
#endif

static void
palette(void)
{
#if defined(GFX_TANDY4)
  /* palette registers (BIOS 10h/00h): black, light cyan, yellow, white, as
     on the theme trial; yellow takes the place of CGA's magenta */
  bios10(0x1000, 0x0000);
  bios10(0x1000, 0x0b01);
  bios10(0x1000, 0x0e02);
  bios10(0x1000, 0x0f03);
#elif defined(GFX_CGA4)
  bios10(0x0b00, 0x0101);       /* palette 1: cyan, magenta, white */
  bios10(0x0b00, 0x0010);       /* high intensity, black background */
#elif defined(GFX_EGA)
  unsigned char i, k, v;
  for(i = 0; i < 16; ++i) {
    /* EGA colour byte: bits 0-2 B G R at 2/3, bits 3-5 b g r at 1/3 */
    v = 0;
    for(k = 0; k < 3; ++k) {
      unsigned char c = pal16[i][2 - k];
      if(c >= 170) v |= 1 << k;
      if(c == 85 || c == 255) v |= 8 << k;
    }
    bios10(0x1000, ((unsigned short)v << 8) | i);
  }
#elif defined(GFX_VGA)
  unsigned char i;
  for(i = 0; i < 16; ++i) {
    bios10(0x1000, ((unsigned short)i << 8) | i);    /* register i -> DAC i */
    dac(i, pal16[i]);
  }
#elif defined(GFX_MCGA)
  unsigned char i, o[3], s1[3], s2[3];
  static const unsigned char black[3] = {0, 0, 0};
  for(i = 0; i < 11; ++i) {
    dac(i, fixed[i]);
  }
  for(i = 0; i < 8; ++i) {
    /* graded bars: rows 0-3 from colour 0 to 1, rows 4-7 from 2 to 3 */
    mix(o, bar_a[i < 4 ? 0 : 2], bar_a[i < 4 ? 1 : 3], i & 3, 3);
    dac(C_BAR_A + i, o);
    mix(o, bar_i[i < 4 ? 0 : 2], bar_i[i < 4 ? 1 : 3], i & 3, 3);
    dac(C_BAR_I + i, o);
  }
  for(i = 0; i < DESK_STEPS; ++i) {
    mix(o, desk_rgb[0], desk_rgb[1], i, DESK_STEPS - 1);
    dac(C_DESK + i, o);
    mix(s1, o, fixed[C_SHBASE], 9, 20);
    dac(C_DESK_SH1 + i, s1);
    mix(s2, o, fixed[C_SHBASE], 4, 20);
    dac(C_DESK_SH2 + i, s2);
  }
  (void)black;
  for(i = 0; i < GFX_ICON_PAL_N; ++i) {
    dac(GFX_ICON_PAL_BASE + i, gfx_icon_pal[i]);
  }
#endif
}

/*---------------------------------------------------------------------------*/
/* Mouse pointer: drawn over the screen with the bytes under it kept, black
   outline, white inside (the other way round where desktop and windows are
   black), hot spot at the top left. Every drawing entry
   takes it off first; the program puts it back when the drawing is done. */
#if (defined(GFX_CGA) && !defined(GFX_LCD)) || defined(GFX_TANDY4)
/* 640x200: pixels more than twice as tall as wide */
static const char *const ptr_shape[] = {
  "X.........",
  "XXX.......",
  "XoooXX....",
  "XoooooXX..",
  "XoooooooXX",
  "XoooXXXX..",
  "XoXXooX...",
  "XX..XooX..",
  ".....XX...",
};
#else
static const char *const ptr_shape[] = {
  "X.......",
  "XX......",
  "XoX.....",
  "XooX....",
  "XoooX...",
  "XooooX..",
  "XoooooX.",
  "XooooooX",
  "XooXXXXX",
  "XoXXoX..",
  "XX.XoX..",
  "X...XoX.",
  "....XoX.",
  ".....XX.",
};
#endif
#define PTR_H (sizeof(ptr_shape) / sizeof(ptr_shape[0]))
#define PTR_PW ((unsigned short)SW * 8)
#define PTR_PH ((unsigned short)SH * CH)
/* bytes kept for eight pixels of a row, and their step in video memory */
#if defined(MONO)
#define GB 1
#define GSTEP 1
#elif defined(GFX_CGA4)                 /* and Tandy 640x200 */
#define GB 2
#define GSTEP 2
#elif defined(GFX_TANDY)
#define GB 4
#define GSTEP 4
#elif defined(GFX_MCGA)
#define GB 8
#define GSTEP 8
#else                                   /* EGA, VGA: a byte in each plane */
#define GB 4
#define GSTEP 1
#endif
#if defined(MONO)
#define PTR_WHITE 1
#elif defined(GFX_CGA4)
#define PTR_WHITE 3
#elif defined(GFX_TANDY)
#define PTR_WHITE 15
#else
#define PTR_WHITE 1                     /* EGA, VGA, MCGA: colour 1 */
#endif

static unsigned char ptr_on;            /* drawn */
static unsigned short ptr_x, ptr_y;
static unsigned char ptr_save[PTR_H][3][GB];
static unsigned char ptr_used[PTR_H];   /* the groups of eight pixels kept, a bit each */

/* video memory offset of pixel row Y of the screen */
static unsigned short
ptr_raw(unsigned short Y)
{
#if defined(GFX_TANDY) || defined(GFX_TANDY4)
  return (Y & 3) * 0x2000 + (Y >> 2) * 160;
#elif defined(GFX_CGA) || defined(GFX_CGA4)
  return (Y & 1) * 0x2000 + (Y >> 1) * 80;
#elif defined(GFX_HERC)
  return (Y & 3) * 0x2000 + (Y >> 2) * 90;
#elif defined(GFX_ATT)
  return (Y & 3) * 0x2000 + (Y >> 2) * 80;
#elif defined(GFX_MCGA)
  return Y * 320;
#else
  return Y * 80;
#endif
}
/* ... and of logical pixel row Y */
static unsigned short
ptr_row(unsigned short Y)
{
  return ptr_raw(PY(Y));
}
/* What lies under a box drawn for a short time (the Alt-Tab switcher, the
   menu of a window): kept in memory and put back when it closes, instead
   of drawing those rows again. Dropped when anything else is drawn while
   the box is up (ctk_gfx_unsave_drop): then the rows are drawn. */
void ctk_gfx_pointer_off(void);
static unsigned char *sv_buf, sv_bad, sv_x1, sv_x2, sv_y1, sv_y2;
static void
sv_vcopy(unsigned short off, unsigned char *b, unsigned short n, unsigned char out)
{
  unsigned short seg = (unsigned short)((unsigned long)VRAM >> 16);
  if(out) {                             /* memory to the screen */
    __asm__ volatile ("push %%es\n\tmov %%dx,%%es\n\tcld\n\trep movsb\n\tpop %%es"
                      : "+S" (b), "+D" (off), "+c" (n)
                      : "d" (seg)
                      : "memory", "cc");
  } else {                              /* the screen to memory */
    __asm__ volatile ("push %%ds\n\tpush %%es\n\tmov %%ds,%%ax\n\tmov %%ax,%%es\n\t"
                      "mov %%dx,%%ds\n\tcld\n\trep movsb\n\tpop %%es\n\tpop %%ds"
                      : "+S" (off), "+D" (b), "+c" (n)
                      : "d" (seg)
                      : "ax", "memory", "cc");
  }
}
static void
sv_copy(unsigned char out)
{
  unsigned short Y, Y9 = (unsigned short)sv_y2 * CH;
  unsigned short n = (unsigned short)(sv_x2 - sv_x1) * GSTEP;
  unsigned char *b = sv_buf;
#if defined(GFX_EGA) || defined(GFX_VGA)
  unsigned char p;
  outw(0x3ce, 0x0001);                  /* no set/reset */
  outw(0x3ce, 0x0003);                  /* no function */
  outw(0x3ce, 0x0005);                  /* write mode 0 */
  outw(0x3ce, 0xff08);                  /* all bits */
  for(p = 0; p < 4; ++p) {
    if(out) {
      outw(0x3c4, ((unsigned short)(1 << p) << 8) | 2);   /* map mask */
    } else {
      outw(0x3ce, ((unsigned short)p << 8) | 4);          /* read map */
    }
#endif
    for(Y = (unsigned short)sv_y1 * CH; Y < Y9; ++Y) {
      sv_vcopy(ptr_row(Y) + (unsigned short)sv_x1 * GSTEP, b, n, out);
      b += n;
    }
#if defined(GFX_EGA) || defined(GFX_VGA)
  }
  outw(0x3c4, 0x0f02);
  outw(0x3ce, 0x0004);
#endif
}
static void
sv_save(unsigned char x1, unsigned char x2, unsigned char y1, unsigned char y2)
{
  unsigned long size = (unsigned long)(x2 - x1) * GSTEP * CH * (y2 - y1);
#if defined(GFX_EGA) || defined(GFX_VGA)
  size *= 4;
#endif
  if(sv_buf != NULL || sv_bad || size > 8192) {
    return;
  }
  sv_buf = malloc((unsigned short)size);
  if(sv_buf == NULL) {
    return;
  }
  sv_x1 = x1;
  sv_x2 = x2;
  sv_y1 = y1;
  sv_y2 = y2;
  sv_copy(0);
}
/* the box closed: 1 when what was under it is back, 0 when its rows must
   be drawn */
unsigned char
ctk_gfx_unsave(void)
{
  unsigned char ok = sv_buf != NULL && !sv_bad;
  if(ok) {
    if(ptr_on) {
      ctk_gfx_pointer_off();
    }
    sv_copy(1);
  }
  free(sv_buf);
  sv_buf = NULL;
  sv_bad = 0;
  return ok;
}
/* something else was drawn while the box was up */
void
ctk_gfx_unsave_drop(void)
{
  free(sv_buf);
  sv_buf = NULL;
  sv_bad = 1;
}

static void
ptr_get(unsigned short off, unsigned char *b)
{
  unsigned char k;
#if defined(GFX_EGA) || defined(GFX_VGA)
  for(k = 0; k < 4; ++k) {
    outw(0x3ce, ((unsigned short)k << 8) | 4);       /* read map select */
    b[k] = VRAM[off];
  }
  outw(0x3ce, 4);
#else
  for(k = 0; k < GB; ++k) {
    b[k] = VRAM[off + k];
  }
#endif
}
static void
ptr_put(unsigned short off, const unsigned char *b)
{
  unsigned char k;
#if defined(GFX_EGA) || defined(GFX_VGA)
  for(k = 0; k < 4; ++k) {
    outb(0x3c5, 1 << k);                /* map mask */
    VRAM[off] = b[k];
  }
  outb(0x3c5, 0x0f);
#else
  for(k = 0; k < GB; ++k) {
    VRAM[off + k] = b[k];
  }
#endif
}
/* eight pixels s with the pixels of a black, those of w white, into d */
static void
ptr_mask(const unsigned char *s, unsigned char a, unsigned char w,
         unsigned char *d)
{
#if defined(MONO)
  d[0] = (s[0] & ~a) | w;
#elif defined(GFX_TANDY4) || defined(GFX_EGA) || defined(GFX_VGA)
  /* bit planes: white has the bits of PTR_WHITE */
  unsigned char k;
  for(k = 0; k < GB; ++k) {
    d[k] = (s[k] & ~a) | (((PTR_WHITE >> k) & 1) ? w : 0);
  }
#else
  /* packed pixels: 2, 4 or 8 bits, the left pixel in the high bits */
  unsigned char i, m = 0x80;
  memcpy(d, s, GB);
  for(i = 0; i < 8; ++i, m >>= 1) {
    if(a & m) {
      unsigned char v = (w & m) ? PTR_WHITE : 0;
#if defined(GFX_CGA4)
      unsigned char sh = 6 - 2 * (i & 3);
      d[i >> 2] = (d[i >> 2] & ~(3 << sh)) | (v << sh);
#elif defined(GFX_TANDY)
      unsigned char sh = (i & 1) ? 0 : 4;
      d[i >> 1] = (d[i >> 1] & ~(15 << sh)) | (v << sh);
#else
      d[i] = v;
#endif
    }
  }
#endif
}

void
ctk_gfx_pointer_off(void)
{
  unsigned char r, g, gx = ptr_x >> 3;
  if(!ptr_on) {
    return;
  }
  for(r = 0; r < PTR_H; ++r) {
    unsigned short off = ptr_raw(ptr_y + r) + gx * GSTEP;
    for(g = 0; g < 3; ++g) {
      if(ptr_used[r] & (1 << g)) {
        ptr_put(off + g * GSTEP, ptr_save[r][g]);
      }
    }
  }
  ptr_on = 0;
}
#define PTR_OFF() do { if(ptr_on) ctk_gfx_pointer_off(); } while(0)

/* the pointer at pixel x, y (taken off where it was) */
void
ctk_gfx_pointer(unsigned short x, unsigned short y)
{
  unsigned char r, g, c, gx = x >> 3;
  unsigned char out[GB];
  if(ptr_on && x == ptr_x && y == ptr_y) {
    return;
  }
  ctk_gfx_pointer_off();
  if(x >= PTR_PW || y >= PTR_PH) {
    return;
  }
  ptr_x = x;
  ptr_y = y;
  for(r = 0; r < PTR_H; ++r) {
    const char *s = ptr_shape[r];
    unsigned short a = 0, w = 0, off;
    unsigned char sh = x & 7, am[3], wm[3];
    ptr_used[r] = 0;
    if(y + r >= PTR_PH) {
      continue;
    }
    /* the row as 16 bits, its first pixel in the top bit, then spread over
       the three bytes of eight pixels it can touch (16-bit arithmetic: the
       long shifts went wrong with ia16-gcc) */
    for(c = 0; s[c]; ++c) {
      if(s[c] != '.') {
        a |= 0x8000U >> c;
        if(s[c] == 'o') {
          w |= 0x8000U >> c;
        }
      }
    }
    am[0] = (a >> 8) >> sh;
    am[1] = a >> sh;
    am[2] = (a << (8 - sh)) & 0xff;
    wm[0] = (w >> 8) >> sh;
    wm[1] = w >> sh;
    wm[2] = (w << (8 - sh)) & 0xff;
#if defined(GFX_INVERT) || defined(GFX_CGA4) || defined(GFX_LCD)
    /* black desktop and windows: a white outline round a black inside
       (on the LCD the same bits show a dark outline round a light inside) */
    wm[0] = am[0] & ~wm[0];
    wm[1] = am[1] & ~wm[1];
    wm[2] = am[2] & ~wm[2];
#endif
    off = ptr_raw(y + r) + gx * GSTEP;
    for(g = 0; g < 3 && gx + g < SW; ++g) {
      unsigned char a8 = am[g], w8 = wm[g];
      if(a8) {
        ptr_get(off + g * GSTEP, ptr_save[r][g]);
        ptr_mask(ptr_save[r][g], a8, w8, out);
        ptr_put(off + g * GSTEP, out);
        ptr_used[r] |= 1 << g;
      }
    }
  }
  ptr_on = 1;
}

/*---------------------------------------------------------------------------*/
/* Cell rows y1 .. y2 - 1, columns x1 .. x2 - 1, moved n rows in video
   memory (screen cells): up for n > 0, down for n < 0; the n rows left
   behind keep what they showed, for the caller to draw over. For a window
   in front with nothing over it: the shell and the editor scroll this way
   instead of drawing all their lines again. */
static void
vmove(unsigned short dst, unsigned short src, unsigned short n)
{
#if defined(GFX_EGA) || defined(GFX_VGA)
  /* (a byte at a time: each one read fills the latches its write uses) */
  __asm__ volatile ("push %%ds\n\tpush %%es\n\tmov %%ax,%%ds\n\tmov %%ax,%%es\n\t"
                    "cld\n\trep movsb\n\tpop %%es\n\tpop %%ds"
#else
  /* two bytes at a time: the string instruction's own cost per byte
     nearly halved (forward, never onto bytes not read yet) */
  __asm__ volatile ("push %%ds\n\tpush %%es\n\tmov %%ax,%%ds\n\tmov %%ax,%%es\n\t"
                    "cld\n\tshr $1,%%cx\n\trep movsw\n\tjnc 1f\n\tmovsb\n"
                    "1:\tpop %%es\n\tpop %%ds"
#endif
                    : "+S" (src), "+D" (dst), "+c" (n)
                    : "a" ((unsigned short)((unsigned long)VRAM >> 16))
                    : "memory", "cc");
}
void
ctk_gfx_scroll(unsigned char x1, unsigned char x2, unsigned char y1,
               unsigned char y2, signed char n)
{
  unsigned short Y, d = (unsigned short)(n > 0 ? n : -n) * CH;
  unsigned short top = (unsigned short)y1 * CH, bottom = (unsigned short)y2 * CH;
  unsigned short len = (unsigned short)(x2 - x1) * GSTEP, off = (unsigned short)x1 * GSTEP;
  PTR_OFF();
#if defined(GFX_EGA) || defined(GFX_VGA)
  outw(0x3ce, 0x0105);                  /* write mode 1: the four planes through the latches */
#endif
  if(n > 0) {
    for(Y = top; Y + d < bottom; ++Y) {
      vmove(ptr_row(Y) + off, ptr_row(Y + d) + off, len);
    }
  } else {
    for(Y = bottom; Y-- > top + d; ) {
      vmove(ptr_row(Y) + off, ptr_row(Y - d) + off, len);
    }
  }
#if defined(GFX_EGA) || defined(GFX_VGA)
  outw(0x3ce, 0x0005);                  /* write mode 0 */
#endif
}

/* (ALCI, D8) the same by pixels: rows y1 .. y2 - 1 (cells) moved up by n
   pixel rows (n > 0) or down; the rows left behind keep what they had */
void
ctk_gfx_scroll_px(unsigned char x1, unsigned char x2, unsigned char y1,
                  unsigned char y2, short n)
{
  unsigned short Y, d = (unsigned short)(n > 0 ? n : -n);
  unsigned short top = (unsigned short)y1 * CH, bottom = (unsigned short)y2 * CH;
  unsigned short len = (unsigned short)(x2 - x1) * GSTEP, off = (unsigned short)x1 * GSTEP;
  if(part_w != NULL) {
    /* cells of a canvas asked for (ctk_gfx_bitmap_part) and not yet drawn:
       drawn now, before the pixels move, or they would be drawn later at
       the place they had before; its redraw still to come draws nothing */
    struct ctk_widget *w = part_w;
    ctk_draw_widget(w, 0, 0, 255);
    part_w = w;
    part_x1 = part_y1 = 255;
    part_x2 = part_y2 = 0;
  }
  PTR_OFF();
#if defined(GFX_EGA) || defined(GFX_VGA)
  outw(0x3ce, 0x0105);
#endif
  if(n > 0) {
    for(Y = top; Y + d < bottom; ++Y) {
      vmove(ptr_row(Y) + off, ptr_row(Y + d) + off, len);
    }
  } else {
    for(Y = bottom; Y-- > top + d; ) {
      vmove(ptr_row(Y) + off, ptr_row(Y - d) + off, len);
    }
  }
#if defined(GFX_EGA) || defined(GFX_VGA)
  outw(0x3ce, 0x0005);
#endif
}

/* A window moved as Nano-X moves one: the cells of its inside copied in
   video memory, then only what changes drawn (ctk.c, REDRAW_MOVE). */
static void
vmove_back(unsigned short dst, unsigned short src, unsigned short n)
{
  /* the same copy from the last byte down, for a move to the right on the
     same pixel row */
  dst += n - 1;
  src += n - 1;
  __asm__ volatile ("push %%ds\n\tpush %%es\n\tmov %%ax,%%ds\n\tmov %%ax,%%es\n\t"
                    "std\n\trep movsb\n\tcld\n\tpop %%es\n\tpop %%ds"
                    : "+S" (src), "+D" (dst), "+c" (n)
                    : "a" ((unsigned short)((unsigned long)VRAM >> 16))
                    : "memory", "cc");
}
/* cell columns x1 .. x2 - 1, rows y1 .. y2 - 1, copied dx columns right
   and dy rows down */
void
ctk_gfx_move(unsigned char x1, unsigned char x2, unsigned char y1,
             unsigned char y2, signed char dx, signed char dy)
{
  unsigned short Y, top = (unsigned short)y1 * CH, bottom = (unsigned short)y2 * CH;
  unsigned short len = (unsigned short)(x2 - x1) * GSTEP;
  unsigned short so = (unsigned short)x1 * GSTEP;
  unsigned short dso = (unsigned short)(x1 + dx) * GSTEP;
  signed short d = (signed short)dy * CH;
  PTR_OFF();
  if(x2 <= x1 || y2 <= y1) {
    return;
  }
#if defined(GFX_EGA) || defined(GFX_VGA)
  outw(0x3ce, 0x0105);                  /* write mode 1: the four planes through the latches */
#endif
  if(dy > 0) {                          /* down: from the bottom row up */
    for(Y = bottom; Y-- > top; ) {
      vmove(ptr_row(Y + d) + dso, ptr_row(Y) + so, len);
    }
  } else if(dy < 0) {
    for(Y = top; Y < bottom; ++Y) {
      vmove(ptr_row(Y + d) + dso, ptr_row(Y) + so, len);
    }
  } else {
    for(Y = top; Y < bottom; ++Y) {
      if(dx > 0) {
        vmove_back(ptr_row(Y) + dso, ptr_row(Y) + so, len);
      } else {
        vmove(ptr_row(Y) + dso, ptr_row(Y) + so, len);
      }
    }
  }
#if defined(GFX_EGA) || defined(GFX_VGA)
  outw(0x3ce, 0x0005);                  /* write mode 0 */
#endif
}
/* the desktop drawn in cell columns x1 .. x2 - 1, rows y1 .. y2 - 1: a
   fill a pixel row where the desktop is one value across (as
   ctk_draw_clear does for whole rows), then the icon column line */
void
ctk_gfx_desk_rect(unsigned char x1, unsigned char x2, unsigned char y1,
                  unsigned char y2)
{
  unsigned char cx;
  PTR_OFF();
  if(y2 > DESK_END) {
    y2 = DESK_END;                      /* not the status bar */
  }
  if(ctk_gfx_bar && y1 == 0) {
    y1 = 1;                             /* nor the bar */
  }
  if(x2 > SW) {
    x2 = SW;
  }
  if(x1 >= x2 || y1 >= y2) {
    return;
  }
#if defined(GFX_EGA) || defined(GFX_VGA)
  {
    /* the white rows, the checker (two passes, every other row) and the
       grey rows: each a block */
    unsigned short ya = (unsigned short)y1 * CH, y9 = (unsigned short)y2 * CH;
    unsigned short b2 = DESK_B(2), b4 = DESK_B(4), e, n = x2 - x1;
    e = y9 < b2 ? y9 : b2;
    if(ya < e) {
      vrows(PY(ya) * 80 + x1, dpat[0], n, e - ya, 80);
    }
    ya = ya > b2 ? ya : b2;
    e = y9 < b4 ? y9 : b4;
    if(ya < e) {
      vrows(PY(ya) * 80 + x1, dpat[2 + (ya & 1)], n, (e - ya + 1) / 2, 160);
      if(ya + 1 < e) {
        vrows(PY(ya + 1) * 80 + x1, dpat[2 + ((ya + 1) & 1)], n, (e - ya) / 2, 160);
      }
    }
    ya = ya > b4 ? ya : b4;
    if(ya < y9) {
      vrows(PY(ya) * 80 + x1, dpat[1], n, y9 - ya, 80);
    }
  }
#elif defined(MONO) || defined(GFX_CGA4) || defined(GFX_TANDY) || \
    defined(GFX_MCGA)
  {
    unsigned short y, y9 = (unsigned short)y2 * CH;
    for(y = (unsigned short)y1 * CH; y < y9; ++y) {
      unsigned short off = ptr_row(y) + (unsigned short)x1 * GSTEP;
      unsigned char line = y == DESK_END * CH - 1;
#if defined(MONO)
      unsigned short n = x2 - x1;
      unsigned char v = line ? 0xff : wall[y & 7];
#if (defined(GFX_CGA) && !defined(GFX_LCD)) || (!defined(GFX_CGA) && !defined(GFX_HERC))
      v = ~v;
#endif
      unsigned short w = v | ((unsigned short)v << 8);
#elif defined(GFX_MCGA)
      unsigned short n = (unsigned short)(x2 - x1) * 8;
      unsigned char v = desk(0, y);     /* (the line comes from desk) */
      unsigned short w = v | ((unsigned short)v << 8);
      (void)line;
#else
      unsigned short n = (unsigned short)(x2 - x1) * GSTEP;
#if defined(GFX_TANDY4)
      unsigned short w = line ? 0x00ff : 0;
#elif defined(GFX_TANDY)
      unsigned short w = line ? C_ETCH0 * 0x1111 : 0x7777;
#else
      unsigned short w = line ? 0x5555 : 0;
#endif
#endif
      /* bytes: the low byte of w, then the high one, again and again (an odd
         count ends on a low byte) */
      __asm__ volatile ("push %%es\n\tmov %%dx,%%es\n\tcld\n\t"
                        "shr $1,%%cx\n\trep stosw\n\tadc %%cx,%%cx\n\trep stosb\n\tpop %%es"
                        : "+D" (off), "+c" (n)
                        : "a" (w), "d" ((unsigned short)((unsigned long)VRAM >> 16))
                        : "memory", "cc");
    }
  }
#endif
#if defined(MONO) || defined(GFX_CGA4) || defined(GFX_TANDY) || \
    defined(GFX_MCGA) || defined(GFX_EGA) || defined(GFX_VGA)
  {
    if(SEP_X / 8 >= x1 && SEP_X / 8 < x2) {
      for(; y1 < y2; ++y1) {
        desk_cell(SEP_X / 8, y1);
      }
    }
    return;
  }
#endif
  for(; y1 < y2; ++y1) {
    for(cx = x1; cx < x2; ++cx) {
      desk_cell(cx, y1);
    }
  }
}
/* the cells a window's frame and body cover: columns x1 .. x2 - 1, rows
   y1 .. y2 - 1 (the row above the title too when the title bar reaches into
   it) */
void
ctk_gfx_window_extent(struct ctk_window *w, unsigned char *x1,
                      unsigned char *x2, unsigned char *y1, unsigned char *y2)
{
  unsigned char y = w->y + 1;
  unsigned short e;
  *x1 = w->x;
  e = (unsigned short)w->x + w->w + 2;
  *x2 = e > SW ? SW : e;
#if CGA_BAR == 2
  *y1 = y >= 2 ? y - 1 : y;
#else
  *y1 = y;
#endif
  e = (unsigned short)y + w->h + 2;
  *y2 = e > SH ? SH : e;
}

/* 1 when cells x1 .. x2 - 1, y1 .. y2 - 1 (a window and the desktop round
   its frame) can be copied dx columns right and dy rows down as they are:
   the desktop under them the same there, no icon column line, away from
   the menu bar and the status bar. The frame then needs no drawing. */
unsigned char
ctk_gfx_copy_whole(unsigned char x1, unsigned char x2, unsigned char y1,
                   unsigned char y2, signed char dx, signed char dy)
{
  unsigned short Y, Y9;
  signed short d = (signed short)dy * CH;
  unsigned char s0 = SEP_X / 8, s1 = (SEP_X + 1) / 8;
  if(y1 < 2 || y2 > SH - 2 || y1 + dy < 2 || y2 + dy > SH - 2) {
    return 0;
  }
  if(!desk_nosep &&
     ((s0 >= x1 && s0 < x2) || (s1 >= x1 && s1 < x2) ||
      (s0 >= x1 + dx && s0 < x2 + dx) || (s1 >= x1 + dx && s1 < x2 + dx))) {
    return 0;
  }
  Y9 = (unsigned short)y2 * CH;
  for(Y = (unsigned short)y1 * CH; Y < Y9 && d != 0; ++Y) {
#if defined(MONO)
    if(wall[Y & 7] != wall[(Y + d) & 7]) {
      return 0;
    }
#elif defined(GFX_MCGA)
    if(mdesk[Y] != mdesk[Y + d]) {
      return 0;
    }
#elif defined(GFX_EGA) || defined(GFX_VGA)
    if(DESKQ(Y) != DESKQ(Y + d)) {
      return 0;
    }
#elif defined(GFX_CGA4) || defined(GFX_TANDY)
    (void)Y;                            /* one colour */
#else
    {
      unsigned char X;
      for(X = 0; X < 8; ++X) {
        if(desk(X, Y) != desk(X, Y + d)) {
          return 0;
        }
      }
    }
#endif
  }
  return 1;
}

/* CTK's title and close buttons where this screen draws them, for the
   mouse: the close box on the left (cells x+1, x+2) in two colours, on
   the right (x+w-1, x+w) in colour, the title button over the rest of
   the bar. (A button of width n at column c takes c .. c+n+1 of the
   window, one cell right of the border.) */
void
ctk_gfx_window_buttons(struct ctk_window *w)
{
  unsigned char rest = w->w > 3 ? w->w - 3 : 0;
#if defined(MONO)
  w->closebutton.x = 0;
  w->titlebutton.x = 2;
#else
  w->titlebutton.x = 0;
  w->closebutton.x = w->w - 2;
#endif
  w->closebutton.w = 1;
  w->titlebutton.w = rest;
}

/* A window put away as it is on the screen when it leaves the front, and
   put back when it comes to front again unchanged (same place, size and
   title; ctk.c knows whether its widgets changed meanwhile): a copy
   instead of drawing it again. The copy stays while nothing in the window
   is drawn again (ctk.c forgets it then), so going back and forth costs
   no new copy. EGA and VGA keep it in the video memory
   past the screen (copied through the latches), the other screens in
   memory outside the program (fmemalloc), two windows at most. From the
   bottom pixel row of the bar above the title down to the shadow, as a
   redraw would leave it. Hercules keeps them in its second page (B800,
   32 KB, mapped by herc_graphics and never shown), when the card has one.
   MCGA keeps none. */
#if !defined(GFX_MCGA) && !defined(NOKEEP)
#define KEEP_WINDOWS 1
#if defined(GFX_EGA) || defined(GFX_VGA) || defined(GFX_HERC)
#define KEEP_SPACE 1                    /* in the card's spare memory */
#endif
#include <malloc.h>
struct kept {
  struct ctk_window *w;
  const char *title;
  unsigned char x, y, ww, h, tl, x1, x2, lru;
  unsigned short Y1, Y2;
#if defined(GFX_EGA) || defined(GFX_VGA)
  unsigned short off;                   /* in the video memory past the screen */
#else
#if defined(GFX_HERC)
  unsigned short off;                   /* in page 1 */
#endif
  unsigned char __far *buf;
#endif
};
static struct kept kept[2];
static unsigned char kept_clock;
#if defined(KEEP_SPACE)
static unsigned short kept_base, kept_end, kept_top;   /* the free video memory */
#if !defined(GFX_HERC)
static void vmove(unsigned short dst, unsigned short src, unsigned short n);
#endif
static void
kept_space(void)
{
#if defined(GFX_HERC)
  if(kept_base == 0) {
    /* page 1 is memory of its own (not on a 32 KB card, where it is
       missing or the same as page 0): two bytes no line of page 0 uses */
    volatile unsigned char __far *p0 = (volatile unsigned char __far *)0xB0007FFFUL;
    volatile unsigned char __far *p1 = (volatile unsigned char __far *)0xB8007FFFUL;
    *p1 = 0x5a;
    *p0 = 0xa5;
    if(*p1 != 0x5a || *p0 != 0xa5) {
      kept_base = kept_end = 1;          /* no room */
      return;
    }
    *p0 = 0;
    kept_base = 16;
    kept_end = 0x8000;
    kept_top = kept_base;
  }
#else
  if(kept_base == 0) {
    unsigned short screen = (unsigned short)SH * CH * 80;
#if defined(GFX_EGA)
    unsigned short bx = 0x10;
    /* the EGA's memory: 3 is 256 KB, 64 KB a plane */
    __asm__ volatile ("push %%bp\n\tint $0x10\n\tpop %%bp"
                      : "+b" (bx)
                      : "a" (0x1200)
                      : "cx", "dx", "si", "di", "memory", "cc");
    if((bx & 0xff) != 3) {
      kept_base = kept_end = 1;          /* no room */
      return;
    }
#endif
    kept_base = (screen + 15) & ~15;
    kept_end = 0xffff;
    kept_top = kept_base;
  }
#endif
}
#endif
static void
kept_copy(struct kept *k, unsigned char out)
{
  unsigned short Y, n = (unsigned short)(k->x2 - k->x1) * GSTEP;
#if defined(GFX_EGA) || defined(GFX_VGA)
  unsigned short o = k->off;
  outw(0x3ce, 0x0105);                  /* write mode 1: the latches */
  for(Y = k->Y1; Y < k->Y2; ++Y, o += n) {
    unsigned short scr = ptr_row(Y) + k->x1;
    if(out) {
      vmove(scr, o, n);
    } else {
      vmove(o, scr, n);
    }
  }
  outw(0x3ce, 0x0005);
#else
  unsigned short seg = (unsigned short)((unsigned long)VRAM >> 16);
#if defined(GFX_HERC)
  unsigned short bseg = 0xb800, bo = k->off;
#else
  unsigned short bseg = (unsigned short)((unsigned long)k->buf >> 16);
  unsigned short bo = (unsigned short)(unsigned long)k->buf;
#endif
  for(Y = k->Y1; Y < k->Y2; ++Y, bo += n) {
    unsigned short scr = ptr_row(Y) + (unsigned short)k->x1 * GSTEP, cnt = n;
    if(out) {                           /* kept bytes to the screen */
      unsigned short si = bo;
      __asm__ volatile ("push %%ds\n\tpush %%es\n\tmov %%ax,%%es\n\tmov %%dx,%%ds\n\t"
                        "cld\n\trep movsb\n\tpop %%es\n\tpop %%ds"
                        : "+S" (si), "+D" (scr), "+c" (cnt)
                        : "a" (seg), "d" (bseg)
                        : "memory", "cc");
    } else {
      unsigned short di = bo;
      __asm__ volatile ("push %%ds\n\tpush %%es\n\tmov %%dx,%%es\n\tmov %%ax,%%ds\n\t"
                        "cld\n\trep movsb\n\tpop %%es\n\tpop %%ds"
                        : "+S" (scr), "+D" (di), "+c" (cnt)
                        : "a" (seg), "d" (bseg)
                        : "memory", "cc");
    }
  }
#endif
}
static void
kept_drop(struct kept *k)
{
#if !defined(KEEP_SPACE)
  if(k->buf != NULL) {
    fmemfree(k->buf);
  }
  k->buf = NULL;
#endif
  k->w = NULL;
}
/* the window w is gone, moved or changed: its copy too */
void
ctk_gfx_forget_window(struct ctk_window *w)
{
  unsigned char i;
  for(i = 0; i < 2; ++i) {
    if(kept[i].w == w) {
      kept_drop(&kept[i]);
    }
  }
}
/* w, in front and drawn whole, leaves the front: keep what it shows */
void
ctk_gfx_keep_window(struct ctk_window *w)
{
  unsigned char x1, x2, y1, y2, i;
  unsigned short Y1, Y2, n;
  unsigned long size;
  struct kept *k;
  for(i = 0; i < 2; ++i) {
    k = &kept[i];
    if(k->w == w && k->x == w->x && k->y == w->y && k->ww == w->w &&
       k->h == w->h && k->title == w->title && k->tl == w->titlelen) {
      k->lru = ++kept_clock;            /* the copy still shows it */
      return;
    }
  }
  ctk_gfx_forget_window(w);
  ctk_gfx_window_extent(w, &x1, &x2, &y1, &y2);
  Y1 = (unsigned short)(w->y + 1) * CH;
  if(w->y + 1 >= 2 && CGA_BAR == 2) {
    Y1 -= 1;                            /* the bar's line in the row above */
  }
  Y2 = (unsigned short)y2 * CH;
  if(Y2 > (unsigned short)DESK_END * CH) {
    return;                             /* (kept clear of the status bar) */
  }
  n = (unsigned short)(x2 - x1) * GSTEP;
  size = (unsigned long)n * (Y2 - Y1);
  /* the slot used longest ago */
  k = kept[0].w == NULL ? &kept[0] : kept[1].w == NULL ? &kept[1] :
      kept[0].lru < kept[1].lru ? &kept[0] : &kept[1];
  kept_drop(k);
#if defined(KEEP_SPACE)
  kept_space();
  if(kept_base == 1 || size > (unsigned long)(kept_end - kept_base)) {
    return;
  }
  if(size > (unsigned long)(kept_end - kept_top)) {
    for(i = 0; i < 2; ++i) {             /* start the space again */
      kept_drop(&kept[i]);
    }
    kept_top = kept_base;
  }
  k->off = kept_top;
  kept_top += (unsigned short)size;
#else
  if(size > 32768UL) {
    return;
  }
  k->buf = fmemalloc(size);
  if(k->buf == NULL) {
    return;
  }
#endif
  (void)i;
  k->w = w;
  k->title = w->title;
  k->tl = w->titlelen;
  k->x = w->x;
  k->y = w->y;
  k->ww = w->w;
  k->h = w->h;
  k->x1 = x1;
  k->x2 = x2;
  k->Y1 = Y1;
  k->Y2 = Y2;
  k->lru = ++kept_clock;
  PTR_OFF();
  kept_copy(k, 0);
}
/* w comes to front: 1 when its copy is back on the screen */
unsigned char
ctk_gfx_restore_window(struct ctk_window *w)
{
  unsigned char i;
  for(i = 0; i < 2; ++i) {
    struct kept *k = &kept[i];
    if(k->w == w) {
      if(k->x != w->x || k->y != w->y || k->ww != w->w || k->h != w->h ||
         k->title != w->title || k->tl != w->titlelen) {
        kept_drop(k);
        return 0;
      }
      PTR_OFF();
      kept_copy(k, 1);
      k->lru = ++kept_clock;            /* still right until it changes */
      return 1;
    }
  }
  return 0;
}
#else
void ctk_gfx_forget_window(struct ctk_window *w) { (void)w; }
void ctk_gfx_keep_window(struct ctk_window *w) { (void)w; }
unsigned char ctk_gfx_restore_window(struct ctk_window *w) { (void)w; return 0; }
#endif

/* cells x1 .. x2 - 1, y1 .. y2 - 1 left alone by what is drawn next, until
   called again with an empty rectangle: icons drawn around a window just
   moved, without drawing over it */
void
ctk_gfx_skip(unsigned char x1, unsigned char x2, unsigned char y1,
             unsigned char y2)
{
  skx1 = x1;
  skx2 = x2;
  sky1 = y1;
  sky2 = y2;
}
/* the cells a desktop icon may take: the picture and the title under it,
   which may run to the screen's edge */
void
ctk_gfx_icon_extent(struct ctk_widget *w, unsigned char *x1,
                    unsigned char *x2, unsigned char *y1, unsigned char *y2)
{
  unsigned char xpos = w->window->x + 1 + w->x, ypos = w->window->y + 2 + w->y;
  *x1 = xpos > 3 ? xpos - 3 : 0;
  *x2 = SW;
  *y1 = ypos;
  *y2 = ypos + GFX_ICON_RH + 1;
}
/* only the frame of a window: title row, sides, bottom and shadow. With
   above set, the row over the title, where the bar's top may take the
   last pixel rows, gets the desktop first (for a window just moved there:
   nothing else may be in that row) */
void
ctk_gfx_window_frame(struct ctk_window *w, unsigned char focus,
                     unsigned char above)
{
  unsigned char x1, x2, y1, y2;
  PTR_OFF();
  ctk_gfx_window_extent(w, &x1, &x2, &y1, &y2);
  if(above && y1 <= w->y) {
    ctk_gfx_desk_rect(x1, x2, y1, y1 + 1);
  }
  draw_windowborders(w->x, w->y + 1, w->w, w->h, 0, SH, focus,
                     w->title, w->titlelen);
}

void
ctk_draw_init(void)
{
  /* the console held while the desktop is on the screen: no switch to
     another console (Alt-F1 .. F8 come to the desktop) and no console
     text drawn over the picture */
  ioctl(0, DCGET_GRAPH, 0);
#if defined(MONO)
  if(ctk_cga_wallpaper >= 4) {
    ctk_cga_wallpaper = 0;
  }
  wall = wallpapers[ctk_cga_wallpaper];
  start_mode = get_mode();
#if defined(GFX_HERC)
  herc_graphics();
#elif defined(GFX_ATT)
  set_mode(0x40);                       /* AT&T 6300, Olivetti M24 */
  if(get_mode() != 0x40) {
    /* a BIOS without mode 40h (an Olivetti card in another PC): the CGA
       mode, with the 400-line bit of the mode register at 3DEh */
    set_mode(6);
    outb(0x3de, 1);
  }
#elif defined(GFX_EGA2)
  /* 640x350: mode 10h, or 0Fh on a monochrome monitor (EGA BIOS 12h/10h
     gives BH=1); writes go to all planes, so 0 and 1 bits give black and
     white */
  {
    unsigned short ax = 0x1200, bx = 0x0010;
    __asm__ volatile ("push %%bp\n\tint $0x10\n\tpop %%bp"
                      : "+a" (ax), "+b" (bx)
                      : : "cx", "dx", "si", "di", "memory", "cc");
    set_mode((bx >> 8) == 1 ? 0x0f : 0x10);
  }
#elif defined(GFX_VGA2)
  set_mode(0x11);
#else
  set_mode(6);
#endif
#elif defined(GFX_TANDY4)
  set_mode(0x0a);
#elif defined(GFX_CGA4)
  set_mode(4);
#elif defined(GFX_EGA)
  set_mode(0x10);
#elif defined(GFX_VGA)
  set_mode(0x12);
#elif defined(GFX_TANDY)
  set_mode(9);                          /* standard palette, nothing to set */
#else
  set_mode(0x13);
#endif
#if defined(GFX_EGA) || defined(GFX_VGA)
  load_bios_font();
  outb(0x3ce, 5); outb(0x3cf, 0);       /* write mode 0 */
  outb(0x3ce, 3); outb(0x3cf, 0);       /* replace, no rotation */
  outb(0x3ce, 1); outb(0x3cf, 0);       /* no set/reset */
  outb(0x3ce, 8); outb(0x3cf, 0xff);    /* all bits */
  outb(0x3c4, 2); outb(0x3c5, 0x0f);    /* map mask: all planes; the index
                                           stays there for write4() */
  desk_patterns();
#endif
#if defined(GFX_MCGA)
  mdesk_init();
#endif
  palette();
  ctk_draw_clear(0, SH);
}
/*---------------------------------------------------------------------------*/
/* Rounded corners of the screen (two-colour screens): rows of the cut, from
   the corner inwards, in pixels */
#if defined(MONO)
static const unsigned char corner_cut[3] = {5, 2, 1};
static void
round_corner(unsigned char left, unsigned char top)
{
  unsigned char r;
  for(r = 0; r < 3; ++r) {
    unsigned char k = corner_cut[r];
    unsigned char m = left ? (unsigned char)(0xff << (8 - k)) : (0xff >> (8 - k));
#if defined(GFX_INVERT)
    mb[top ? r : CH - 1 - r] &= ~m;     /* black corners: paper */
#else
    mb[top ? r : CH - 1 - r] |= m;
#endif
  }
}
#endif
/*---------------------------------------------------------------------------*/
static void
status_line(void)
{
  unsigned char i;
  static const char left[] = " Alci";
  static const char right[] = GFX_LABEL " ";
  unsigned char rl = sizeof(right) - 1;
#if defined(MONO)
  rows_solid(C_PAPER);                  /* its line is drawn above it */
#elif CH == 8
  rows_solid(C_STATUS);                 /* its line is drawn above it (desk) */
#else
  rows_solid(C_STATUS);
  rowbg[0] = C_ETCH0;
  rowbg[1] = C_ETCH1;
#endif
  barfont = 1;
  for(i = 0; i < SW; ++i) {
    unsigned char c = ' ';
    if(i < sizeof(left) - 1) {
      c = left[i];
    } else if(i >= SW - rl) {
      c = right[i - (SW - rl)];
    }
    comp_text(c, C_INK);
#if defined(MONO)
    if(i == 0 || i == SW - 1) {
      round_corner(i == 0, 0);
    }
#endif
    BLITC(i, SH - 1);
  }
  barfont = 0;
}

static void
clear_line(unsigned char line)
{
  unsigned char i;
  if(line == SH - 1 && !ctk_gfx_bar) {
    status_line();
    return;
  }
#if defined(MONO)
  {
    /* fast path: the wallpaper cell is the same everywhere but by the
       icon column line */
    unsigned char sepc = SEP_X / 8;
    desk_cell(0, line);
    for(i = 1; i < SW; ++i) {
      if(i != sepc) {
        blit_again(i, line);
      }
    }
    desk_cell(sepc, line);
  }
#elif defined(GFX_EGA) || defined(GFX_VGA)
  {
    /* every cell of a desktop row is alike but the one with the line: the
       planes of cell 0, each pixel row filled across the screen at once */
    unsigned char sepc = SEP_X / 8, r, k, q[4], n[4];
    unsigned short base = (unsigned short)PCY(line) * (CH * 80);
    (void)i;
    for(r = 0; r < CH; r += k) {
      /* this row and the next ones alike: one fill */
      desk16(0, line * CH + r, q);
      for(k = 1; r + k < CH; ++k) {
        desk16(0, line * CH + r + k, n);
        if(n[0] != q[0] || n[1] != q[1] || n[2] != q[2] || n[3] != q[3]) {
          break;
        }
      }
      vrow(base + r * 80, q, 80 * k);
    }
    desk_cell(sepc, line);
  }
#else
  {
    /* every cell of a desktop row is alike but the one with the line */
    unsigned char sepc = SEP_X / 8;
    desk_cell(0, line);
    for(i = 1; i < SW; ++i) {
      if(i != sepc) {
        blit_again(i, line);
      }
    }
    desk_cell(sepc, line);
  }
#endif
}

#if defined(GFX_EGA) || defined(GFX_VGA)
/* n bytes copied in video memory from src to dst through the latches
   (write mode 1), all four planes at once; dst after src repeats the
   bytes between them */
static void
vcopy(unsigned short dst, unsigned short src, unsigned short n)
{
  outw(0x3ce, 0x0105);                  /* write mode 1 */
  __asm__ volatile ("push %%ds\n\tpush %%es\n\tmov %%ax,%%ds\n\tmov %%ax,%%es\n\t"
                    "cld\n\trep movsb\n\tpop %%es\n\tpop %%ds"
                    : "+S" (src), "+D" (dst), "+c" (n)
                    : "a" (0xa000)
                    : "memory", "cc");
  outw(0x3ce, 0x0005);                  /* write mode 0 */
}
/* the desktop from pixel row y to y2, the icon column line aside: runs of
   alike rows in one fill, runs of two alternating rows (the checker) as
   two rows repeated through the latches */
static void
desk_fill(unsigned short y, unsigned short y2)
{
  /* white down to band 2, the checker of bands 2 and 3, grey below: each
     as one fill, the checker as its first two rows repeated */
  static const unsigned short ends[3] = {DESK_B(2), DESK_B(4), 0xffff};
  unsigned char i, q[4];
  for(i = 0; i < 3 && y < y2; ++i) {
    unsigned short e = ends[i] < y2 ? ends[i] : y2;
    if(y >= e) {
      continue;
    }
    desk16(0, y, q);
    if(i != 1 || e - y < 2) {
      vrow(PY(y) * 80, q, (e - y) * 80);  /* (or a single row of the checker) */
    } else {
      vrow(PY(y) * 80, q, 80);
      desk16(0, y + 1, q);
      vrow(PY(y + 1) * 80, q, 80);
      if(e - y > 2) {
        vcopy(PY(y + 2) * 80, PY(y) * 80, (e - y - 2) * 80);
      }
    }
    y = e;
  }
}
#endif
void
ctk_draw_clear(unsigned char y1, unsigned char y2)
{
  unsigned char i;
  PTR_OFF();
  if(ctk_gfx_bar && y1 == 0) {
    y1 = 1;                             /* the bar: drawn with the menus */
  }
#if defined(MONO)
  /* each pixel row of the desktop is one byte across the screen (the
     wallpaper, or the line over the status bar): a fill a row, where the
     card keeps it, then the cells of the icon column line, then the
     status bar */
  unsigned char ye = y2 < DESK_END ? y2 : DESK_END;
  if(y1 < ye) {
    unsigned short y, y9 = (unsigned short)ye * CH;
    for(y = (unsigned short)y1 * CH; y < y9; ++y) {
      unsigned short p = PY(y);
      unsigned char v = y == DESK_END * CH - 1 ? 0xff : wall[y & 7];
      unsigned short n = SW;
      unsigned char cy = y / CH;
      if(keep_any && KRUNS(cy) != 0xff) {
        /* the runs of cells not kept, each a fill */
#if defined(GFX_CGA)
        unsigned short o0 = (p & 1) * 0x2000 + (p >> 1) * 80, sg = 0xb800;
#if !defined(GFX_LCD)
        unsigned char vv = ~v;
#else
        unsigned char vv = v;
#endif
#elif defined(GFX_HERC)
        unsigned short o0 = (p & 3) * 0x2000 + (p >> 2) * 90, sg = 0xb000;
        unsigned char vv = v;
#elif defined(GFX_ATT)
        unsigned short o0 = (p & 3) * 0x2000 + (p >> 2) * 80, sg = 0xb800;
        unsigned char vv = ~v;
#else
        unsigned short o0 = p * 80, sg = 0xa000;
        unsigned char vv = ~v;
#endif
        KEPT_RUNS(cy, a, b, {
          unsigned short off = o0 + a, k = b - a;
          __asm__ volatile ("push %%es\n\tmov %%dx,%%es\n\tcld\n\trep stosb\n\tpop %%es"
                            : "+D" (off), "+c" (k)
                            : "a" ((unsigned short)vv), "d" (sg)
                            : "memory", "cc");
        });
        continue;
      }
#if defined(GFX_CGA)
      unsigned short off = (p & 1) * 0x2000 + (p >> 1) * 80, seg = 0xb800;
#if !defined(GFX_LCD)
      v = ~v;
#endif
#elif defined(GFX_HERC)
      unsigned short off = (p & 3) * 0x2000 + (p >> 2) * 90, seg = 0xb000;
#elif defined(GFX_ATT)
      unsigned short off = (p & 3) * 0x2000 + (p >> 2) * 80, seg = 0xb800;
      v = ~v;
#else
      unsigned short off = p * 80, seg = 0xa000;
      v = ~v;
#endif
      __asm__ volatile ("push %%es\n\tmov %%dx,%%es\n\tcld\n\trep stosb\n\tpop %%es"
                        : "+D" (off), "+c" (n)
                        : "a" ((unsigned short)v), "d" (seg)
                        : "memory", "cc");
    }
    for(i = y1; i < ye; ++i) {
      if(!KEPT(SEP_X / 8, i)) {
        desk_cell(SEP_X / 8, i);
      }
    }
  }
  if(y2 == SH && !ctk_gfx_bar) {
    status_line();
  }
  return;
#endif
#if defined(GFX_CGA4) || defined(GFX_TANDY)
  /* the desktop is one colour, a word repeated across a pixel row (black
     on CGA, grey on Tandy, the line over the status bar in its colour): a
     fill a row in the card's banks, then the cells of the icon column
     line, then the status bar */
  unsigned char ye = y2 < DESK_END ? y2 : DESK_END;
  if(y1 < ye) {
    unsigned short y, y9 = (unsigned short)ye * CH;
    for(y = (unsigned short)y1 * CH; y < y9; ++y) {
      unsigned short p = PY(y);
      unsigned char line = y == DESK_END * CH - 1;
#if defined(GFX_TANDY4)
      /* 640x200, four colours: the low then the high plane byte */
      unsigned short off = (p & 3) * 0x2000 + (p >> 2) * 160, n = 80;
      unsigned short v = line ? 0x00ff : 0;
#elif defined(GFX_TANDY)
      /* 320x200, 16 colours: two pixels a byte */
      unsigned short off = (p & 3) * 0x2000 + (p >> 2) * 160, n = 80;
      unsigned short v = line ? C_ETCH0 * 0x1111 : 0x7777;
#else
      /* CGA 320x200: four pixels a byte, colour 1 = 01 */
      unsigned short off = (p & 1) * 0x2000 + (p >> 1) * 80, n = 40;
      unsigned short v = line ? 0x5555 : 0;
#endif
      if(keep_any && KRUNS(y / CH) != 0xff) {
        /* the runs of cells not kept, each a fill */
        unsigned short o0 = off, wpc = n / SW;
        KEPT_RUNS(y / CH, a, b, {
          unsigned short o = o0 + a * wpc * 2, k = (b - a) * wpc;
          __asm__ volatile ("push %%es\n\tmov %%dx,%%es\n\tcld\n\trep stosw\n\tpop %%es"
                            : "+D" (o), "+c" (k)
                            : "a" (v), "d" (0xb800)
                            : "memory", "cc");
        });
        continue;
      }
      __asm__ volatile ("push %%es\n\tmov %%dx,%%es\n\tcld\n\trep stosw\n\tpop %%es"
                        : "+D" (off), "+c" (n)
                        : "a" (v), "d" (0xb800)
                        : "memory", "cc");
    }
    for(i = y1; i < ye; ++i) {
      if(!KEPT(SEP_X / 8, i)) desk_cell(SEP_X / 8, i);
    }
  }
  if(y2 == SH && !ctk_gfx_bar) {
    status_line();
  }
  return;
#endif
#if defined(GFX_MCGA)
  /* each pixel row of the desktop is one colour: a fill across the screen,
     then the cells of the icon column line, then the status bar */
  unsigned char ye = y2 < DESK_END ? y2 : DESK_END;
  if(y1 < ye) {
    unsigned short y, y9 = (unsigned short)ye * CH, k;
    for(y = (unsigned short)y1 * CH; y < y9; y += k) {
      unsigned short off = PY(y) * 320, n;
      unsigned char v = desk(0, y);
      if(keep_any && KRUNS(y / CH) != 0xff) {
        /* a row at a time: the runs of cells not kept, each a fill */
        k = 1;
        KEPT_RUNS(y / CH, a, b, {
          unsigned short o = off + a * 8, m = (b - a) * 8;
          __asm__ volatile ("push %%es\n\tmov %%dx,%%es\n\tcld\n\trep stosb\n\tpop %%es"
                            : "+D" (o), "+c" (m)
                            : "a" ((unsigned short)v), "d" (0xa000)
                            : "memory", "cc");
        });
        continue;
      }
      for(k = 1; y + k < y9 && desk(0, y + k) == v; ++k) ;
      if(keep_any && k > CH - y % CH) {
        k = CH - y % CH;                /* the next cell row may keep cells */
      }
      n = k * 320;
      __asm__ volatile ("push %%es\n\tmov %%dx,%%es\n\tcld\n\trep stosb\n\tpop %%es"
                        : "+D" (off), "+c" (n)
                        : "a" ((unsigned short)v), "d" (0xa000)
                        : "memory", "cc");
    }
    for(i = y1; i < ye; ++i) {
      if(!KEPT(SEP_X / 8, i)) desk_cell(SEP_X / 8, i);
    }
  }
  if(y2 == SH && !ctk_gfx_bar) {
    status_line();
  }
  return;
#endif
#if defined(GFX_EGA) || defined(GFX_VGA)
  /* the desktop rows at once, then the cells of the icon column line, then
     the status bar */
  unsigned char ye = y2 < DESK_END ? y2 : DESK_END;
  if(y1 < ye) {
    if(keep_any) {
      /* a row at a time: the runs of cells not kept, each a fill */
      unsigned short y, y9 = (unsigned short)ye * CH;
      unsigned char q[4];
      unsigned short k;
      for(y = (unsigned short)y1 * CH; y < y9; y += k) {
        /* the pixel rows alike in this cell row: one rectangle a run */
        unsigned char q2[4], cy = y / CH;
        desk16(0, y, q);
        for(k = 1; y + k < (unsigned short)(cy + 1) * CH; ++k) {
          desk16(0, y + k, q2);
          if(memcmp(q, q2, 4) != 0) {
            break;
          }
        }
        if(KRUNS(cy) == 0xff) {
          vrows(PY(y) * 80, q, 80, k, 80);
        } else {
          KEPT_RUNS(cy, a, b, vrows(PY(y) * 80 + a, q, b - a, k, 80));
        }
      }
    } else {
      desk_fill((unsigned short)y1 * CH, (unsigned short)ye * CH);
    }
    for(i = y1; i < ye; ++i) {
      if(!KEPT(SEP_X / 8, i)) {
        desk_cell(SEP_X / 8, i);
      }
    }
  }
  if(y2 == SH && !ctk_gfx_bar) {
    status_line();
  }
  return;
#endif
  for(i = y1; i < y2; ++i) {
    clear_line(i);
  }
}
/*---------------------------------------------------------------------------*/
/* Buttons and text entries: a cap cell on each side of the text. The frame
   runs in column 4 of the left cap and column 3 of the right one. */
#if CH == 8
/* 8-pixel cells: buttons are rounded brackets, a filled pill when focused;
   text entries have side bars and a line under the text (as on the CGA
   theme P1), so no line runs through the letters */
static const unsigned char cap_b[2][8] = {
  {0x0e,0x18,0x30,0x30,0x30,0x30,0x18,0x0e}, {0x70,0x18,0x0c,0x0c,0x0c,0x0c,0x18,0x70}};
static const unsigned char cap_f[2][8] = {
  {0x0f,0x1f,0x3f,0x3f,0x3f,0x3f,0x1f,0x0f}, {0xf0,0xf8,0xfc,0xfc,0xfc,0xfc,0xf8,0xf0}};
static const unsigned char cap_e[2][8] = {
  {0xc0,0xc0,0xc0,0xc0,0xc0,0xc0,0xc0,0xff}, {0x03,0x03,0x03,0x03,0x03,0x03,0x03,0xff}};
#if defined(MONO) || defined(GFX_CGA4)
/* buttons as on the approved trial: a box with cut corners round the small
   font (rows 1-6), and a second line on each side when it has the focus */
static const unsigned char cap_box[2][8] = {
  {0x07,0x08,0x08,0x08,0x08,0x08,0x08,0x07}, {0xe0,0x10,0x10,0x10,0x10,0x10,0x10,0xe0}};
#endif
#if defined(MONO)
static const unsigned char cap_ef[2][8] = {
  {0xf0,0xf0,0xf0,0xf0,0xf0,0xf0,0xf0,0xff}, {0x0f,0x0f,0x0f,0x0f,0x0f,0x0f,0x0f,0xff}};
/* (ALCI) the box open at the top (a free row there, the letters' rows
   kept), a shadow under it and on the right, a pixel down and a pixel
   right of the box's sides: the light from the top left */
static const unsigned char cap_boxm[2][8] = {
  {0x00,0x08,0x08,0x08,0x08,0x08,0x08,0x07}, {0x00,0x10,0x18,0x18,0x18,0x18,0x18,0xf8}};
static const unsigned char cap_boxf[2][8] = {
  {0x00,0x28,0x28,0x28,0x28,0x28,0x28,0x07}, {0x00,0x14,0x1c,0x1c,0x1c,0x1c,0x1c,0xf8}};
#else
static void
cap8(unsigned char cx, unsigned char cy, unsigned char right,
     const unsigned char (*pat)[8], unsigned char col, unsigned char col2)
{
  unsigned char r;
#if defined(GFX_CGA4)
  for(r = 0; r < 8; ++r) {
    unsigned char m = pat[right][r], k = r < 4 ? col : col2;
    P1[r] = (k & 2) ? m : 0;            /* paper is colour 0 */
    P0[r] = (k & 1) ? m : 0;
  }
  blit_planes(cx, cy);
#elif defined(GFX_TANDY)
  for(r = 0; r < 8; ++r) {
    unsigned char q0 = 0, q1 = 0, q2 = 0, q3 = 0;
    unsigned char m = pat[right][r];
    unsigned char k = r < 4 ? col : col2;
    FILL16(0xff, C_PAPER);
    FILL16(m, k);
    P0[r] = q0; P1[r] = q1; P2[r] = q2; P3[r] = q3;
  }
  blit_planes(cx, cy);
#else
  unsigned char c;
  for(r = 0; r < 8; ++r) {
    for(c = 0; c < 8; ++c) {
      pix[r][c] = (pat[right][r] & (0x80 >> c)) ? (r < 4 ? col : col2) : C_PAPER;
    }
  }
  blit(cx, cy);
#endif
}
#endif
#endif

static void
cap(unsigned char cx, unsigned char cy, unsigned char right,
    unsigned char fill_t, unsigned char fill_b, unsigned char edge,
    unsigned char ring)
{
  unsigned char r, c, f = right ? 3 : 4;
#if defined(GFX_CGA4) && CGA4_BTN
  if(ring != 2) {
    /* the box in the frame colour, filled when focused */
    for(r = 0; r < 8; ++r) {
      unsigned char line = cap_box[right][r];
      unsigned char in = (r == 0 || r == 7) ? 0 : (right ? 0xe0 : 0x07);
      unsigned char fl = fill_t != C_PAPER ? in : 0;
      P1[r] = (edge & 2 ? line : 0) | (fill_t & 2 ? fl : 0);
      P0[r] = (edge & 1 ? line : 0) | (fill_t & 1 ? fl : 0);
    }
    (void)c; (void)f; (void)fill_b;
    blit_planes(cx, cy);
    return;
  }
#endif
#if CH == 8 && !defined(MONO)
  if(fill_t != C_PAPER) {
    cap8(cx, cy, right, cap_f, fill_t, fill_b);
  } else if(ring == 2) {
    cap8(cx, cy, right, cap_e, edge, edge);
  } else {
    cap8(cx, cy, right, cap_b, edge, edge);
  }
  return;
#endif
#if defined(MONO) && CH == 8
  /* brackets, a pill when focused; entries: side bars and a line under */
  {
    const unsigned char (*pat)[8] = ring == 5 ? cap_boxf : ring == 4 ? cap_boxm :
      ring == 3 ? cap_ef : ring == 2 ? cap_e : cap_b;
    (void)r; (void)c; (void)f; (void)fill_b; (void)edge;
    blit_bytes(cx, cy, pat[right]);
    return;
  }
#elif defined(MONO)
  /* the same shapes on tall cells: the box with cut corners (a second line
     on each side when focused), the entry's side bars and line under */
  {
    unsigned char top, mid, bot;
    if(ring >= 4) {
      top = bot = right ? 0xe0 : 0x07;
      mid = ring == 5 ? (right ? 0x14 : 0x28) : (right ? 0x10 : 0x08);
    } else if(ring >= 2) {
      mid = top = ring == 3 ? (right ? 0x0f : 0xf0) : (right ? 0x03 : 0xc0);
      bot = 0xff;
    } else {
      top = bot = right ? 0x70 : 0x0e;
      mid = right ? 0x0c : 0x30;
    }
    for(r = 0; r < CH; ++r) {
      mb[r] = r == 0 ? top : r == CH - 1 ? bot : mid;
    }
    (void)c; (void)f; (void)fill_b; (void)edge;
    blit_bytes(cx, cy, mb);
    return;
  }
#endif
#if defined(GFX_EGA) || defined(GFX_VGA)
  /* in planes, a row at a time: paper, the fill inside, the frame column,
     the lines at top and bottom with the corners cut, the focus ring */
  {
    /* the few caps there are (left or right, look) composed once and kept */
    static struct {
      unsigned char right, t, b, e, ring, used;
      unsigned char data[4 * CH];
    } keep[6];
    static unsigned char next;
    unsigned char in = right ? 0xe0 : 0x07, fb = 0x80 >> f;
    unsigned char hl = right ? 0xf0 : 0x0f, rb = 0x80 >> (right ? f + 2 : f - 2);
    (void)c;
    for(r = 0; r < 6; ++r) {
      if(keep[r].used && keep[r].right == right && keep[r].t == fill_t &&
         keep[r].b == fill_b && keep[r].e == edge && keep[r].ring == ring) {
        memcpy(cb4, keep[r].data, 4 * CH);
        write4(cx, cy);
        return;
      }
    }
    for(r = 0; r < CH; ++r) {
      unsigned char q0 = 0, q1 = 0, q2 = 0, q3 = 0;
      FILL16(0xff, C_PAPER);
      FILL16(in, r < CH / 2 ? fill_t : fill_b);
      FILL16(fb, edge);
      if(r == 0 || r == CH - 1) {
        FILL16(hl, edge);
        FILL16(fb, C_PAPER);
      } else if(ring && r >= 2 && r <= CH - 3) {
        FILL16(rb, C_RING);
      }
      P0[r] = q0; P1[r] = q1; P2[r] = q2; P3[r] = q3;
    }
    keep[next].right = right; keep[next].t = fill_t; keep[next].b = fill_b;
    keep[next].e = edge; keep[next].ring = ring; keep[next].used = 1;
    memcpy(keep[next].data, cb4, 4 * CH);
    if(++next == 6) {
      next = 0;
    }
    write4(cx, cy);
    return;
  }
#endif
  for(r = 0; r < CH; ++r) {
    for(c = 0; c < 8; ++c) {
      unsigned char in = right ? (c < f) : (c > f);
      pix[r][c] = in ? (r < CH / 2 ? fill_t : fill_b) : C_PAPER;
    }
    pix[r][f] = edge;
  }
  pix_hline(0, right ? 0 : f, right ? f : 7, edge);
  pix_hline(CH - 1, right ? 0 : f, right ? f : 7, edge);
  pix[0][f] = C_PAPER;                  /* cut corners */
  pix[CH - 1][f] = C_PAPER;
#if CH > 8 && !defined(MONO)
  if(ring) {
    /* focus ring outside the frame, on cells tall enough for it */
    unsigned char g = right ? f + 2 : f - 2;
    pix_vline(g, 2, CH - 3, C_RING);
  }
#endif
  (void)ring;
  blit(cx, cy);
}

static void
button(unsigned char x, unsigned char y, const char *s, unsigned char len,
       unsigned char kf)
{
#if defined(MONO)
  unsigned char t = C_PAPER, b = C_PAPER, fg = C_INK, e = C_INK;
#elif CH == 8
  unsigned char t = C_PAPER, b = C_PAPER, fg = C_INK, e = C_EDGE_I;
  if(kf) {
    t = C_BAR_AT; b = C_BAR_AB; fg = C_TITLE_A; e = C_EDGE_A;
  }
#else
  unsigned char t = C_BAR_IT, b = C_BAR_IB, fg = C_INK, e = C_EDGE_I;
  if(kf) {
    t = C_BAR_AT; b = C_BAR_AB; fg = C_TITLE_A; e = C_EDGE_A;
  }
#endif
#if defined(MONO)
  cap(x, y, 0, t, b, e, kf ? 5 : 4);
#else
  cap(x, y, 0, t, b, e, kf);
#endif
  gotoxy(x + 1, y);
#if defined(GFX_MCGA)
  {
    unsigned char r;
    for(r = 0; r < CH; ++r) {
      rowbg[r] = kf ? C_BAR_A + r : C_BAR_I + r;
    }
  }
#else
  {
    unsigned char r;
    for(r = 0; r < CH; ++r) {
      rowbg[r] = r < CH / 2 ? t : b;
    }
  }
#endif
#if defined(MONO) && CH == 8
  rows_solid(C_PAPER);
  rowbg[CH - 1] = C_INK;                /* the shadow under the box (cap_boxm) */
#elif defined(MONO)
  rows_solid(C_PAPER);
  rowbg[0] = rowbg[CH - 1] = C_INK;     /* the box, clear of the small font */
#elif defined(GFX_CGA4) && CGA4_BTN
  rows_solid(kf ? C_BAR_AT : C_PAPER);
  rowbg[0] = rowbg[CH - 1] = C_EDGE_A;  /* the box above and below */
#elif CH == 8
  if(!kf) {
    rows_solid(C_PAPER);
  }
#else
  rowbg[0] = rowbg[CH - 1] = e;
#endif
#if defined(GFX_CGA4) && CGA4_BTN == 2
  barfont = 2;                          /* the small font, as on two colours */
#else
  barfont = 1;
#endif
  text(s, len, fg);
  barfont = 0;
#if defined(MONO)
  cap(cursx, y, 1, t, b, e, kf ? 5 : 4);
#else
  cap(cursx, y, 1, t, b, e, kf);
#endif
  ++cursx;
}
/*---------------------------------------------------------------------------*/
/* Desktop icons */
#if defined(GFX_CGA4) || defined(PL16)
#define GFX_PALETTE_ONLY                /* only GFX_ICON_PACKED4, GFX_ICON_PLANES16 */
#include "gfx-icons.h"
#undef GFX_PALETTE_ONLY
#endif
#if defined(GFX_ICON_SMALL) || defined(GFX_LCD)
/* titles of the Contiki programs that do not fit in five letters */
static const char * const short_titles[][2] = {
  {"Calculator", "Calc"}, {"Directory", "Dir"}, {"Editor", "Edit"},
  {"E-mail", "Mail"}, {"Network setup", "Net"}, {"Command shell", "Shell"},
  {"Processes", "Procs"}, {"Telnet", "Term"}, {"Telnet server", "TelSv"},
  {"Web server", "WebSv"}, {"Web browser", "WWW"}
};
#endif
/* n bytes of an icon's picture, in far memory, to a buffer */
static void
icon_bytes(unsigned char *dst, const unsigned char __far *src, unsigned short n)
{
  /* (ALCI) REP MOVSB from the icon's segment: half the time of the loop */
  unsigned short so = (unsigned short)(unsigned long)src, ss = (unsigned short)((unsigned long)src >> 16);
  __asm__ volatile ("push %%es\n\tpush %%ds\n\tpop %%es\n\tpush %%ds\n\tmov %%dx,%%ds\n\t"
                    "cld\n\trep movsb\n\tpop %%ds\n\tpop %%es"
                    : "+S" (so), "+D" (dst), "+c" (n)
                    : "d" (ss)
                    : "memory");
}

/* an icon's title as shown: a long one keeps its first word ("About
   Contiki" -> "About"); its length */
static unsigned char
icon_title(struct ctk_widget *w, const char **tp)
{
  const char *title = w->widget.icon.title;
  unsigned char i, len = strlen(title);
#if defined(GFX_ICON_SMALL) || defined(GFX_LCD)
  /* five letters at most under the small icons, and no wider than the
     T1200's icons: known long titles have a short form */
#if defined(GFX_LCD)
  if(len > GFX_ICON_CW)
#endif
  for(i = 0; i < sizeof(short_titles) / sizeof(short_titles[0]); ++i) {
    if(strcmp(title, short_titles[i][0]) == 0) {
      title = short_titles[i][1];
      len = strlen(title);
      break;
    }
  }
#endif
  if(len > GFX_ICON_CW && strncmp(title, "Alci ", 5) == 0) {
    title += 5;                         /* "Alci Write" -> "Write" */
    len -= 5;
  }
  if(len > GFX_ICON_CW) {
    for(i = 0; i < len && title[i] != ' '; ++i) ;
    len = i;
#if defined(GFX_ICON_SMALL)
    if(len > GFX_ICON_CW) {
      len = GFX_ICON_CW;
    }
#endif
  }
  *tp = title;
  return len;
}
static void
icon(struct ctk_widget *w, unsigned char xpos, unsigned char ypos,
     unsigned char clipy1, unsigned char clipy2, unsigned char sel)
{
  static unsigned char rowbuf[128];     /* a cell or a row of the picture */
  const struct gfx_icon *ic = (const struct gfx_icon *)w->widget.icon.bitmap;
  const char *title;
  unsigned char i, j, r, c, len;
  unsigned short ox, oy;
  if(ic != NULL) {
    ox = xpos * 8 + (GFX_ICON_CW * 8 - ic->w) / 2;
    oy = ypos * CH + (GFX_ICON_RH * CH - ic->h) / 2;
    for(j = 0; j < GFX_ICON_RH; ++j) {
      unsigned char cy = ypos + j;
      if(cy < clipy1 || cy >= clipy2) {
        continue;
      }
      for(i = 0; i < GFX_ICON_CW; ++i) {
        unsigned short X0 = (xpos + i) * 8, Y0 = cy * CH;
        /* columns of this cell inside the drawing */
        short d0 = (short)X0 - (short)ox;
#if defined(MONO)
        /* two colours: the icon is stored as cells, ready to copy */
        (void)d0; (void)Y0;
        icon_bytes(rowbuf, ic->px + ((unsigned short)j * GFX_ICON_CW + i) * CH, CH);
        blit_bytes(xpos + i, cy, rowbuf);
        continue;
#elif (defined(GFX_CGA4) || defined(GFX_TANDY)) && defined(GFX_ICON_PACKED4)
        /* cells packed as in video memory, over the desktop colour */
        (void)d0; (void)Y0;
        icon_bytes((unsigned char *)cb4, ic->px + ((unsigned short)j * GFX_ICON_CW + i) * sizeof(cb4), sizeof(cb4));
        write4(xpos + i, cy);
        continue;
#elif defined(GFX_ICON_PLANES16)
        /* cells as planes with the mask of the drawing, over the desktop */
        {
          /* each row: the desktop's plane bytes (never the line, out of
             the way of the icons) where the mask has no bits, the icon's
             where it has */
          const unsigned char *s = rowbuf;
          const unsigned char *q = deskrow[Y0];
          unsigned char *o = cb4;
          unsigned short n = CH;
          (void)d0;
          icon_bytes(rowbuf, ic->px + ((unsigned short)j * GFX_ICON_CW + i) * (5 * CH), 5 * CH);
          __asm__ volatile ("cld\n"
                            "1:\tlodsb\n\tnot %%al\n\tmov %%al,%%ah\n\t"
                            "mov (%%bx),%%al\n\tand %%ah,%%al\n\tor (%%si),%%al\n\tmov %%al,(%%di)\n\t"
                            "mov 1(%%bx),%%al\n\tand %%ah,%%al\n\tor 1(%%si),%%al\n\tmov %%al,%c[c1](%%di)\n\t"
                            "mov 2(%%bx),%%al\n\tand %%ah,%%al\n\tor 2(%%si),%%al\n\tmov %%al,%c[c2](%%di)\n\t"
                            "mov 3(%%bx),%%al\n\tand %%ah,%%al\n\tor 3(%%si),%%al\n\tmov %%al,%c[c3](%%di)\n\t"
                            "add $4,%%si\n\tadd $4,%%bx\n\tinc %%di\n\tloop 1b"
                            : "+S" (s), "+D" (o), "+c" (n), "+b" (q)
                            : [c1] "i" (CH), [c2] "i" (2 * CH), [c3] "i" (3 * CH)
                            : "ax", "memory", "cc");
          write4(xpos + i, cy);
        }
        continue;
#endif
        for(r = 0; r < CH; ++r) {
          unsigned short Y = Y0 + r;
          const unsigned char *row = NULL;
          if(Y >= oy && Y < oy + ic->h && ic->w <= sizeof(rowbuf)) {
            icon_bytes(rowbuf, ic->px + (Y - oy) * ic->w, ic->w);
            row = rowbuf;
          }
#if defined(MONO)
          {
            /* icons on two colours are opaque: ink where the drawing has
               it, the wallpaper outside the drawing */
            unsigned char b = 0;
            for(c = 0; c < 8; ++c) {
              short d = d0 + c;
              b <<= 1;
              if(row && d >= 0 && d < (short)ic->w) {
                b |= row[d] == C_INK;
              } else {
                b |= (wall[r] >> (7 - c)) & 1;
              }
            }
            mb[r] = b;
          }
#else
#if defined(GFX_MCGA)
          {
            /* the desktop behind: one colour a row (the icons stay clear
               of the icon column line) */
            unsigned char dv = desk(X0, Y), *o = pix[r];
            for(c = 0; c < 8; ++c) {
              short d = d0 + c;
              unsigned char v = 255;
              if(row && d >= 0 && d < (short)ic->w) {
                v = row[d];
              }
              o[c] = v == 255 ? dv : v;
            }
          }
#else
          for(c = 0; c < 8; ++c) {
            short d = d0 + c;
            unsigned char v = 255;
            if(row && d >= 0 && d < (short)ic->w) {
              v = row[d];
            }
            pix[r][c] = v == 255 ? desk(X0 + c, Y) : v;
          }
#endif
#endif
        }
#if defined(MONO)
        blit_bytes(xpos + i, cy, mb);
#else
        blit(xpos + i, cy);
#endif
      }
    }
  }
  /* title under the icon, centred; when selected, in a pill */
  len = icon_title(w, &title);
  desk_nosep = 1;
  {
    unsigned char x = xpos, ty = ypos + GFX_ICON_RH;
    if(len < GFX_ICON_CW) {
      x = xpos + (GFX_ICON_CW - len) / 2;
    }
    if(x + len > SW) {
      x = SW - len;
    }
    if(ty < clipy1 || ty >= clipy2) {
      desk_nosep = 0;
      return;
    }
#if defined(MONO)
    /* on two colours the title sits on plain paper, inverted in a pill
       when selected */
    rows_solid(sel ? C_INK : C_PAPER);
    for(i = 0; i < len; ++i) {
      barfont = 1;
      comp_text(title[i], sel ? C_PAPER : C_INK);
      barfont = 0;
      if(sel && (i == 0 || i == len - 1)) {
        unsigned char bit = i == 0 ? 0x80 : 0x01;
        mb[0] &= ~bit;
        mb[CH - 1] &= ~bit;
      }
      blit_bytes(x + i, ty, mb);
    }
    (void)r; (void)c;
#elif defined(GFX_ICON_SMALL)
    {
      /* centred to the pixel under the icon: a title of an even number of
         letters starts half a cell in, so each cell takes the halves of
         two letters */
      unsigned short lx = xpos * 8 + (GFX_ICON_CW - len) * 4;
      unsigned short lx1 = lx + len * 8, Y0 = ty * CH;
      unsigned char cx;
      (void)x;
      for(cx = lx / 8; cx <= (lx1 - 1) / 8; ++cx) {
        unsigned short X0 = cx * 8;
#if defined(GFX_MCGA)
        /* one desktop colour a row away from the icon column line */
        unsigned char dv[CH];
        for(r = 0; r < CH; ++r) {
          dv[r] = desk(X0, Y0 + r);
        }
#endif
        for(c = 0; c < 8; ++c) {
          unsigned short X = X0 + c;
          unsigned char in = X >= lx && X < lx1;
          const unsigned char *g = in ? glyph(title[(X - lx) / 8]) : NULL;
          unsigned char bit = 0x80 >> ((X - lx) & 7);
          for(r = 0; r < CH; ++r) {
#if defined(GFX_MCGA)
            unsigned char v = cx == SEP_X / 8 ? desk(X, Y0 + r) : dv[r];
#else
            unsigned char v = desk(X, Y0 + r);
#endif
            if(in) {
              if(sel && !((r == 0 || r == CH - 1) && (X == lx || X == lx1 - 1))) {
#if defined(GFX_MCGA)
                v = C_BAR_A + r * 8 / CH;
#else
                v = r < CH / 2 ? C_BAR_AT : C_BAR_AB;
#endif
              }
              if(g[r] & bit) {
                v = sel ? C_TITLE_A : C_INK;
              }
            }
            pix[r][c] = v;
          }
        }
        blit(cx, ty);
      }
    }
#elif defined(GFX_EGA) || defined(GFX_VGA)
    /* in planes: the desktop rows (the line left out), the bar colours of
       the pill when selected with its ends rounded, the letter */
    for(i = 0; i < len; ++i) {
      unsigned short Y0 = ty * CH;
      const unsigned char *g = glyph(title[i]);
      unsigned char fg = sel ? C_TITLE_A : C_INK;
      for(r = 0; r < CH; ++r) {
        const unsigned char *d = deskrow[Y0 + r];
        unsigned char q0 = d[0], q1 = d[1], q2 = d[2], q3 = d[3];
        if(sel) {
          unsigned char m = 0xff;
          if((r == 0 || r == CH - 1) && (i == 0 || i == len - 1)) {
            m = i == 0 ? 0x7f : 0xfe;
          }
          FILL16(m, r < CH / 2 ? C_BAR_AT : C_BAR_AB);
        }
        FILL16(g[r], fg);
        P0[r] = q0; P1[r] = q1; P2[r] = q2; P3[r] = q3;
      }
      write4(x + i, ty);
    }
    (void)c;
#else
    for(i = 0; i < len; ++i) {
      unsigned short X0 = (x + i) * 8, Y0 = ty * CH;
#if defined(GFX_MCGA)
      /* one desktop colour a row (the line is left out here) */
      for(r = 0; r < CH; ++r) {
        memset(pix[r], sel ? C_INK : desk(X0, Y0 + r), 8);
      }
#else
      for(r = 0; r < CH; ++r) {
        for(c = 0; c < 8; ++c) {
          pix[r][c] = sel ? C_INK : desk(X0 + c, Y0 + r);
        }
      }
#endif
#if !defined(MONO)
      if(sel) {
        for(r = 0; r < CH; ++r) {
#if defined(GFX_MCGA)
          memset(pix[r], C_BAR_A + r * 8 / CH, 8);
#else
          memset(pix[r], r < CH / 2 ? C_BAR_AT : C_BAR_AB, 8);
#endif
        }
      }
#endif
      if(sel && (i == 0 || i == len - 1)) {
        /* rounded ends */
        unsigned char k = i == 0 ? 0 : 7;
        pix[0][k] = desk(X0 + k, Y0);
        pix[CH - 1][k] = desk(X0 + k, Y0 + CH - 1);
      }
      pix_glyph(title[i], sel ? C_TITLE_A : C_INK);
      blit(x + i, ty);
    }
#endif
  }
  desk_nosep = 0;
}
/*---------------------------------------------------------------------------*/
static void
draw_widget(struct ctk_widget *w, unsigned char x, unsigned char y,
            unsigned char clipy1, unsigned char clipy2, unsigned char focus)
{
  unsigned char xpos = x + w->x, ypos = y + w->y;
  unsigned char yclipped = (ypos >= clipy1 && ypos < clipy2);
  unsigned char kf = (focus & CTK_FOCUS_WIDGET) != 0;
  unsigned char i, tmp, xscroll;
  char *s;

  switch(w->type) {
  case CTK_WIDGET_SEPARATOR:
    if(yclipped) {
      rows_solid(C_PAPER);
#if defined(MONO)
      pix_rows();
      for(i = 0; i < 8; i += 2) {
        pix[CH / 2][i] = C_INK;
      }
#else
      pix_rows();
      pix_hline(CH / 2 - 1, 0, 7, C_ETCH0);
      pix_hline(CH / 2, 0, 7, C_ETCH1);
#endif
      blit(xpos, ypos);
      for(i = 1; i < w->w; ++i) {
        blit_again(xpos + i, ypos);
      }
    }
    break;
  case CTK_WIDGET_LABEL:
    rows_solid(C_PAPER);
    s = w->widget.label.text;
    for(i = 0; i < w->h; ++i) {
      if(ypos >= clipy1 && ypos < clipy2) {
        gotoxy(xpos, ypos);
        label_text(s, w->w);
        tmp = w->w - (cursx - xpos);
        if(tmp > 0 && tmp <= w->w) {
          blank(tmp);
        }
      }
      ++ypos;
      s += w->w;
    }
    break;
  case CTK_WIDGET_BUTTON:
    if(!yclipped) {
      break;
    }
    if(w->window != NULL &&
       (w == (struct ctk_widget *)&w->window->titlebutton ||
        w == (struct ctk_widget *)&w->window->closebutton)) {
      /* both live in the title row: draw it again with the focus mark;
         right after the borders, only if there is a mark */
      struct ctk_window *win = w->window;
      if(gfresh && !kf) {
        break;
      }
      set_geom(win->x, win->y + 1, win->w, win->h,
               (focus & (CTK_FOCUS_WINDOW | CTK_FOCUS_DIALOG)) != 0,
               win->title, win->titlelen);
      gkf_title = kf && w == (struct ctk_widget *)&win->titlebutton;
      gkf_close = kf && w == (struct ctk_widget *)&win->closebutton;
      {
        /* only the cells the focus mark can reach: the close box or the
           title with its plate */
        unsigned short a, b;
        if(w == (struct ctk_widget *)&win->closebutton) {
          a = gbox0 - 1;
          b = gbox1 + 1;
        } else {
          a = gtx0 > 5 ? gtx0 - 5 : 0;
          b = gtx0 + gn * ADV + 3;
        }
        a /= 8;
        b /= 8;
        title_row(a > gx + 1 ? a : gx + 1, b < gxr - 1 ? b : gxr - 1);
      }
      gkf_title = gkf_close = 0;
      break;
    }
    button(xpos, ypos, w->widget.button.text, w->w, kf);
    break;
  case CTK_WIDGET_HYPERLINK:
    if(yclipped) {
      rows_solid(kf ? C_INK : C_PAPER);
#if !defined(MONO)
      if(kf) {
        rows_bar(1);
      }
#endif
      rowbg[CH - 1] = kf ? rowbg[CH - 1] :
#if defined(MONO)
        C_INK;
#else
        C_LINK;
#endif
      gotoxy(xpos, ypos);
#if defined(MONO)
      text(w->widget.hyperlink.text, w->w, kf ? C_PAPER : C_INK);
#else
      text(w->widget.hyperlink.text, w->w, kf ? C_TITLE_A : C_LINK);
#endif
    }
    break;
  case CTK_WIDGET_TEXTENTRY:
    if(yclipped) {
      unsigned char edit = w->widget.textentry.state == CTK_TEXTENTRY_EDIT;
      unsigned char e = kf ? C_EDGE_A : C_EDGE_I;
#if !defined(MONO)
      if(kf) {
        e = C_RING;
      }
#endif
      xscroll = 0;
      tmp = w->w - 1;
      if(w->widget.textentry.xpos >= tmp) {
        xscroll = w->widget.textentry.xpos - tmp;
      }
      s = w->widget.textentry.text + xscroll;
#if defined(MONO)
      cap(xpos, ypos, 0, C_PAPER, C_PAPER, e, kf ? 3 : 2);
#else
      cap(xpos, ypos, 0, C_PAPER, C_PAPER, e, CH == 8 ? 2 : 0);
#endif
      gotoxy(xpos + 1, ypos);
      for(i = 0; i < w->w; ++i) {
        unsigned char c = *s;
        unsigned char cur = edit && (i == w->widget.textentry.xpos - xscroll);
        rows_solid(cur ? C_INK : C_PAPER);
#if !defined(MONO)
        if(cur) {
          rows_bar(1);
        }
#endif
#if CH == 8 || defined(MONO)
        rowbg[CH - 1] = e;              /* a line under the text */
#else
        rowbg[0] = rowbg[CH - 1] = e;
#endif
        text_cell(c == 0 ? ' ' : (unsigned char)c,
#if defined(MONO)
                  cur ? C_PAPER : C_INK
#else
                  cur ? C_TITLE_A : C_INK
#endif
                  );
        if(c) {
          ++s;
        }
      }
#if defined(MONO)
      cap(cursx, ypos, 1, C_PAPER, C_PAPER, e, kf ? 3 : 2);
#else
      cap(cursx, ypos, 1, C_PAPER, C_PAPER, e, CH == 8 ? 2 : 0);
#endif
    }
    break;
  case CTK_WIDGET_ICON:
    if(yclipped || ypos + GFX_ICON_RH >= clipy1) {
      icon(w, xpos, ypos, clipy1, clipy2, kf);
    }
    break;
  case CTK_WIDGET_BITMAP:
    {
      /* (ALCI, D8) a canvas changed in part (ctk_gfx_bitmap_part): only
         those cells, when the widget alone is drawn again */
      unsigned char px1 = 0, px2 = 255, py1 = 0, py2 = 255;
      if(w == part_w) {
        if(widget_alone) {
          px1 = part_x1; px2 = part_x2; py1 = part_y1; py2 = part_y2;
        }
        part_w = NULL;
      }
      /* (ALCI) cells of 8 x CH one-bit pixels, ink on paper, in far
         memory: the web browser's pictures, which alciproxy draws for
         this cell height (ctk_draw_cellh) */
      /* each cell drawn as a letter whose rows are the picture's: the
         fast way text takes on every screen */
      static unsigned char cell[CH];
      const unsigned char __far *bm;
      unsigned char j, r, z, rows = (w == rows_w);
      unsigned short stride = w->w;
      if(px2 > w->w) px2 = w->w;
      if(py2 > w->h) py2 = w->h;
      rows_solid(C_PAPER);
      bitrows = cell;
      for(i = py1; i < py2; ++i) {
        if(ypos + i < clipy1 || ypos + i >= clipy2) {
          continue;
        }
        if(rows) {                      /* pixel rows one after the other */
          static unsigned char zc[SW];  /* the cells of the row with ink */
          bm = w->widget.bitmap.bitmap + (unsigned short)i * CH * stride + px1;
#if defined(GFX_CGA) && CH == 8
          if(skx1 >= skx2 && xpos + px2 <= SW && ypos + i < SH && px2 > px1) {
            /* CGA: each pixel row of the cells straight from the canvas to
               the screen (inverted but on the LCD), no cell composed */
            unsigned short n = px2 - px1, k;
            unsigned short sseg = (unsigned short)((unsigned long)bm >> 16);
            unsigned short soff = (unsigned short)(unsigned long)bm;
            unsigned short d0 = (unsigned short)PCY(ypos + i) * 320 + xpos + px1;
            for(r = 0; r < CH; ++r, soff += stride) {
              unsigned short si = soff, di = d0 + (r & 1) * 0x2000 + (r >> 1) * 80;
              if((unsigned short)i * CH + r < part_r1 || (unsigned short)i * CH + r >= part_r2) {
                continue;               /* (rows not asked for: ctk_gfx_bitmap_px) */
              }
              k = n;
#if defined(GFX_LCD)
              __asm__ volatile ("push %%ds\n\tpush %%es\n\tmov $0xb800,%%ax\n\tmov %%ax,%%es\n\t"
                                "mov %%dx,%%ds\n\tcld\n\trep movsb\n\tpop %%es\n\tpop %%ds"
                                : "+S" (si), "+D" (di), "+c" (k) : "d" (sseg) : "ax", "memory", "cc");
#else
              /* (two bytes at a time, eight words a turn of the loop: on
                 the 8088 a LOOP costs 17 cycles, a third of what a word
                 costs; Trixter's rule, unroll the short loops) */
              __asm__ volatile ("push %%ds\n\tpush %%es\n\tmov $0xb800,%%ax\n\tmov %%ax,%%es\n\t"
                                "mov %%dx,%%ds\n\tcld\n\tshr $1,%%cx\n\tjnc 2f\n\t"
                                "lodsb\n\tnot %%al\n\tstosb\n"
                                "2:\tmov %%cx,%%bx\n\tand $7,%%bx\n\tjz 5f\n"
                                "6:\tlodsw\n\tnot %%ax\n\tstosw\n\tdec %%bx\n\tjnz 6b\n"
                                "5:\tshr $1,%%cx\n\tshr $1,%%cx\n\tshr $1,%%cx\n\tjcxz 3f\n"
                                "1:\tlodsw\n\tnot %%ax\n\tstosw\n\tlodsw\n\tnot %%ax\n\tstosw\n"
                                "\tlodsw\n\tnot %%ax\n\tstosw\n\tlodsw\n\tnot %%ax\n\tstosw\n"
                                "\tlodsw\n\tnot %%ax\n\tstosw\n\tlodsw\n\tnot %%ax\n\tstosw\n"
                                "\tlodsw\n\tnot %%ax\n\tstosw\n\tlodsw\n\tnot %%ax\n\tstosw\n"
                                "\tloop 1b\n"
                                "3:\tpop %%es\n\tpop %%ds"
                                : "+S" (si), "+D" (di), "+c" (k) : "d" (sseg) : "ax", "bx", "memory", "cc");
#endif
            }
            continue;
          }
#endif
          if(gfresh) {                  /* (the window just cleared: blank cells are paper
                                           already; which are, found a row at a time) */
            unsigned short n = px2 - px1;
            unsigned short seg = (unsigned short)((unsigned long)bm >> 16);
            unsigned short off = (unsigned short)(unsigned long)bm;
            memset(zc, 0, n);
            for(r = 0; r < CH; ++r, off += stride) {
              unsigned short d = off, c = n;
              while(c) {                /* zeros skipped by the string instruction */
                __asm__ volatile ("push %%es\n\tmov %%dx,%%es\n\txor %%al,%%al\n\t"
                                  "cld\n\trepe scasb\n\tpop %%es"
                                  : "+D" (d), "+c" (c) : "d" (seg) : "ax", "cc");
                if(((const unsigned char __far *)((unsigned long)seg << 16 | (d - 1)))[0] == 0) {
                  break;                /* to the end, all zero */
                }
                zc[d - 1 - off] = 1;
              }
            }
          }
          for(j = px1; j < px2; ++j, ++bm) {
            const unsigned char __far *q = bm;
            if(gfresh && !zc[j - px1]) {
              continue;
            }
            for(r = z = 0; r < CH; ++r, q += stride) {
              z |= cell[r] = *q;
            }
            comp_text(z ? 0x80 : ' ', C_INK);
            BLITC(xpos + j, ypos + i);
          }
          continue;
        }
        bm = w->widget.bitmap.bitmap + ((unsigned short)i * w->w + px1) * CH;
        for(j = px1; j < px2; ++j, bm += CH) {
          for(r = z = 0; r < CH; ++r) {
            z |= cell[r] = bm[r];
          }
          if(!z && gfresh) {
            continue;
          }
          comp_text(z ? 0x80 : ' ', C_INK);
          BLITC(xpos + j, ypos + i);
        }
      }
      bitrows = NULL;
    }
    break;
  default:
    break;
  }
}
/*---------------------------------------------------------------------------*/
void
ctk_draw_widget(struct ctk_widget *w, unsigned char focus,
                unsigned char clipy1, unsigned char clipy2)
{
  struct ctk_window *win = w->window;
  PTR_OFF();
  if(w == win->focused) {
    focus |= CTK_FOCUS_WIDGET;
  }
  widget_alone = 1;
  draw_widget(w, win->x + 1, win->y + 2, clipy1, clipy2, focus);
  widget_alone = 0;
}
/*---------------------------------------------------------------------------*/
/* (ALCI, D8) For programs that draw their own pixels into a bitmap widget
   (the word processor): the rows of the window font, CH bytes from the
   top, one bit a pixel, bit 7 on the left */
const unsigned char *
ctk_gfx_glyph(unsigned char c)
{
  unsigned char save = barfont;
  const unsigned char *g;
  barfont = 0;
  g = glyph(c == 0x80 ? '?' : c);
  barfont = save;
  return g;
}
/* a bitmap widget's pixels come in rows: the width of the widget in bytes,
   one pixel row after the other (one such widget at a time, NULL: none) */
void
ctk_gfx_bitmap_rows(struct ctk_widget *w)
{
  rows_w = w;
}
/* the cells x1 .. x2 - 1, y1 .. y2 - 1 of a bitmap widget changed: drawn
   again alone, the rest left as it is; rectangles asked before the widget
   is drawn are joined */
void
ctk_gfx_bitmap_part(struct ctk_widget *w, unsigned char x1, unsigned char y1,
                    unsigned char x2, unsigned char y2)
{
  if(part_w == w) {
    if(x1 < part_x1) part_x1 = x1;
    if(y1 < part_y1) part_y1 = y1;
    if(x2 > part_x2) part_x2 = x2;
    if(y2 > part_y2) part_y2 = y2;
  } else {
    if(part_w != NULL) {
      part_x1 = part_y1 = 0;            /* another canvas waits: all of it */
      part_x2 = part_y2 = 255;
      ctk_widget_redraw(part_w);
    }
    part_w = w;
    part_x1 = x1; part_y1 = y1; part_x2 = x2; part_y2 = y2;
  }
  ctk_widget_redraw(w);
}
/* (ALCI) the same, drawn now: what waits drawn first, then these cells
   alone (not joined: two parts far apart cost only themselves) */
/* (ALCI) pixel rows r1 .. r2 of a canvas's cells x1 .. x2 drawn now: a
   line of text sent alone, without the rest of the cells it touches
   (lines 21 rows tall over cells of 8: some rows sent twice, a third
   more; CGA, the rows path; elsewhere the cells whole) */
void
ctk_gfx_bitmap_px(struct ctk_widget *w, unsigned char x1, unsigned char x2,
                  unsigned short r1, unsigned short r2)
{
  if(r2 <= r1) {
    return;
  }
  part_r1 = r1;
  part_r2 = r2;
  ctk_gfx_bitmap_now(w, x1, r1 / CH, x2, (r2 + CH - 1) / CH);
  part_r1 = 0;
  part_r2 = 0xffff;
}
void
ctk_gfx_bitmap_now(struct ctk_widget *w, unsigned char x1, unsigned char y1,
                   unsigned char x2, unsigned char y2)
{
  if(part_w != NULL && part_w != w) {
    ctk_gfx_bitmap_part(w, x1, y1, x2, y2);     /* (another waits: as before) */
    return;
  }
  if(part_w == w) {
    ctk_draw_widget(w, 0, 0, 255);
  }
  part_w = w;
  part_x1 = x1; part_y1 = y1; part_x2 = x2; part_y2 = y2;
  ctk_draw_widget(w, 0, 0, 255);
  part_w = w;                           /* (its redraw to come draws nothing) */
  part_x1 = part_y1 = 255;
  part_x2 = part_y2 = 0;
}
/*---------------------------------------------------------------------------*/
void
ctk_draw_clear_window(struct ctk_window *window, unsigned char focus,
                      unsigned char clipy1, unsigned char clipy2)
{
  unsigned char i, h = window->y + 2 + window->h;
  unsigned long full = 0;
  struct ctk_widget *w;
  PTR_OFF();
  /* rows a label fills from side to side (an editor or shell line) are
     left alone: the label draws every cell of them right after */
  for(w = window->inactive; w != NULL; w = w->next) {
    if(w->type == CTK_WIDGET_LABEL && w->x == 0 && w->w >= window->w) {
      unsigned char r;
      for(r = w->y; r < w->y + w->h && r < 32; ++r) {
        full |= 1UL << r;
      }
    }
  }
  rows_solid(C_PAPER);
  for(i = window->y + 2; i < h; ++i) {
    if(full & (1UL << (i - window->y - 2))) {
      continue;
    }
    if(i >= clipy1 && i <= clipy2) {
      gotoxy(window->x + 1, i);
      blank(window->w);
    }
  }
}
/*---------------------------------------------------------------------------*/
void
ctk_draw_window(struct ctk_window *window, unsigned char focus,
                unsigned char clipy1, unsigned char clipy2,
                unsigned char draw_borders)
{
  struct ctk_widget *w;
  unsigned char x = window->x, y = window->y + 1, wf;
  PTR_OFF();

  ++clipy2;
  if(clipy2 <= y) {
    return;
  }
  if(draw_borders) {
    draw_windowborders(x, y, window->w, window->h, clipy1, clipy2, focus,
                       window->title, window->titlelen);
  }
  gfresh = draw_borders;
  for(w = window->inactive; w != NULL; w = w->next) {
    draw_widget(w, x + 1, y + 1, clipy1, clipy2, focus);
  }
  for(w = window->active; w != NULL; w = w->next) {
    wf = focus;
    if(w == window->focused) {
      wf |= CTK_FOCUS_WIDGET;
    }
    draw_widget(w, x + 1, y + 1, clipy1, clipy2, wf);
  }
  gfresh = 0;
}
/*---------------------------------------------------------------------------*/
void
ctk_draw_dialog(struct ctk_window *dialog)
{
  struct ctk_widget *w;
  unsigned char x = dialog->x, y = dialog->y + 1, i, wf;
  unsigned char x1 = x + 1, y1 = y + 1, y2 = y1 + dialog->h;
  PTR_OFF();

  draw_windowborders(x, y, dialog->w, dialog->h, 0, SH,
                     CTK_FOCUS_DIALOG, dialog->title, dialog->titlelen);
  rows_solid(C_PAPER);
  for(i = y1; i < y2; ++i) {
    gotoxy(x1, i);
    blank(dialog->w);
  }
  gfresh = 1;
  for(w = dialog->inactive; w != NULL; w = w->next) {
    draw_widget(w, x1, y1, 0, SH, CTK_FOCUS_DIALOG);
  }
  for(w = dialog->active; w != NULL; w = w->next) {
    wf = CTK_FOCUS_DIALOG;
    if(w == dialog->focused) {
      wf |= CTK_FOCUS_WIDGET;
    }
    draw_widget(w, x1, y1, 0, SH, wf);
  }
  gfresh = 0;
}
/*---------------------------------------------------------------------------*/
/* Menus: the bar in the top row, an open menu below its title; or, the
   bar at the bottom (ctk_gfx_bar), the bar on the last row with the menus
   over it, the first menu (the programs) called "Alci", then a button a
   window, the clock and the desktop menu */
#define MPAD (ctk_gfx_bar ? 2 : 1)      /* the cells round a menu's title */
#define MROW(y, n) (ctk_gfx_bar ? SH - (n) + (y) : (y) + 1)
static void
menubar_rows(void)
{
#if defined(MONO)
  rows_solid(C_PAPER);
  rowbg[ctk_gfx_bar ? 0 : CH - 1] = C_INK;
#else
  rows_bar(1);
#endif
}
static unsigned char
menubar_fg(void)
{
#if defined(MONO)
  return C_INK;
#else
  return C_TITLE_A;
#endif
}
static const char *
menu_label(struct ctk_menus *menus, struct ctk_menu *m, unsigned char *len)
{
  if(ctk_gfx_bar && m == menus->menus->next) {
    *len = 4;
    return "Alci";
  }
  *len = m->titlelen;
  return m->title;
}
/* where menu m's title starts on the bar (NULL: where the menus end) */
static unsigned char
menu_tx(struct ctk_menus *menus, struct ctk_menu *want)
{
  struct ctk_menu *m;
  unsigned char x = ctk_gfx_bar ? 0 : 5, l;
  if(want == menus->desktopmenu) {
    return SW - menus->desktopmenu->titlelen - MPAD;
  }
  for(m = menus->menus->next; m != NULL && m != want; m = m->next) {
    menu_label(menus, m, &l);
    x += l + MPAD;
  }
  return x;
}
/* the left end of an open menu */
unsigned char
ctk_gfx_menu_x(struct ctk_menus *menus, struct ctk_menu *m)
{
  unsigned char x = menu_tx(menus, m);
  return x + CTK_CONF_MENUWIDTH > SW ? SW - CTK_CONF_MENUWIDTH : x;
}
/* the row of item y of an open menu of n */
unsigned char
ctk_gfx_menu_row(unsigned char y, unsigned char n)
{
  return MROW(y, n);
}

/* The Alci button at the left end of the bar, raised as Windows 95's
   Start button (light edge on top and left, dark on the bottom and right,
   the name in bold), pressed while its menu is open */
#if defined(MONO)
#define BTN_FACE C_PAPER
#elif defined(GFX_CGA4)
#define BTN_FACE 1                      /* cyan (light cyan on the Tandy) */
#elif defined(GFX_TANDY) || defined(GFX_EGA) || defined(GFX_VGA)
#define BTN_FACE C_GREY                 /* grey, as on Windows 95 */
#else
#define BTN_FACE C_HL
#endif
#if defined(GFX_CGA4)
#define BTN_LIGHT 3
#define BTN_DARK 0
#else
#define BTN_LIGHT C_PAPER
#define BTN_DARK C_INK
#endif
static void
bar_button(unsigned char x0, const char *t, unsigned char len,
           unsigned char pressed)
{
  unsigned char i, w = len + 2, r, c;
#if defined(MONO)
  unsigned char face = pressed ? C_INK : C_PAPER, fg = pressed ? C_PAPER : C_INK;
#else
  unsigned char face = BTN_FACE, fg = BTN_DARK;
  unsigned char hi = pressed ? BTN_DARK : BTN_LIGHT, lo = pressed ? BTN_LIGHT : BTN_DARK;
#endif
  barfont = 1;
  for(i = 0; i < w; ++i) {
    rows_solid(face);
    pix_rows();
    if(i >= 1 && i <= len) {
      /* the letter in bold (and a pixel lower when pressed) */
#if CH == 8
      /* the small bold font of the bars: inside the edges */
      unsigned char ch = (unsigned char)t[i - 1];
      const unsigned char *g = font_bar[(ch < 32 || ch >= 128 ? '?' : ch) - 32];
#define BOLD(v) (v)
#else
      const unsigned char *g = glyph((unsigned char)t[i - 1]);
#define BOLD(v) ((v) | ((v) >> 1))
#endif
      for(r = 0; r + pressed < CH; ++r) {
        unsigned char b = BOLD(g[r]);
        for(c = 0; c < 8; ++c) {
          if(b & (0x80 >> c)) {
            pix[r + pressed][c] = fg;
          }
        }
      }
#undef BOLD
    }
#if defined(MONO)
    /* a frame, with a shadow on the bottom and the right when raised */
    pix_hline(0, 0, 7, C_INK);
    pix_hline(CH - 1, 0, 7, C_INK);
    if(!pressed) {
      pix_hline(CH - 2, 0, 7, C_INK);
    }
    if(i == 0) {
      pix_vline(0, 0, CH - 1, C_INK);
    }
    if(i == w - 1) {
      pix_vline(7, 0, CH - 1, C_INK);
      if(!pressed) {
        pix_vline(6, 0, CH - 1, C_INK);
      }
    }
#else
    pix_hline(0, 0, 7, hi);
    pix_hline(CH - 1, 0, 7, lo);
    if(i == 0) {
      pix_vline(0, 0, CH - 1, hi);
      pix[CH - 1][0] = lo;
    }
    if(i == w - 1) {
      pix_vline(7, 0, CH - 1, lo);
      pix[0][7] = hi;
    }
#endif
    blit(x0 + i, 0);
  }
  barfont = 0;
}

static void
draw_menu(struct ctk_menus *menus, struct ctk_menu *m)
{
  unsigned char x, x2, y, i, len, n = m->nitems, ll;
  const char *lab = menu_label(menus, m, &ll);

  /* the open title: inverted on two colours, light on colour screens */
#if defined(MONO)
  rows_solid(C_INK);
  rowbg[CH - 1] = C_INK;
#else
  rows_solid(C_HL);
#endif
  x = cursx;
  if(ctk_gfx_bar && m == menus->menus->next) {
    bar_button(x, lab, ll, 1);
    gotoxy(x + ll + 2, 0);
  } else {
  barfont = 1;
#if defined(MONO)
#define MT_FG C_PAPER
#elif defined(GFX_CGA4)
#define MT_FG 0                         /* black on the white title */
#else
#define MT_FG C_INK
#endif
  if(ctk_gfx_bar) {
    text_cell(' ', MT_FG);
  }
  text(lab, ll, MT_FG);
  text_cell(' ', MT_FG);
#undef MT_FG
  barfont = 0;
  }
  x2 = cursx;
  if(x + CTK_CONF_MENUWIDTH > SW) {
    x = SW - CTK_CONF_MENUWIDTH;
  }
  for(y = 0; y < n; ++y) {
    unsigned char act = (y == m->active), last = (y == n - 1);
    const char *t = m->items[y].title;
    len = strlen(t);
    for(i = 0; i < CTK_CONF_MENUWIDTH; ++i) {
      unsigned char c = (i >= 1 && i - 1 < len) ? t[i - 1] : ' ';
      if(act) {
#if defined(MONO)
        rows_solid(C_INK);
#else
        rows_bar(1);
#endif
      } else {
        rows_solid(C_PAPER);
      }
      pix_rows();
      if(t[0] == '-') {
        pix_hline(CH / 2, 0, 7, C_SEPLINE);
      } else if(c != ' ') {
        pix_glyph(c, act ? C_SEL_FG : C_INK);
      }
      /* frame: sides and bottom (top, over the bar) */
      if(i == 0) {
        pix_vline(0, 0, CH - 1, C_EDGE_A);
      }
      if(i == CTK_CONF_MENUWIDTH - 1) {
        pix_vline(7, 0, CH - 1, C_EDGE_A);
      }
      if(ctk_gfx_bar ? y == 0 : last) {
        pix_hline(ctk_gfx_bar ? 0 : CH - 1, 0, 7, C_EDGE_A);
      }
      blit(x + i, MROW(y, n));
    }
  }
  gotoxy(x2, 0);
  menubar_rows();
}

/* The windows on the bar: in the order they opened, the one in front
   marked; drawn again when they change */
#define BAR_N 12
static struct ctk_window *bw[BAR_N], *bw_front;
static unsigned char bn;
static unsigned short bw_sig;
static char bar_clock[6];
static unsigned short bar_min = 0xffff;
static struct ctk_menus *bar_menus;     /* (the clock's place) */

/* the cells of the windows' buttons: x0 .. x1 - 1 */
static void
bar_span(struct ctk_menus *menus, unsigned char *x0, unsigned char *x1)
{
  *x0 = menu_tx(menus, NULL) + 1;
  *x1 = SW - menus->desktopmenu->titlelen - MPAD - 6;
}
/* the width of a button's title, all fitting */
static unsigned char
bar_tw(unsigned char x0, unsigned char x1)
{
  unsigned char per;
  if(bn == 0 || x1 <= x0) {
    return 0;
  }
  per = (x1 - x0) / bn;
  if(per > 15) {
    per = 15;
  }
  return per > 3 ? per - 3 : 0;
}
/* a window's title on its button, at most tw letters: "Alci Write" is
   "Write" where it does not fit */
static const char *
bar_title(struct ctk_window *w, unsigned char tw, unsigned char *len)
{
  const char *t = w->title;
  unsigned char l = w->titlelen;
  if(l > tw && l > 5 && strncmp(t, "Alci ", 5) == 0) {
    t += 5;
    l -= 5;
  }
  *len = l < tw ? l : tw;
  return t;
}
static void
bar_draw_windows(struct ctk_menus *menus)
{
  unsigned char x0, x1, tw, k, fg = menubar_fg();
  bar_span(menus, &x0, &x1);
  tw = bar_tw(x0, x1);
  barfont = 1;
  gotoxy(x0, 0);
  for(k = 0; k < bn && tw > 0; ++k) {
    struct ctk_window *w = bw[k];
    unsigned char l;
    const char *t = bar_title(w, tw, &l);
    unsigned char f = fg;
    if(w == bw_front) {
#if defined(MONO)
      rows_solid(C_INK);
      f = C_PAPER;
#else
      rows_solid(C_HL);
#if defined(GFX_CGA4)
      f = 0;
#else
      f = C_INK;
#endif
#endif
    } else {
      menubar_rows();
    }
    text_cell(' ', f);
    text(t, l, f);
    text_cell(' ', f);
    menubar_rows();
    text_cell(' ', fg);
  }
  menubar_rows();
  if(cursx < x1) {
    blank(x1 - cursx);
  }
  barfont = 0;
}
static void
bar_draw_clock(struct ctk_menus *menus)
{
  unsigned char x0, x1;
  bar_span(menus, &x0, &x1);
  menubar_rows();
  barfont = 1;
  gotoxy(x1, 0);
  text(bar_clock, 5, menubar_fg());
  text_cell(' ', menubar_fg());
  barfont = 0;
}
/* the time on the bar, once a minute (from the desktop's loop) */
void
ctk_gfx_bar_clock(void)
{
  unsigned short m = (unsigned short)((unsigned long)time(NULL) % 86400UL / 60);
  if(!ctk_gfx_bar || m == bar_min) {
    return;
  }
  bar_min = m;
  bar_clock[0] = '0' + m / 600;
  bar_clock[1] = '0' + m / 60 % 10;
  bar_clock[2] = ':';
  bar_clock[3] = '0' + m % 60 / 10;
  bar_clock[4] = '0' + m % 10;
  if(bar_menus != NULL) {
    PTR_OFF();
    bar_draw_clock(bar_menus);
  }
}
/* the windows open now (front first): kept in the order they came */
void
ctk_gfx_bar_windows(struct ctk_menus *menus, struct ctk_window *list)
{
  struct ctk_window *w;
  unsigned char i, k;
  unsigned short sig = 0;
  if(!ctk_gfx_bar) {
    return;
  }
  for(i = k = 0; i < bn; ++i) {         /* the ones gone */
    for(w = list; w != NULL && w != bw[i]; w = w->next) ;
    if(w != NULL) {
      bw[k++] = bw[i];
    }
  }
  bn = k;
  for(w = list; w != NULL; w = w->next) {       /* the new ones, oldest first */
    for(i = 0; i < bn && bw[i] != w; ++i) ;
    if(i == bn && bn < BAR_N) {
      for(i = bn; i > k; --i) {
        bw[i] = bw[i - 1];
      }
      bw[k] = w;
      ++bn;
    }
  }
  bw_front = list;
  for(i = 0; i < bn; ++i) {
    sig = (sig << 3 | sig >> 13) ^ (unsigned short)bw[i] ^ bw[i]->titlelen ^
      (unsigned short)bw[i]->title;
  }
  sig ^= (unsigned short)list;
  if(sig != bw_sig) {
    bw_sig = sig;
    PTR_OFF();
    bar_draw_windows(menus);
  }
}
/* what the bar has at column x: 1 a menu (*mp), 2 a window (*wp), 0
   nothing */
unsigned char
ctk_gfx_bar_at(struct ctk_menus *menus, unsigned char x,
               struct ctk_menu **mp, struct ctk_window **wp)
{
  struct ctk_menu *m;
  unsigned char mx = menu_tx(menus, menus->menus->next), l, x0, x1, tw, k;
  for(m = menus->menus->next; m != NULL; m = m->next) {
    menu_label(menus, m, &l);
    if(x >= mx && x < mx + l + MPAD) {
      *mp = m;
      return 1;
    }
    mx += l + MPAD;
  }
  if(x >= menu_tx(menus, menus->desktopmenu)) {
    *mp = menus->desktopmenu;
    return 1;
  }
  if(!ctk_gfx_bar) {
    return 0;
  }
  bar_span(menus, &x0, &x1);
  tw = bar_tw(x0, x1);
  for(k = 0; k < bn && tw > 0; ++k) {
    bar_title(bw[k], tw, &l);
    if(x >= x0 && x < x0 + l + 2) {
      *wp = bw[k];
      return 2;
    }
    x0 += l + 3;
  }
  return 0;
}

/* A row of a box of choices, drawn as an open menu is: cells x0 ..
   x0 + wd - 1 of row cy, the text from the second cell, marked when act,
   the frame's top on the first row and its bottom on the last. */
static void
list_row(unsigned char x0, unsigned char cy, unsigned char wd,
         const char *t, unsigned char len, unsigned char act,
         unsigned char first, unsigned char last)
{
  unsigned char i;
  for(i = 0; i < wd; ++i) {
    unsigned char c = (i >= 1 && i - 1 < len) ? t[i - 1] : ' ';
    if(act) {
#if defined(MONO)
      rows_solid(C_INK);
#else
      rows_bar(1);
#endif
    } else {
      rows_solid(C_PAPER);
    }
    pix_rows();
    if(c != ' ') {
      pix_glyph(c, act ? C_SEL_FG : C_INK);
    }
    if(i == 0) {
      pix_vline(0, 0, CH - 1, C_EDGE_A);
    }
    if(i == wd - 1) {
      pix_vline(7, 0, CH - 1, C_EDGE_A);
    }
    if(first) {
      pix_hline(0, 0, 7, C_EDGE_A);
    }
    if(last) {
      pix_hline(CH - 1, 0, 7, C_EDGE_A);
    }
    blit(x0 + i, cy);
  }
}

/* The window switcher of Alt-Tab: the titles of the windows from front to
   back, the chosen one marked, in a box in the middle of the screen. The
   rows it takes go to *y1 .. *y2 - 1. */
void
ctk_gfx_switcher(struct ctk_window *list, struct ctk_window *sel,
                 unsigned char *y1, unsigned char *y2)
{
  struct ctk_window *w;
  unsigned char n = 0, wd = 14, x0, y0, y;
  for(w = list; w != NULL && n < SH - 6; w = w->next, ++n) {
    if(w->titlelen + 2 > wd) {
      wd = w->titlelen + 2;
    }
  }
  if(wd > SW - 4) {
    wd = SW - 4;
  }
  x0 = (SW - wd) / 2;
  y0 = (SH - n) / 2;
  *y1 = y0;
  *y2 = y0 + n;
  PTR_OFF();
  sv_save(x0, x0 + wd, y0, y0 + n);
  for(w = list, y = 0; y < n; w = w->next, ++y) {
    list_row(x0, y0 + y, wd, w->title, w->titlelen, w == sel,
             y == 0, y == n - 1);
  }
}

/* The menu of a window (Alt-Space): n choices under the left end of its
   title bar, choice sel marked; its rows go to *y1 .. *y2 - 1. */
void
ctk_gfx_popup(unsigned char x, unsigned char y, const char * const *items,
              unsigned char n, unsigned char sel, unsigned char *y1,
              unsigned char *y2)
{
  unsigned char k, wd = 0;
  for(k = 0; k < n; ++k) {
    unsigned char l = strlen(items[k]) + 2;
    if(l > wd) {
      wd = l;
    }
  }
  if(x + wd > SW) {
    x = SW - wd;
  }
  if(y + n > DESK_END) {
    y = DESK_END - n;
  }
  *y1 = y;
  *y2 = y + n;
  PTR_OFF();
  sv_save(x, x + wd, y, y + n);
  for(k = 0; k < n; ++k) {
    list_row(x, y + k, wd, items[k], strlen(items[k]), k == sel,
             k == 0, k == n - 1);
  }
}

void
ctk_draw_menus(struct ctk_menus *menus)
{
  struct ctk_menu *m;
  unsigned char fg = menubar_fg(), l;
  const char *t;

  PTR_OFF();
  menubar_rows();
  gotoxy(0, 0);
  barfont = 1;
  if(!ctk_gfx_bar) {
    text(" ///", 4, fg);
    text_cell(' ', fg);
  }
  for(m = menus->menus->next; m != NULL; m = m->next) {
    if(m != menus->open && ctk_gfx_bar && m == menus->menus->next) {
      t = menu_label(menus, m, &l);
      bar_button(cursx, t, l, 0);
      gotoxy(cursx + l + 2, 0);
      menubar_rows();
      barfont = 1;
    } else if(m != menus->open) {
      t = menu_label(menus, m, &l);
      if(ctk_gfx_bar) {
        text_cell(' ', fg);
      }
      text(t, l, fg);
      text_cell(' ', fg);
    } else {
      barfont = 0;
      draw_menu(menus, m);
      barfont = 1;
    }
  }
  {
    unsigned char dl = menus->desktopmenu->titlelen + MPAD;
    menubar_rows();
    if(ctk_gfx_bar) {
      blank(1);
      barfont = 0;
      bar_draw_windows(menus);
      if(bar_min == 0xffff) {
        ctk_gfx_bar_clock();
      }
      bar_menus = menus;
      bar_draw_clock(menus);
      barfont = 1;
    } else if(cursx < SW - dl) {
      blank(SW - dl - cursx);
    }
  }
  if(menus->desktopmenu != menus->open) {
    if(ctk_gfx_bar) {
      text_cell(' ', fg);
    }
    text(menus->desktopmenu->title, menus->desktopmenu->titlelen, fg);
    text_cell(' ', fg);
  } else {
    barfont = 0;
    draw_menu(menus, menus->desktopmenu);
  }
  barfont = 0;
#if defined(MONO)
  if(!ctk_gfx_bar) {
    /* rounded top corners of the screen */
    menubar_rows();
    comp_text(' ', C_INK);
    round_corner(1, 1);
    blit_bytes(0, 0, mb);
    comp_text(' ', C_INK);
    round_corner(0, 1);
    blit_bytes(SW - 1, 0, mb);
  }
#endif
}
/*---------------------------------------------------------------------------*/
/* (ALCI) the height of a character cell in pixels, for the pictures of
   the web browser */
unsigned char
ctk_draw_cellh(void)
{
  return CH;
}
/* (the bar at the bottom: a row more than the screen's, as if a status
   bar were below it, since programs leave that row out) */
unsigned char
ctk_draw_height(void)
{
  return SH + ctk_gfx_bar;
}
unsigned char
ctk_draw_width(void)
{
  return SW;
}

/*---------------------------------------------------------------------------*/
/* (ALCI) The cells drawn whole next are kept out of ctk_draw_clear, so
   they show what they showed until drawn again (no blank in between) */
void
ctk_gfx_hold_clear(void)
{
  if(keep_any) {
    memset(keepm, 0, sizeof(keepm));
    keep_any = 0;
  }
  krow = 0xff;
}
static void
keep(unsigned char x1, unsigned char x2, unsigned char y1, unsigned char y2)
{
  /* the first and last bytes in part, the bytes between whole */
  unsigned char y, b1, b2, m1, m2, i;
  if(x2 > SW) x2 = SW;
  if(y1 < khold1) y1 = khold1;
  if(y2 > khold2) y2 = khold2;
  if(x1 >= x2 || y1 >= y2) {
    return;
  }
  b1 = x1 >> 3;
  b2 = (x2 - 1) >> 3;
  m1 = 0xff >> (x1 & 7);
  m2 = 0xff << (7 - ((x2 - 1) & 7));
  if(b1 == b2) {
    m1 &= m2;
  }
  for(y = y1; y < y2; ++y) {
    unsigned char *m = keepm[y];
    m[b1] |= m1;
    if(b2 > b1) {
      for(i = b1 + 1; i < b2; ++i) {
        m[i] = 0xff;
      }
      m[b2] |= m2;
    }
  }
  keep_any = 1;
  krow = 0xff;
}
/* only rows y1 .. y2 - 1 are cleared next: the others need no marks */
void
ctk_gfx_hold_rows(unsigned char y1, unsigned char y2)
{
  khold1 = y1;
  khold2 = y2 < SH ? y2 : SH;
}
/* a desktop icon: its picture and the cells of its title */
void
ctk_gfx_hold_icon(struct ctk_widget *w)
{
  const char *title;
  unsigned char len, x, xpos = w->window->x + 1 + w->x, ypos = w->window->y + 2 + w->y;
  if(w->widget.icon.bitmap != NULL) {
    keep(xpos, xpos + GFX_ICON_CW, ypos, ypos + GFX_ICON_RH);
  }
  len = icon_title(w, &title);
  if(len == 0) {
    return;
  }
#if defined(GFX_ICON_SMALL) && !defined(MONO)
  {
    /* centred to the pixel: the cells the letters touch */
    unsigned short lx = xpos * 8 + (GFX_ICON_CW - len) * 4;
    x = lx / 8;
    keep(x, (lx + len * 8 - 1) / 8 + 1, ypos + GFX_ICON_RH, ypos + GFX_ICON_RH + 1);
  }
#else
  x = xpos;
  if(len < GFX_ICON_CW) {
    x = xpos + (GFX_ICON_CW - len) / 2;
  }
  if(x + len > SW) {
    x = SW - len;
  }
  keep(x, x + len, ypos + GFX_ICON_RH, ypos + GFX_ICON_RH + 1);
#endif
}
/* a window: its frame and inside */
void
ctk_gfx_hold_window(struct ctk_window *w)
{
  unsigned char x1, x2, y1, y2;
  ctk_gfx_window_extent(w, &x1, &x2, &y1, &y2);
  keep(x1, x2, w->y + 1, y2);
}
