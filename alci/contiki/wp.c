/*
 * Word processor for the CTK desktop on ELKS/Alci (task D8), step 1: the
 * canvas.
 *
 * A window whose inside is one bitmap widget, a canvas of one-bit pixels
 * in far memory that this program draws into itself; after a change only
 * the cells that changed are drawn again (ctk_gfx_bitmap_part). The
 * letters come from the desktop's window font (ctk_gfx_glyph), placed at
 * any pixel: each is as wide as its ink plus one pixel, a first try of
 * proportional text with the font every screen already has.
 *
 * This step only types and erases on lines, to try the canvas on every
 * screen and to time a key; the engine comes in step 2
 * (alci/docs/wp.md).
 *
 * Keys: letters, Enter, Backspace; Ctrl-L clears the page.
 *
 * Copyright (c) 2026, the Alci contributors. BSD 3-clause licence, the
 * terms of Contiki 1.x.
 */
#include <string.h>
#include <malloc.h>

#include "ek.h"
#include "ctk.h"
#include "loader.h"
#include "arg.h"
#include "ctk-draw.h"

const unsigned char *ctk_gfx_glyph(unsigned char c);
void ctk_gfx_bitmap_part(struct ctk_widget *w, unsigned char x1, unsigned char y1,
                         unsigned char x2, unsigned char y2);
unsigned char ctk_draw_cellh(void);

EK_EVENTHANDLER(wp_eventhandler, ev, data);
EK_PROCESS(p, "Word processor", EK_PRIO_NORMAL, wp_eventhandler, NULL, NULL);
static ek_id_t id = EK_ID_NONE;

static struct ctk_window window;
static struct ctk_bitmap canvas;

/* the canvas: wc x hc cells of 8 x ch pixels, cell after cell, each cell
   ch bytes from the top, bit 7 on the left (as the desktop draws it) */
static unsigned char __far *bm;
static unsigned char wc, hc, ch;
static unsigned short pw, ph;            /* in pixels */

/* the cells changed since the last update */
static unsigned char dx1, dy1, dx2, dy2;

#define MARGIN 8                        /* pixels left of the text */
#define LEAD 2                          /* pixels between lines */
#define MAXLINE 120

/* where the letters of the current line start, to take them back */
static unsigned short xs[MAXLINE];
static unsigned char nx;
static unsigned short cx, cy;           /* the next letter's place */

/*---------------------------------------------------------------------------*/
static unsigned char __far *
row_at(unsigned short x, unsigned short y)
{
  return bm + ((unsigned short)(y / ch) * wc + (x >> 3)) * ch + y % ch;
}
static void
dirty(unsigned short x1, unsigned short y1, unsigned short x2, unsigned short y2)
{
  /* pixels x1 .. x2 - 1, y1 .. y2 - 1 */
  unsigned char a = x1 >> 3, b = (x2 + 7) >> 3, c = y1 / ch, d = (y2 + ch - 1) / ch;
  if(dx2 == 0) {
    dx1 = a; dx2 = b; dy1 = c; dy2 = d;
    return;
  }
  if(a < dx1) dx1 = a;
  if(b > dx2) dx2 = b;
  if(c < dy1) dy1 = c;
  if(d > dy2) dy2 = d;
}
static void
update(void)
{
  if(dx2 != 0) {
    ctk_gfx_bitmap_part((struct ctk_widget *)&canvas, dx1, dy1, dx2, dy2);
    dx2 = 0;
  }
}
/* the bits of one pixel row, w pixels wide at x, set (ink) or cleared */
static void
put_bits(unsigned short x, unsigned short y, unsigned char b, unsigned char ink)
{
  unsigned char s = x & 7;
  unsigned char __far *q = row_at(x, y);
  if(ink) {
    q[0] |= b >> s;
    if(s && (x >> 3) + 1 < wc) {
      q[ch] |= b << (8 - s);
    }
  } else {
    q[0] &= ~(b >> s);
    if(s && (x >> 3) + 1 < wc) {
      q[ch] &= ~(b << (8 - s));
    }
  }
}
/* the width of a letter: its ink and one pixel, or half a cell for a space */
static unsigned char
width(unsigned char c)
{
  const unsigned char *g = ctk_gfx_glyph(c);
  unsigned char r, all = 0, w;
  for(r = 0; r < ch; ++r) {
    all |= g[r];
  }
  if(all == 0) {
    return 4;
  }
  for(w = 8; w > 0 && !(all & (1 << (8 - w))); --w) ;
  return w + 1;
}
static void
letter(unsigned short x, unsigned short y, unsigned char c, unsigned char ink)
{
  const unsigned char *g = ctk_gfx_glyph(c);
  unsigned char r;
  for(r = 0; r < ch; ++r) {
    put_bits(x, y + r, ink ? g[r] : 0xff, ink);
  }
  dirty(x, y, x + 9, y + ch);
}
/* the cursor: a line one pixel wide, drawn by turning the bits over */
static void
cursor(void)
{
  unsigned char r;
  for(r = 0; r < ch; ++r) {
    unsigned char __far *q = row_at(cx, cy + r);
    *q ^= 0x80 >> (cx & 7);
  }
  dirty(cx, cy, cx + 1, cy + ch);
}
static void
clear_page(void)
{
  unsigned short n = (unsigned short)wc * hc * ch, i;
  for(i = 0; i < n; ++i) {
    bm[i] = 0;
  }
  nx = 0;
  cx = MARGIN;
  cy = LEAD;
  dx1 = dy1 = 0;
  dx2 = wc;
  dy2 = hc;
}
static void
newline(void)
{
  if(cy + 2 * (ch + LEAD) <= ph) {
    cy += ch + LEAD;
  }
  cx = MARGIN;
  nx = 0;
}
static void
key(unsigned char k)
{
  unsigned char w;
  cursor();                             /* off */
  if(k == 0x0c) {                       /* Ctrl-L */
    clear_page();
  } else if(k == CH_ENTER) {
    newline();
  } else if(k == CH_DEL) {
    if(nx > 0) {
      cx = xs[--nx];
      letter(cx, cy, ' ', 0);           /* the letter's cell width cleared */
    }
  } else if(k >= 32 && k < 127) {
    w = width(k);
    if(cx + w > pw - MARGIN || nx == MAXLINE) {
      newline();                        /* no words yet: the line just breaks */
    }
    xs[nx++] = cx;
    letter(cx, cy, k, 1);
    cx += w;
  }
  cursor();                             /* on */
  update();
}
/*---------------------------------------------------------------------------*/
static void
wp_quit(void)
{
  ek_exit();
  id = EK_ID_NONE;
  if(bm != NULL) {
    fmemfree(bm);
    bm = NULL;
  }
  LOADER_UNLOAD();
}
EK_EVENTHANDLER(wp_eventhandler, ev, data)
{
  EK_EVENTHANDLER_ARGS(ev, data);
  if(ev == EK_EVENT_INIT) {
    ctk_window_new(&window, wc, hc, "Word processor");
    CTK_BITMAP_NEW(&canvas, 0, 0, wc, hc, bm);
    CTK_WIDGET_ADD(&window, &canvas);
    clear_page();
    cursor();
    ctk_window_open(&window);
    CTK_WIDGET_FOCUS(&window, NULL);
  } else if(ev == ctk_signal_keypress) {
    key((ctk_arch_key_t)(unsigned short)data);
  } else if(ev == ctk_signal_widget_activate) {
    CTK_WIDGET_FOCUS(&window, NULL);
  } else if(ev == ctk_signal_window_close && data == (ek_data_t)&window) {
    wp_quit();
  } else if(ev == EK_EVENT_REQUEST_EXIT) {
    ctk_window_close(&window);
    wp_quit();
  }
}

LOADER_INIT_FUNC(wp_init, arg)
{
  arg_free(arg);
  if(id != EK_ID_NONE) {
    return;
  }
  wc = ctk_draw_width() - 2;
  hc = ctk_draw_height() - 4;
  ch = ctk_draw_cellh();
  pw = (unsigned short)wc * 8;
  ph = (unsigned short)hc * ch;
  bm = fmemalloc((unsigned short)wc * hc * ch);
  if(bm == NULL) {
    LOADER_UNLOAD();
    return;                             /* no memory */
  }
  id = ek_start(&p);
}
