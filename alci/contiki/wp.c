/*
 * Word processor for the CTK desktop on ELKS/Alci (task D8), step 2: the
 * engine (alci/docs/wp.md).
 *
 * The window: Open, Save, New and a status line, under them a canvas, a
 * bitmap widget of one-bit pixels in far memory that this program draws
 * into itself (ctk_gfx_bitmap_part draws again only the cells that
 * changed). Letters come from the desktop's window font (ctk_gfx_glyph),
 * each as wide as its ink plus one pixel; a line is one row of cells.
 *
 * The text is in blocks of BLK bytes in far memory, cut from areas of
 * AREA bytes; a full block is split in two. Positions are offsets in the
 * whole text. Lines break after the last space that fits (inside a word
 * longer than the line), and after a new line ('\n', a paragraph).
 *
 * The screen keeps where each of its lines starts (from geoWrite's line
 * table on the C64): after a change the lines are laid out again from the
 * line before the change, and only until a line starts where it started
 * before; only the lines that changed are drawn again (from the text
 * library of PC/GEOS). A letter typed at the end of a line draws only
 * itself (GEOS's optimized update). Moving the view a line copies the
 * rows in video memory and draws the new one.
 *
 * Keys: letters, Enter, Backspace, Delete, arrows, Home, End, Page Up and
 * Down, Tab, Ctrl-O open, Ctrl-S save, Ctrl-N new; a click places the
 * cursor. Files: plain text.
 *
 * Copyright (c) 2026, the Alci contributors. BSD 3-clause licence, the
 * terms of Contiki 1.x.
 */
#include <string.h>
#include <malloc.h>
#include <fcntl.h>
#include <unistd.h>

#include "ek.h"
#include "ctk.h"
#include "ctk-mouse.h"
#include "loader.h"
#include "arg.h"
#include "ctk-draw.h"
#include "filedlg.h"
#include "desk.h"

const unsigned char *ctk_gfx_glyph(unsigned char c);
void ctk_gfx_bitmap_part(struct ctk_widget *w, unsigned char x1, unsigned char y1,
                         unsigned char x2, unsigned char y2);
unsigned char ctk_draw_cellh(void);
unsigned char ctk_window_isfront(struct ctk_window *w);
void ctk_gfx_scroll(unsigned char x1, unsigned char x2, unsigned char y1,
                    unsigned char y2, signed char n);

EK_EVENTHANDLER(wp_eventhandler, ev, data);
EK_PROCESS(p, "Word processor", EK_PRIO_NORMAL, wp_eventhandler, NULL, NULL);
static ek_id_t id = EK_ID_NONE;

static struct ctk_window window;
static struct ctk_button openbutton = {CTK_BUTTON(0, 0, 4, "Open")};
static struct ctk_button savebutton = {CTK_BUTTON(7, 0, 4, "Save")};
static struct ctk_button newbutton = {CTK_BUTTON(14, 0, 3, "New")};
#define STATUS_X 19
#define STATUS_MAX 40
static char statustext[STATUS_MAX];
static struct ctk_label statuslabel = {CTK_LABEL(STATUS_X, 0, 20, 1, statustext)};
static struct ctk_bitmap canvas;

static struct ctk_window confirm;
static struct ctk_label confirmlabel = {CTK_LABEL(0, 0, 22, 1, "The text is not saved.")};
static struct ctk_button csavebutton = {CTK_BUTTON(0, 2, 4, "Save")};
static struct ctk_button cdropbutton = {CTK_BUTTON(7, 2, 9, "Throw out")};
static struct ctk_button ccancelbutton = {CTK_BUTTON(19, 2, 4, "Back")};

static char filename[FILEDLG_PATHLEN + 1];
static unsigned char dialog;            /* 1 open, 2 save as */
static unsigned char modified, quitting, shown_modified = 255;
static const char *message;

/*---------------------------------------------------------------------------*/
/* The text */

#define BLK 2048                        /* a block of text */
#define AREA 16384U                     /* far memory taken at a time */
#define MAXBLK 192                      /* blocks: up to 384 KB of text */
#define MAXAREA (MAXBLK * (unsigned long)BLK / AREA)
#define FILL (BLK * 3 / 4)              /* a block filled from a file */

static char __far *area[MAXAREA];
static unsigned char nareas;
static char __far *freelist;            /* free blocks, linked by their start */
static char __far *blk[MAXBLK];         /* the text's blocks, in order */
static unsigned short blen[MAXBLK];
static unsigned short nblk;
static unsigned long len;               /* the whole text */
static unsigned short cb;               /* the last block found */
static unsigned long cbstart;           /* where it starts */

/* n bytes moved inside one far segment, the two places may overlap */
#ifndef __ia16__                        /* the engine tested on a PC */
#define fmove(d, s, n) memmove(d, s, n)
#else
static void
fmove(void __far *dst, void __far *src, unsigned short n)
{
  unsigned short seg = (unsigned short)((unsigned long)dst >> 16);
  unsigned short d = (unsigned short)(unsigned long)dst;
  unsigned short s = (unsigned short)(unsigned long)src;
  if(n == 0) {
    return;
  }
  if(d > s) {                           /* from the end down */
    d += n - 1;
    s += n - 1;
    __asm__ volatile ("push %%ds\n\tpush %%es\n\tmov %%ax,%%ds\n\tmov %%ax,%%es\n\t"
                      "std\n\trep movsb\n\tcld\n\tpop %%es\n\tpop %%ds"
                      : "+S" (s), "+D" (d), "+c" (n) : "a" (seg) : "memory", "cc");
  } else {
    __asm__ volatile ("push %%ds\n\tpush %%es\n\tmov %%ax,%%ds\n\tmov %%ax,%%es\n\t"
                      "cld\n\trep movsb\n\tpop %%es\n\tpop %%ds"
                      : "+S" (s), "+D" (d), "+c" (n) : "a" (seg) : "memory", "cc");
  }
}
#endif
static char __far *
new_block(void)
{
  char __far *b;
  if(freelist == NULL) {
    unsigned short i;
    char __far *a;
    if(nareas == MAXAREA || (a = fmemalloc(AREA)) == NULL) {
      return NULL;
    }
    area[nareas++] = a;
    for(i = 0; i < AREA / BLK; ++i) {
      *(char __far * __far *)(a + i * BLK) = freelist;
      freelist = a + i * BLK;
    }
  }
  b = freelist;
  freelist = *(char __far * __far *)b;
  return b;
}
static void
free_block(char __far *b)
{
  *(char __far * __far *)b = freelist;
  freelist = b;
}
static void
free_all(void)
{
  while(nareas > 0) {
    fmemfree(area[--nareas]);
  }
  freelist = NULL;
  nblk = 0;
  len = 0;
  cb = 0;
  cbstart = 0;
}
/* an empty text: one empty block */
static unsigned char
start_text(void)
{
  free_all();
  blk[0] = new_block();
  if(blk[0] == NULL) {
    return 0;
  }
  blen[0] = 0;
  nblk = 1;
  return 1;
}
/* the block holding position p (p == len: the last one), *o: p in it */
static unsigned short
find(unsigned long p, unsigned short *o)
{
  while(p < cbstart) {
    --cb;
    cbstart -= blen[cb];
  }
  while(cb + 1 < nblk && p >= cbstart + blen[cb]) {
    cbstart += blen[cb];
    ++cb;
  }
  *o = (unsigned short)(p - cbstart);
  return cb;
}
static unsigned char
char_at(unsigned long p)
{
  unsigned short o, b = find(p, &o);
  return blk[b][o];
}
/* block b split in two halves; 0 when there is no memory */
static unsigned char
split(unsigned short b)
{
  char __far *n;
  unsigned short h = blen[b] / 2, i;
  if(nblk == MAXBLK || (n = new_block()) == NULL) {
    return 0;
  }
  for(i = nblk; i > b + 1; --i) {
    blk[i] = blk[i - 1];
    blen[i] = blen[i - 1];
  }
  ++nblk;
  for(i = h; i < blen[b]; ++i) {
    n[i - h] = blk[b][i];
  }
  blk[b + 1] = n;
  blen[b + 1] = blen[b] - h;
  blen[b] = h;
  return 1;
}
static unsigned char
insert_at(unsigned long p, unsigned char c)
{
  unsigned short o, b;
  char __far *q;
  b = find(p, &o);
  if(blen[b] == BLK) {
    if(!split(b)) {
      message = "Memory full";
      return 0;
    }
    b = find(p, &o);
  }
  q = blk[b];
  fmove(q + o + 1, q + o, blen[b] - o);
  q[o] = c;
  ++blen[b];
  ++len;
  modified = 1;
  return 1;
}
static void
delete_at(unsigned long p)
{
  unsigned short o, b, i, n;
  char __far *q;
  if(p >= len) {
    return;
  }
  b = find(p, &o);
  q = blk[b];
  n = --blen[b];
  fmove(q + o, q + o + 1, n - o);
  --len;
  modified = 1;
  if(n == 0 && nblk > 1) {              /* an empty block goes */
    free_block(blk[b]);
    for(i = b; i + 1 < nblk; ++i) {
      blk[i] = blk[i + 1];
      blen[i] = blen[i + 1];
    }
    --nblk;
    cb = 0;
    cbstart = 0;
  }
}

/*---------------------------------------------------------------------------*/
/* The canvas */

static unsigned char __far *bm;
#define MAXL 32                         /* lines on the canvas at most */
static unsigned char wc, hc, ch;        /* canvas in cells; cell height */
static unsigned short pw;               /* its width in pixels */
static unsigned char nl;                /* lines on it: one a row of cells */
static unsigned char dx1, dy1, dx2, dy2; /* cells changed */
static unsigned char wtab[256];         /* width of each letter */
static unsigned char used[MAXL];        /* cells holding ink, from the left */

#define MARGIN 8
#define RIGHT (pw - MARGIN)
#define TABW 32

static void
dirty(unsigned char x1, unsigned char y1, unsigned char x2, unsigned char y2)
{
  if(dx2 == 0) {
    dx1 = x1; dy1 = y1; dx2 = x2; dy2 = y2;
    return;
  }
  if(x1 < dx1) dx1 = x1;
  if(y1 < dy1) dy1 = y1;
  if(x2 > dx2) dx2 = x2;
  if(y2 > dy2) dy2 = y2;
}
static void
update(void)
{
  if(dx2 != 0) {
    ctk_gfx_bitmap_part((struct ctk_widget *)&canvas, dx1, dy1, dx2, dy2);
    dx2 = 0;
  }
}
static void
widths(void)
{
  unsigned short c;
  unsigned char r, all, w;
  for(c = 0; c < 256; ++c) {
    const unsigned char *g;
    if(c < 32 || c == 127) {
      wtab[c] = 0;
      continue;
    }
    g = ctk_gfx_glyph(c);
    for(r = all = 0; r < ch; ++r) {
      all |= g[r];
    }
    if(all == 0) {
      wtab[c] = 4;                      /* a space: half a cell */
      continue;
    }
    for(w = 8; w > 0 && !(all & (1 << (8 - w))); --w) ;
    wtab[c] = w + 1;
  }
}
/* the width of c at x */
static unsigned char
wid(unsigned char c, unsigned short x)
{
  if(c == '\t') {
    return TABW - (x - MARGIN) % TABW;
  }
  return wtab[c];
}
/* letter c at pixel x of line row y (a row of cells), its ink added */
static void
letter(unsigned short x, unsigned char y, unsigned char c)
{
  const unsigned char *g = ctk_gfx_glyph(c);
  unsigned char __far *q = bm + ((unsigned short)y * wc + (x >> 3)) * ch;
  unsigned char s = x & 7, r, cx = x >> 3;
  if(s && cx + 1 < wc) {
    for(r = 0; r < ch; ++r) {
      q[r] |= g[r] >> s;
      q[ch + r] |= g[r] << (8 - s);
    }
  } else {
    for(r = 0; r < ch; ++r) {
      q[r] |= g[r] >> s;
    }
  }
  dirty(cx, y, cx + 2 > wc ? wc : cx + 2, y + 1);
}
/* the cursor: one pixel wide, its bits turned over */
static void
flip_cursor(unsigned short x, unsigned char y)
{
  unsigned char __far *q = bm + ((unsigned short)y * wc + (x >> 3)) * ch;
  unsigned char b = 0x80 >> (x & 7), r;
  for(r = 0; r < ch; ++r) {
    q[r] ^= b;
  }
  dirty(x >> 3, y, (x >> 3) + 1, y + 1);
}

/*---------------------------------------------------------------------------*/
/* Lines */

#define NONE 0xffffffffUL
static unsigned long ls[MAXL + 1];      /* where the lines on screen start */
static unsigned long cur;               /* the cursor */
static unsigned short want;             /* its x, kept going up and down */
static unsigned short curx;
static unsigned char curl;              /* its line */
static unsigned char cur_on;

/* the line starting at s (s < len): where the next one would start */
static unsigned long
line_end(unsigned long s)
{
  unsigned long p = s, sp = NONE;
  unsigned short x = MARGIN, o, b;
  unsigned char c;
  b = find(s, &o);
  for(;;) {
    while(o >= blen[b]) {
      if(++b >= nblk) {
        return len;
      }
      o = 0;
    }
    c = blk[b][o];
    if(c == '\n') {
      return p + 1;
    }
    x += wid(c, x);
    if(x > RIGHT && p > s) {
      if(c == ' ') {
        return p + 1;                   /* the space stays at the end */
      }
      return sp != NONE ? sp : p;
    }
    if(c == ' ' || c == '\t') {
      sp = p + 1;
    }
    ++p;
    ++o;
  }
}
/* where the line after the one starting at s starts; NONE: no more lines
   (a line starts at len only after a new line) */
static unsigned long
next_start(unsigned long s)
{
  unsigned long e;
  if(s == NONE || s >= len) {
    return NONE;
  }
  e = line_end(s);
  if(e == len && char_at(len - 1) != '\n') {
    return NONE;
  }
  return e;
}
/* the start of the line before the one starting at s (s > 0) */
static unsigned long
line_before(unsigned long s)
{
  unsigned long p = s - 1, q, e;
  while(p > 0 && char_at(p - 1) != '\n') {
    --p;                                /* the paragraph holding s - 1 */
  }
  for(q = p;; q = e) {
    e = line_end(q);
    if(e >= s) {
      return q;
    }
  }
}
/* row r drawn again: only the cells that held ink or will hold it are
   cleared and sent to the screen (an empty line costs nothing) */
static void view_from(unsigned long s);
static void draw_all(void);
/* the start of the line holding position p (p < len) */
static unsigned long
line_start(unsigned long p)
{
  unsigned long q = p, e;
  while(q > 0 && char_at(q - 1) != '\n') {
    --q;                                /* the paragraph's start */
  }
  for(;; q = e) {
    e = line_end(q);
    if(e > p || e == q) {
      return q;
    }
  }
}
/* after a change in the top row: if the line above it (off the screen)
   now takes some of its words, the view starts with that line; 1 if so */
static unsigned char
top_moved(void)
{
  unsigned long t;
  if(ls[0] == 0 || ls[0] >= len || char_at(ls[0] - 1) == '\n') {
    return 0;
  }
  t = line_start(ls[0]);
  if(t == ls[0]) {
    return 0;
  }
  view_from(t);
  draw_all();
  return 1;
}
static void
draw_line(unsigned char r)
{
  unsigned long p, e;
  unsigned short x = MARGIN, o, b, last = 0;
  unsigned char c, old = used[r], now = 0;
  if(r == curl && cur_on) {
    if(old < (curx >> 3) + 1) {
      old = (curx >> 3) + 1;            /* the cursor goes with the row */
    }
    cur_on = 0;
  }
  if(old) {
    fmemset(bm + (unsigned short)r * wc * ch, 0, (unsigned short)old * ch);
  }
  p = ls[r];
  e = ls[r + 1];
  if(p != NONE && p < len) {
    if(e == NONE) {
      e = len;
    }
    b = find(p, &o);
    for(; p < e; ++p, ++o) {
      while(o >= blen[b]) {
        ++b;
        o = 0;
      }
      c = blk[b][o];
      if(c > ' ' && x < pw) {
        letter(x, r, c);
        last = x + 8;
      }
      x += wid(c, x);
    }
    now = (last + 7) >> 3;
    if(now > wc) {
      now = wc;
    }
  }
  used[r] = now;
  if(old > now) {
    dirty(0, r, old, r + 1);
  } else if(now) {
    dirty(0, r, now, r + 1);
  }
}
/* the lines from row r down laid out again; the rows from "first" to
   "last" changed in any case; stops at a line past "last" that ends where
   it did */
static void
layout_from(unsigned char r, unsigned char first, unsigned char last)
{
  unsigned char j, moved = 0, ended;
  unsigned long e;
  for(j = r; j < nl; ++j) {
    e = next_start(ls[j]);
    ended = e != ls[j + 1];             /* the row ends elsewhere */
    if(ended) {
      ls[j + 1] = e;
    }
    if(moved || ended || (j >= first && j <= last)) {
      draw_line(j);
    }
    moved = ended;                      /* so the next row starts elsewhere */
    if(!ended && j >= last) {
      break;                            /* from here on as before */
    }
  }
}
static void
draw_all(void)
{
  unsigned char r;
  fmemset(bm, 0, (unsigned short)wc * nl * ch);
  memset(used, 0, sizeof(used));
  cur_on = 0;
  for(r = 0; r < nl; ++r) {
    draw_line(r);
  }
  dx1 = dy1 = 0;
  dx2 = wc;
  dy2 = nl;
}
/* the screen from the line starting at s */
static void
view_from(unsigned long s)
{
  unsigned char j;
  ls[0] = s;
  for(j = 0; j < nl; ++j) {
    ls[j + 1] = next_start(ls[j]);
  }
}
/* the row of position p on the screen, or 255 */
static unsigned char
row_of(unsigned long p)
{
  unsigned char j;
  for(j = 0; j < nl && ls[j] != NONE; ++j) {
    if(p >= ls[j] && (ls[j + 1] == NONE || p < ls[j + 1])) {
      return j;
    }
  }
  return 255;
}
/* x of position p in row r */
static unsigned short
x_of(unsigned char r, unsigned long p)
{
  unsigned long q;
  unsigned short x = MARGIN;
  for(q = ls[r]; q < p; ++q) {
    x += wid(char_at(q), x);
  }
  return x;
}
/* the position in row r nearest to x */
static unsigned long
at_x(unsigned char r, unsigned short want_)
{
  unsigned long q = ls[r], e = ls[r + 1] == NONE ? len : ls[r + 1] - 1;
  unsigned short x = MARGIN, w;
  for(; q < e; ++q) {
    w = wid(char_at(q), x);
    if(x + w / 2 >= want_) {
      break;
    }
    x += w;
  }
  return q;
}
/* the canvas rows moved by one: up (n > 0, the text goes up) or down */
static void
move_rows(signed char n)
{
  unsigned short rowb = (unsigned short)wc * ch, k = (unsigned short)(nl - 1) * rowb;
  if(n > 0) {
    fmove(bm, bm + rowb, k);
    memmove(used, used + 1, nl - 1);
  } else {
    fmove(bm + rowb, bm, k);
    memmove(used + 1, used, nl - 1);
  }
}
/* the view moved by one line, up (n > 0) or down */
static void
scroll(signed char n)
{
  unsigned char j, fast = ctk_window_isfront(&window);
  if(n > 0) {
    if(ls[1] == NONE) {
      return;
    }
    for(j = 0; j < nl; ++j) {
      ls[j] = ls[j + 1];
    }
    ls[nl] = next_start(ls[nl - 1]);
    move_rows(1);
    if(curl < nl) {
      --curl;
    }
    if(dx2 != 0) {                      /* the cells waiting moved too */
      dy1 = dy1 > 0 ? dy1 - 1 : 0;
      dy2 = dy2 > 1 ? dy2 - 1 : 1;
    }
    if(fast) {
      unsigned char wx = window.x + 1, wy = window.y + 3;
      ctk_gfx_scroll(wx, wx + wc, wy, wy + nl, 1);
    } else {
      dirty(0, 0, wc, nl);
    }
    draw_line(nl - 1);
  } else {
    if(ls[0] == 0 || ls[0] == NONE) {
      return;
    }
    for(j = nl; j > 0; --j) {
      ls[j] = ls[j - 1];
    }
    ls[0] = line_before(ls[1]);
    move_rows(-1);
    if(curl < nl) {
      ++curl;
    }
    if(dx2 != 0) {
      dy2 = dy2 < nl ? dy2 + 1 : nl;
      ++dy1;
    }
    if(fast) {
      unsigned char wx = window.x + 1, wy = window.y + 3;
      ctk_gfx_scroll(wx, wx + wc, wy, wy + nl, -1);
    } else {
      dirty(0, 0, wc, nl);
    }
    draw_line(0);
  }
}

/*---------------------------------------------------------------------------*/
/* The cursor and the keys */

static void
status(void)
{
  const char *n = filename[0] ? filename : "(new)";
  unsigned short k, w = statuslabel.w;
  memset(statustext, ' ', sizeof(statustext));
  if(message) {
    k = strlen(message);
    memcpy(statustext, message, k < w ? k : w);
    message = NULL;
    shown_modified = 255;               /* the name back at the next key */
  } else {
    k = strlen(n);
    if(k > w - 2) {
      n += k - (w - 2);
      k = w - 2;
    }
    memcpy(statustext, n, k);
    if(modified) {
      statustext[k + 1] = '*';
    }
    shown_modified = modified;
  }
  CTK_WIDGET_REDRAW(&statuslabel);
}
static void
cursor_off(void)
{
  if(cur_on) {
    flip_cursor(curx, curl);
    cur_on = 0;
  }
}
/* the cursor on the screen, the view moved to it if needed */
static void
cursor_show(void)
{
  unsigned char r;
  unsigned short n;
  for(n = 0; (r = row_of(cur)) == 255 && n < 2 * MAXL; ++n) {
    scroll(cur < ls[0] ? -1 : 1);
  }
  if(r == 255) {                        /* far away: the view from there */
    unsigned long p = cur;
    while(p > 0 && char_at(p - 1) != '\n') {
      --p;
    }
    view_from(p);
    draw_all();
    while((r = row_of(cur)) == 255 && ls[1] != NONE) {
      view_from(ls[1]);
    }
    draw_all();
  }
  curl = r;
  curx = x_of(r, cur);
  if(curx >= pw) {
    curx = pw - 1;
  }
  flip_cursor(curx, curl);
  cur_on = 1;
}
static void
typed(unsigned char c)
{
  unsigned char r = curl, j;
  unsigned long e = ls[r + 1];
  unsigned short x = curx;
  /* the fast way: a letter added at the end of a line, room left in it */
  unsigned char fast = (e == NONE ? cur == len : (cur + 1 == e && char_at(cur) == '\n'))
                       && c > ' ' && x + wtab[c] <= RIGHT;
  if(!insert_at(cur, c)) {
    return;
  }
  ++cur;
  for(j = r + 1; j <= nl; ++j) {
    if(ls[j] != NONE) {
      ++ls[j];
    }
  }
  if(r == 0 && top_moved()) {
    return;
  }
  if(fast) {
    letter(x, r, c);
    if(used[r] < ((x + 15) >> 3)) {
      used[r] = (x + 15) >> 3 > wc ? wc : (x + 15) >> 3;
    }
    layout_from(r, nl, 0);              /* checks: nothing should move */
  } else {
    layout_from(r > 0 ? r - 1 : 0, r, r);
  }
}
static void
erased(unsigned long p)
{
  unsigned char r = row_of(p), j;
  if(r == 255) {                        /* above the screen: from there */
    delete_at(p);
    while(p > 0 && char_at(p - 1) != '\n') {
      --p;
    }
    view_from(p);
    draw_all();
    return;
  }
  delete_at(p);
  for(j = r + 1; j <= nl; ++j) {
    if(ls[j] != NONE && ls[j] > p) {
      --ls[j];
    }
  }
  if(ls[r] != NONE && ls[r] > len) {
    ls[r] = len;
  }
  if(r == 0 && top_moved()) {
    return;
  }
  layout_from(r > 0 ? r - 1 : 0, r, r);
}
static void
start_over(void)
{
  if(!start_text()) {
    message = "No memory";
  }
  cur = 0;
  want = MARGIN;
  modified = 0;
  view_from(0);
  draw_all();
  curl = 0;
  cur_on = 0;
}
static void
load(char *name)
{
  static char chunk[256];
  int fd, k, i;
  unsigned short b;
  fd = open(name, O_RDONLY);
  if(fd < 0) {
    message = "Cannot open";
    return;
  }
  start_text();
  b = 0;
  while((k = read(fd, chunk, sizeof(chunk))) > 0) {
    for(i = 0; i < k; ++i) {
      unsigned char c = chunk[i];
      if(c == '\r') {
        continue;
      }
      if(blen[b] == FILL) {
        if(nblk == MAXBLK || (blk[nblk] = new_block()) == NULL) {
          message = "Too long: cut";
          goto out;
        }
        blen[nblk] = 0;
        b = nblk++;
      }
      blk[b][blen[b]++] = c;
      ++len;
    }
  }
out:
  close(fd);
  strcpy(filename, name);
  cur = 0;
  want = MARGIN;
  modified = 0;
  view_from(0);
  draw_all();
  curl = 0;
  cur_on = 0;
}
static void
store(void)
{
  static char chunk[256];
  int fd;
  unsigned short b, o, k = 0;
  fd = open(filename, O_WRONLY | O_CREAT | O_TRUNC, 0644);
  if(fd < 0) {
    message = "Cannot save";
    return;
  }
  for(b = 0; b < nblk; ++b) {
    for(o = 0; o < blen[b]; ++o) {
      chunk[k++] = blk[b][o];
      if(k == sizeof(chunk)) {
        if(write(fd, chunk, k) != (int)k) {
          goto full;
        }
        k = 0;
      }
    }
  }
  if(k && write(fd, chunk, k) != (int)k) {
    goto full;
  }
  close(fd);
  modified = 0;
  message = "Saved";
  return;
full:
  close(fd);
  message = "Disk full?";
}
static void
save(void)
{
  if(filename[0] == 0) {
    dialog = 2;
    filedlg_open("Save as", "Save", filename);
  } else {
    store();
  }
}
static void
line_up(void)
{
  unsigned char r = row_of(cur);
  if(r == 0) {
    if(ls[0] == 0) {
      return;
    }
    scroll(-1);
    r = 1;
  }
  cur = at_x(r - 1, want);
}
static void
line_down(void)
{
  unsigned char r = row_of(cur);
  if(ls[r + 1] == NONE) {
    return;
  }
  if(r + 1 >= nl) {
    scroll(1);
    r = nl - 2;
  }
  cur = at_x(r + 1, want);
}
static void
key(ctk_arch_key_t k)
{
  unsigned char r, keep = 0;
  cursor_off();
  switch(k) {
  case CH_CURS_LEFT:
    if(cur > 0) {
      --cur;
    }
    break;
  case CH_CURS_RIGHT:
    if(cur < len) {
      ++cur;
    }
    break;
  case CH_CURS_UP:
    line_up();
    keep = 1;
    break;
  case CH_CURS_DOWN:
    line_down();
    keep = 1;
    break;
  case CH_PGUP:
    for(r = 1; r < nl; ++r) {
      line_up();
    }
    keep = 1;
    break;
  case CH_PGDN:
    for(r = 1; r < nl; ++r) {
      line_down();
    }
    keep = 1;
    break;
  case CH_HOME:
    cur = ls[curl];
    break;
  case CH_END:
    cur = ls[curl + 1] == NONE ? len : ls[curl + 1] - 1;
    break;
  case CH_ENTER:
    typed('\n');
    break;
  case CH_DEL:
    if(cur > 0) {
      --cur;
      erased(cur);
    }
    break;
  case CH_DELFWD:
    erased(cur);
    break;
  case 0x0f:                            /* Ctrl-O */
    dialog = 1;
    filedlg_open("Open a file", "Open", filename);
    break;
  case 0x13:                            /* Ctrl-S */
    save();
    break;
  case 0x0e:                            /* Ctrl-N */
    start_over();
    filename[0] = 0;
    break;
  case '\t':
    typed('\t');
    break;
  default:
    if(ctk_arch_isprint(k)) {
      typed((unsigned char)k);
    }
    break;
  }
  cursor_show();
  if(!keep) {
    want = curx;
  }
  update();
  if(message || modified != shown_modified) {
    status();
  }
}
/* a click in the text: the cursor there */
static void
click(void)
{
  int r = (int)ctk_mouse_ytoc(ctk_mouse_y()) - (window.y + 3);
  int x = (int)ctk_mouse_x() - (window.x + 1) * 8;
  if(r < 0 || r >= nl || ls[r] == NONE || x < 0) {
    return;
  }
  cursor_off();
  cur = at_x((unsigned char)r, (unsigned short)x);
  cursor_show();
  want = curx;
  update();
}

/*---------------------------------------------------------------------------*/
unsigned char wp_unsaved(void);
static struct desk_hook hook = {NULL, "The text is not saved.", wp_unsaved, NULL, NULL, NULL};

static void
wp_quit(void)
{
  desk_hook_remove(&hook);
  free_all();
  if(bm != NULL) {
    fmemfree(bm);
    bm = NULL;
  }
  ek_exit();
  id = EK_ID_NONE;
  LOADER_UNLOAD();
}
static void
ask_before_closing(void)
{
  ctk_window_open(&window);             /* CTK has closed it: back it comes */
  ctk_dialog_new(&confirm, 24, 3);
  CTK_WIDGET_ADD(&confirm, &confirmlabel);
  CTK_WIDGET_ADD(&confirm, &csavebutton);
  CTK_WIDGET_ADD(&confirm, &cdropbutton);
  CTK_WIDGET_ADD(&confirm, &ccancelbutton);
  CTK_WIDGET_FOCUS(&confirm, &csavebutton);
  ctk_dialog_open(&confirm);
}
static void
redisplay(void)
{
  cursor_off();
  cursor_show();
  update();
  status();
}
EK_EVENTHANDLER(wp_eventhandler, ev, data)
{
  unsigned char r;
  r = filedlg_event(ev, data);
  if(r != FILEDLG_NOTMINE) {
    if(r == FILEDLG_OK) {
      if(dialog == 1) {
        load(filename);
      } else {
        store();
      }
    }
    if(r != FILEDLG_BUSY) {
      dialog = 0;
      if(quitting && !modified) {
        ctk_window_close(&window);
        wp_quit();
        return;
      }
      quitting = 0;
      redisplay();
    }
    return;
  }
  if(quitting && ev == ctk_signal_widget_activate) {
    ctk_dialog_close();
    if(data == (ek_data_t)&cdropbutton) {
      ctk_window_close(&window);
      wp_quit();
    } else if(data == (ek_data_t)&csavebutton) {
      save();                           /* asks for a name if there is none */
      if(!dialog && !modified) {
        ctk_window_close(&window);
        wp_quit();
      } else if(!dialog) {
        quitting = 0;
        redisplay();
      }
    } else {
      quitting = 0;
      redisplay();
    }
    return;
  }
  if(quitting && (ev == ctk_signal_keypress || ev == ctk_signal_pointer_button)) {
    if(ev == ctk_signal_keypress && (ctk_arch_key_t)(unsigned short)data == CH_ESC) {
      ctk_dialog_close();
      quitting = 0;
      redisplay();
    }
    return;
  }
  if(ev == EK_EVENT_INIT) {
    ctk_window_new(&window, wc, hc, "Word processor");
    CTK_WIDGET_ADD(&window, &openbutton);
    CTK_WIDGET_ADD(&window, &savebutton);
    CTK_WIDGET_ADD(&window, &newbutton);
    CTK_WIDGET_ADD(&window, &statuslabel);
    CTK_BITMAP_NEW(&canvas, 0, 1, wc, nl, bm);
    CTK_WIDGET_ADD(&window, &canvas);
    if(filename[0]) {
      load(filename);
    } else {
      start_over();
    }
    cursor_show();
    dx2 = 0;                            /* the window is drawn whole */
    status();
    ctk_window_open(&window);
    CTK_WIDGET_FOCUS(&window, NULL);
  } else if(ev == ctk_signal_keypress) {
    key((ctk_arch_key_t)(unsigned short)data);
  } else if(ev == ctk_signal_pointer_button) {
    if(data != 0) {
      click();
    }
  } else if(ev == ctk_signal_widget_activate) {
    CTK_WIDGET_FOCUS(&window, NULL);    /* Enter goes back to the text */
    if(data == (ek_data_t)&openbutton) {
      key(0x0f);
    } else if(data == (ek_data_t)&savebutton) {
      key(0x13);
    } else if(data == (ek_data_t)&newbutton) {
      key(0x0e);
    }
  } else if(ev == ctk_signal_window_close && data == (ek_data_t)&window) {
    if(modified) {
      quitting = 1;
      ask_before_closing();
    } else {
      wp_quit();
    }
  } else if(ev == EK_EVENT_REQUEST_EXIT) {
    ctk_window_close(&window);
    wp_quit();
  }
}

/* arg: a file to open, or nothing */
LOADER_INIT_FUNC(wp_init, arg)
{
  if(id == EK_ID_NONE) {
    wc = ctk_draw_width() - 2;
    hc = ctk_draw_height() - 4;
    ch = ctk_draw_cellh();
    nl = hc - 1;
    if(nl > MAXL) {
      nl = MAXL;
    }
    pw = (unsigned short)wc * 8;
    statuslabel.w = wc - STATUS_X < 20 ? wc - STATUS_X : 20;
    bm = fmemalloc((unsigned short)wc * nl * ch);
    if(bm == NULL) {
      arg_free(arg);
      LOADER_UNLOAD();
      return;                           /* no memory: no word processor */
    }
    widths();
    filename[0] = 0;
    if(arg != NULL) {
      strncpy(filename, arg, FILEDLG_PATHLEN);
      filename[FILEDLG_PATHLEN] = 0;
    }
    id = ek_start(&p);
    desk_hook_add(&hook);
  }
  arg_free(arg);
}

/* for the quit question (the hook): open with a text not saved */
unsigned char
wp_unsaved(void)
{
  return id != EK_ID_NONE && modified;
}
