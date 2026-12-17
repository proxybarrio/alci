/*
 * Alci Write, the word processor of the CTK desktop on ELKS/Alci (task D8):
 * fonts and styles (alci/docs/wp.md).
 *
 * What makes it light and fast comes from geoWrite on the Commodore 64:
 *
 *   - Formatting lives in the text: a code (ESC, font, size, style, END)
 *     changes font, size or style from where it stands on; the text and
 *     its formatting are one stream, read once from the start of a line.
 *   - Fonts are GEOS's bitmap fonts (FreeGEOS, Apache 2.0) in the C64's
 *     form: each size one strip of bits per pixel row and a table of where
 *     each letter starts in it (tools/geosfont.py). A letter is taken out of
 *     the rows a byte at a time. Bold, italic and underline are drawn from
 *     the plain letters when a font has no such letters of its own.
 *   - Two caches, as on the C64: the letters' widths (enough to lay text
 *     out) for every size in use, the strips (needed only to draw) for the
 *     sizes drawn last, the oldest given back first.
 *   - The screen's line table keeps, for each line, where it starts, the
 *     font and style in force there, its top, height and baseline: any
 *     line is laid out and drawn again on its own.
 *
 * From the text library of PC/GEOS: after a change the lines are laid out
 * again only until one starts where it did before; a letter typed at the
 * end of a line draws only itself.
 *
 * The canvas is a bitmap widget whose pixels are in rows
 * (ctk_gfx_bitmap_rows): drawn to the screen only where it changed
 * (ctk_gfx_bitmap_part), moved a line by copying video memory
 * (ctk_gfx_scroll_px).
 *
 * Keys: letters, Enter, Backspace, Delete, arrows, Home, End, Page Up and
 * Down; Ctrl-B bold, Ctrl-K italic, Ctrl-U underline, Ctrl-F the next
 * font, Ctrl-G the next size (also as buttons); Ctrl-O open, Ctrl-S save,
 * Ctrl-N new; Esc the File menu; a click places the cursor. Files: text with the codes in it
 * (RTF comes at step 5).
 *
 * Copyright (c) 2026, the Alci contributors. BSD 3-clause licence, the
 * terms of Contiki 1.x.
 */
#include <string.h>
#include <stdlib.h>
#include <malloc.h>
#include <fcntl.h>
#include <unistd.h>
#include <time.h>

#include "ek.h"
#include "ctk.h"
#include "ctk-mouse.h"
#include "loader.h"
#include "arg.h"
#include "ctk-draw.h"
#include "filedlg.h"
/* Functions called seldom (files, printing, the dialogs) are far, in the
   program's second code segment (tools/mkmod.py): the first is full.
   FARC on a declaration, FARS before a definition (and __far after it). */
/* keys of the scroll bars (codes no key sends): the view a line up or
   down, to document place sb_to, sideways to sb_hx */
#define SB_UP   0x9e
#define SB_DOWN 0x9f
#define SB_JUMP 0x1e
#define SB_SIDE 0x1f
#ifdef WPTEST
#define FARC
#define FARS
#else
#define FARC __far __attribute__((far_section))
#define FARS __attribute__((far_section))
#endif
#include "desk.h"
#include "wpcore.h"
#include "wpin.h"

void ctk_gfx_bitmap_part(struct ctk_widget *w, unsigned char x1, unsigned char y1,
                         unsigned char x2, unsigned char y2);
void ctk_gfx_bitmap_rows(struct ctk_widget *w);
void ctk_gfx_bitmap_now(struct ctk_widget *w, unsigned char x1, unsigned char y1,
                        unsigned char x2, unsigned char y2);
void ctk_gfx_bitmap_px(struct ctk_widget *w, unsigned char x1, unsigned char x2,
                       unsigned short r1, unsigned short r2);
unsigned char ctk_draw_cellh(void);
unsigned char ctk_window_isfront(struct ctk_window *w);
extern unsigned char desk_wake_soon;    /* main.c: the next idle call soon */
#ifndef WPTEST
unsigned char ctk_arch_keyavail(void);  /* main.c: a key waiting */
#endif
#if defined(__ia16__)
/* memcpy and memcmp of the program's own: the desktop's are reached
   through the module's import stubs and copy a byte at a time, and gcc
   calls memcpy for every structure copied (a line's formatting, 28
   bytes; XT, a page up: memcpy and memcmp 8 % of it). A word at a time
   here, the segment registers as the small model has them */
void *
memcpy(void *d, const void *s, size_t n)
{
  void *r = d;
  __asm__ volatile ("push %%es\n\tpush %%ds\n\tpop %%es\n\tcld\n\tshr $1,%%cx\n\t"
                    "rep movsw\n\tadc %%cx,%%cx\n\trep movsb\n\tpop %%es"
                    : "+D" (d), "+S" (s), "+c" (n) : : "memory", "cc");
  return r;
}
int
memcmp(const void *a, const void *b, size_t n)
{
  int r = 0;
  if(n != 0) {
    __asm__ volatile ("push %%es\n\tpush %%ds\n\tpop %%es\n\tcld\n\trepe cmpsb\n\t"
                      "je 1f\n\tmov $1,%%dx\n\tjae 1f\n\tmov $-1,%%dx\n"   /* (the flags of the */
                      "1:\tpop %%es"                         /* bytes that differ) */
                      : "+S" (a), "+D" (b), "+c" (n), "+d" (r) : : "memory", "cc");
  }
  return r;
}
#endif
static unsigned char pp_cut;            /* a page being made: its line left for a key */
/* a key waiting, the keyboard asked now (ctk_arch_keyavail asks it at one
   call in 8: enough between letters drawn, not between lines measured) */
static unsigned char
key_now(void)
{
  unsigned char i;
  for(i = 0; i < 8; ++i) {
    if(ctk_arch_keyavail()) {
      return 1;
    }
  }
  return 0;
}
unsigned long clock_time(void);         /* main.c: ms (the low half used) */
void ctk_gfx_scroll_px(unsigned char x1, unsigned char x2, unsigned char y1,
                       unsigned char y2, short n);
int ldr_open(const char *name);
const unsigned char *ctk_gfx_glyph(unsigned char c);
extern struct ctk_window *ctk_tabkey_window;

EK_EVENTHANDLER(wp_eventhandler, ev, data);
EK_PROCESS(p, "Alci Write", EK_PRIO_NORMAL, wp_eventhandler, NULL, NULL);
static ek_id_t id = EK_ID_NONE;

static struct ctk_window window;
/* the File menu, a dialog of buttons (geoWrite's file menu) */
static struct ctk_window fmenu;
static struct ctk_button m_open = {CTK_BUTTON(0, 0, 9, "Open...  ")};
static struct ctk_button m_save = {CTK_BUTTON(0, 1, 9, "Save     ")};
static struct ctk_button m_saveas = {CTK_BUTTON(0, 2, 9, "Save as..")};
static struct ctk_button m_rename = {CTK_BUTTON(0, 3, 9, "Rename...")};
static struct ctk_button m_revert = {CTK_BUTTON(0, 4, 9, "Revert   ")};
static struct ctk_button m_new = {CTK_BUTTON(0, 5, 9, "New      ")};
static struct ctk_button m_print = {CTK_BUTTON(0, 6, 9, "Print... ")};
static struct ctk_button m_pict = {CTK_BUTTON(0, 7, 9, "Picture..")};
static struct ctk_button m_zoom = {CTK_BUTTON(0, 8, 9, "Zoom     ")};
static struct ctk_button m_back = {CTK_BUTTON(0, 9, 9, "Back     ")};
static struct ctk_button *const mitems[] = {
  &m_open, &m_save, &m_saveas, &m_rename, &m_revert, &m_new, &m_print, &m_pict, &m_zoom, &m_back
};
#define NMENU 10
static unsigned char fmenu_open, fmsel;
static void ask(unsigned char a);
static void zoom(unsigned char z);
static void redisplay(void);
#define STATUS_MAX 60
static char statustext[STATUS_MAX];
static struct ctk_bitmap canvas, rulerbar, toolbar, vbar, hbar;

static struct ctk_window confirm;
static struct ctk_label confirmlabel = {CTK_LABEL(0, 0, 22, 1, "The text is not saved.")};
static struct ctk_button csavebutton = {CTK_BUTTON(0, 2, 4, "Save")};
static struct ctk_button cdropbutton = {CTK_BUTTON(7, 2, 9, "Throw out")};
static struct ctk_button ccancelbutton = {CTK_BUTTON(19, 2, 4, "Back")};

/* the page dialog (F4): a page to go to, the first page's number, a title page */
static struct ctk_window pgdlg;
static struct ctk_label pglab1 = {CTK_LABEL(0, 0, 13, 1, "Go to page")};
static char pgto[6];
static struct ctk_textentry pgtoe = {CTK_TEXTENTRY(13, 0, 5, 1, pgto, 5)};
static struct ctk_label pglab2 = {CTK_LABEL(0, 1, 13, 1, "First number")};
static char pgfirst[6];
static unsigned char pg_input(ctk_arch_key_t c, struct ctk_textentry *t);
static struct ctk_textentry pgfe = {CTK_TEXTENTRY_INPUT(13, 1, 5, 1, pgfirst, 5, pg_input)};
static struct ctk_label pglab3 = {CTK_LABEL(0, 2, 13, 1, "Title page")};
static struct ctk_button pgtbut = {CTK_BUTTON(13, 2, 3, "No ")};
static struct ctk_label pglab4 = {CTK_LABEL(0, 3, 21, 1, "(page 1 without them)")};
static struct ctk_label pglab5 = {CTK_LABEL(0, 4, 13, 1, "Pictures")};
static struct ctk_button pgpbut = {CTK_BUTTON(13, 4, 5, "Shown")};
static struct ctk_button pgok = {CTK_BUTTON(0, 6, 2, "OK")};
static struct ctk_button pgback = {CTK_BUTTON(6, 6, 4, "Back")};
static unsigned char pgopen, pgtitle, pgfresh, pghide;
/* the first number typed: it replaces the one shown */
static unsigned char
pg_input(ctk_arch_key_t c, struct ctk_textentry *t)
{
  if(c != 0) {
    if(pgfresh && c >= '0' && c <= '9') {
      t->text[0] = 0;
      t->xpos = 0;
    }
    pgfresh = 0;
  }
  return 0;
}
static void pg_dialog(void) FARC;

/* the search dialog (Ctrl-F), geoWrite's: a word to find, its
   replacement, whole words or any part, all pages or the cursor's page */
#define FINDLEN 31
static struct ctk_window fdlg;
static struct ctk_label flab1 = {CTK_LABEL(0, 0, 8, 1, "Find")};
static char ftext[FINDLEN + 1];
static struct ctk_textentry fte = {CTK_TEXTENTRY(8, 0, 20, 1, ftext, FINDLEN)};
static struct ctk_label flab2 = {CTK_LABEL(0, 1, 8, 1, "Replace")};
static char rtext[FINDLEN + 1];
static struct ctk_textentry rte = {CTK_TEXTENTRY(8, 1, 20, 1, rtext, FINDLEN)};
static struct ctk_label flab3 = {CTK_LABEL(0, 3, 6, 1, "Words")};
static struct ctk_button fwbut = {CTK_BUTTON(6, 3, 5, "Parts")};
static struct ctk_label flab4 = {CTK_LABEL(14, 3, 5, 1, "Where")};
static struct ctk_button fpbut = {CTK_BUTTON(20, 3, 6, "All   ")};
static struct ctk_button fnext = {CTK_BUTTON(0, 5, 4, "Next")};
static struct ctk_button frep = {CTK_BUTTON(7, 5, 7, "Replace")};
static struct ctk_button fall = {CTK_BUTTON(17, 5, 3, "All")};
static struct ctk_button fback = {CTK_BUTTON(23, 5, 4, "Back")};
static unsigned char fopen_, fwhole, fpage;

static char filename[FILEDLG_PATHLEN + 1];
static unsigned char dialog;            /* 1 open, 2 save as */
static unsigned char modified, quitting, shown_modified = 255;
static unsigned short shown_page;
static const char *message;

/*---------------------------------------------------------------------------*/
/* The text */

static char __far *area[MAXAREA];
static unsigned char nareas;
static char __far *freelist;            /* free blocks, linked by their start */
/* The document: its blocks in order (dblk, dblen; an of them). The engine
   works in a window on it (docs/wp.md, the text in pieces): the run of
   blocks blk[0 .. nblk), the document's from wb on; every place in the
   engine (tpos) counts from the window's start, wbase in the document.
   A header or a footer is a document of its own (hf), always whole in
   the window: ab and al are the blocks of the one in the engine. */
static char __far *dblk[MAXBLK];
static unsigned short dblen[MAXBLK];
static char __far **ab = dblk;          /* the document in the engine */
static unsigned short *al = dblen;
static unsigned short an, amax = MAXBLK; /* its blocks, at most */
static char __far **blk = dblk;         /* the window: ab + wb */
static unsigned short *blen = dblen;
static unsigned short wb, nblk;
static tpos len;                        /* the window's length */
static dpos wbase, wafter;              /* the bytes before it, after it */
static struct st wst = {1, 12, 0, {8, 8, 8, A_LEFT, 0, {0}}};   /* the formatting at its start (plain) */
static unsigned char wpara = 1;         /* it starts a paragraph (0: only inside a paragraph
                                           longer than the window can go back) */
#define PSTART(p) ((p) == 0 ? wpara : char_at((p) - 1) == '\n')   /* p starts a paragraph */
#define WD(p) (wbase + (p))             /* a place in the window, in the document */
#define DLEN (wbase + len + wafter)     /* the document's length */
static unsigned char xc_ok;             /* x_of's memory (below) still good */
static dpos pdirty = DNONE;             /* the first change the pages have not seen */
static unsigned short cb;               /* the last block found */
static tpos cbstart;                    /* where it starts */
static unsigned short dcb;              /* the same for d_at, in the document */
static dpos dcbs;
static struct wfile wf = {-1};          /* the work file (wpcore.h) */
/* the text's window while a header is in the engine (hf_swap_in) */
static struct {
  unsigned short an, wb, nblk, cb;
  tpos len, cbstart;
  dpos wbase, wafter;
} sv;
static unsigned short wkeep = 0xffff;   /* a block not to be written out now */
static char __far *dbuf;                /* d_at's copy of a block in the work file */
static unsigned short dbslot = 0xffff;  /* its slot */
static unsigned char hf_on;             /* the text in the engine: 0 the text, 1 the header, 2 the footer */
static struct hftext hf[2];
static struct pic pics[MAXPIC];
static unsigned char npic, pic_n;       /* pictures; the one of the code read last */
static unsigned char pic_hide;          /* pictures shown as frames */
#define PIC_W (pic_n < npic ? pics[pic_n].w : 0)
#define PIC_H (pic_n < npic ? pics[pic_n].h : 0)

#ifndef __ia16__                        /* the engine tested on a PC */
#define fmove(d, s, n) memmove(d, s, n)
#define fcopy(d, s, n) memcpy(d, s, n)
#define fzero(d, n) memset(d, 0, n)
#else
/* n bytes of a far place zeroed, a word at a time (the libc's far memset
   goes a byte at a time in C: several times slower on the 8088) */
static void
fzero(void __far *dst, unsigned short n)
{
  unsigned short seg = (unsigned short)((unsigned long)dst >> 16);
  unsigned short d = (unsigned short)(unsigned long)dst;
  __asm__ volatile ("push %%es\n\tmov %%dx,%%es\n\txor %%ax,%%ax\n\tcld\n\t"
                    "shr $1,%%cx\n\trep stosw\n\tadc %%cx,%%cx\n\trep stosb\n\tpop %%es"
                    : "+D" (d), "+c" (n) : "d" (seg) : "ax", "memory", "cc");
}
/* n bytes moved inside one far segment, the two places may overlap */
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
                      "std\n\tshr $1,%%cx\n\tjnc 1f\n\tmovsb\n"   /* (by words: an odd */
                      "1:\tdec %%si\n\tdec %%di\n\trep movsw\n\t"   /* byte first) */
                      "cld\n\tpop %%es\n\tpop %%ds"
                      : "+S" (s), "+D" (d), "+c" (n) : "a" (seg) : "memory", "cc");
  } else {
    __asm__ volatile ("push %%ds\n\tpush %%es\n\tmov %%ax,%%ds\n\tmov %%ax,%%es\n\t"
                      "cld\n\tshr $1,%%cx\n\trep movsw\n\tadc %%cx,%%cx\n\t"
                      "rep movsb\n\tpop %%es\n\tpop %%ds"
                      : "+S" (s), "+D" (d), "+c" (n) : "a" (seg) : "memory", "cc");
  }
}
/* n bytes copied from one far place to another in any segment, not
   overlapping (fmove keeps to dst's segment) */
static void
fcopy(void __far *dst, void __far *src, unsigned short n)
{
  unsigned short d = (unsigned short)(unsigned long)dst;
  unsigned short s = (unsigned short)(unsigned long)src;
  __asm__ volatile ("push %%ds\n\tpush %%es\n\tmov %%ax,%%es\n\tmov %%dx,%%ds\n\t"
                    "cld\n\tshr $1,%%cx\n\trep movsw\n\tadc %%cx,%%cx\n\t"
                    "rep movsb\n\tpop %%es\n\tpop %%ds"
                    : "+S" (s), "+D" (d), "+c" (n)
                    : "a" ((unsigned short)((unsigned long)dst >> 16)),
                      "d" ((unsigned short)((unsigned long)src >> 16))
                    : "memory", "cc");
}
#endif
/* n bytes copied from one block to another (they may be in different
   areas: fmove wants one segment) */
static void
bcopy_(char __far *d, const char __far *s, unsigned short n)
{
  fcopy(d, (char __far *)s, n);         /* (two blocks: never overlapping) */
}

static unsigned char spill(void);
static unsigned char pp_free(void);   /* (the pages made ahead: below) */
static char __far *
new_block(void)
{
  char __far *b;
  if(freelist == NULL) {
    unsigned short i;
    char __far *a = NULL;
    if(nareas < MAXAREA && (a = mem_area(nareas)) == NULL && pp_free()) {
      a = mem_area(nareas);             /* (the pages made ahead given back first) */
    }
    if(nareas == MAXAREA || a == NULL) {
      if(!spill()) {                    /* (a block away from the window to the work file) */
        return NULL;
      }
    } else {
      area[nareas++] = a;
      for(i = 0; i < AREA / BLK; ++i) {
        *(char __far * __far *)(a + i * BLK) = freelist;
        freelist = a + i * BLK;
      }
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
static char chunk[256];                 /* far bytes to and from files go through here */
static unsigned char __far *bslot;      /* a block in memory still in its slot: the slot + 1
                                           (far: taken when the work file is first needed) */
/* the clean copies follow the blocks: an entry put in at k (before an
   grows), taken out at k (before it shrinks); block k changed */
static unsigned short gen_text;         /* grows with every change of the text (pp_good) */
static void
bs_dirty(unsigned short k)
{
  unsigned char s;
  ++gen_text;
  if(!hf_on && bslot != NULL && (s = bslot[k]) != 0) {
    --s;
    wf.used[s >> 3] &= ~(1 << (s & 7)); /* (its slot free again) */
    bslot[k] = 0;
  }
}
static void
bs_ins(unsigned short k)
{
  unsigned short i;
  if(!hf_on && bslot != NULL) {
    for(i = an; i > k; --i) {
      bslot[i] = bslot[i - 1];
    }
    bslot[k] = 0;
  }
}
static void
bs_del(unsigned short k)
{
  if(!hf_on && bslot != NULL) {
    bs_dirty(k);
    for(; k + 1 < an; ++k) {
      bslot[k] = bslot[k + 1];
    }
  }
}
/* the engine on the document, its window empty (no blocks) */
static void
w_reset(void)
{
  ab = blk = dblk;
  al = blen = dblen;
  amax = MAXBLK;
  an = wb = nblk = 0;
  len = 0;
  wbase = wafter = 0;
  wst = plain;
  wpara = 1;
  cb = dcb = 0;
  cbstart = dcbs = 0;
  xc_ok = 0;
}
static void
free_all(void)
{
  while(nareas > 0) {
    fmemfree(area[--nareas]);
  }
  freelist = NULL;
  w_reset();
  hf[0].n = hf[1].n = 0;
  memset(wf.used, 0, sizeof(wf.used));
  if(bslot != NULL) {
    fzero(bslot, MAXBLK);
  }
  dbslot = 0xffff;
  while(npic > 0) {
    if(pics[--npic].bits != NULL) {
      fmemfree(pics[npic].bits);
    }
  }
}
/* an empty text: one empty block */
static unsigned char
start_text(void)
{
  free_all();
  dblk[0] = new_block();
  if(dblk[0] == NULL) {
    return 0;
  }
  dblen[0] = 0;
  an = nblk = 1;
  return 1;
}
/* the block holding position p (p == len: the last one), *o: p in it */
static unsigned short
find(tpos p, unsigned short *o)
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
char_at(tpos p)
{
  unsigned short o, b;
  if(p >= cbstart && p - cbstart < blen[cb]) {
    return blk[cb][(unsigned short)(p - cbstart)];   /* in the block last used */
  }
  b = find(p, &o);
  return blk[b][o];
}
#ifdef WPTEST
static unsigned long n_spill, n_load, n_dread, n_move, n_set;   /* (tools/wptest: the work file's traffic) */
#define COUNT(n) (++(n))
#else
#define COUNT(n)
#endif
static unsigned char read_at(int fd, long where, void __far *to, unsigned short n);
/* the byte at document place p (p < DLEN), the window or not */
static unsigned char
d_at(dpos p)
{
  while(p < dcbs) {
    --dcb;
    dcbs -= al[dcb];
  }
  while(dcb + 1 < an && p >= dcbs + al[dcb]) {
    dcbs += al[dcb];
    ++dcb;
  }
  if(ONDISK(ab[dcb])) {                 /* in the work file: read into dbuf */
    unsigned short s = DSLOT(ab[dcb]);
    if(dbuf == NULL) {                  /* (no memory for it: the byte alone) */
      lseek(wf.fd, (long)s * BLK + (unsigned short)(p - dcbs), SEEK_SET);
      return read(wf.fd, chunk, 1) == 1 ? chunk[0] : 0;
    }
    if(dbslot != s) {
      COUNT(n_dread);
      if(!read_at(wf.fd, (long)s * BLK, dbuf, al[dcb])) {
        return 0;
      }
      dbslot = s;
    }
    return dbuf[(unsigned short)(p - dcbs)];
  }
  return ab[dcb][(unsigned short)(p - dcbs)];
}
/* a block of the document written to the work file (not one of the
   window's, not wkeep: the farthest from the window); 0 if none can be */
static unsigned char
spill(void)
{
  unsigned char r;
  COUNT(n_spill);
  if(bslot == NULL && (bslot = fmemalloc(MAXBLK)) != NULL) {
    fzero(bslot, MAXBLK);               /* (the clean copies: from the first block out) */
  }
  if(dbuf == NULL) {
    dbuf = fmemalloc(BLK);              /* (d_at's copy: taken now, while there is memory) */
  }
  if(hf_on) {                           /* (the text's window as it waits) */
    r = wf_spill(&wf, dblk, dblen, sv.an, sv.wb, sv.wb + sv.nblk, 0xffff, &freelist, bslot, chunk, sizeof(chunk));
  } else {
    r = wf_spill(&wf, ab, al, an, wb, wb + nblk, wkeep, &freelist, bslot, chunk, sizeof(chunk));
  }
  if(r && dbslot == wf.wr) {
    dbslot = 0xffff;                    /* (its slot written again) */
  }
  return r;
}
/* block i of the document in memory again, if it is in the work file; 0 if
   it cannot be */
static unsigned char
b_load(unsigned short i)
{
  char __far *n;
  unsigned short s;
  if(!ONDISK(ab[i])) {
    return 1;
  }
  s = DSLOT(ab[i]);
  COUNT(n_load);
  if((n = new_block()) == NULL) {
    return 0;
  }
  if(!read_at(wf.fd, (long)s * BLK, n, al[i])) {
    free_block(n);
    return 0;
  }
  if(bslot != NULL) {
    bslot[i] = s + 1;                   /* (the slot kept while the block is not changed) */
  } else {
    wf.used[s >> 3] &= ~(1 << (s & 7));
  }
  ab[i] = n;
  return 1;
}
/* block b split in two halves; 0 when there is no memory */
static unsigned char
split(unsigned short b)
{
  char __far *n;
  unsigned short h = blen[b] / 2, i;
  if(an == amax || (n = new_block()) == NULL) {
    return 0;
  }
  for(i = an; i > wb + b + 1; --i) {    /* (the document's blocks after it move up) */
    ab[i] = ab[i - 1];
    al[i] = al[i - 1];
  }
  bs_dirty(wb + b);
  bs_ins(wb + b + 1);
  ++an;
  ++nblk;
  bcopy_(n, blk[b] + h, blen[b] - h);
  blk[b + 1] = n;
  blen[b + 1] = blen[b] - h;
  blen[b] = h;
  dcb = 0;
  dcbs = 0;
  return 1;
}
/* Undo and redo: every change to the text logged as it is made (a byte
   put in, a byte taken out, a byte written over), the changes of one
   action grouped into a step that starts with a mark holding the cursor;
   a ring in far memory, the oldest steps dropped whole when it is full.
   Undo plays a step back, redo forward. A new change drops what could
   be redone. The places are the document's (they outlive the window). */
#define ULOG 4096U                      /* entries: 16 KB */
#define U_INS 0UL
#define U_DEL 1UL
#define U_PUT 2UL                       /* the byte: old and new xored */
#define U_MARK 3UL                      /* a step starts; the cursor before it */
#define U_POS(e) ((e) & 0x3fffffUL)
/* (the byte and the type from the high word: ia16-gcc got the byte wrong
   from a 32-bit shift by 22) */
#define U_BYTE(e) ((unsigned char)((unsigned short)((e) >> 16) >> 6))
#define U_TYPE(e) ((unsigned char)((unsigned short)((e) >> 16) >> 14))
#define U_ENTRY(t, c, p) (((t) << 30) | ((unsigned long)(unsigned char)(c) << 22) | (p))
static unsigned long __far *ulog;
static unsigned short uhead, utail, utop;       /* the end, the oldest, the end of what can be redone */
static unsigned char urec = 1, utyping, upend;  /* upend: a step begun, its mark not yet written */
static unsigned char ufull;             /* a step longer than the log: not kept */
static dpos upcur;
#define U_MARKAT(p) ((U_MARK << 30) | (p))
/* the history forgotten (another text in the engine, a file read) */
static void
u_clear(void)
{
  uhead = utail = utop = 0;
  upend = utyping = 0;
}
static void
u_add(unsigned long e)
{
  if(!urec || ufull) {
    return;
  }
  if(ulog == NULL && (ulog = fmemalloc(ULOG * sizeof(unsigned long))) == NULL) {
    return;
  }
  if(upend) {                           /* the step's first change: its mark first */
    upend = 0;
    u_add(U_MARKAT(upcur));
  }
  ulog[uhead] = e;
  uhead = (uhead + 1) % ULOG;
  utop = uhead;
  if(uhead == utail) {                  /* full: the oldest step goes */
    do {
      utail = (utail + 1) % ULOG;
    } while(utail != uhead && U_TYPE(ulog[utail]) != U_MARK);
    if(utail == uhead) {                /* (this step alone fills it: it cannot be undone) */
      u_clear();
      ufull = 1;
    }
  }
}
/* The tops of the views a page down left, the last on top: a page up
   starts from one again, checked by its lines down to the view's top,
   with no walk back from the paragraph's start through the text (some
   200 ms on the XT, reading the work file). A change before a top drops
   it (and those after it): its place or its lines are no longer sure;
   so does a view drawn again for anything but a page key (draw_all),
   the window moved on the document, another zoom. */
#define PGS 6
static struct pgtop {
  tpos t;                               /* the top's start */
  struct st s0;                         /* and its formatting */
  unsigned short pg, py, pe, ppg;       /* its page and place on it, and the line */
  unsigned char fb;                     /* above's (pg_walk's lpg, lpy, tpe, tpg, tfb) */
} pgs[PGS];
/* a page up back to a top kept exactly: its page known (no walk from the
   page's start, 30 lines or so of line_end and line_h; view_from) */
static unsigned char pgk_ok;
static struct pgtop pgk;
static unsigned char pgs_n, pgs_zn, pk_in, pp_in;
static dpos pgs_wb;
static void
changed(tpos p)
{
  while(pgs_n > 0 && pgs[pgs_n - 1].t >= p) {
    --pgs_n;                            /* (the tops past p, the last pushed) */
  }
  xc_ok = 0;
  if(WD(p) < pdirty) {
    pdirty = WD(p);
  }
  modified = 1;
  dcb = 0;
  dcbs = 0;
  ++gen_text;
}
#define WCAP 0xff00U                    /* the window's length at most (a place is 16-bit) */
static unsigned char
insert_at(tpos p, unsigned char c)
{
  unsigned short o, b;
  char __far *q;
  if(len >= WCAP || nblk == 0) {
    message = "Memory full";
    return 0;
  }
  b = find(p, &o);
  if(blen[b] == BLK) {
    if(!split(b)) {
      message = "Memory full";
      return 0;
    }
    b = find(p, &o);
  }
  changed(p);
  bs_dirty(wb + b);
  q = blk[b];
  fmove(q + o + 1, q + o, blen[b] - o);
  q[o] = c;
  ++blen[b];
  ++len;
  u_add(U_ENTRY(U_INS, c, WD(p)));
  return 1;
}
static void delete_at(tpos p);
/* the byte at p written over with c */
static void
put_at(tpos p, unsigned char c)
{
  unsigned short o, b = find(p, &o);
  bs_dirty(wb + b);
  u_add(U_ENTRY(U_PUT, blk[b][o] ^ c, WD(p)));
  blk[b][o] = c;
  changed(p);
}
/* n bytes put in at p, all or none (a code never left half in) */
static unsigned char
ins(tpos p, const unsigned char __far *a, unsigned char n)
{
  unsigned char k;
  for(k = 0; k < n; ++k) {
    if(!insert_at(p + k, a[k])) {
      while(k--) {
        delete_at(p);
      }
      return 0;
    }
  }
  return 1;
}
static void
delete_at(tpos p)
{
  unsigned short o, b, i, n;
  char __far *q;
  if(p >= len) {
    return;
  }
  changed(p);
  b = find(p, &o);
  bs_dirty(wb + b);
  q = blk[b];
  u_add(U_ENTRY(U_DEL, q[o], WD(p)));
  n = --blen[b];
  fmove(q + o, q + o + 1, n - o);
  --len;
  if(n == 0 && nblk > 1) {              /* an empty block goes */
    free_block(blk[b]);
    bs_del(wb + b);
    for(i = wb + b; i + 1 < an; ++i) {
      ab[i] = ab[i + 1];
      al[i] = al[i + 1];
    }
    --an;
    --nblk;
    cb = 0;
    cbstart = 0;
  }
}

/* The header and the footer (geoWrite's, on every page, in its top and
   bottom margins) are texts of their own, edited with the same engine:
   it works on their blocks while the text's window waits as it was. */
static struct st sv_wst;
static unsigned char sv_wpara;
/* header (w 1) or footer (w 2) into the engine, the text aside; 0: no memory */
FARS static unsigned char
hf_swap_in(unsigned char w) __far
{
  struct hftext *h = &hf[w - 1];
  unsigned short i;
  if(h->n == 0) {
    if((h->b[0] = new_block()) == NULL) {
      return 0;
    }
    h->l[0] = 0;
    h->n = 1;
  }
  sv.an = an;
  sv.wb = wb;
  sv.nblk = nblk;
  sv.cb = cb;
  sv.len = len;
  sv.cbstart = cbstart;
  sv.wbase = wbase;
  sv.wafter = wafter;
  sv_wst = wst;
  sv_wpara = wpara;
  wpara = 1;
  ab = blk = h->b;
  al = blen = h->l;
  an = nblk = h->n;
  amax = HMB;
  wb = 0;
  wbase = wafter = 0;
  wst = plain;
  for(len = 0, i = 0; i < an; ++i) {
    len += al[i];
  }
  cb = dcb = 0;
  cbstart = dcbs = 0;
  xc_ok = 0;
  hf_on = w;
  return 1;
}
/* and back out: the text in the engine again */
static void
hf_swap_out(void)
{
  hf[hf_on - 1].n = (unsigned char)an;
  ab = dblk;
  al = dblen;
  amax = MAXBLK;
  an = sv.an;
  wb = sv.wb;
  nblk = sv.nblk;
  blk = ab + wb;
  blen = al + wb;
  len = sv.len;
  cb = sv.cb;
  cbstart = sv.cbstart;
  wbase = sv.wbase;
  wafter = sv.wafter;
  wst = sv_wst;
  wpara = sv_wpara;
  dcb = 0;
  dcbs = 0;
  xc_ok = 0;
  hf_on = 0;
}
/* the length of header or footer i */
static unsigned short
hf_len(unsigned char i)
{
  unsigned short k, n = 0;
  if(hf_on == i + 1) {
    return (unsigned short)len;
  }
  for(k = 0; k < hf[i].n; ++k) {
    n += hf[i].l[k];
  }
  return n;
}

static unsigned char
st_eq(const struct st *a, const struct st *b)
{
  return font_eq(a, b) && memcmp(&a->r, &b->r, sizeof(a->r)) == 0;
}
/* a ruler from its 23 bytes */
static void
ruler_get(struct ruler *r, const unsigned char *a)
{
  unsigned char i;
  r->left = ((a[0] - 64) << 6) | (a[1] - 64);
  r->right = ((a[2] - 64) << 6) | (a[3] - 64);
  r->indent = ((a[4] - 64) << 6) | (a[5] - 64);
  r->align = (a[6] - 64) & 3;
  r->spacing = ((a[6] - 64) >> 2) & 3;
  for(i = 0; i < NTAB; ++i) {
    r->tab[i] = ((a[7 + 2 * i] - 64) << 6) | (a[8 + 2 * i] - 64);
  }
}
/* the code (font or ruler) starting at p read into *s: its length, 0 if
   none starts there */
static unsigned char
code_at(tpos p, struct st *s)
{
  unsigned char c, a[RLEN], k;
  if(p >= len) {
    return 0;
  }
  c = char_at(p);
  if(c == PIC && p + CODE <= len && char_at(p + CODE - 1) == END) {
    pic_n = (char_at(p + 1) - 32) << 6 | (char_at(p + 2) - 32);
    return CODE;
  }
  if(c == ESC && p + CODE <= len && char_at(p + CODE - 1) == END) {
    s->fam = char_at(p + 1) - 32;
    s->pt = char_at(p + 2) - 32;
    s->sty = char_at(p + 3) - 64;
    return CODE;
  }
  if(c == RULER && p + RLEN <= len && char_at(p + RLEN - 1) == END) {
    for(k = 0; k < RLEN - 2; ++k) {
      a[k] = char_at(p + 1 + k);
    }
    ruler_get(&s->r, a);
    return RLEN;
  }
  return 0;
}
/* a ruler code ends just before p */
static unsigned char
ruler_before(tpos p)
{
  return p >= RLEN && p <= len && char_at(p - 1) == END && char_at(p - RLEN) == RULER;
}
/* the code ending at p - 1 read into *s; 0 if p is not just after one */
static unsigned char
code_before(tpos p, struct st *s)
{
  if(p < CODE || p > len || char_at(p - 1) != END || char_at(p - CODE) != ESC) {
    return 0;
  }
  s->fam = char_at(p - 4) - 32;
  s->pt = char_at(p - 3) - 32;
  s->sty = char_at(p - 2) - 64;
  return 1;
}
/* p moved out of a code it is inside, to the code's end */
static tpos
out_of_code(tpos p)
{
  unsigned char k, c;
  unsigned short o, b;
  if(p == 0 || p > len) {
    return p;
  }
  /* back from p - 1 in the blocks themselves, not a search a letter (it
     runs at every key) */
  b = find(p - 1, &o);
  if(o >= RLEN - 2) {
    /* the usual case: all of the bytes looked at in this block, read
       backwards through a far pointer */
    const unsigned char __far *q = (const unsigned char __far *)blk[b] + o;
#if defined(__ia16__)
    /* in assembly: lodsb backwards; AH: 0 nothing, 1 a font code or a
       picture (k < CODE), 2 a ruler; CX counts k down from RLEN - 1 */
    unsigned short si = (unsigned short)(unsigned long)q, kk, res;
    unsigned short seg = (unsigned short)((unsigned long)q >> 16);
    __asm__ volatile ("push %%ds\n\tmov %%dx,%%ds\n\tstd\n\tmov $%c[n],%%cx\n\txor %%ah,%%ah\n"
                      "1:\tlodsb\n\t"
                      "cmp $%c[ru],%%al\n\tje 5f\n\t"
                      "cmp $%c[lim],%%cx\n\tjbe 3f\n\t"            /* k < CODE */
                      "cmp $%c[esc],%%al\n\tje 4f\n\tcmp $%c[pic],%%al\n\tje 4f\n\tjmp 2f\n"
                      "3:\tcmp $64,%%al\n\tjb 6f\n"                  /* k >= CODE, c < 64: stop */
                      "2:\tloop 1b\n\tjmp 6f\n"
                      "4:\tmov $1,%%ah\n\tjmp 6f\n"
                      "5:\tmov $2,%%ah\n"
                      "6:\tcld\n\tpop %%ds"
                      : "+S" (si), "=c" (kk), "=a" (res)
                      : "d" (seg), [n] "i" (RLEN - 1), [lim] "i" (RLEN - CODE),
                        [ru] "i" (RULER), [esc] "i" (ESC), [pic] "i" (PIC)
                      : "memory", "cc");
    k = RLEN - kk;                      /* the k of the byte found */
    if((res >> 8) == 1) {
      return p - k + CODE;
    }
    if((res >> 8) == 2) {
      return p - k + RLEN;
    }
    return p;
#else
    for(k = 1; k < RLEN; ++k) {
      c = *q--;
      if((c == ESC || c == PIC) && k < CODE) {
        return p - k + CODE;
      }
      if(c == RULER) {
        return p - k + RLEN;
      }
      if(k >= CODE && c < 64) {
        break;
      }
    }
    return p;
#endif
  }
  for(k = 1; k < RLEN && k <= p; ++k) {
    while(o >= blen[b]) {               /* (an empty block: the one before) */
      if(b == 0) {
        return p;
      }
      o = blen[--b] - 1;
    }
    c = blk[b][o];
    if(o == 0) {
      if(b == 0) {
        o = 0xffff;                     /* the text's start: no more */
      } else {
        o = blen[--b] - 1;
      }
    } else {
      --o;
    }
    if((c == ESC || c == PIC) && k < CODE) {
      return p - k + CODE;
    }
    if(c == RULER) {
      return p - k + RLEN;
    }
    if(k >= CODE && c < 64) {           /* past a font code, and no ruler */
      break;                            /* holds such a byte */
    }
  }
  return p;
}
/* where the last byte ch (END, a new line) in q[0 .. n) is: its index + 1;
   0 if none */
static unsigned short
last_of(const char __far *q, unsigned short n, unsigned char ch)
{
#if defined(__ia16__)
  unsigned short seg = (unsigned short)((unsigned long)q >> 16);
  unsigned short di = (unsigned short)(unsigned long)q + n - 1;
  if(n == 0) {
    return 0;
  }
  __asm__ volatile ("push %%es\n\tmov %%dx,%%es\n\tstd\n\trepne scasb\n\tcld\n\t"
                    "jne 1f\n\tinc %%cx\n\tjmp 2f\n1:\txor %%cx,%%cx\n2:\tpop %%es"
                    : "+D" (di), "+c" (n) : "d" (seg), "a" ((unsigned short)ch) : "memory", "cc");
  return n;
#else
  while(n > 0 && (unsigned char)q[n - 1] != ch) {
    --n;
  }
  return n;
#endif
}
#define last_end(q, n) last_of(q, n, END)
/* the start of the paragraph q is in: just past the last new line before
   it (0: none), found a block at a time with the string instruction */
static tpos
para_back(tpos q)
{
  unsigned short b, o, k;
  while(q > 0) {
    b = find(q - 1, &o);
    k = last_of(blk[b], o + 1, '\n');
    if(k) {
      return q - 1 - o + k;
    }
    q -= o + 1;
  }
  return 0;
}
/* the formatting in force at p: the last font code and the last ruler
   code before it */
static struct st
state_at(tpos p)
{
  struct st s = wst, t;                 /* (at the window's start: what was in force there) */
  unsigned char font = 0, rul = 0;
  unsigned short b, o, k;
  while(p > 0 && !(font && rul)) {
    /* the codes end with END: the last one before p looked for a block
       at a time (with the string instruction), not a byte at a time */
    b = find(p - 1, &o);
    k = last_end(blk[b], o + 1);
    if(k == 0) {
      p -= o + 1;                       /* (none in this block: the one before) */
      continue;
    }
    p -= o + 1 - k;                     /* (just past it) */
    if(!font && code_before(p, &t)) {
      s.fam = t.fam;
      s.pt = t.pt;
      s.sty = t.sty;
      font = 1;
    } else if(!rul && ruler_before(p)) {
      code_at(p - RLEN, &t);
      s.r = t.r;
      rul = 1;
    }
    --p;
  }
  return s;
}

/*---------------------------------------------------------------------------*/
/* Fonts (tools/geosfont.py): .wpf files in the desktop's directory */

/* the bar at the bottom (the desktop): ctk_draw_height() a row more */
extern unsigned char ctk_gfx_bar;
static unsigned char wc, hc, ch, crows; /* in cells; cell height; its rows */

#define NFAM 7
#define SYSFAM NFAM                     /* no font file at all: the built-in one */
static const char *const famfile[NFAM] = {
  "berkeley.wpf", "universi.wpf", "esquire.wpf", "bison.wpf",
  "alcisans.wpf", "alciserf.wpf", "alcimono.wpf"
};
static const char *const famname[NFAM + 1] = {
  "Berkeley", "University", "Esquire", "Bison", "Alci Sans", "Alci Serif", "Alci Mono",
  "System"
};
#define MAXSZ 12
struct fsize {                          /* a size in a font file */
  unsigned char pt, bold, h, base, under, pad;
  unsigned short stride;
  unsigned long pos;
};
static struct fsize sizes[NFAM][MAXSZ];
static unsigned char nsizes[NFAM];      /* 255: not read yet */
/* The wide view (Ctrl-]), for screens whose pixels are twice as tall as wide
   (CGA's 640 by 200): a point two pixels across, the letters from the
   .wp2 files (tools/wpfwide.py), each exactly twice as wide as in the
   .wpf, so a text lays out the same in both views (in points) and only
   the drawing changes; the page wider than the window scrolls sideways,
   as geoWrite's on the C64. A family without a .wp2 has its .wpf's
   pixels doubled. The narrow view on such screens: 1.25 pixels a point
   (the .wp5 letters, or made in memory: get_s5). */
static unsigned char zx;                /* the view asked: 1 wide (Ctrl-], File: Zoom) */
static unsigned char zn;                /* the drawing now: pixels for 4 points (4, 5, 8) */
static unsigned char znar = 4;          /* the narrow view's: 5 on CGA (a point 1.25 pixels,
                                           the page's line still whole in the window) */
static unsigned char zfile;             /* the .wp2 files read: 1 */
static unsigned short hx;               /* the view's left edge on the page, points */
static unsigned char famfx[NFAM];       /* the file read: 1 the .wp2 */
#ifdef WPTEST
static unsigned long hmoves;            /* (tools/wptest: the view moved sideways) */
#endif
/* a doc x in canvas pixels */
#define SX(x) ((short)((((short)(x) - (short)hx) * zn) >> 2))
/* the view's width in points */
#define VW ((unsigned short)(((unsigned long)pw << 2) / zn))

/* a size in use: its widths always (the metrics cache), its strip when
   drawn lately (the strip cache) */
#define NSET 12
#define STRIPS 32768U                   /* far memory for strips at most */
struct fset {
  unsigned char fam, pt, sty;           /* what was asked */
  unsigned char h, base, under;
  unsigned char synth;                  /* bold drawn from the plain letters */
  unsigned char outl;                   /* outlined: drawn hollow, 2 points wider */
  unsigned char fx;                     /* its file's letters: 1 twice as wide */
  unsigned short stride;
  unsigned long pos;
  unsigned short __far *offs;           /* 225 words */
  unsigned char __far *strip;           /* NULL: not in memory */
  unsigned short stripsize;
  /* the letters a point 1.25 pixels (the narrow view on CGA), made from
     the strip once: every column of a letter taken from its strip's
     column nearest to the middle of it */
  unsigned short __far *o5;
  unsigned char __far *s5;
  unsigned short s5size, stride5;
  unsigned char s5z;                    /* the zoom they were made for: 5, or 8
                                           (the narrow letters doubled for the
                                           wide view, no .wp2: the floppies) */
  unsigned char zi;                     /* its size's place in the font file */
  unsigned short used;                  /* when last needed */
  unsigned short pdfsz;                 /* its size in the PDF, hundredths of a pixel; 0: not known */
  unsigned char cw[224];                /* each letter's width (cwidth), near at hand */
};
static struct fset fs[NSET];
static unsigned char nfs;
static struct fset *gif;                /* (draw_span's letters table: its set) */
#if defined(__ia16__)
static void gc_flush(void);
static unsigned char gc_release(void);
#define GC_FLUSH() gc_flush()
#else
#define GC_FLUSH()
#endif
/* the letters' widths from the places in the strip */
static void
cw_fill(struct fset *f)
{
  gif = NULL; GC_FLUSH();
  unsigned char k;
  unsigned short a = f->offs[0], e;
  for(k = 0; k < 224; ++k, a = e) {
    e = f->offs[k + 1];
    f->cw[k] = (unsigned char)((e - a) >> f->fx) + f->synth + 2 * f->outl;
  }
}
/* a letters table (offs, o5): 225 places in the strip, then for each
   letter the first and the past-last pixel row holding ink (255: not
   looked at yet), so that blank rows above and below are not drawn */
#define OFFS (225 * 2 + 224 * 2)
static void
trim_init(unsigned short __far *o)
{
  unsigned char __far *t = (unsigned char __far *)(o + 225);
  unsigned short i;
  for(i = 0; i < 224 * 2; ++i) {
    t[i] = 255;
  }
}
static struct fset *pin;                /* a set in use while others are asked for (wid) */
static unsigned short clock_use, stripmem;

/* font file fam: x.wpf, or x.wp2 or x.wp5 (last: 'f', '2' or '5') */
static int
font_open5(unsigned char fam, char last, long *base)
{
  char name[13];
  int fd;
  strcpy(name, famfile[fam]);
  name[strlen(name) - 1] = last;
  fd = ldr_open(name);
  if(fd >= 0) {
    *base = lseek(fd, 0L, SEEK_CUR);
  }
  return fd;
}
static int
font_open(unsigned char fam, long *base)
{
  return font_open5(fam, famfx[fam] ? '2' : 'f', base);
}
/* the directory of font file fam */
FARS static void
read_sizes(unsigned char fam) __far
{
  unsigned char head[22], e[12];
  unsigned char i, n;
  long base;
  int fd = -1;
  if((famfx[fam] = zfile) != 0 && (fd = font_open(fam, &base)) < 0) {
    famfx[fam] = 0;                     /* no wide file: the narrow one */
  }
  if(fd < 0) {
    fd = font_open(fam, &base);
  }
  nsizes[fam] = 0;
  if(fd < 0) {
    return;
  }
  if(read(fd, head, 22) == 22 && memcmp(head, "WPF1", 4) == 0
     && (head[21] == 2) == famfx[fam]) {
    n = head[20] < MAXSZ ? head[20] : MAXSZ;
    for(i = 0; i < n && read(fd, e, 12) == 12; ++i) {
      struct fsize *z = &sizes[fam][i];
      z->pt = e[0];
      z->bold = e[1] != 0;
      z->h = e[2];
      z->base = e[3];
      z->under = e[4];
      memcpy(&z->stride, e + 6, 2);     /* (little-endian, as the 8086) */
      memcpy(&z->pos, e + 8, 4);
    }
    nsizes[fam] = i;
  }
  close(fd);
}
/* the size of fam nearest to pt, bold ones if asked and there */
static struct fsize *
pick_size(unsigned char fam, unsigned char pt, unsigned char bold)
{
  struct fsize *best = NULL;
  unsigned char i, d, bd = 255;
  if(nsizes[fam] == 255) {
    read_sizes(fam);
  }
  for(i = 0; i < nsizes[fam]; ++i) {
    struct fsize *z = &sizes[fam][i];
    d = z->pt > pt ? z->pt - pt : pt - z->pt;
    d = d * 2 + (z->bold != bold);
    if(d < bd) {
      bd = d;
      best = z;
    }
  }
  return best;
}
static unsigned char
read_at(int fd, long where, void __far *to, unsigned short n)
{
  unsigned short k, i;
  unsigned char __far *q = to;
  lseek(fd, where, SEEK_SET);
  while(n) {
    k = n < sizeof(chunk) ? n : sizeof(chunk);
    if(read(fd, chunk, k) != (int)k) {
      return 0;
    }
    for(i = 0; i < k; ++i) {
      q[i] = chunk[i];
    }
    q += k;
    n -= k;
  }
  return 1;
}
/* the letters at 1.25 given back */
static void
drop_s5(struct fset *f)
{
  if(f->s5 != NULL) {
    fmemfree(f->s5);
    gif = NULL; GC_FLUSH();
    fmemfree(f->o5);
    f->s5 = NULL;
    f->o5 = NULL;
    stripmem -= f->s5size;
  }
}
/* the strip of the least recently used set given back; 0 if none */
static unsigned char
drop_strip(struct fset *keep)
{
  unsigned char i;
  struct fset *old = NULL;
#if defined(__ia16__)
  if(gc_release()) {
    return 1;                           /* (the letters' row copies first) */
  }
#endif
  for(i = 0; i < nfs; ++i) {
    if((fs[i].strip != NULL || fs[i].s5 != NULL) && &fs[i] != keep
       && (old == NULL || fs[i].used < old->used)) {
      old = &fs[i];
    }
  }
  if(old == NULL) {
    return 0;
  }
  if(old->strip != NULL) {
    fmemfree(old->strip);
    gif = NULL; GC_FLUSH();
    old->strip = NULL;
    stripmem -= old->stripsize;
  }
  drop_s5(old);
  return 1;
}
/* The built-in font, for a desktop without font files (GEOS has BSW 9 in
   its kernal for the same reason): the window font's letters made
   proportional, each as wide as its ink and a pixel more */
/* Latin-1 letters from 0xc0 on: the letter and its accent (` ' ^ ~ " o ,) */
static const char sys_base[] =
  "AAAAAA\0CEEEEIIII\0NOOOOO\0\0UUUUY\0\0aaaaaa\0ceeeeiiii\0nooooo\0\0uuuuy\0y";
static const char sys_mark[] =
  "`'^~\"o\0,`'^\"`'^\"\0~`'^~\"\0\0`'^\"'\0\0`'^~\"o\0,`'^\"`'^\"\0~`'^~\"\0\0`'^\"'\0\"";
/* three pixels wide, two rows: the accents drawn over a letter */
static unsigned char
sys_accent(char m, unsigned char r)
{
  switch(m) {
  case '`': return r ? 0x40 : 0x80;
  case '\'': return r ? 0x40 : 0x20;
  case '^': return r ? 0xa0 : 0x40;
  case '~': return r ? 0xc0 : 0x60;
  case '"': return r ? 0 : 0xa0;
  case 'o': return r ? 0x40 : 0xa0;
  }
  return 0;
}
/* the rows of c in the built-in font: the window font's letters, its
   ASCII only, so the accented ones made of a letter and an accent above
   it (when the letter leaves two rows free) or a cedilla below */
static const unsigned char *
sys_rows(unsigned char c)
{
  static unsigned char g[16];
  const unsigned char *b;
  unsigned char r, t, e, m, lo, hi, sh;
  char k;
  if(c < 0xc0 || sys_base[c - 0xc0] == 0) {
    return ctk_gfx_glyph(c < 128 ? c : '?');
  }
  b = ctk_gfx_glyph((unsigned char)sys_base[c - 0xc0]);
  k = sys_mark[c - 0xc0];
  for(r = 0, m = 0, t = 255, e = 0; r < ch && r < sizeof(g); ++r) {
    g[r] = b[r];
    m |= b[r];
    if(b[r]) {
      if(t == 255) {
        t = r;
      }
      e = r;
    }
  }
  if(m == 0) {
    return g;
  }
  if(sys_base[c - 0xc0] == 'i') {       /* the dot gives way to the accent */
    for(r = t; r < ch && g[r]; ++r) {
      g[r] = 0;
    }
    for(; r < ch && !g[r]; ++r) ;
    t = r;
  }
  for(lo = 0; !(m & (0x80 >> lo)); ++lo) ;
  for(hi = 7; !(m & (0x80 >> hi)); --hi) ;
  sh = (lo + hi) / 2;                   /* the accent's middle over the letter's */
  sh = sh ? sh - 1 : 0;
  if(k == ',') {
    if(e + 2 < ch) {
      g[e + 1] |= 0x40 >> sh;
      g[e + 2] |= 0xc0 >> sh;
    } else if(e + 1 < ch) {             /* one row left: a short hook */
      g[e + 1] |= 0x60 >> sh;
    }
  } else if(t >= 2) {
    g[t - 2] |= sys_accent(k, 0) >> sh;
    g[t - 1] |= sys_accent(k, 1) >> sh;
  }
  return g;
}
static unsigned char sys_lead(unsigned char c, unsigned char *w)
{
  const unsigned char *g = sys_rows(c);
  unsigned char r, m = 0, lead = 0;
  for(r = 0; r < ch; ++r) {
    m |= g[r];
  }
  if(m == 0) {
    *w = c == ' ' || c == 0xa0 ? (ch > 8 ? 5 : 4) : 0;
    return 0;
  }
  while(!(m & 0x80)) {
    m <<= 1;
    ++lead;
  }
  for(*w = 0; m; m <<= 1) {
    ++*w;
  }
  ++*w;
  return lead;
}
static struct fset *
sys_set(struct fset *f, const struct st *s)
{
  unsigned short c, o = 0;
  unsigned char w;
  f->h = ch;
  f->base = ch > 8 ? ch - 3 : 7;
  f->under = f->base;
  f->synth = (s->sty & S_BOLD) != 0;
  f->used = ++clock_use;
  if((f->offs = fmemalloc(OFFS)) == NULL) {
    *f = fs[--nfs];
    return NULL;
  }
  trim_init(f->offs);
  for(c = 32; c < 256; ++c) {
    f->offs[c - 32] = o;
    sys_lead((unsigned char)c, &w);
    o += w;
  }
  f->offs[224] = o;
  f->stride = (o + 7) >> 3;
  f->stripsize = (unsigned short)ch * f->stride + 2;
  cw_fill(f);
  return f;
}
static void
sys_strip(struct fset *f)
{
  unsigned short c, o, i;
  unsigned char r, w, lead;
  unsigned char __far *q;
  for(i = 0; i < f->stripsize; ++i) {
    f->strip[i] = 0;
  }
  for(c = 33; c < 256; ++c) {
    const unsigned char *g;
    lead = sys_lead((unsigned char)c, &w);
    g = sys_rows((unsigned char)c);       /* again: sys_lead used the buffer */
    if(w == 0) {
      continue;
    }
    o = f->offs[c - 32];
    for(r = 0, q = f->strip; r < ch; ++r, q += f->stride) {
      unsigned char b = (unsigned char)(g[r] << lead);
      q[o >> 3] |= b >> (o & 7);
      if(o & 7) {
        q[(o >> 3) + 1] |= (unsigned char)(b << (8 - (o & 7)));
      }
    }
  }
}
/* the set for formatting s: its widths in memory; NULL if no font */
static struct fset *
get_set(const struct st *s)
{
  unsigned char i;
  struct fset *f;
  struct fsize *z;
  int fd;
  long base;
  struct st q;
  if(s->sty & (S_SUPER | S_SUB)) {      /* raised or lowered: two thirds the size */
    q = *s;
    q.pt = s->pt * 2 / 3 < 6 ? 6 : s->pt * 2 / 3;
    q.sty &= ~(S_SUPER | S_SUB);
    s = &q;
  }
  {
    /* a walk with a pointer (no multiply a set), and the set found last
       tried first: most calls ask for it again */
    static struct fset *last;
    unsigned char st = s->sty & (S_BOLD | S_OUTLINE);
    struct fset *e = fs + nfs;
    if(last != NULL && last < e && last->fam == s->fam && last->pt == s->pt && last->sty == st) {
      last->used = ++clock_use;
      return last;
    }
    for(f = fs; f < e; ++f) {
      if(f->fam == s->fam && f->pt == s->pt && f->sty == st) {
        f->used = ++clock_use;
        return last = f;
      }
    }
  }
  z = s->fam < NFAM ? pick_size(s->fam, s->pt, s->sty & S_BOLD) : NULL;
  if(z == NULL && s->fam != plain.fam && s->fam != SYSFAM) {
    struct st p = plain;                /* that font missing: the plain one */
    p.sty = s->sty;
    return get_set(&p);
  }
  if(z == NULL && s->fam != SYSFAM) {   /* no font file: the built-in one */
    struct st p = plain;
    p.fam = SYSFAM;
    p.sty = s->sty;
    return get_set(&p);
  }
  if(nfs == NSET) {                     /* the oldest set goes (not the one pinned) */
    f = pin == fs ? &fs[1] : &fs[0];
    for(i = 1; i < nfs; ++i) {
      if(&fs[i] != pin && fs[i].used < f->used) {
        f = &fs[i];
      }
    }
    if(f->strip != NULL) {
      fmemfree(f->strip);
      gif = NULL; GC_FLUSH();
      stripmem -= f->stripsize;
    }
    drop_s5(f);
    fmemfree(f->offs);
  } else {
    f = &fs[nfs++];
  }
  memset(f, 0, sizeof(*f));
  f->fam = s->fam;
  f->pt = s->pt;
  f->sty = s->sty & (S_BOLD | S_OUTLINE);
  f->outl = (s->sty & S_OUTLINE) != 0;
  if(z == NULL) {
    return sys_set(f, s);
  }
  f->h = z->h;
  f->base = z->base;
  f->under = z->under;
  f->synth = (s->sty & S_BOLD) && !z->bold;
  f->fx = famfx[s->fam];
  f->zi = (unsigned char)(z - sizes[s->fam]);
  f->stride = z->stride;
  f->stripsize = (unsigned short)z->h * z->stride + 2;
  f->used = ++clock_use;
  if((f->offs = fmemalloc(OFFS)) != NULL) {
    trim_init(f->offs);
  }
  fd = font_open(s->fam, &base);
  f->pos = base + z->pos;
  if(f->offs == NULL || fd < 0 || !read_at(fd, f->pos, f->offs, 225 * 2)) {
    if(fd >= 0) {
      close(fd);
    }
    if(f->offs != NULL) {
      fmemfree(f->offs);
    }
    *f = fs[--nfs];
    return NULL;
  }
  close(fd);
  cw_fill(f);
  return f;
}
/* its strip in memory too */
static unsigned char
get_strip(struct fset *f)
{
  int fd;
  long base;
  if(f->strip != NULL) {
    return 1;
  }
  while(stripmem + f->stripsize > STRIPS && drop_strip(f)) ;
  while((f->strip = fmemalloc(f->stripsize)) == NULL && drop_strip(f)) ;
  if(f->strip == NULL) {
    return 0;
  }
  stripmem += f->stripsize;
  if(f->fam == SYSFAM) {
    sys_strip(f);
    return 1;
  }
  fd = font_open(f->fam, &base);
  if(fd < 0 || !read_at(fd, f->pos + 225 * 2, f->strip, f->stripsize - 2)) {
    if(fd >= 0) {
      close(fd);
    }
    fmemfree(f->strip);
    gif = NULL; GC_FLUSH();
    f->strip = NULL;
    stripmem -= f->stripsize;
    return 0;
  }
  close(fd);
  f->strip[f->stripsize - 2] = f->strip[f->stripsize - 1] = 0;
  return 1;
}
/* the set's letters at 1.25 read from the family's .wp5, drawn for them
   by FreeType (tools/wpfwide.py -5: the outline fonts); 0 if none */
FARS static unsigned char
s5_file(struct fset *f) __far
{
  unsigned char head[22], e[12];
  unsigned short st, sz;
  unsigned long pos;
  long base;
  int fd = font_open5(f->fam, '5', &base);
  if(fd < 0) {
    return 0;
  }
  if(read(fd, head, 22) != 22 || memcmp(head, "WPF1", 4) != 0 || head[21] != 5
     || head[20] <= f->zi || lseek(fd, base + 22 + 12L * f->zi, SEEK_SET) < 0
     || read(fd, e, 12) != 12 || e[2] != f->h) {
    close(fd);
    return 0;
  }
  memcpy(&st, e + 6, 2);
  memcpy(&pos, e + 8, 4);
  sz = st * f->h + 2;
  while(stripmem + sz + 225 * 2 > STRIPS && drop_strip(f)) ;
  if((f->o5 = fmemalloc(OFFS)) == NULL) {
    close(fd);
    return 0;
  }
  trim_init(f->o5);
  if((f->s5 = fmemalloc(sz)) == NULL || !read_at(fd, base + pos, f->o5, 225 * 2)
     || !read_at(fd, base + pos + 225 * 2, f->s5, sz - 2)) {
    if(f->s5 != NULL) {
      fmemfree(f->s5);
      gif = NULL; GC_FLUSH();
    }
    fmemfree(f->o5);
    f->s5 = NULL;
    f->o5 = NULL;
    close(fd);
    return 0;
  }
  close(fd);
  f->s5[sz - 2] = f->s5[sz - 1] = 0;
  f->stride5 = st;
  f->s5size = sz + 225 * 2;
  stripmem += f->s5size;
  return 1;
}
/* the set's letters at 1.25 made from its strip (in memory); 0 if no room */
static const unsigned char dbl4[16];   /* (below) */
static unsigned char src8(const unsigned char __far *row, unsigned short b);
static unsigned char
get_s5(struct fset *f)
{
  unsigned short k, x, j, src, ws, n, tot;
  unsigned char r, fx = f->fx;
  if(f->s5 != NULL && f->s5z == zn) {
    return 1;
  }
  drop_s5(f);                           /* (made for the other zoom) */
  if(zn == 5 && f->fam != SYSFAM && s5_file(f)) {
    f->s5z = 5;
    return 1;
  }
  if(!get_strip(f)) {
    return 0;
  }
  if(zn == 8) {                         /* doubled: twice as wide, each */
    for(k = tot = 0; k < 224; ++k) {    /* letter from a byte's start */
      ws = f->offs[k + 1] - f->offs[k];
      tot += ((ws << 1) + 7) & ~7;
    }
  } else {
    for(k = tot = 0; k < 224; ++k) {
      ws = f->offs[k + 1] - f->offs[k];
      tot += ((ws >> fx) * 5 + 2) >> 2;
    }
  }
  f->stride5 = (tot + 7) >> 3;
  f->s5size = f->stride5 * f->h + 2 + 225 * 2;
  while(stripmem + f->s5size > STRIPS && drop_strip(f)) ;
  if((f->o5 = fmemalloc(OFFS)) == NULL) {
    return 0;
  }
  trim_init(f->o5);
  if((f->s5 = fmemalloc(f->s5size - 225 * 2)) == NULL) {
    fmemfree(f->o5);
    f->o5 = NULL;
    return 0;
  }
  stripmem += f->s5size;
  f->s5z = zn;
  if(zn == 8) {                         /* each 4 bits of a letter 8, from a */
    fzero(f->s5, f->s5size - 225 * 2);  /* table, the letter from a byte's */
    for(k = x = 0; k < 224; ++k) {      /* start (glyph1 then shifts once) */
      unsigned char nb, rem, m;
      f->o5[k] = x;
      src = f->offs[k];
      ws = f->offs[k + 1] - src;
      nb = (unsigned char)((ws + 3) >> 2);
      for(r = 0; r < f->h; ++r) {
        const unsigned char __far *row = f->strip + r * f->stride;
        unsigned char __far *dp = f->s5 + r * f->stride5 + (x >> 3);
        for(j = 0; j < nb; ++j) {
          m = src8(row, src + 4 * j) >> 4;
          rem = (unsigned char)(ws - 4 * j);
          if(rem < 4) {
            m &= (0xf0 >> rem) & 0x0f;  /* (not the next letter's) */
          }
          dp[j] = dbl4[m];
        }
      }
      x += ((ws << 1) + 7) & ~7;
    }
    f->o5[224] = x;
    return 1;
  }
  fzero(f->s5, f->s5size - 225 * 2);
  for(k = x = 0; k < 224; ++k) {
    f->o5[k] = x;
    src = f->offs[k];
    ws = f->offs[k + 1] - src;
    n = ((ws >> fx) * 5 + 2) >> 2;
    for(j = 0; j < n; ++j, ++x) {
      unsigned short c = src + (unsigned short)(((2UL * j + 1) * ws) / (2 * n));
      unsigned char m = 0x80 >> (c & 7), d = 0x80 >> (x & 7);
      const unsigned char __far *sp = f->strip + (c >> 3);
      unsigned char __far *dp = f->s5 + (x >> 3);
      for(r = 0; r < f->h; ++r, sp += f->stride, dp += f->stride5) {
        if(*sp & m) {
          *dp |= d;
        }
      }
    }
  }
  f->o5[224] = x;
  return 1;
}
/* the width of letter c in set f */
static unsigned char
cwidth(struct fset *f, unsigned char c)
{
  if(f == NULL || c < 32) {
    return 0;
  }
  return f->cw[c - 32];
}

/*---------------------------------------------------------------------------*/
/* The canvas: wc bytes a pixel row, ph rows */

static unsigned char __far *bm;
static unsigned short pw, ph;           /* in pixels */
/* The page, as geoWrite's narrow page: 496 pixels wide (a pixel a point,
   about A4's text width) where the window has room, else the window; its
   text as high as A4's proportions leave after a margin above and below.
   On the screen a gap with a dashed line between pages. */
static unsigned short pgw, pbh;
#define GAP 6
static unsigned short fld_page;         /* the page drawn; 0: none */
static char fld_date[12], fld_time[6], fld_num[6];
static unsigned char titlepg;           /* no header nor footer on the first page */
static unsigned short pg1 = 1;          /* the first page's number */
/* the date and the time now, for the fields (the clock as the PC keeps
   it, read as UTC: no time zones here); 1 if they changed */
static unsigned char
fields_now(void)
{
  char od[sizeof(fld_date)], ot[sizeof(fld_time)];
  static const char mon[] = "JanFebMarAprMayJunJulAugSepOctNovDec";
  static const unsigned char md[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
  unsigned long t = (unsigned long)time(NULL);
  unsigned short d = (unsigned short)(t / 86400UL), y = 1970, yl;
  unsigned short m = (unsigned short)(t % 86400UL / 60);
  unsigned char k = 0, ml;
  char *q;
  memcpy(od, fld_date, sizeof(od));
  memcpy(ot, fld_time, sizeof(ot));
  for(;; ++y) {
    yl = (y & 3) == 0 && (y % 100 != 0 || y % 400 == 0) ? 366 : 365;
    if(d < yl) {
      break;
    }
    d -= yl;
  }
  for(;; ++k) {
    ml = md[k] + (k == 1 && yl == 366);
    if(d < ml || k == 11) {
      break;
    }
    d -= ml;
  }
  q = fld_date;
  ++d;
  if(d >= 10) {
    *q++ = '0' + d / 10;
  }
  *q++ = '0' + d % 10;
  *q++ = ' ';
  memcpy(q, mon + k * 3, 3);
  q += 3;
  *q++ = ' ';
  q[0] = '0' + y / 1000;
  q[1] = '0' + y / 100 % 10;
  q[2] = '0' + y / 10 % 10;
  q[3] = '0' + y % 10;
  q[4] = 0;
  fld_time[0] = '0' + m / 600;
  fld_time[1] = '0' + m / 60 % 10;
  fld_time[2] = ':';
  fld_time[3] = '0' + m % 60 / 10;
  fld_time[4] = '0' + m % 10;
  fld_time[5] = 0;
  return memcmp(od, fld_date, sizeof(od)) || memcmp(ot, fld_time, sizeof(ot));
}
/* what field c shows */
static const char *
fld_text(unsigned char c)
{
  if(c == F_DATE) {
    return fld_date;
  }
  if(c == F_TIME) {
    return fld_time;
  }
  if(fld_page == 0) {
    return "#";
  }
  {
    char *q = fld_num + sizeof(fld_num);
    unsigned short n = fld_page;
    *--q = 0;
    do {
      *--q = '0' + n % 10;
    } while((n /= 10) != 0);
    return q;
  }
}
static unsigned char dx1, dy1, dx2, dy2; /* cells changed */
static unsigned char __far *ink;        /* per pixel row: bytes holding ink (far: the near heap is the desktop's) */
static unsigned char __far *rb;         /* the ruler bar: cell after cell */

#define MARGIN 8
#define RIGHT (pw - MARGIN)
#define TABW 32

/* pixel rows y1 .. y2 - 1, bytes x1 .. x2 - 1 to be sent to the screen */
static void
dirty_px(unsigned short y1, unsigned short y2, unsigned char x1, unsigned char x2)
{
  unsigned char a = y1 / ch, b = (y2 + ch - 1) / ch;
  if(y2 <= y1 || x2 <= x1) {
    return;
  }
  if(b > crows) {
    b = crows;
  }
  if(x2 > wc) {
    x2 = wc;
  }
  if(dx2 == 0) {
    dx1 = x1; dx2 = x2; dy1 = a; dy2 = b;
    return;
  }
  if(x1 < dx1) dx1 = x1;
  if(x2 > dx2) dx2 = x2;
  if(a < dy1) dy1 = a;
  if(b > dy2) dy2 = b;
}
/* the cells changed so far drawn now, alone (the window in front), so
   that cells changed later far from them are not joined to them */
static void
update_now(void)
{
  if(dx2 != 0 && ctk_window_isfront(&window)) {
    ctk_gfx_bitmap_now((struct ctk_widget *)&canvas, dx1, dy1, dx2, dy2);
    dx2 = 0;
  }
}
static void sb_show(void);
static void
update(void)
{
  if(dx2 != 0) {
    ctk_gfx_bitmap_part((struct ctk_widget *)&canvas, dx1, dy1, dx2, dy2);
    dx2 = 0;
  }
  sb_show();
}
/* the 8 bits b at pixel x of row y, added */
static void
put8(short x, unsigned short y, unsigned char b)
{
  unsigned char __far *q;
  unsigned char s;
  if(b == 0 || y >= ph || x <= -8 || x >= 0 && (x >> 3) >= wc) {
    return;
  }
  if(x < 0) {                           /* (cut by the left edge: what is left of */
    bm[y * wc] |= b << -x;              /* the byte; the whole byte was dropped, */
    if(ink[y] == 0) {                   /* and a picture's left edge with it) */
      ink[y] = 1;
    }
    return;
  }
  q = bm + y * wc + (x >> 3);
  s = x & 7;
  q[0] |= b >> s;
  if(s && (x >> 3) + 1 < wc) {
    q[1] |= b << (8 - s);
  }
  if(ink[y] < (x >> 3) + 2) {
    ink[y] = (x >> 3) + 2 > wc ? wc : (x >> 3) + 2;
  }
}
/* letter c of set f, its top-left at x, y; the style's look added.
   As the C64 does it: each pixel row of the letter cut from the strip a
   byte at a time and ORed into the canvas row at the bit it starts on;
   the row's address worked out once (no multiply per byte, which on the
   8088 costs more than the drawing) */
static unsigned short g_sseg, g_dseg;    /* glyph1's segments, for its assembly, */
static unsigned short g_rows, g_stride, g_wc;   /* and the rows, their steps */
/* the 8 bits of a strip row from bit b on */
static unsigned char
src8(const unsigned char __far *row, unsigned short b)
{
  return (unsigned char)(((row[b >> 3] << 8) | row[(b >> 3) + 1]) >> (8 - (b & 7)));
}
/* 4 bits each doubled; 8 bits two by two into 4 (either inked) */
static const unsigned char dbl4[16] = {
  0x00, 0x03, 0x0c, 0x0f, 0x30, 0x33, 0x3c, 0x3f,
  0xc0, 0xc3, 0xcc, 0xcf, 0xf0, 0xf3, 0xfc, 0xff
};
static unsigned char
half4(unsigned char b)
{
  return ((b & 0xc0) ? 8 : 0) | ((b & 0x30) ? 4 : 0) | ((b & 0x0c) ? 2 : 0) | ((b & 0x03) ? 1 : 0);
}
#if defined(__ia16__)
/* rows of up to 8 columns of a letter: from the strip (segment g_sseg,
   offset soff, the columns from bit ss of each row's word) or-ed into the
   canvas (g_dseg, doff, from bit sd), rows strides g_stride and g_wc: the
   row's word masked to the columns, moved once right or left */
static void
glyph_cols(unsigned short soff, unsigned short doff, unsigned char ss, unsigned char sd,
           unsigned char w, unsigned char rows)
{
  unsigned short m16 = (0xffffu >> ss) & ~(0xffffu >> (ss + w));
  unsigned short di = doff, si = soff, sg = g_sseg, dg = g_dseg;
  unsigned short cx2 = ((unsigned short)rows << 8) | (sd >= ss ? sd - ss : ss - sd);
  if(sd >= ss) {
    __asm__ volatile ("push %%bp\n\tpush %%ds\n\tpush %%es\n\t"
                      "pushw %[wcv]\n\tpushw %[str]\n\tmov %%sp,%%bp\n\t"
                      "mov %%dx,%%es\n\tmov %%ax,%%ds\n\t"
                      "mov 2(%%bp),%%dx\n\tmov 0(%%bp),%%bp\n"
                      "0:\tmov (%%si),%%ax\n\txchg %%al,%%ah\n\tand %%bx,%%ax\n\tjz 1f\n\t"
                      "shr %%cl,%%ax\n\tor %%ah,%%es:(%%di)\n\tor %%al,%%es:1(%%di)\n"
                      "1:\tadd %%bp,%%si\n\tadd %%dx,%%di\n\tdec %%ch\n\tjnz 0b\n\t"
                      "add $4,%%sp\n\tpop %%es\n\tpop %%ds\n\tpop %%bp"
                      : "+S" (si), "+D" (di), "+c" (cx2), "+d" (dg), "+a" (sg)
                      : "b" (m16), [wcv] "m" (g_wc), [str] "m" (g_stride)
                      : "memory", "cc");
  } else {
    __asm__ volatile ("push %%bp\n\tpush %%ds\n\tpush %%es\n\t"
                      "pushw %[wcv]\n\tpushw %[str]\n\tmov %%sp,%%bp\n\t"
                      "mov %%dx,%%es\n\tmov %%ax,%%ds\n\t"
                      "mov 2(%%bp),%%dx\n\tmov 0(%%bp),%%bp\n"
                      "0:\tmov (%%si),%%ax\n\txchg %%al,%%ah\n\tand %%bx,%%ax\n\tjz 1f\n\t"
                      "shl %%cl,%%ax\n\tor %%ah,%%es:(%%di)\n\tor %%al,%%es:1(%%di)\n"
                      "1:\tadd %%bp,%%si\n\tadd %%dx,%%di\n\tdec %%ch\n\tjnz 0b\n\t"
                      "add $4,%%sp\n\tpop %%es\n\tpop %%ds\n\tpop %%bp"
                      : "+S" (si), "+D" (di), "+c" (cx2), "+d" (dg), "+a" (sg)
                      : "b" (m16), [wcv] "m" (g_wc), [str] "m" (g_stride)
                      : "memory", "cc");
  }
}
#endif
static void
glyph1(struct fset *f, unsigned char sty, short x, short y, unsigned char c,
       unsigned char clear, unsigned short ylo, unsigned short yhi)
{
  unsigned short o, w, i, v, stride;
  unsigned char r, n, s, xb, last, bold, sz;
  short px;
  unsigned char __far *row;
  unsigned char __far *q;
  unsigned char __far *strip, *tr;
#ifdef WPTEST
  if((zn == 5 || (zn == 8 && !f->fx && !getenv("WPNOMADE"))) && get_s5(f)) {
#else
  if((zn == 5 || (zn == 8 && !f->fx)) && get_s5(f)) {
#endif
    o = f->o5[c - 32];                  /* the letters made for 1.25, or */
    w = f->o5[c - 31] - o;              /* doubled for the wide view */
    strip = f->s5;
    stride = f->stride5;
    sz = zn;
    tr = (unsigned char __far *)(f->o5 + 225) + 2 * (c - 32);
  } else {
    o = f->offs[c - 32];
    w = f->offs[c - 31] - o;
    strip = f->strip;
    stride = f->stride;
    sz = f->fx ? 8 : 4;                 /* its strip's pixels for 4 points */
    tr = (unsigned char __far *)(f->offs + 225) + 2 * (c - 32);
  }
  if(tr[0] == 255) {                    /* its rows with ink: found once */
    unsigned char t = 255, e = 0;
    for(r = 0, row = strip; r < f->h; ++r, row += stride) {
      for(i = 0; i < w; i += 8) {
        n = w - i < 8 ? w - i : 8;
        if(src8(row, o + i) & (unsigned char)(0xff << (8 - n))) {
          if(t == 255) {
            t = r;
          }
          e = r + 1;
          break;
        }
      }
    }
    tr[0] = t == 255 ? 0 : t;
    tr[1] = e;
  }
  {                                     /* (rows of the canvas) */
    short lo = (short)ylo, hi = (short)yhi;
    if(lo < y + tr[0]) {
      lo = y + tr[0];
    }
    if(hi > y + tr[1]) {
      hi = y + tr[1];
    }
    if(hi <= 0 || lo >= hi) {
      return;
    }
    ylo = lo < 0 ? 0 : lo;
    yhi = hi;
  }
  bold = f->synth * (zn >> 2);          /* pixels the stems are thickened by */
  if(yhi > ph) {
    yhi = ph;
  }
  q = NULL;
#if defined(__ia16__)
  if(!(sty & S_ITALIC) && !bold && !clear && x >= 0 && w > 0 && sz == zn &&
     (x >> 3) + ((w + 7) >> 3) + 1 <= wc) {
    /* the usual letter, whole inside the row: each pixel row in
       assembly, the source bits at the same place in every byte (o & 7)
       moved to the letter's (x & 7), or-ed into the canvas */
    unsigned char nb = (w + 7) >> 3;
    unsigned char lm = (unsigned char)(0xff << (8 - (w - 8 * (nb - 1))));
    unsigned short sh = ((unsigned short)(x & 7) << 8) | (o & 7);
    g_sseg = (unsigned short)((unsigned long)strip >> 16);
    g_dseg = (unsigned short)((unsigned long)bm >> 16);
    unsigned short soff = (unsigned short)(unsigned long)strip + (o >> 3);
    unsigned short doff = (unsigned short)(unsigned long)bm + (x >> 3);
    xb = x >> 3;
    {                                   /* the rows inside ylo .. yhi only, */
      short r0 = (short)ylo - y, r1 = (short)yhi - y;    /* the canvas row's */
      if(r0 < 0) {                      /* address worked out once and moved */
        r0 = 0;                         /* on a row at a time */
      }
      if(r1 > f->h) {
        r1 = f->h;
      }
      if(r0 >= r1) {
        return;
      }
      r = (unsigned char)r0;
      n = (unsigned char)r1;
      soff += r * stride;
      doff += (unsigned short)(y + r) * wc;
    }
    if(w <= 16) {                       /* a letter two bytes wide or less: */
      unsigned char k = w > 8 ? 8 : (unsigned char)w;   /* a byte's columns at */
      g_stride = stride;                /* a time (two passes for a wide one) */
      g_wc = wc;
      glyph_cols(soff, doff, o & 7, x & 7, k, n - r);
      if(w > 8) {
        glyph_cols(soff + 1, doff + 1, o & 7, x & 7, (unsigned char)(w - 8), n - r);
      }
      last = xb + nb + 1;               /* (its rows hold ink: a bound) */
      if(last > wc) {
        last = wc;
      }
      for(; r < n; ++r) {
        if(ink[y + r] < last) {
          ink[y + r] = last;
        }
      }
      return;
    }
    {                                   /* all its rows in one go: the source */
      unsigned short di = doff, si = soff, cnt = ((unsigned short)lm << 8) | nb;
      unsigned short hit = g_dseg, sg = g_sseg;    /* row and the canvas row moved */
      g_rows = n - r;                   /* on by stride and wc (kept on the */
      g_stride = stride;                /* stack, as DS is the strip's) */
      g_wc = wc;
      __asm__ volatile ("push %%bp\n\tpush %%ds\n\tpush %%es\n\t"
                        "pushw %[rows]\n\tpushw %[wcv]\n\tpushw %[str]\n\tmov %%sp,%%bp\n\t"
                        "mov %%dx,%%es\n\tmov %%ax,%%ds\n\txor %%dx,%%dx\n\tcld\n"
                        "0:\tpush %%si\n\tpush %%di\n\tpush %%bx\n"
                        "1:\tlodsw\n\tdec %%si\n\txchg %%al,%%ah\n\tshl %%cl,%%ax\n\t"
                        "cmp $1,%%bl\n\tjne 2f\n\tand %%bh,%%ah\n"
                        "2:\ttest %%ah,%%ah\n\tjz 3f\n\tmov $0,%%al\n\t"
                        "xchg %%cl,%%ch\n\tshr %%cl,%%ax\n\txchg %%cl,%%ch\n\t"
                        "or %%ah,%%es:(%%di)\n\tor %%al,%%es:1(%%di)\n\tmov $1,%%dl\n"
                        "3:\tinc %%di\n\tdec %%bl\n\tjnz 1b\n\t"
                        "pop %%bx\n\tpop %%di\n\tpop %%si\n\t"
                        "add 0(%%bp),%%si\n\tadd 2(%%bp),%%di\n\tdecw 4(%%bp)\n\tjnz 0b\n\t"
                        "add $6,%%sp\n\tpop %%es\n\tpop %%ds\n\tpop %%bp"
                        : "+S" (si), "+D" (di), "+b" (cnt), "+d" (hit), "+a" (sg)
                        : "c" (sh), [rows] "m" (g_rows), [wcv] "m" (g_wc), [str] "m" (g_stride)
                        : "memory", "cc");
      if(hit) {                         /* inked: as far as the letter goes, */
        last = xb + nb + 1;             /* in each of its rows (a bound) */
        if(last > wc) {
          last = wc;
        }
        for(; r < n; ++r) {
          if(ink[y + r] < last) {
            ink[y + r] = last;
          }
        }
      }
    }
    return;
  }
#endif
  {
    /* the letter's width on the canvas: its strip's, doubled when a
       narrow letter goes to the wide view, halved when a wide one is
       printed (1.25 not made for want of room: its strip's) */
    unsigned short W = zn == 8 && sz == 4 ? w << 1 : zn == 4 && sz == 8 ? w >> 1 : w;
    short xs;
    for(r = 0, row = strip; r < f->h; ++r, row += stride) {
      if(y + r < (short)ylo || y + r >= (short)yhi) {
        continue;
      }
      q = q == NULL ? bm + (unsigned short)(y + r) * wc : q + wc;   /* (rows in a row) */
      px = x;
      if(sty & S_ITALIC) {
        px += ((((int)f->base - r) / 3) * zn) >> 2;
        if(px < 0 && hx == 0) {
          px = 0;
        }
      }
      s = px & 7;
      xs = px >> 3;                     /* (the view scrolled: may start left of it) */
      last = 0;
      for(i = 0; i < W && xs < (short)wc; i += 8, ++xs) {
        unsigned char bb, sp = 0;
        if(W == w) {
          bb = src8(row, o + i);
        } else if(W > w) {
          bb = dbl4[src8(row, o + (i >> 1)) >> 4];
        } else {
          bb = (half4(src8(row, o + 2 * i)) << 4) | half4(src8(row, o + 2 * i + 8));
        }
        if(xs < -2) {
          continue;
        }
        n = W - i < 8 ? W - i : 8;
        bb &= (unsigned char)(0xff << (8 - n));
        if(bb == 0) {
          continue;
        }
        v = ((unsigned short)bb << 8) >> s;
        if(bold) {
          unsigned short v0 = v;
          v |= v0 >> 1;
          if(bold > 1) {
            v |= v0 >> 2;
            sp = s == 7 && (bb & 1) ? 0x80 : 0;   /* the bit past the word */
          }
        }
        if(clear) {
          if(xs >= 0) {
            q[xs] &= ~(v >> 8);
          }
          if(xs >= -1 && xs + 1 < (short)wc) {
            q[xs + 1] &= ~(unsigned char)v;
          }
          continue;
        }
        if(xs >= 0) {
          q[xs] |= v >> 8;
        }
        if((v & 0xff) && xs >= -1 && xs + 1 < (short)wc) {
          q[xs + 1] |= (unsigned char)v;
        }
        if(sp && xs + 2 < (short)wc) {
          q[xs + 2] |= sp;
        }
        if(xs + 3 > 0) {
          last = (unsigned char)(xs + 3);
        }
      }
      if(last) {
        if(last > wc) {
          last = wc;
        }
        if(ink[y + r] < last) {
          ink[y + r] = last;
        }
      }
    }
  }
}
static void
glyph(struct fset *f, unsigned char sty, unsigned short x, unsigned short y,
      unsigned char c)
{
  if(c <= 32 || f == NULL || !get_strip(f) || y >= ph) {
    return;
  }
  short px = SX(x), d = zn >> 2;        /* (a point: d pixels across, or about) */
  if(px >= (short)pw || px + (((short)cwidth(f, c) * zn) >> 2) <= 0) {
    return;                             /* off the view, left or right */
  }
  if(f->outl) {                         /* outlined: around, then hollowed */
    glyph1(f, sty, px, y, c, 0, y, y + f->h);
    glyph1(f, sty, px + 2 * d, y, c, 0, y, y + f->h);
    glyph1(f, sty, px + d, y - 1, c, 0, y, y + f->h);
    glyph1(f, sty, px + d, y + 1, c, 0, y, y + f->h);
    glyph1(f, sty, px + d, y, c, 1, y, y + f->h);
    return;
  }
  glyph1(f, sty, px, y, c, 0, 0, ph);
}
/* raised (superscript, negative) or lowered (subscript) */
static short
vshift(const struct fset *f, unsigned char sty)
{
  return sty & S_SUPER ? -(short)(f->base / 2) : sty & S_SUB ? (short)(f->base / 3) : 0;
}
/* a line of w pixels at x, y: underline */
static void
hline(unsigned short x0, unsigned short y, unsigned short w0)
{
  short x = SX(x0), w = SX(x0 + w0) - x;
  if(x < 0) {
    w += x;
    x = 0;
  }
  while(w > 0) {
    unsigned char n = w < 8 ? w : 8;
    put8(x, y, (unsigned char)(0xff << (8 - n)));
    x += n;
    w -= n;
  }
}

/*---------------------------------------------------------------------------*/
/* Lines: the line table of the screen (geoWrite's) */

#define MAXL 64
#define NONE ((tpos)0xffff)          /* (no place: the window is shorter, WCAP) */
static tpos ls[MAXL + 1];      /* where each line starts */
static struct st lst[MAXL + 1];         /* the formatting in force there */
static unsigned short ly[MAXL + 1];     /* its top */
static unsigned char lh[MAXL + 1], lb[MAXL + 1]; /* height, baseline */
static unsigned short lx[MAXL + 1];     /* where its first letter goes */
static unsigned short lq[MAXL + 1];     /* justified: pixels added to each space */
static unsigned char lrm[MAXL + 1];     /* and one more to the first lrm spaces */
static tpos ljl[MAXL + 1];     /* the spaces before this one */
static unsigned short lpy[MAXL + 1];    /* its place on its page */
static unsigned short lpg[MAXL + 1];    /* its page, from 1 */
static unsigned char lce[MAXL + 1];     /* its height without the gap */
static unsigned char lgp[MAXL + 1];     /* the gap above it (a new page) */
static unsigned char lfb[MAXL + 1];     /* it ends with a page break */
static unsigned short tpe, tpg;         /* the line above the view: where it ends on its page, */
static unsigned char tfb;               /* its page, whether it ends with a page break */
static void pg_note(unsigned short pg, dpos p, const struct st *st);
static unsigned char nv;                /* lines in the view, the last cut */
static tpos cur;               /* the cursor */
static tpos sel = NONE;        /* the selection's other end; NONE: none */
static unsigned short want;             /* its x, kept going up and down */
static unsigned short curx;
static unsigned char curl;              /* its line */
static unsigned char cur_on;

/*---------------------------------------------------------------------------*/
/* The window moves (docs/wp.md, the text in pieces): when the cursor or the
   view comes within a quarter of it from an edge (w_keep, before a key),
   when the cursor goes to a far place (w_at), and as a walk through the
   document goes on (w_fwd: the pages, search, saving, printing; parked,
   so the view's places are left alone and the window put back after).
   Its start is a paragraph's start (else a place out of any code), made
   the start of a block, and so is its end; the formatting in force at
   its start is kept (wst). Neighbouring small blocks are made one as it
   moves (the moves cut blocks). */
#ifndef WMAX
#define WMAX 57344UL                    /* 56 KB: a key's changes keep it below WCAP */
#endif
static dpos wmax = WMAX;                /* the window's size, at most */
static unsigned char wpark;             /* a walk going on: the view's places left alone */
static dpos wps, wpe;                   /* the window before the walk */
static struct st wpst;

/* the start of the code that q is inside, or q */
static dpos
d_clean(dpos q)
{
  unsigned char k, c;
  for(k = 1; k < RLEN && k <= q; ++k) {
    c = d_at(q - k);
    if(((c == ESC || c == PIC) && k < CODE) || c == RULER) {
      return q - k;
    }
    if(k >= CODE && c < 64) {
      break;
    }
  }
  return q;
}
/* a paragraph's start at q or before it, not more than m before; else q
   out of any code */
static dpos
d_para(dpos q, dpos m)
{
  dpos k;
  for(k = 0; k < m; ++k) {
    if(q == k || d_at(q - k - 1) == '\n') {
      return q - k;
    }
  }
  return d_clean(q);
}
static struct st d_state(dpos p);
static void d_fwd(struct st *s, dpos q, dpos p);
/* a paragraph's start at q or before it, not more than m before; DNONE
   if none */
static dpos
d_pstart(dpos q, dpos m)
{
  dpos k;
  for(k = 0; k <= m; ++k) {
    if(q == k || d_at(q - k - 1) == '\n') {
      return q - k;
    }
  }
  return DNONE;
}
/* where a window holding d starts: a paragraph's start about back bytes
   before d (within a quarter of the window); else the start of the next
   paragraph before d; else the start of d's own paragraph, if the window
   can still hold d well (3/4 of it before d at most); else (a paragraph
   longer than that) a place out of any code a little before d */
static dpos
w_start_at(dpos d, dpos back)
{
  dpos t = d > back ? d - back : 0, s, q;
  if((s = d_pstart(t, wmax / 4)) != DNONE) {
    return s;
  }
  for(q = t; q < d; ++q) {
    if(d_at(q) == '\n') {
      return q + 1;
    }
  }
  if((s = d_pstart(t, wmax / 4 * 3 - (d - t))) != DNONE) {
    return s;
  }
  return d_clean(t);
}
/* neighbouring blocks that fit in one made one, but not across s or e */
static void
d_merge(dpos s, dpos e)
{
  unsigned short i = 0, k;
  dpos b = 0, m;
  while(i + 1 < an) {
    m = b + al[i];
    if(m != s && m != e && al[i] + al[i + 1] <= BLK && !ONDISK(ab[i]) && !ONDISK(ab[i + 1])) {
      bcopy_(ab[i] + al[i], ab[i + 1], al[i + 1]);
      al[i] += al[i + 1];
      free_block(ab[i + 1]);
      bs_dirty(i);
      bs_del(i + 1);
      for(k = i + 1; k + 1 < an; ++k) {
        ab[k] = ab[k + 1];
        al[k] = al[k + 1];
      }
      --an;
    } else {
      b = m;
      ++i;
    }
  }
  dcb = 0;
  dcbs = 0;
}
/* document place *at made the start of a block, if there is memory (else
   the nearest start of a block before it, or after it, out of any code,
   in *at): that block's index (an: the document's end) */
static unsigned short
d_split(dpos *at, unsigned char after)
{
  dpos s = *at, b = 0;
  unsigned short i, o, k;
  char __far *n;
  for(i = 0; i < an && b + al[i] <= s; ++i) {
    b += al[i];
  }
  if(i == an || b == s) {
    return i;
  }
  o = (unsigned short)(s - b);
  wkeep = i;                            /* (it stays in memory while it is cut) */
  if(an < amax && b_load(i) && (n = new_block()) != NULL) {
    wkeep = 0xffff;
    for(k = an; k > i + 1; --k) {
      ab[k] = ab[k - 1];
      al[k] = al[k - 1];
    }
    bs_dirty(i);
    bs_ins(i + 1);
    ++an;
    bcopy_(n, ab[i] + o, al[i] - o);
    ab[i + 1] = n;
    al[i + 1] = al[i] - o;
    al[i] = o;
    dcb = 0;
    dcbs = 0;
    return i + 1;
  }
  wkeep = 0xffff;
  if(after) {
    do {
      b += al[i++];
    } while(i < an && d_clean(b) != b);
  } else {
    while(i > 0 && d_clean(b) != b) {
      b -= al[--i];
    }
  }
  *at = b;
  return i;
}
static void w_shift(dpos ob);
/* two blocks can still be had (taken and given back); 0 if not */
static unsigned char
spare(void)
{
  char __far *a = new_block();
  char __far *b;
  if(a == NULL) {
    return 0;
  }
  b = new_block();
  free_block(a);
  if(b == NULL) {
    return 0;
  }
  free_block(b);
  return 1;
}
/* the window made s .. e (d in it), the formatting *st in force at s
   (ob: where the window was). Its blocks in the work file are read back,
   from the one holding d outwards: if memory cannot hold them all, the
   window is what could be read (its ends at block starts out of any code,
   wmax made that size); 0 if not even d's block could be (an empty
   window). wcut: it was cut. */
static unsigned char wcut;
static unsigned char
w_set(dpos s, dpos e, struct st *st, dpos d)
{
  dpos dl = DLEN, s0 = s, b;
  unsigned short i, j, k, lo, hi;
  COUNT(n_set);
  wb = an;                              /* (the old window's blocks may go to the work file now) */
  nblk = 0;
  d_merge(s, e);
  i = d_split(&s, 0);
  if(s != s0) {
    *st = d_state(s);
  }
  j = d_split(&e, 1);
  if(dl == 0) {
    i = 0;
    j = an;
  }
  for(k = i, b = s; k + 1 < j && b + al[k] <= d; ++k) {
    b += al[k];                         /* (k: the block holding d) */
  }
  wb = i;                               /* (the blocks wanted kept from spill) */
  nblk = j - i;
  lo = k;
  hi = k;
  if(k < j && b_load(k)) {
    for(hi = k + 1; lo > i || hi < j; ) {
      if(hi < j && (lo == i || hi - k <= k - lo)) {
        if(!b_load(hi)) {
          break;
        }
        ++hi;
      } else {
        if(!b_load(lo - 1)) {
          break;
        }
        --lo;
      }
    }
  }
  if(lo == hi && dl != 0) {
    wb = an;                            /* (nothing could be read: the window empty) */
    blk = ab + an;
    blen = al + an;
    nblk = 0;
    len = 0;
    wbase = dl;
    wafter = 0;
    return 0;
  }
  wcut = lo > i || hi < j;
  if(wcut) {                            /* memory short: what could be read */
    s0 = s;
    for(; i < lo; ++i) {
      s += al[i];
    }
    while(lo < k && d_clean(s) != s) {
      s += al[lo++];
    }
    d_fwd(st, s0, s);                   /* (the formatting at the new start) */
    for(e = s, j = lo; j < hi; ++j) {
      e += al[j];
    }
    while(hi > k + 1 && d_clean(e) != e) {
      e -= al[--hi];
    }
    wmax = e - s > 5 * BLK ? (e - s) / 8 * 7 : 4 * BLK;  /* (with room: placed again, it fits) */
    message = "Memory short: a smaller window";
    i = lo;
    j = hi;
  }
  wb = i;
  nblk = j - i;
  blk = ab + wb;
  blen = al + wb;
  len = e - s;
  wbase = s;
  wafter = dl - e;
  wst = *st;
  wpara = s == 0 || d_at(s - 1) == '\n';
  cb = 0;
  cbstart = 0;
  xc_ok = 0;
  return 1;
}
/* the window moved so that document place d is in it, wmax / div bytes
   from its start (div 0: none; as far as the document allows); smaller if
   memory cannot hold it */
static void
w_move(dpos d, unsigned char div)
{
  dpos dl = DLEN, s, e, back, ob = wbase;
  struct st st;
  unsigned char tries = 3;
  if(hf_on) {
    return;                             /* (a header: always whole) */
  }
  COUNT(n_move);
  do {
    dcb = 0;
    dcbs = 0;
    back = div ? wmax / div : 0;
    s = w_start_at(d, back);
    e = s + wmax;
    e = e >= dl ? dl : d_para(e, wmax / 8);
    if(s >= wbase && s <= wbase + len && nblk) {
      st = state_at((tpos)(s - wbase)); /* (from the window as it is) */
    } else if(s > wbase + len && s - (wbase + len) < 4 * BLK && nblk) {
      st = state_at(len);               /* (a little past it: read on to s) */
      d_fwd(&st, wbase + len, s);
    } else {
      st = d_state(s);
    }
    if(!w_set(s, e, &st, d)) {
      message = "Memory full";          /* (the work file could not be read) */
      break;
    }
    /* cut (memory short): placed again at the size that fits, so that its
       ends are a paragraph's again; and so if it leaves no block for the
       keys to come (a full block cut in two, a header begun) */
    if(!wcut && !spare() && len > 4 * BLK) {
      wmax = len / 4 * 3;
      wcut = 1;
      message = "Memory short: a smaller window";
    }
  } while(wcut && --tries);
  if(!wpark) {
    w_shift(ob);
  }
}
/* a place held by the view moved with the window: NONE if out of it */
static tpos
w_conv(tpos p, dpos ob)
{
  dpos d = ob + p;
  if(p == NONE || d < wbase || d > wbase + len) {
    return NONE;
  }
  return (tpos)(d - wbase);
}
static void
w_shift(dpos ob)
{
  unsigned char j;
  dpos d = ob + cur;
  cur = d < wbase ? 0 : d > wbase + len ? len : (tpos)(d - wbase);
  sel = w_conv(sel, ob);
  for(j = 0; j <= MAXL; ++j) {
    ls[j] = w_conv(ls[j], ob);
    if(ljl[j] != 0 && (ljl[j] = w_conv(ljl[j], ob)) == NONE) {
      ljl[j] = 0;
    }
  }
}
/* a walk through the document starts, and ends: the window put back */
static void
w_park(void)
{
  if(wpark++ == 0) {
    wps = wbase;
    wpe = wbase + len;
    wpst = wst;
  }
}
static void
w_unpark(void)
{
  if(wpark == 1 && (wbase != wps || wbase + len != wpe)) {
    w_set(wps, wpe, &wpst, wps + cur);
    if(wbase != wps || wbase + len != wpe) {
      wpark = 0;                        /* (memory short: not all of it came back) */
      w_shift(wps);
      return;
    }
  }
  --wpark;
}
/* document place d in the window, well inside it (a quarter of it after,
   and before it as much unless walking forward, div 8: a little), the
   window moved if needed (div: as w_move); its place there, NONE if
   memory could not bring it */
static tpos
w_to(dpos d, unsigned char div)
{
  dpos m = wmax / 4, b = wbase ? (div == 8 ? 64 : m) : 0;
  if(d < wbase + b || d > WD(len) || (wafter && WD(len) - d < m) || len > wmax + 2 * BLK) {
    w_move(d, div);                     /* (a window a block or two longer, its ends where
                                           no block could be cut: left as it is) */
  }
  return d >= wbase && d <= WD(len) ? (tpos)(d - wbase) : NONE;
}
#define w_fwd(d) w_to(d, 8)                /* walking forward */
/* walking forward: where in the window it has to move on (NONE: never) */
static tpos
w_lim(void)
{
  return !wafter ? NONE : len > wmax / 4 ? len - (tpos)(wmax / 4) : 0;
}
#define w_at(d) w_to(d, 2)                 /* the cursor going there */
/* document place d in the window, else o */
static tpos
w_in(dpos d, tpos o)
{
  return d >= wbase && d <= wbase + len ? (tpos)(d - wbase) : o;
}
/* the window on a document of n bytes just read: from its start */
static void
w_start(dpos n)
{
  wb = nblk = 0;
  blk = ab;
  blen = al;
  len = 0;
  wbase = 0;
  wafter = n;
  wst = plain;
  w_move(0, 0);
}
/* before a key: the cursor, the view and the selection well inside the
   window (a quarter of it on each side), so that the key never works at
   an edge of it with more text beyond. A selection too long for that is
   cut to what fits around the cursor. */
#define WM (wmax / 4)
static void view_from(tpos s, struct st s0);
static void
w_keep(void)
{
  tpos lo = ls[0] != NONE && ls[0] < cur ? ls[0] : cur, hi = cur;
  dpos ds;
  unsigned char short_;
  if(sel != NONE) {
    if(sel < lo) {
      lo = sel;
    }
    if(sel > hi) {
      hi = sel;
    }
  }
  if(hf_on) {
    return;
  }
  if((wbase || wafter) && len > 4 * BLK && !spare()) {
    wmax = len / 4 * 3;                 /* (memory short: a smaller window, blocks for the key) */
    message = "Memory short: a smaller window";
  } else if(!((wbase && lo < WM) || (wafter && len - hi < WM) || len > wmax + 2 * BLK)) {
    return;
  }
  /* (the view ran into the window's end: laid out again after, there is
     more text below now; only with a window small for the screen) */
  short_ = nv < MAXL && ls[nv] == NONE && wafter;
  ds = sel != NONE ? WD(sel) : DNONE;
  if(ds != DNONE && hi - lo <= wmax / 8 * 3) {
    w_move(WD(lo), 4);                  /* all of it, and the view */
    sel = (tpos)(ds - wbase);
  } else {
    w_move(WD(cur), 2);
    if(ds != DNONE) {                   /* what fits of it */
      sel = ds < wbase + (wbase ? WM : 0) ? (wbase ? WM : 0)
        : ds > WD(len) - (wafter ? WM : 0) ? len - (wafter ? WM : 0) : (tpos)(ds - wbase);
      sel = out_of_code(sel);
    }
  }
  if(short_ && ls[0] != NONE) {
    view_from(ls[0], lst[0]);
  }
}

/* how wide the word after the tab at p is up to its decimal point (its
   last '.' or ','; none: the whole word), in the formatting t */
static unsigned short
dec_w(tpos p, struct st t)
{
  unsigned short w = 0, sep = 0xffff;
  unsigned char c, n, k;
  struct fset *f = get_set(&t);
  for(++p, k = 0; p < len && k < 40; ++p, ++k) {
    c = char_at(p);
    if(ISCODE(c) && (n = code_at(p, &t)) != 0) {
      f = get_set(&t);
      p += n - 1;
      continue;
    }
    if(c == ' ' || c == '\t' || c == '\n' || c == PB) {
      break;
    }
    if(c == '.' || c == ',') {
      sep = w;
    }
    w += cwidth(f, c);
  }
  return sep != 0xffff ? sep : w;
}
/* (a letter's width straight from the table; tabs and fields through wid) */
#define WID(f, c, x, t, p) ((c) >= 32 && (f) != NULL ? (f)->cw[(c) - 32] : wid(f, c, x, t, p))
/* the width of c at p, x in set f, formatting t (a tab: to the next stop,
   the ruler's, then every TABW from the left margin; a decimal stop puts
   the decimal point of the word after it there) */
static unsigned char
wid(struct fset *f, unsigned char c, unsigned short x, const struct st *t, tpos p)
{
  const struct ruler *r = &t->r;
  if(c == '\t') {
    unsigned char i;
    for(i = 0; i < NTAB && r->tab[i]; ++i) {
      unsigned short s = TABPOS(r->tab[i]);
      if(s > x) {
        if(r->tab[i] & TAB_DEC) {
          unsigned short d;
          pin = f;                      /* (the caller goes on with f) */
          d = dec_w(p, *t);
          pin = NULL;
          s = s > x + d ? s - d : x + 1;
        }
        return s - x < 255 ? s - x : 255;
      }
    }
    if(x < r->left) {
      return r->left - x;
    }
    return TABW - (x - r->left) % TABW;
  }
  if(ISFIELD(c)) {
    const char *q = fld_text(c);
    unsigned char w = 0;
    while(*q) {
      w += cwidth(f, *q++);
    }
    return w;
  }
  return cwidth(f, c);
}
/* s starts a paragraph: then the ruler code opening it, if any, read
   into *t; 1 if so */
static unsigned char
para_start(tpos s, struct st *t)
{
  if(s > len || !PSTART(s)) {
    return 0;
  }
  if(s < len && char_at(s) == RULER) {
    code_at(s, t);
  }
  return 1;
}
/* the code starting at b, *o read into *s; b, o left on its last byte;
   its length */
static unsigned char
read_code(unsigned short *b, unsigned short *o, struct st *s)
{
  unsigned char a[RLEN], k, n = blk[*b][*o] == RULER ? RLEN : CODE, pic = blk[*b][*o] == PIC;
  for(k = 0; k < n - 1; ++k) {
    if(++*o >= blen[*b]) {
      ++*b;
      *o = 0;
    }
    a[k] = blk[*b][*o];
  }
  if(n == CODE && pic) {
    pic_n = (a[0] - 32) << 6 | (a[1] - 32);
  } else if(n == CODE) {
    s->fam = a[0] - 32;
    s->pt = a[1] - 32;
    s->sty = a[2] - 64;
  } else {
    ruler_get(&s->r, a);
  }
  return n;
}
/* the line starting at s with formatting *s0 (s < len): where the next one
   would start; *s0 becomes the formatting there */
static tpos line_walk(tpos s, struct st *s0);
/* Lines found are kept (a place, its formatting, where the next starts and
   its formatting), until the text, the window or the page changes: a page
   up walks the lines above the view to find its top (lines_back), the
   page's lines from the page's start for its number (pg_walk), then lays
   them out; each line was walked two or three times (XT, a page up after
   an edit: line_end a tenth of it). In tables of 64 by the place. */
#define LMN 64
static struct lmemo {
  tpos s, e;
  struct st a, b;
} lmemo[LMN];
static unsigned short lm_gen, lm_pgw;
static dpos lm_wb;
static tpos lm_len;
static unsigned char lm_zn, lm_hf, lm_ok;
#ifdef WPTEST
static unsigned long n_lmemo;           /* (tools/wptest: lines found kept) */
static unsigned long n_leftskip;        /* (and letters left of the view) */
static unsigned long n_ruler;           /* (and rulers drawn) */
#endif
static tpos
line_end(tpos s, struct st *s0)
{
  struct lmemo *m;
  tpos e;
  if(!pk_in && !pp_in) {
    return line_walk(s, s0);            /* (kept for page keys and pages made ahead
                                           only: an edit changes the text, and its
                                           lines found are never asked for again) */
  }
  if(!lm_ok || lm_gen != gen_text || lm_wb != wbase || lm_len != len || lm_pgw != pgw
     || lm_zn != zn || lm_hf != hf_on) {
    unsigned char i;
    for(i = 0; i < LMN; ++i) {
      lmemo[i].s = NONE;
    }
    lm_gen = gen_text;
    lm_wb = wbase;
    lm_len = len;
    lm_pgw = pgw;
    lm_zn = zn;
    lm_hf = hf_on;
    lm_ok = 1;
  }
  m = &lmemo[(unsigned char)(s ^ (s >> 6)) & (LMN - 1)];
  if(m->s == s && st_eq(&m->a, s0)) {
#ifdef WPTEST
    {                                   /* (the same as walked) */
      struct st t = *s0;
      tpos e2 = line_walk(s, &t);
      if(e2 != m->e || !st_eq(&t, &m->b)) {
        printf("line_end: kept %u, walked %u\n", (unsigned)m->e, (unsigned)e2);
        exit(1);
      }
      ++n_lmemo;
    }
#endif
    *s0 = m->b;
    return m->e;
  }
  m->a = *s0;
  e = line_walk(s, s0);
  m->s = s;
  m->e = e;
  m->b = *s0;
  return e;
}
static tpos
line_walk(tpos s, struct st *s0)
{
  tpos p = s, sp = NONE;
  unsigned short x, o, b, right;
  unsigned char c;
  struct st st = *s0;
  unsigned char spf, spp, sps;          /* the font after the last space */
  struct fset *f;
  x = para_start(s, &st) ? st.r.indent : st.r.left;
  right = pgw - st.r.right;
  if(right < x + 16) {
    right = x + 16;
  }
  f = get_set(&st);
  b = find(s, &o);
  for(;;) {
    while(o >= blen[b]) {
      if(++b >= nblk) {
        *s0 = st;
        return len;
      }
      o = 0;
    }
#if defined(__ia16__)
    if(f != NULL) {                     /* a run of plain letters in assembly: */
      unsigned short si = (unsigned short)(unsigned long)(blk[b] + o), s0i = si;   /* up */
      unsigned short n = blen[b] - o, sg = (unsigned short)((unsigned long)blk[b] >> 16);
      unsigned short lsp = 0;           /* to a code, a tab, a field, a new line or */
      __asm__ volatile ("push %%bp\n\tpush %%es\n\tmov %%ax,%%es\n\txor %%bp,%%bp\n\t"   /* a letter */
                        "xor %%ax,%%ax\n"                  /* past the right edge; */
                        "0:\tmov %%es:(%%si),%%al\n\tcmp $32,%%al\n\tjb 9f\n\t"   /* the */
                        "jne 1f\n\tlea 1(%%si),%%bp\n"   /* last space noted */
                        "1:\txlat\n\tadd %%ax,%%dx\n\tcmp %%di,%%dx\n\tja 8f\n\t"
                        "inc %%si\n\tloop 0b\n\tjmp 9f\n"
                        "8:\tsub %%ax,%%dx\n"
                        "9:\tmov %%bp,%%ax\n\tpop %%es\n\tpop %%bp"
                        : "+S" (si), "+c" (n), "+d" (x), "=a" (lsp)
                        : "a" (sg), "b" (f->cw - 32), "D" (right)
                        : "memory", "cc");
      if(lsp > s0i && lsp <= si) {      /* (a space consumed: the line may break */
        sp = p + (lsp - s0i);           /* after it, in this formatting) */
        spf = st.fam;
        spp = st.pt;
        sps = st.sty;
      }
      p += si - s0i;
      o += si - s0i;
      if(o >= blen[b]) {
        continue;
      }
    }
#endif
    c = blk[b][o];
    if(c == '\n' || c == PB) {
      *s0 = st;
      return p + 1;
    }
    if(ISCODE(c)) {                     /* a code: no width, another font */
      tpos q = p;
      p += read_code(&b, &o, &st);
      f = get_set(&st);
      ++o;
      if(c == PIC) {                    /* a picture: as wide as it is */
        x += PIC_W;
        if(x > right && q > s) {
          *s0 = st;
          return sp != NONE ? sp : q;
        }
        sp = p;                         /* (a line may break after it) */
        spf = st.fam;
        spp = st.pt;
        sps = st.sty;
      }
      continue;
    }
    x += WID(f, c, x, &st, p);
    if(x > right && p > s) {
      if(c == ' ') {
        *s0 = st;
        return p + 1;                   /* the space stays at the end */
      }
      if(sp != NONE) {
        st.fam = spf;
        st.pt = spp;
        st.sty = sps;
        *s0 = st;
        return sp;
      }
      *s0 = st;
      return p;
    }
    if(c == ' ' || c == '\t') {
      sp = p + 1;
      spf = st.fam;
      spp = st.pt;
      sps = st.sty;
    }
    ++p;
    ++o;
  }
}
/* where the line after the one starting at s starts (NONE: no more lines;
   a line starts at len only after a new line); *s0 as line_end */
static tpos
next_start(tpos s, struct st *s0)
{
  tpos e;
  if(s == NONE || s >= len) {
    return NONE;
  }
  e = line_end(s, s0);
  if(e == len && char_at(len - 1) != '\n' && char_at(len - 1) != PB) {
    return NONE;
  }
  return e;
}
/* the height of the line from s to e with formatting *t (moved on to
   its end), its ascent in *up; *pb: the line ends with a page break */
static unsigned char
line_h(tpos s, tpos e, struct st *t, unsigned char *upp, unsigned char *pb)
{
  struct fset *f = get_set(t);
  short v0 = f ? f->h - f->base + vshift(f, t->sty) : 2;
  unsigned char up = f ? f->base - vshift(f, t->sty) : 8, h;
  unsigned char down = v0 > 0 ? v0 : 0, c;
  unsigned short b, o;
  *pb = 0;
  if(s != NONE && s < e) {
    b = find(s, &o);
    for(; s < e; ++s, ++o) {
      while(o >= blen[b]) {
        ++b;
        o = 0;
      }
#if defined(__ia16__)
      {                                 /* to the next code or page break in */
        unsigned short n = blen[b] - o; /* assembly (the letters change nothing) */
        unsigned short di = (unsigned short)(unsigned long)(blk[b] + o), d0 = di;
        if(n > e - s) {
          n = e - s;
        }
        __asm__ volatile ("push %%es\n\tmov %%ax,%%es\n"
                          "0:\tcmpb $32,%%es:(%%di)\n\tjb 9f\n\tinc %%di\n\tloop 0b\n"
                          "9:\tpop %%es"
                          : "+D" (di), "+c" (n)
                          : "a" ((unsigned short)((unsigned long)blk[b] >> 16))
                          : "memory", "cc");
        s += di - d0;
        o += di - d0;
        if(s >= e) {
          break;
        }
        if(o >= blen[b]) {
          --s;                          /* (the loop steps on: the next block) */
          --o;
          continue;
        }
      }
#endif
      c = blk[b][o];
      if(ISCODE(c)) {
        s += read_code(&b, &o, t) - 1;
        if(c == PIC) {                  /* a picture stands on the baseline */
          if(PIC_H > up) {
            up = PIC_H;
          }
        } else if((f = get_set(t)) != NULL) {
          short v = vshift(f, t->sty);
          if(f->base - v > up) up = f->base - v;
          if(f->h - f->base + v > down) down = f->h - f->base + v;
        }
      } else if(c == PB) {
        *pb = 1;
      }
    }
  }
  {
    unsigned short hh = up + down;
    if(t->r.spacing) {
      hh += (up + down) * t->r.spacing / 2;
    }
    h = hh > 255 ? 255 : (unsigned char)hh;
  }
  *upp = up;
  return h;
}
/* height and baseline of line j (ls[j] .. ls[j + 1], formatting lst[j]),
   its place on its page (a line that does not fit starts the next one,
   a gap above it showing the page's edge), and where its letters go:
   the ruler's alignment, the spaces widened when justified (not in the
   last line of a paragraph) */
static void
place(unsigned char j, unsigned char h, unsigned char up)
{
  unsigned char gap = 0;
  unsigned short pe = j ? lpy[j - 1] + lce[j - 1] : tpe, pg = j ? lpg[j - 1] : tpg;
  if((j ? lfb[j - 1] : tfb) || (pe > 0 && pe + h > pbh)) {
    lpy[j] = 0;                         /* its page: after the line above, or the next */
    lpg[j] = pg + 1;
  } else {
    lpy[j] = pe;
    lpg[j] = pg;
  }
  if(lpy[j] == 0 && lpg[j] > 1) {
    gap = GAP;
    pg_note(lpg[j], WD(ls[j]), &lst[j]);
  }
  lce[j] = h;
  lgp[j] = gap;
  lh[j] = h + gap;
  lb[j] = up + gap;
}
static void
measure(unsigned char j)
{
  tpos p = ls[j], e = ls[j + 1] == NONE ? len : ls[j + 1], last = 0;
  struct st t = lst[j];
  unsigned char first = p != NONE && para_start(p, &t);
  struct fset *f;
  unsigned char up, h, c, tabs = 0;
  unsigned short b, o, x, x0, xv, sp = 0, spv = 0, right;
  struct st t0 = t;
  h = line_h(p, e, &t, &up, &lfb[j]);
  place(j, h, up);
  t = t0;
  x0 = first ? t.r.indent : t.r.left;
  x = xv = x0;
  lx[j] = x0;
  lq[j] = 0;
  lrm[j] = 0;
  ljl[j] = 0;
  if(t.r.align == A_LEFT || p == NONE || p >= e) {
    return;                             /* left: no widths needed */
  }
  f = get_set(&t);
  b = find(p, &o);
  for(; p < e; ++p, ++o) {
    while(o >= blen[b]) {
      ++b;
      o = 0;
    }
    c = blk[b][o];
    if(ISCODE(c)) {
      tpos q = p;
      p += read_code(&b, &o, &t) - 1;
      f = get_set(&t);
      if(c == PIC) {
        x += PIC_W;
        xv = x;
        spv = sp;
        last = q;
      }
      continue;
    }
    if(c == '\n' || c == PB) {
      continue;
    }
    x += WID(f, c, x, &t, p);
    if(c == ' ') {
      ++sp;
    } else if(c == '\t') {
      tabs = 1;
    } else {
      xv = x;                           /* the last letter's end */
      spv = sp;
      last = p;
    }
  }
  right = pgw - t.r.right;
  if(!tabs && xv < right) {
    unsigned short room = right - xv;
    if(t.r.align == A_CENTER) {
      lx[j] = x0 + room / 2;
    } else if(t.r.align == A_RIGHT) {
      lx[j] = x0 + room;
    } else if(spv && e < len && char_at(e - 1) != '\n' && char_at(e - 1) != PB) {
      lq[j] = room / spv;               /* justified: a line broken by wrapping */
      lrm[j] = (unsigned char)(room % spv);
      ljl[j] = last;
    }
  }
}
/* The pages (geoWrite's page table, kept lazily as on the C64): where
   each page starts, with the formatting there, known from the first page
   on as far as the text has been laid out; a change drops the pages from
   its paragraph on, to be found again when needed. */
struct pgent {
  dpos pos;                             /* (in the document) */
  struct st st;
};
#define MAXPG 400
static struct pgent __far *pgt;         /* page n + 1 in pgt[n] */
static unsigned short npg;              /* pages known */
static void
pg_fix(void)
{
  dpos q;
  if(pdirty == DNONE) {
    return;
  }
  q = pdirty > 0 ? pdirty - 1 : 0;
  if(q > DLEN) {
    q = DLEN;
  }
  if(q >= wbase && q <= WD(len)) {      /* in the window: found a block at a time */
    tpos t = para_back((tpos)(q - wbase));   /* (a byte at a time through d_at, */
    q = WD(t);                          /* a long paragraph cost 30 ms on the XT */
  }                                     /* before a page up could start) */
  while(q > 0 && d_at(q - 1) != '\n') {
    --q;                                /* its paragraph's start */
  }
  while(npg > 1 && pgt[npg - 1].pos >= q) {  /* (a page may start at its first line) */
    --npg;
  }
  pdirty = DNONE;
}
/* page pg starts at p with formatting *st (found while laying out) */
static void
pg_note(unsigned short pg, dpos p, const struct st *st)
{
  pg_fix();
  if(!hf_on && pgt != NULL && pg == npg + 1 && pg <= MAXPG && p > pgt[npg - 1].pos) {
    pgt[npg].pos = p;
    pgt[npg].st = *st;
    ++npg;
  }
}
/* the codes from document place q up to p applied to *s (read forward) */
static void
d_fwd(struct st *s, dpos q, dpos p)
{
  unsigned char a[RLEN], k, c;
  while(q < p) {
    c = d_at(q);
    if((c == ESC || c == PIC) && q + CODE <= p && d_at(q + CODE - 1) == END) {
      if(c == ESC) {
        s->fam = d_at(q + 1) - 32;
        s->pt = d_at(q + 2) - 32;
        s->sty = d_at(q + 3) - 64;
      }
      q += CODE;
    } else if(c == RULER && q + RLEN <= p && d_at(q + RLEN - 1) == END) {
      for(k = 0; k < RLEN - 2; ++k) {
        a[k] = d_at(q + 1 + k);
      }
      ruler_get(&s->r, a);
      q += RLEN;
    } else {
      ++q;
    }
  }
}
/* the formatting in force at document place p (state_at's, through the
   whole document): from the page known last before p when it is near
   (its codes up to p read forward), else back from p until a font code
   and a ruler are found */
static struct st
d_state(dpos p)
{
  struct st s = plain;
  unsigned char font = 0, rul = 0, a[RLEN], k, c;
  unsigned short i;
  dpos q = p;
  pg_fix();
  for(i = npg; i > 1 && pgt[i - 1].pos > p; --i) ;
  if(pgt != NULL && p - pgt[i - 1].pos < 4 * BLK) {
    s = pgt[i - 1].st;
    d_fwd(&s, pgt[i - 1].pos, p);
    return s;
  }
  while(q > 0 && !(font && rul)) {
    c = d_at(--q);
    if(c == ESC && !font && q + CODE <= p && d_at(q + CODE - 1) == END) {
      s.fam = d_at(q + 1) - 32;
      s.pt = d_at(q + 2) - 32;
      s.sty = d_at(q + 3) - 64;
      font = 1;
    } else if(c == RULER && !rul && q + RLEN <= p && d_at(q + RLEN - 1) == END) {
      for(k = 0; k < RLEN - 2; ++k) {
        a[k] = d_at(q + 1 + k);
      }
      ruler_get(&s.r, a);
      rul = 1;
    }
  }
  return s;
}
/* the start of the line holding position p (p < len) */
static tpos
line_start(tpos p, struct st *s0)
{
  tpos q = p, e;
  struct st s, t;
  q = para_back(q);                     /* the paragraph's start */
  s = state_at(q);
  for(;; q = e) {
    t = s;
    e = line_end(q, &t);
    if(e > p || e == q) {
      *s0 = s;
      return q;
    }
    s = t;
  }
}
/* Pages found by laying out lines from the last page known on, until
   the line starting at document place s (or, with want, until page want
   starts): its page and its place on it. The window goes along. */
static void
pg_walk(dpos s, unsigned short want, unsigned short *pg, unsigned short *py)
{
  unsigned char top = 0;
  unsigned short i, n, y = 0;
  dpos p;
  tpos e, q;
  struct st t, t2, t3;
  unsigned char h, up, pb, pbprev = 0;
  pg_fix();
  for(i = npg; i > 1 && pgt[i - 1].pos >= s; --i) ;  /* (from the page before: the line above) */
  n = i;
  p = pgt[i - 1].pos;
  t = pgt[i - 1].st;
  w_park();
  for(;;) {
    if(pp_cut == 3 && key_now()) {
      pp_cut = 4;                       /* (a page made ahead: a key first) */
      break;
    }
    if((q = w_fwd(p)) == NONE) {
      break;                            /* (no memory for the window) */
    }
    t2 = t;
    e = next_start(q, &t2);
    t3 = t;
    para_start(q, &t3);
    h = line_h(q, e == NONE ? len : e, &t3, &up, &pb);
    if(p >= s && !want) {
      tpe = y;                          /* the line above it, for the view's top */
      tpg = n;
      tfb = pbprev;
      top = 1;
    }
    if(y > 0 && (pbprev || y + h > pbh)) {
      ++n;                              /* this line starts a page */
      y = 0;
      pg_note(n, p, &t);
      if(want && n >= want) {
        break;
      }
    }
    if(p >= s || e == NONE) {
      break;
    }
    y += h;
    pbprev = pb;
    p = WD(e);
    t = t2;
  }
  w_unpark();
  *pg = n;
  *py = y;
  (void)top;
}
/* where page n starts in the document (the last page if there are fewer) */
static dpos
page_start(unsigned short n, struct st *st)
{
  unsigned short pg, py;
  pg_fix();
  if(n > npg) {
    pg_walk(DLEN, n, &pg, &py);
  }
  if(n > npg) {
    n = npg;
  }
  if(n < 1) {
    n = 1;
  }
  *st = pgt[n - 1].st;
  return pgt[n - 1].pos;
}
/* rows y0 .. y1 - 1, pixels xa .. xb - 1 inverted (the selection) */
static unsigned short x_of(unsigned char j, tpos p, struct st *s);
static void
invert(unsigned short y0, unsigned short y1, unsigned short xa0, unsigned short xb0)
{
  unsigned char ba, bb, ma, mb, i;
  unsigned char __far *q;
  short sa = SX(xa0), sb = SX(xb0);
  unsigned short xa = sa < 0 ? 0 : sa, xb = sb < 0 ? 0 : sb;
  if(xb > pw) {
    xb = pw;
  }
  if(xa >= xb) {
    return;
  }
  ba = xa >> 3;
  bb = (xb - 1) >> 3;
  ma = 0xff >> (xa & 7);
  mb = 0xff << (7 - ((xb - 1) & 7));
  for(q = bm + y0 * wc; y0 < y1; ++y0, q += wc) {
    if(ba == bb) {
      q[ba] ^= ma & mb;
    } else {
      q[ba] ^= ma;
      for(i = ba + 1; i < bb; ++i) {
        q[i] ^= 0xff;
      }
      q[bb] ^= mb;
    }
    if(ink[y0] < bb + 1) {
      ink[y0] = bb + 1;
    }
  }
}
/* picture pic_n drawn with its top left corner at x, y (rows above y0
   not: they belong to the line above); hidden, its frame */
static unsigned char pv_d, pv_dx;      /* the preview's shrinking, while it draws */
static void
pic_draw(unsigned short x, unsigned short y, unsigned short y0)
{
  struct pic *q = &pics[pic_n];
  unsigned short r, i, bw = (q->w + 7) >> 3;
  unsigned char __far *row = q->bits;
  for(r = 0; r < q->h; ++r, row += bw) {
    if(y + r < y0 || (pv_d > 1 && (y + r) % pv_d)) {
      continue;                         /* (shrunk: one row of d, one pixel of dx, */
    }                                   /* so that greys stay grey) */
    if(pic_hide) {
      if(r == 0 || r == q->h - 1) {
        hline(x, y + r, q->w);
      } else {
        hline(x, y + r, 1);
        hline(x + q->w - 1, y + r, 1);
      }
      continue;
    }
    for(i = 0; i < bw; ++i) {
      unsigned char m = 0xff, k;
      short px = SX(x + (i << 3));
      if(pv_dx > 1) {
        for(k = 0, m = 0; k < 8; ++k) {
          if((x + (i << 3) + k) % pv_dx == 0) {
            m |= 0x80 >> k;
          }
        }
      }
      if(zn == 8) {                     /* the wide view: each pixel twice */
        put8(px, y + r, dbl4[(row[i] & m) >> 4]);
        put8(px + 8, y + r, dbl4[(row[i] & m) & 15]);
      } else if(zn == 5) {              /* 1.25: each pixel on its one or two */
        unsigned char b = row[i] & m;
        for(k = 0; k < 8; ++k) {
          if(b & (0x80 >> k)) {
            short a = SX(x + (i << 3) + k), e = SX(x + (i << 3) + k + 1);
            do {
              put8(a, y + r, 0x80);
            } while(++a < e);
          }
        }
      } else {
        put8(px, y + r, row[i] & m);
      }
    }
  }
}
#if defined(__ia16__)
/* The plain letters of a run drawn straight from draw_span: what glyph
   and glyph1 work out for every letter (the strip, the rows' places)
   worked out once for a font, a style and a row, the rows each letter
   holds ink in taken from its trims, the canvas rows' ink raised once at
   the end (as far as the run's letters go: a bound). Anything else (a
   letter not met yet, one cut by the view, wider than two bytes, italic,
   bold made, outlined, rows outside the canvas) goes through glyph. */
static struct fset *gf;
static unsigned char gsty, gok, gr0 = 255, gr1, glast;
static unsigned char g_rlo __attribute__((used)), g_rhi __attribute__((used));   /* (the font's rows inside the view) */
static short gtop;
static unsigned short gsoff, gdoff, growS[64], growD[64];
static struct fset *grf;
static unsigned short grst;
static unsigned char grwc, grh;
/* each letter of the font in use, near at hand: its place in the strip,
   its width (255: not looked at yet), its rows with ink */
static unsigned char __far *gis;        /* (the strip the places are in) */
static unsigned short __far *gio;       /* (and its table of places) */
static unsigned short gio_o[224];       /* (separate arrays: indexed without */
static unsigned char giw[224], git0[224], git1[224];   /* a multiply) */

#if defined(__ia16__)
/* Each letter's rows copied once, as the run draws them most: a word a row,
   the letter's 8 columns (of up to four groups of 8) in its high byte from
   bit 15 down. The run's rows then are a load, a shift and two ors, through
   an unrolled list of rows entered by its count, with no mask, no swap of
   the bytes and no loop (XT, a 72-letter line: 62 -> 43 ms, meas/cgab/gb.c).
   Two fonts kept, made a letter at a time when one is first drawn: the
   block's first 224 words are the letters' places in it (bit 0: not made). */
#define GCS 2
static struct gcs {
  struct fset *f;
  unsigned char __far *strip;
  unsigned short __far *ot;
  unsigned char h, zn;
  unsigned short __far *blk;
  unsigned short size, used;
} gcs[GCS];
static unsigned short g_cseg __attribute__((used)), g_coff __attribute__((used)), gc_clock;

static unsigned short __far *gcb;       /* the block in use (NULL: none) */
static void
gc_flush(void)
{
  unsigned char i;
  for(i = 0; i < GCS; ++i) {
    gcs[i].f = NULL;
  }
  gcb = NULL;
  g_cseg = 0;
}
static unsigned char
gc_release(void)
{
  unsigned char i, r = 0;
  for(i = 0; i < GCS; ++i) {
    if(gcs[i].blk != NULL) {
      fmemfree(gcs[i].blk);
      gcs[i].blk = NULL;
      gcs[i].f = NULL;
      r = 1;
    }
  }
  gcb = NULL;
  g_cseg = 0;
  return r;
}
/* the block for the font in use (gif, gis, gio, rows h): found, or made
   empty in the least used place; none if memory is short */
FARS static void
gc_pick(unsigned char h) __far
{
  unsigned char i, k;
  struct gcs *g = NULL;
  unsigned short sz, w;
  gcb = NULL;
  g_cseg = 0;
  ++gc_clock;
  for(i = 0; i < GCS; ++i) {
    if(gcs[i].f == gif && gcs[i].strip == gis && gcs[i].ot == gio && gcs[i].h == h
       && gcs[i].zn == zn && gcs[i].blk != NULL) {
      g = &gcs[i];
      break;
    }
  }
  if(g == NULL) {
    for(i = 0; i < GCS; ++i) {
      if(g == NULL || gcs[i].blk == NULL && g->blk != NULL
         || (gcs[i].blk == NULL) == (g->blk == NULL) && gcs[i].used < g->used) {
        g = &gcs[i];
      }
    }
    for(k = 0, sz = 224 * 2; k < 224; ++k) {
      w = gio[k + 1] - gio[k];
      if(w <= 32) {
        sz += ((w + 7) >> 3) * h * 2;
      }
    }
    if(g->blk != NULL && g->size < sz) {
      fmemfree(g->blk);
      g->blk = NULL;
    }
    g->f = NULL;
    if(g->blk == NULL) {
      if(wf.fd >= 0 || (g->blk = fmemalloc(sz)) == NULL) {
        return;
      }
      if(!spare()) {                    /* (the text comes first) */
        fmemfree(g->blk);
        g->blk = NULL;
        return;
      }
      g->size = sz;
    }
    for(k = 0, sz = 224; k < 224; ++k) {   /* (each letter's place, bit 0: */
      g->blk[k] = sz * 2 + 1;           /* not made yet) */
      w = gio[k + 1] - gio[k];
      if(w <= 32) {
        sz += ((w + 7) >> 3) * h;
      }
    }
    g->f = gif;
    g->strip = gis;
    g->ot = gio;
    g->h = h;
    g->zn = zn;
  }
  g->used = gc_clock;
  gcb = g->blk;
  g_cseg = (unsigned short)((unsigned long)gcb >> 16);
  g_coff = (unsigned short)(unsigned long)gcb;
}
/* letter c's rows put in the block (its strip at g_sseg:gsoff, rows growS) */
FARS static void
gc_make(unsigned char c, unsigned short top) __far
{
  unsigned short o = gio_o[c], w = gio[c + 1] - gio[c];
  unsigned short __far *d;
  unsigned char __far *sp = (unsigned char __far *)(((unsigned long)g_sseg << 16) | gsoff);
  unsigned char j, r, ss = o & 7, m;
  if(gcb == NULL || !(gcb[c] & 1) || w > 32) {
    return;
  }
  d = gcb + (gcb[c] >> 1);
  for(j = 0; j < (w + 7) >> 3; ++j) {
    m = (unsigned char)(0xff00u >> (w - 8 * j >= 8 ? 8 : w - 8 * j));
    for(r = 0; r < grh; ++r) {
      unsigned char __far *q = sp + growS[r] + (o >> 3) + j;
      unsigned short v = ((unsigned short)q[0] << 8 | q[1]) << ss;
      *d++ = (unsigned short)((v >> 8) & m) << 8;
    }
  }
  gcb[c] &= ~1;
  (void)top;
}
#endif
static void
gctx_off(void)
{
  unsigned char r;
  if(gok == 1) {
    for(r = gr0; r < gr1; ++r) {
      if(ink[gtop + r] < glast) {
        ink[gtop + r] = glast;
      }
    }
  }
  gr0 = 255;
  gr1 = glast = 0;
  gf = NULL;
  gok = 0;
}
static unsigned char
fast_glyph(struct fset *f, unsigned char sty, unsigned short x, short top, unsigned char c)
{
  unsigned short o, soff, doff;
  unsigned char e, w, t0, t1;
  short px;
  if(f != gf || sty != gsty || top != gtop) {
    unsigned char __far *strip = NULL;
    unsigned short __far *ot = NULL;
    unsigned short stride = 0;
    unsigned char sz = 0, r;
    gctx_off();
    gf = f;
    gsty = sty;
    gtop = top;
    gok = 2;
    /* a line cut by the top or the bottom of the view: its rows outside
       left out (g_rlo .. g_rhi), no longer every letter the slow way (XT,
       a page up: some 200 letters, the last line of each page made) */
    g_rlo = top < 0 ? (unsigned char)(top < -64 ? 64 : -top) : 0;
    g_rhi = top + f->h > (short)ph ? (unsigned char)((short)ph - top < 0 ? 0 : (short)ph - top) : f->h;
    if(!(sty & S_ITALIC) && !f->synth && !f->outl && g_rlo < g_rhi
       && f->h <= 64 && (zn == 4 || zn == 5 || zn == 8)) {
      if((zn == 5 || (zn == 8 && !f->fx)) && get_s5(f)) {
        ot = f->o5;
        strip = f->s5;
        stride = f->stride5;
        sz = zn;
      } else if(get_strip(f)) {
        ot = f->offs;
        strip = f->strip;
        stride = f->stride;
        sz = f->fx ? 8 : 4;
      }
      if(sz == zn) {
        if(f != gif || strip != gis || ot != gio) {   /* another font (or its strip made
                                           again: the offsets may come back elsewhere,
                                           the old ones freed): its letters looked at anew */
          unsigned char __far *t = (unsigned char __far *)(ot + 225);
          unsigned char k;
          for(k = 0; k < 224; ++k, t += 2) {
            gio_o[k] = ot[k];
            giw[k] = t[0] == 255 ? 255 : ot[k + 1] - ot[k] > 32 ? 254 : (unsigned char)(ot[k + 1] - ot[k]);
            git0[k] = t[0];
            git1[k] = t[1];
          }
          gif = f;
          gis = strip;
          gio = ot;
          gc_pick(f->h);
        }
        g_sseg = (unsigned short)((unsigned long)strip >> 16);
        g_dseg = (unsigned short)((unsigned long)bm >> 16);
        gsoff = (unsigned short)(unsigned long)strip;
        gdoff = (unsigned short)(unsigned long)bm + (unsigned short)top * wc;
        g_stride = stride;
        g_wc = wc;
        if(f != grf || stride != grst || wc != grwc || f->h != grh) {
          grf = f;                      /* (the rows' places: the same for */
          grst = stride;                /* every line of the font) */
          grwc = wc;
          grh = f->h;
          for(r = 0, o = soff = 0; r < f->h; ++r, o += stride, soff += wc) {
            growS[r] = o;
            growD[r] = soff;
          }
        }
        gok = 1;
      }
    }
  }
  if(gok != 1) {
    return 0;
  }
  c -= 32;
  w = giw[c];
  if(w == 255) {                        /* its trims found since (by glyph1)? */
    unsigned char __far *t = (unsigned char __far *)(gio + 225) + 2 * c;
    if(t[0] == 255) {
      return 0;
    }
    w = gio[c + 1] - gio[c] > 32 ? 254 : (unsigned char)(gio[c + 1] - gio[c]);
    giw[c] = w;
    git0[c] = t[0];
    git1[c] = t[1];
  }
  if(w == 254) {
    return 0;                           /* (wider than four bytes) */
  }
  t0 = git0[c] < g_rlo ? g_rlo : git0[c];
  t1 = git1[c] > g_rhi ? g_rhi : git1[c];
  if(t0 >= t1) {
    return 1;                           /* (no ink, or none in the view) */
  }
  px = (short)x - (short)hx;
  px = zn == 4 ? px : zn == 8 ? px << 1 : px + (px >> 2);
  e = (unsigned char)((px >> 3) + ((w + 7) >> 3) + 1);
  if(px < 0 || w == 0) {
    return 0;
  }
  if((px >> 3) + ((w + 7) >> 3) + 1 > wc) {
    if((px >> 3) >= wc) {
      return 1;                         /* (past the right edge) */
    }
    w = (unsigned char)((wc << 3) - px < w ? (wc << 3) - px : w);   /* (cut at the edge: */
    e = wc;                             /* its columns past it left out, so */
  }                                     /* nothing is written past the row) */
  if(gcb != NULL && (gcb[c] & 1)) {
    gc_make(c, 0);                      /* (the run takes it from now on) */
  }
  o = gio_o[c];
  soff = gsoff + (o >> 3) + growS[t0];
  doff = gdoff + growD[t0] + (px >> 3);
  for(;;) {                             /* (8 columns at a time: in the */
    glyph_cols(soff, doff, o & 7, px & 7, w > 8 ? 8 : w, t1 - t0);
    if(w <= 8) {                        /* wide view most capitals and some */
      break;                            /* small letters are past 16) */
    }
    w -= 8;
    ++soff;
    ++doff;
  }
  if(e > glast) {
    glast = e;
  }
  if(t0 < gr0) {
    gr0 = t0;
  }
  if(t1 > gr1) {
    gr1 = t1;
  }
  return 1;
}
/* A run of plain letters drawn in one loop of assembly, as the text
   routines of GEOS and Windows do it: from the text at g_tseg:g_tp up to
   g_te, x at g_x, the font's tables of fast_glyph (its context already
   set by a letter before). It stops at anything else (a code, a field, a
   letter not looked at yet or wider than four bytes, one cut by the view),
   left to draw_span; g_tp and g_x say how far it went. In C the same
   letters cost a call each and their tests (the profile of a page drawn:
   fast_glyph and draw_span above the rows' own loop) */
static unsigned short g_tp __attribute__((used)), g_te __attribute__((used)),
                      g_tseg __attribute__((used)), g_x __attribute__((used)),
                      g_k __attribute__((used));
static unsigned char *g_cw __attribute__((used));
static unsigned char g_n __attribute__((used)), g_w __attribute__((used)),
                     g_ss __attribute__((used)), g_sd __attribute__((used));
extern void wp_glyph_run(void);
#define GR_ROW "\tlodsw\n\tshr %cl,%ax\n\tor %ah,%es:(%di)\n\tor %al,%es:1(%di)\n\tadd %dx,%di\n"
#define GR_R4 GR_ROW GR_ROW GR_ROW GR_ROW
#define GR_R16 GR_R4 GR_R4 GR_R4 GR_R4
__asm__ (
  "\t.pushsection .text\n"
  "\t.global wp_glyph_run\n"
  "wp_glyph_run:\n"
  "\tpush %bp\n\tpush %si\n\tpush %di\n\tpush %es\n"
  "gr_next:\n"
  "\tmov g_tp,%si\n"
  "\tcmp g_te,%si\n"
  "\tjb 1f\n"
  "\tjmp gr_end\n"
  "1:\tmov g_tseg,%es\n"
  "\tmov %es:(%si),%al\n"
  "\tcmp $32,%al\n"
  "\tjae 1f\n"
  "\tjmp gr_end\n"                      /* (a code, a field: to draw_span) */
  "1:\txor %ah,%ah\n"
  "\tsub $32,%al\n"
  "\tmov %ax,%bx\n"
  "\tmov g_cw,%di\n"
  "\tmov (%bx,%di),%cl\n"
  "\txor %ch,%ch\n"                     /* (cx: its width, points) */
  "\tor %bx,%bx\n"
  "\tjz gr_skip\n"                      /* (a space: moved past) */
  "\tmov giw(%bx),%dl\n"
  "\tcmp $254,%dl\n"
  "\tjb 1f\n"
  "\tjmp gr_end\n"
  "1:\tmov git0(%bx),%dh\n"          /* (its rows, inside the view's) */
  "\tcmp g_rlo,%dh\n\tjae 4f\n\tmov g_rlo,%dh\n"
  "4:\tmov git1(%bx),%al\n"
  "\tcmp g_rhi,%al\n\tjbe 5f\n\tmov g_rhi,%al\n"
  "5:\tcmp %al,%dh\n"
  "\tjb gr_ink\n"
  "gr_skip:\n"                          /* (no ink: moved past) */
  "\tinc %si\n\tmov %si,g_tp\n"
  "\tadd %cx,g_x\n"
  "\tjmp gr_next\n"
  "gr_ink:\n"
  "\tcmpw $0,g_cseg\n"                /* (rows copied: this letter's made? */
  "\tje 6f\n"                          /* if not, drawn by C, which makes them) */
  "\tmov g_cseg,%es\n"
  "\tmov %bx,%di\n\tshl %di\n\tadd g_coff,%di\n"
  "\ttestb $1,%es:(%di)\n"
  "\tjz 6f\n"
  "\tjmp gr_end\n"
  "6:\tmov g_x,%ax\n"
  "\tsub hx,%ax\n"
  "\tjae 1f\n"
  "\tjmp gr_end\n"                      /* (left of the view) */
  "1:\tcmpb $4,zn\n"
  "\tje 3f\n"
  "\tcmpb $8,zn\n"
  "\tjne 2f\n"
  "\tshl %ax\n"
  "\tjmp 3f\n"
  "2:\tmov %ax,%di\n\tshr %di\n\tshr %di\n\tadd %di,%ax\n"
  "3:\tor %dl,%dl\n"
  "\tjnz 1f\n"
  "\tjmp gr_end\n"
  "1:\tmov %cx,g_k\n"
  "\tmov %ax,%di\n\tshr %di\n\tshr %di\n\tshr %di\n"   /* (di: its byte) */
  "\tmov %dl,%cl\n\txor %ch,%ch\n\tadd $7,%cx\n"
  "\tshr %cx\n\tshr %cx\n\tshr %cx\n\tadd %di,%cx\n\tinc %cx\n"
  "\tor %ch,%ch\n"
  "\tjnz 1f\n"
  "\tcmp wc,%cl\n"
  "\tjbe 2f\n"
  "1:\tjmp gr_end\n"                    /* (past the right edge) */
  "2:\tinc %si\n\tmov %si,g_tp\n"       /* (taken: drawn) */
  "\tmov g_k,%si\n\tadd %si,g_x\n"
  "\tcmp %cl,glast\n\tjae 1f\n\tmov %cl,glast\n"
  "1:\tcmp %dh,gr0\n\tjbe 1f\n\tmov %dh,gr0\n"
  "1:\tmov git1(%bx),%cl\n"
  "\tcmp g_rhi,%cl\n\tjbe 4f\n\tmov g_rhi,%cl\n"
  "4:\tcmp %cl,gr1\n\tjae 1f\n\tmov %cl,gr1\n"
  "1:\tsub %dh,%cl\n\tmov %cl,g_n\n"
  "\tmov %dl,g_w\n"
  "\tand $7,%al\n\tmov %al,g_sd\n"
  "\tshl %bx\n"
  "\tcmpw $0,g_cseg\n"
  "\tje 6f\n"
  "\tjmp gr_copied\n"
  "6:\tmov gio_o(%bx),%si\n"
  "\tmov %si,%ax\n\tand $7,%al\n\tmov %al,g_ss\n"
  "\tshr %si\n\tshr %si\n\tshr %si\n"
  "\tadd gsoff,%si\n"
  "\tmov %dh,%bl\n\txor %bh,%bh\n\tshl %bx\n"
  "\tadd growS(%bx),%si\n"
  "\tadd gdoff,%di\n"
  "\tadd growD(%bx),%di\n"
  "\tmov g_w,%dl\n"
  "\tcmp $8,%dl\n\tjbe 1f\n\tmov $8,%dl\n"
  "1:\tcall gr_cols\n"
  "\tmov g_w,%dl\n"
  "\tsub $8,%dl\n"
  "\tja 1f\n"
  "\tjmp gr_next\n"
  "1:\tmov %dl,g_w\n"                  /* (8 columns more) */
  "\tinc %si\n\tinc %di\n"
  "\tcmp $8,%dl\n\tjbe 2f\n\tmov $8,%dl\n"
  "2:\tcall gr_cols\n"
  "\tmov g_w,%dl\n"
  "\tsub $8,%dl\n"
  "\tja 1b\n"
  "\tjmp gr_next\n"
  /* from the rows copied: si the letter's place in the block, then its row
     t0; the rows g_n drawn by entering the unrolled list g_n blocks from its
     end, a group of 8 columns at a time (bp: from one group's next row to
     the following group's row t0) */
  "gr_copied:\n"
  "\tmov g_cseg,%es\n"
  "\tmov g_coff,%si\n"
  "\tadd %es:(%bx,%si),%si\n"
  "\tmov %dh,%bl\n\txor %bh,%bh\n\tshl %bx\n"
  "\tadd %bx,%si\n"
  "\tadd gdoff,%di\n"
  "\tadd growD(%bx),%di\n"
  "\tmov g_n,%al\n\txor %ah,%ah\n"
  "\tmov grh,%bl\n\txor %bh,%bh\n\tsub %ax,%bx\n\tshl %bx\n\tmov %bx,%bp\n"
  "\tshl %ax\n\tshl %ax\n\tmov %ax,%bx\n\tshl %ax\n\tadd %ax,%bx\n"   /* (12 bytes a row) */
  "\tcall 7f\n"                         /* (the list's end from where the code */
  "7:\tpop %ax\n"                      /* runs: the module's code addresses */
  "\tadd $gr_rows_end-7b,%ax\n"        /* are not moved by the loader) */
  "\tsub %bx,%ax\n\tmov %ax,%bx\n"
  "\tmov g_w,%ch\n\tadd $7,%ch\n\tshr %ch\n\tshr %ch\n\tshr %ch\n"
  "\tmov g_sd,%cl\n"
  "\tmov g_wc,%dx\n"
  "\tmov g_dseg,%es\n"
  "\tmov g_cseg,%ax\n"
  "\tmov %ax,%ds\n"
  "1:\tpush %di\n\tcall *%bx\n\tpop %di\n"
  "\tdec %ch\n\tjz 2f\n"
  "\tadd %bp,%si\n\tinc %di\n\tjmp 1b\n"
  "2:\tpush %ss\n\tpop %ds\n"
  "\tjmp gr_next\n"
  "gr_end:\n"
  "\tpop %es\n\tpop %di\n\tpop %si\n\tpop %bp\n"
  "\tret\n"
  "gr_rows:\n"
  GR_R16 GR_R16 GR_R16 GR_R16
  "gr_rows_end:\n"
  "\tret\n"
  /* up to 8 columns (dl) of the rows g_n: the strip's word at si masked
     from bit g_ss, moved to bit g_sd, or-ed at di; si, di kept */
  "gr_cols:\n"
  "\tpush %si\n\tpush %di\n"
  "\tmov g_ss,%cl\n"
  "\tmov $0xffff,%bx\n\tshr %cl,%bx\n"
  "\tadd %dl,%cl\n"
  "\tmov $0xffff,%ax\n\tshr %cl,%ax\n\tnot %ax\n\tand %ax,%bx\n"
  "\tmov g_sd,%cl\n"
  "\tsub g_ss,%cl\n"
  "\tmov g_n,%ch\n"
  "\tmov g_wc,%dx\n"
  "\tmov g_stride,%bp\n"
  "\tmov g_dseg,%es\n"
  "\tmov g_sseg,%ax\n"
  "\tjb gr_left\n"
  "\tmov %ax,%ds\n"
  "0:\tmov (%si),%ax\n\txchg %al,%ah\n\tand %bx,%ax\n\tjz 1f\n"
  "\tshr %cl,%ax\n\tor %ah,%es:(%di)\n\tor %al,%es:1(%di)\n"
  "1:\tadd %bp,%si\n\tadd %dx,%di\n\tdec %ch\n\tjnz 0b\n"
  "\tjmp 2f\n"
  "gr_left:\n"
  "\tneg %cl\n"
  "\tmov %ax,%ds\n"
  "0:\tmov (%si),%ax\n\txchg %al,%ah\n\tand %bx,%ax\n\tjz 1f\n"
  "\tshl %cl,%ax\n\tor %ah,%es:(%di)\n\tor %al,%es:1(%di)\n"
  "1:\tadd %bp,%si\n\tadd %dx,%di\n\tdec %ch\n\tjnz 0b\n"
  "2:\tpush %ss\n\tpop %ds\n"
  "\tpop %di\n\tpop %si\n"
  "\tret\n"
  "\t.popsection\n"
);
#define GCTX_OFF() gctx_off()
#define FAST_GLYPH(f, sty, x, top, c) fast_glyph(f, sty, x, top, c)
#else
#define GCTX_OFF()
#define FAST_GLYPH(f, sty, x, top, c) 0
#endif
/* the letters and underlines of line j from p to e put, from x with
   formatting s there (justified spaces counted from the line's start) */
static void
draw_span(unsigned char j, tpos p, tpos e, unsigned short x, const struct st *sp)
{
  unsigned short y0 = ly[j], o, b, k, tt = 0;
  unsigned short xend = hx + (unsigned short)(((unsigned long)pw << 2) / zn);
  unsigned char c, nsp = 0, tsty = 0;
  struct fset *tf = NULL;
  struct st s = *sp;
  struct fset *f;
  f = get_set(&s);
  GCTX_OFF();
  if(p != NONE && p < len) {
    b = find(p, &o);
    while(p < e) {
      if(pp_cut == 1 && ctk_arch_keyavail()) {
        pp_cut = 2;                     /* (made again from its start later) */
        break;
      }
      if(x >= xend) {                   /* past the view's right edge: nothing more
                                           to see (in the wide view every line runs
                                           past it; its letters went the slow way to
                                           draw nothing, 7 or so a line) */
        break;
      }
      while(o >= blen[b]) {
        ++b;
        o = 0;
      }
      c = blk[b][o];
      if(ISCODE(c)) {
        p += read_code(&b, &o, &s);
        f = get_set(&s);
        tf = NULL;                      /* (a set's place may hold another font now) */
        GCTX_OFF();
        ++o;
        if(c == PIC && PIC_W) {
          pic_draw(x, y0 + lb[j] - PIC_H, y0);
          x += PIC_W;
        }
        continue;
      }
#if defined(__ia16__)
      if(c >= ' ' && gok == 1 && f == gf && f == tf && s.sty == gsty && s.sty == tsty
         && (short)tt == gtop && !(s.sty & S_UNDER) && p >= ljl[j] && x >= hx) {
        unsigned short n = blen[b] - o, t0;   /* (the letters after the first, */
        if(n > e - p) {                 /* in one go; a page made ahead asks */
          n = e - p;                    /* for keys every few) */
        }
        if(pp_cut == 1 && n > 8) {
          n = 8;
        }
        g_tseg = (unsigned short)((unsigned long)blk[b] >> 16);
        t0 = g_tp = (unsigned short)(unsigned long)blk[b] + o;
        g_te = t0 + n;
        g_x = x;
        g_cw = f->cw;
        wp_glyph_run();
        if((n = g_tp - t0) != 0) {
          x = g_x;
          p += n;
          o += n;
          continue;
        }
      }
#endif
      k = WID(f, c, x, &s, p);
      if(c == ' ' && p < ljl[j]) {      /* justified */
        k += lq[j] + (nsp++ < lrm[j]);
      }
      if(f != NULL && (c >= 32 || ISFIELD(c))) {
        unsigned short top;
        if(f != tf || s.sty != tsty) {  /* (worked out again only when they change) */
          tf = f;
          tsty = s.sty;
          tt = y0 + lb[j] - f->base + vshift(f, s.sty);
        }
        top = tt;
        if(ISFIELD(c)) {
          const char *q = fld_text(c);
          unsigned short xx = x;
          GCTX_OFF();
          for(; *q; ++q) {
            glyph(f, s.sty, xx, top, *q);
            xx += cwidth(f, *q);
          }
        } else if(c > ' ' && x + 64 <= hx) {
          /* left of the view, all of it (the widest letter, 24 points,
             slanted and outlined, is well under 64 points): nothing to
             draw. It went the slow way to draw nothing, most of each line
             of a view moved sideways (XT: End to a line's end past the
             view, 1.6 s) */
#ifdef WPTEST
          {                             /* (drawn anyway: it must change nothing) */
            unsigned long h0 = 0, h1 = 0;
            unsigned short yy, xx, y0 = top, y1 = top + f->h > ph ? ph : top + f->h;
            for(yy = y0; yy < y1; ++yy) for(xx = 0; xx < wc; ++xx) h0 = h0 * 31 + bm[yy * wc + xx];
            GCTX_OFF();
            glyph(f, s.sty, x, top, c);
            for(yy = y0; yy < y1; ++yy) for(xx = 0; xx < wc; ++xx) h1 = h1 * 31 + bm[yy * wc + xx];
            if(h0 != h1) {
              printf("a letter left of the view drew: x %u hx %u c %u\n", x, hx, c);
              exit(1);
            }
            ++n_leftskip;
          }
#endif
        } else if(c > ' ' && !FAST_GLYPH(f, s.sty, x, (short)top, c)) {
          GCTX_OFF();                   /* (glyph may move the strips) */
          glyph(f, s.sty, x, top, c);
        }
        if(s.sty & S_UNDER) {
          hline(x, top + f->under, k);
        }
      }
      x += k;
      ++p;
      ++o;
    }
  }
  GCTX_OFF();
}
/* line j drawn again: its rows cleared, its letters and underlines put */
static void
draw_line(unsigned char j)
{
  tpos e;
  unsigned short y0 = ly[j], y1 = ly[j] + lh[j], y;
  unsigned char old = 0, now = 0;
  if(y1 > ph) {
    y1 = ph;
  }
  if(y0 >= y1) {
    return;
  }
  if(j == curl && cur_on) {
    cur_on = 0;                         /* cleared with the rows */
  }
  /* each row wiped only as far as it holds ink (the cursor's bar counted) */
  {
    unsigned char __far *q = bm + y0 * wc;
    for(y = y0; y < y1; ++y, q += wc) {
      if(ink[y]) {
        if(ink[y] > old) {
          old = ink[y];
        }
        fzero(q, ink[y]);
        ink[y] = 0;
      }
    }
  }
  e = ls[j + 1] == NONE ? len : ls[j + 1];
  draw_span(j, ls[j], e, lx[j], &lst[j]);
  if(lgp[j] && y0 + lgp[j] / 2 < y1) {  /* a new page: a dashed line in the gap */
    unsigned char __far *q = bm + (y0 + lgp[j] / 2) * wc;
    short e = SX(pgw);
    unsigned char i, n = e <= 0 ? 0 : e >= (short)pw ? wc : (unsigned char)((e + 7) >> 3);
    for(i = 0; i < n; ++i) {
      q[i] |= 0xcc;
    }
    if(ink[y0 + lgp[j] / 2] < n) {
      ink[y0 + lgp[j] / 2] = n;
    }
  }
  if(sel != NONE && sel != cur) {        /* the selected part shown inverted */
    tpos a = sel < cur ? sel : cur, b = sel < cur ? cur : sel;
    e = ls[j + 1] == NONE ? len : ls[j + 1];
    if(a < e && b > ls[j]) {
      unsigned short xa = a <= ls[j] ? lx[j] : x_of(j, a, NULL);
      unsigned short xb = x_of(j, b < e ? b : e, NULL);
      if(b >= e && ls[j + 1] != NONE) {
        xb += 4;                        /* on into the next line */
      }
      invert(y0, y1, xa, xb);
    }
  }
  for(y = y0; y < y1; ++y) {
    if(ink[y] > now) {
      now = ink[y];
    }
  }
  dirty_px(y0, y1, 0, old > now ? old : now);
}
/* where a layout after a change in line r starts: the line before it
   (it may take a word back), and further up while lines were cut inside
   a word too long for them, which a shorter word lets go back up */
static unsigned char
back_from(unsigned char r)
{
  unsigned char j = r > 0 ? r - 1 : 0, c;
  while(j > 0 && ls[j + 1] != NONE && ls[j + 1] > 0) {
    c = char_at(ls[j + 1] - 1);
    if(c == ' ' || c == '\n' || c == '\t') {
      break;                            /* line j + 1 starts a word */
    }
    --j;
  }
  return j;
}
/* the lines from row r down laid out again; the rows from "first" to
   "last" changed in any case; stops at a line past "last" that ends and
   is placed as before */
static unsigned char same_row = 255;   /* a line known not to change */
static unsigned char lay_now;           /* (draw_all: each line shown when drawn) */
/* the rows from top down wiped: no text there */
static void
clear_below(unsigned short top)
{
  unsigned short y;
  unsigned char old = 0;
  unsigned char __far *q = bm + top * wc;
  for(y = top; y < ph; ++y, q += wc) {
    if(ink[y]) {
      if(ink[y] > old) {
        old = ink[y];
      }
      fzero(q, ink[y]);
      ink[y] = 0;
    }
  }
  if(old) {
    dirty_px(top, ph, 0, old);
  }
}
/* A line's look, apart from its place: what it draws depends on these
   (its start and formatting, height, baseline, x, the spaces widened,
   the page's gap and number); two lines with the same start and sum are
   drawn the same, so one moved up or down needs only its pixels moved */
static unsigned short
line_sum(unsigned char j)
{
  /* (h * 33 by a shift: a multiplication costs some 120 cycles on the
     8088, and this sum is taken of every line of a layout) */
#define SUM(v) (h = (h << 5) + h + (v))
  const unsigned char *q = (const unsigned char *)&lst[j];
  unsigned short h = 5381, i;
  for(i = 0; i + 1 < sizeof(struct st); i += 2) {
    SUM(q[i] | (q[i + 1] << 8));
  }
  if(sizeof(struct st) & 1) {
    SUM(q[sizeof(struct st) - 1]);
  }
  SUM(lh[j]);
  SUM(lb[j]);
  SUM(lx[j]);
  SUM(lq[j]);
  SUM(lrm[j]);
  SUM(ljl[j] ? ljl[j] - ls[j] : 0xffff);
  SUM(lgp[j]);
  SUM(lce[j]);
  SUM(lfb[j]);
  SUM(lpg[j]);
#undef SUM
  return h;
}
/* the view before a layout: each line's start, top, height and sum */
static tpos ols[MAXL + 1];
static unsigned short oly[MAXL + 1], osum[MAXL + 1];
static unsigned char olh[MAXL + 1], onv;
static unsigned char need[MAXL + 1];    /* lines to draw */
/* and what measuring each line found that does not hang on its page, kept
   in far memory: a line that only moved (one joined above it, or split)
   is taken from there instead of measured again */
struct oline {
  struct st st;                         /* its formatting at the start */
  unsigned char ce, up, fb, rm, lb, gp;
  unsigned short x, q;
  tpos jl;                              /* (from its start) */
};
static struct oline __far *ol;
static tpos lo_ok = NONE;               /* lines starting from here on (and past the
                                           lines changed) may be taken from ol */
/* lo_eq: a line starting at lo_ok too (a new line typed or taken out at a
   paragraph's start: the text after it a paragraph's first as before);
   ol_dead: the old line that went with it, its place never matched */
static unsigned char lo_eq, ol_dead = 255;
/* an old line (from row r on, before this layout) starting where line j
   now starts, with the same formatting, its end known: 255 if none. Its
   text is the same (it starts past lo_ok, after the line that changed) */
static unsigned char
old_line(unsigned char r, unsigned char j)
{
  unsigned char k;
  struct st t;
  if(ol == NULL || ls[j] == NONE || ls[j] < lo_ok || (ls[j] == lo_ok && !lo_eq)) {
    return 255;
  }
  for(k = r; k + 1 < onv; ++k) {
    if(ols[k] == ls[j] && ols[k + 1] != NONE) {
      fcopy(&t, &ol[k].st, sizeof t);
      return st_eq(&t, &lst[j]) ? k : 255;
    }
  }
  return 255;
}
/* line j measured as old line k was: only its place on its page found again */
static void
measure_as(unsigned char j, unsigned char k)
{
  struct oline o;
  fcopy(&o, ol + k, sizeof o);
  lfb[j] = o.fb;
  place(j, o.ce, o.up);
  lx[j] = o.x;
  lq[j] = o.q;
  lrm[j] = o.rm;
  ljl[j] = o.jl == 0xffff ? 0 : ls[j] + o.jl;
}
/* The edit a layout follows, when it is one plain letter (typed or
   taken out): from ed_a to ed_b the letter typed (none: taken out, ed_w
   wide); NONE: another edit. Past it the text is as before, so a line
   that changed keeps the pixels of the letters it had: they are moved
   along the row by bits instead of drawn again (shift_line) */
static tpos ed_a = NONE, ed_b;
#ifdef WPTEST
#define SHFAIL do { if(getenv("WPSHWHY")) printf("shift_line %d: no, line %d\n", j, __LINE__); return 0; } while(0)
#else
#define SHFAIL return 0
#endif
#ifdef WPTEST
#define WPNOSHIFT (getenv("WPNOSHIFT") != NULL)
#else
#define WPNOSHIFT 0
#endif
#ifdef WPTEST
static unsigned long n_shift;           /* (tools/wptest: lines made by shifting) */
static unsigned long n_pgtop;           /* (and pages up found from a top kept) */
static unsigned long n_pgk;             /* (and their page known) */
#endif
static unsigned short ed_w;
/* x after the text from p to e, from x with formatting t (left as it is
   there); 0xffff if a code, a tab or a field is on the way, or a letter
   that reaches out of its width (italic) */
static tpos sw_stop;                    /* (span_w: where it stopped, at lim) */
static unsigned short
span_wl(tpos p, tpos e, const struct st *t, unsigned short x, unsigned short lim);
static unsigned short
span_w(tpos p, tpos e, const struct st *t, unsigned short x)
{
  return span_wl(p, e, t, x, 0xffff);
}
/* the same, stopping before a letter that would end past lim (sw_stop) */
static unsigned short
span_wl(tpos p, tpos e, const struct st *t, unsigned short x, unsigned short lim)
{
  struct fset *f = get_set(t);
  unsigned short b, o, n;
  const unsigned char *w;
  const unsigned char __far *q;
  unsigned char c;
  if(f == NULL || (t->sty & S_ITALIC)) {
    return 0xffff;
  }
  if(p >= e) {
    return x;
  }
  w = f->cw - 32;
  b = find(p, &o);
  while(p < e) {                        /* a block's run at a time */
    while(o >= blen[b]) {
      ++b;
      o = 0;
    }
    n = blen[b] - o;
    if(n > e - p) {
      n = e - p;
    }
#if defined(__ia16__)
    {                                   /* the run in assembly: a letter's */
      unsigned short si = (unsigned short)(unsigned long)(blk[b] + o), s0 = si;   /* width */
      unsigned short ax = (unsigned short)((unsigned long)blk[b] >> 16);   /* by xlat */
      __asm__ volatile ("push %%es\n\tmov %%ax,%%es\n\txor %%ax,%%ax\n"
                        "0:\tmov %%es:(%%si),%%al\n\tinc %%si\n\tcmp $32,%%al\n\tjb 2f\n\t"
                        "xlat\n\tadd %%ax,%%dx\n\tcmp %%di,%%dx\n\tja 3f\n\tloop 0b\n\tjmp 9f\n"
                        "2:\tcmp $10,%%al\n\tjne 4f\n\tloop 0b\n\tjmp 9f\n"
                        "3:\tsub %%ax,%%dx\n\tdec %%si\n\tmov $1,%%ah\n\tjmp 9f\n"
                        "4:\tdec %%si\n\tmov $2,%%ah\n"
                        "9:\tpop %%es"
                        : "+S" (si), "+c" (n), "+d" (x), "+a" (ax)
                        : "b" (w), "D" (lim)
                        : "memory", "cc");
      p += si - s0;
      o += si - s0;
      if(ax >> 8) {
        if((ax >> 8) == 2) {
          return 0xffff;                /* (a code, a tab or a field) */
        }
        sw_stop = p;                    /* (the letter past lim) */
        return x;
      }
    }
#else
    for(q = blk[b] + o, o += n; n; --n, ++p) {
      c = *q++;
      if(c < 32) {
        if(c != '\n') {
          return 0xffff;
        }
        continue;
      }
      if(x + w[c] > lim) {
        sw_stop = p;
        return x;
      }
      x += w[c];
    }
#endif
  }
  sw_stop = p;
  return x;
}
/* letters of formatting t in a line of height h, baseline b: all of them
   (and the underline) inside its rows; 1 if so */
static unsigned char
fits(const struct st *t, unsigned char b, unsigned char h)
{
  struct fset *f = get_set(t);
  short top;
  if(f == NULL || f->outl) {
    return 0;
  }
  top = (short)b - f->base + vshift(f, t->sty);
  return top >= 0 && top + f->h <= h && (!(t->sty & S_UNDER) || top + f->under < h);
}
/* the line from p to e (NONE: the text's end), formatting t, height h,
   baseline b: one plain formatting, none of its pixels outside its rows */
static unsigned char
plain_line(tpos p, tpos e, const struct st *t, unsigned char b, unsigned char h)
{
  return fits(t, b, h) && span_w(p, e == NONE ? len : e, t, 0) != 0xffff;
}
/* the bits of a row's copy (s: 2 bytes of nothing before it) from bit sa
   on, n of them (none else in s), or-ed into row d from bit da: a byte
   at a time, each from the source's word at the same bit (in assembly) */
static void
bits_or(unsigned char __far *d, unsigned char *s, unsigned short sa, unsigned short da,
        unsigned short n)
{
  unsigned short i0 = da >> 3, i1 = (da + n + 7) >> 3, e = sa + n;
  short sb = (short)(i0 << 3) + (short)sa - (short)da;
  unsigned char *q;
  if(i1 > wc) {                         /* (past the row's end: cut, as drawing cuts) */
    i1 = wc;
  }
  if(i0 >= i1) {
    return;
  }
  s[(sa >> 3) - 1] = 0;                 /* nothing but those bits read */
  s[sa >> 3] &= 0xff >> (sa & 7);
  s[e >> 3] &= (unsigned char)~(0xff >> (e & 7));
  s[(e >> 3) + 1] = 0;
  q = s + (sb < 0 ? -1 : sb >> 3);
#if defined(__ia16__)
  {
    unsigned short si = (unsigned short)q, di = (unsigned short)(unsigned long)(d + i0);
    unsigned short cnt = i1 - i0, sh = sb & 7, seg = (unsigned short)((unsigned long)d >> 16);
    __asm__ volatile ("push %%es\n\tmov %%bx,%%es\n"
                      "0:\tmov (%%si),%%ax\n\txchg %%al,%%ah\n\tshl %%cl,%%ax\n\t"
                      "or %%ah,%%es:(%%di)\n\tinc %%si\n\tinc %%di\n\tdec %%dx\n\tjnz 0b\n\t"
                      "pop %%es"
                      : "+S" (si), "+D" (di), "+d" (cnt)
                      : "b" (seg), "c" (sh)
                      : "ax", "memory", "cc");
  }
#else
  for(; i0 < i1; ++i0, ++q) {
    d[i0] |= (unsigned char)((((unsigned short)q[0] << 8) | q[1]) << (sb & 7) >> 8);
  }
#endif
}
/* line j, changed by the edit, made from what its row held (line k of the
   view before, at the same place): the letters before the edit kept where
   they are, those past it (the same as before) moved along by bits, only
   the rest drawn; 0 if it cannot be (then it is drawn whole) */
static unsigned char
shift_line(unsigned char r, unsigned char j)
{
  static unsigned char rowb[2 + 104];   /* (a row's copy, nothing before it) */
  unsigned char *row = rowb + 2;
  unsigned char k, pre, old = 0, now = 0, cin;
  tpos A, B, En, Eo;
  unsigned short nxA, oxA, xD = 0, w, y, y0 = ly[j], y1 = ly[j] + lh[j], pE, sa, da, n;
  struct st sA, sD, t;
  struct oline o;
  struct fset *f;
  if(ed_a == NONE || ol == NULL || WPNOSHIFT || (zn != 4 && zn != 8) || hx || wc > 100
     || pw != (unsigned short)wc << 3
     || (sel != NONE && sel != cur) || ls[j] == NONE || lgp[j] || ljl[j] || y1 > ph
     || (cur_on && j == curl)) {
    SHFAIL;
  }
  for(k = r; k + 1 < onv && ols[k] != NONE && oly[k] != y0; ++k) ;
  if(k + 1 >= onv || ols[k] == NONE || oly[k] != y0 || olh[k] != lh[j]) {
    SHFAIL;
  }
  fcopy(&o, ol + k, sizeof o);
  if(o.lb != lb[j] || o.gp || o.jl != 0xffff || (ed_a == ed_b && ols[k] == ed_a)) {
    SHFAIL;                           /* (taken out at its start: which line?) */
  }
  En = ls[j + 1] == NONE ? len : ls[j + 1];
  Eo = ols[k + 1] == NONE ? len : ols[k + 1];
  A = ls[j] > ols[k] ? ls[j] : ols[k];
  if(A < ed_b) {
    A = ed_b;
  }
  B = En < Eo ? En : Eo;
  if(A >= B) {
#ifdef WPTEST
    if(getenv("WPSHWHY")) printf("  ls %u ols %u En %u Eo %u ed %u-%u k %d\n", ls[j], ols[k], En, Eo, ed_a, ed_b, k);
#endif
    SHFAIL;
  }
  /* the old line, all of it one plain formatting (its pixels each its
     letter's own): where A was in it */
  t = o.st;
  cin = ed_a == ed_b ? ols[k] < ed_a && ed_a <= A : ols[k] <= ed_a && ed_a < A;
  if(cin) {
    oxA = span_w(ols[k], ed_a, &t, o.x);
    if(oxA == 0xffff || (oxA = span_w(ed_b, A, &t, oxA + ed_w)) == 0xffff) {
      SHFAIL;
    }
  } else if((oxA = span_w(ols[k], A, &t, o.x)) == 0xffff) {
    SHFAIL;
  }
  if(span_w(A, Eo, &t, 0) == 0xffff || !fits(&t, o.lb, olh[k])) {
    SHFAIL;
  }
  /* the lines around it, before and now: none of their pixels in its rows
     (what is there is the line's own) */
  if((j > 0 && !plain_line(ls[j - 1], ls[j], &lst[j - 1], lb[j - 1], lh[j - 1]))
     || (j + 1 < nv && !plain_line(ls[j + 1], ls[j + 2], &lst[j + 1], lb[j + 1], lh[j + 1]))) {
    SHFAIL;
  }
  if(k > r) {
    struct oline o2;
    fcopy(&o2, ol + k - 1, sizeof o2);
    if(!plain_line(ols[k - 1], ols[k], &o2.st, o2.lb, olh[k - 1])) {
      SHFAIL;
    }
  }
  if(ols[k + 1] != NONE && oly[k + 1] < ph) {
    struct oline o2;
    if(k + 2 >= onv) {
      SHFAIL;
    }
    fcopy(&o2, ol + k + 1, sizeof o2);
    if(!plain_line(ols[k + 1], ols[k + 2], &o2.st, o2.lb, olh[k + 1])) {
      SHFAIL;
    }
  }
  /* the new line: A at the same formatting, the letters to it */
  nxA = x_of(j, A, &sA);
  if(!st_eq(&sA, &t) || !fits(&sA, lb[j], lh[j])) {
    SHFAIL;
  }
  /* the letters moved: those whole in the view before (moved left, one
     cut at the view's right edge would show its part cut away: drawn) */
  w = span_wl(A, B, &sA, oxA, nxA < oxA ? (unsigned short)(((unsigned long)pw << 2) / zn) : 0xffff);
  if(w == 0xffff) {
    SHFAIL;
  }
  w -= oxA;
  B = sw_stop;
  if(A >= B) {
    SHFAIL;
  }
  f = get_set(&sA);
  pre = ls[j] == ols[k] && lx[j] == o.x && ed_a > ls[j] && st_eq(&lst[j], &o.st);
  if(pre) {                             /* the letters before the edit kept */
    xD = x_of(j, ed_a, &sD);
    if(span_w(ls[j], ed_a, &lst[j], lx[j]) == 0xffff) {
      pre = 0;
    }
  }
  pE = pre ? SX(xD) : 0;
  sa = SX(oxA);
  da = SX(nxA);
  n = SX(oxA + w) - sa;
  for(y = y0; y < y1; ++y) {
    if(ink[y] > old) {
      old = ink[y];
    }
  }
  for(y = y0; y < y1; ++y) {
    unsigned char __far *q = bm + y * wc;
    unsigned char m = ink[y], i;
    if(!m) {
      continue;
    }
    fcopy(row, q, m);
    for(i = m; i < (unsigned char)(((sa + n) >> 3) + 2) && i < 102; ++i) {
      row[i] = 0;                       /* (bits read past the ink: none) */
    }
    i = pE >> 3;                        /* the row wiped past the letters kept */
    if(i < m) {
      q[i] &= (unsigned char)(0xff << (8 - (pE & 7)));
      if(i + 1 < m) {
        fzero(q + i + 1, m - i - 1);
      }
    }
    if(n && (sa >> 3) < m) {
      bits_or(q, row, sa, da, n);
    }
    i = da + n + 7 > (wc << 3) ? wc : (unsigned char)((da + n + 7) >> 3);
    if(i < (unsigned char)((pE + 7) >> 3)) {
      i = (unsigned char)((pE + 7) >> 3);
    }
    ink[y] = i > wc ? wc : i;
  }
  draw_span(j, pre ? ed_a : ls[j], A, pre ? xD : lx[j], pre ? &sD : &lst[j]);
  draw_span(j, B, En, nxA + w, &sA);
  for(y = y0; y < y1; ++y) {
    if(ink[y] > now) {
      now = ink[y];
    }
  }
  (void)f;
  dirty_px(y0, y1, (unsigned char)(pE >> 3), old > now ? old : now);
#ifdef WPTEST
  ++n_shift;
  if(getenv("WPSHLOG")) {
    printf("shift %d (old %d) y %u-%u A %u B %u En %u Eo %u ls %u ols %u ed %u-%u pre %d pE %u sa %u da %u n %u\n",
           j, k, y0, y1, A, B, En, Eo, ls[j], ols[k], ed_a, ed_b, pre, pE, sa, da, n);
  }
  if(getenv("WPSHCHK")) {               /* the same as drawing it whole? */
    static unsigned char sv[100 * 40];
    unsigned short nb = (y1 - y0) * wc;
    for(y = y0; y < y1; ++y) {
      unsigned short x;
      for(x = ink[y]; x < wc; ++x) {
        if(bm[y * wc + x]) {
          printf("shift_line %d: row %u ink %u, byte %u inked\n", j, y, ink[y], x);
          exit(1);
        }
      }
    }
    if(nb <= sizeof sv) {
      memcpy(sv, bm + y0 * wc, nb);
      draw_line(j);
      if(memcmp(sv, bm + y0 * wc, nb)) {
        printf("shift_line %d (old %d): A %u B %u En %u Eo %u ols %u ls %u ed %u-%u w%u pre %d pE %u sa %u da %u n %u oxA %u nxA %u\n",
               j, k, A, B, En, Eo, ols[k], ls[j], ed_a, ed_b, ed_w, pre, pE, sa, da, n, oxA, nxA);
        for(y = 0; y < y1 - y0; ++y) {
          unsigned short x;
          if(!memcmp(sv + y * wc, bm + (y0 + y) * wc, wc)) continue;
          printf(" %3u s ", y0 + y); for(x = 0; x < wc; ++x) printf("%02x", sv[y * wc + x]);
          printf("\n     d "); for(x = 0; x < wc; ++x) printf("%02x", bm[(y0 + y) * wc + x]); printf("\n");
        }
        exit(1);
      }
    }
  }
#endif
  return 1;
}
/* lines that only moved (an Enter, a line joined): their pixels moved
   together, from where they were to where they go, rows and ink; 1 if
   any (they need no drawing). Only lines whole on the screen before,
   none of those that changed (first .. last), and not with the cursor on */
/* line j among those that changed: but one after the first, wholly past
   the text that changed (lo_ok), only moved if its look is the same */
#define CHANGED(j) ((j) >= first && (j) <= last && ((j) == first || ls[j] < lo_ok))
static unsigned char
move_lines(unsigned char r, unsigned char first, unsigned char last)
{
  unsigned char j, k, m;
  unsigned short src, dst, n, y;
  unsigned char w = 0;
  if(cur_on) {
    return 0;
  }
  for(j = r; j < nv; ++j) {
    if(!need[j] || CHANGED(j) || ls[j] == NONE) {
      continue;
    }
    for(k = r; k < onv; ++k) {
      if(ols[k] == ls[j] && oly[k] != ly[j] && oly[k] + olh[k] <= ph && osum[k] == line_sum(j)) {
        break;
      }
    }
    if(k >= onv) {
      continue;
    }
    for(m = 0; j + m < nv && k + m < onv && ls[j + m] != NONE && !CHANGED(j + m)
          && ols[k + m] == ls[j + m] && oly[k + m] + olh[k + m] <= ph
          && osum[k + m] == line_sum(j + m); ++m) ;
    src = oly[k];
    dst = ly[j];
    n = oly[k + m - 1] + olh[k + m - 1] - src;  /* the rows of the m lines */
    if(dst + n > ph) {
      n = ph - dst;                     /* (the last ones cut at the bottom) */
    }
    for(y = 0; y < n; ++y) {
      if(ink[src + y] > w) w = ink[src + y];
    }
    for(y = dst < src ? dst : src; y < (dst < src ? src : dst) + n && y < ph; ++y) {
      if(ink[y] > w) w = ink[y];        /* (what was there before, wiped) */
    }
    /* moved in the canvas, then copied to the screen at once: on the CGA
       a move in video memory reads it too, slower than writing the rows
       from the canvas (XT: Backspace in the middle 684 -> 584 ms) */
    fmove(bm + dst * wc, bm + src * wc, n * wc);
    fmove(ink + dst, ink + src, n);
    if(dst < src) {                     /* rows left behind below: wiped by */
      for(y = dst + n; y < src + n && y < ph; ++y) {  /* the lines drawn there */
        fzero(bm + y * wc, wc);         /* or clear_below; their ink gone */
        ink[y] = 0;
      }
    } else {
      for(y = src; y < dst; ++y) {
        fzero(bm + y * wc, wc);
        ink[y] = 0;
      }
    }
    dirty_px(dst < src ? dst : src, (dst < src ? src : dst) + n, 0, w);
    if(ctk_window_isfront(&window)) {
      update_now();
    }
    for(y = 0; y < m; ++y) {
      need[j + y] = 0;
    }
    return 1;                           /* (one run of lines: the usual case) */
  }
  return 0;
}
/* the lines from row r down laid out again; the rows from "first" to
   "last" changed in any case; stops at a line past "last" that ends and
   is placed as before. All lines are measured first, then the ones that
   only moved have their pixels moved, then the rest are drawn */
/* line j of a page drawn whole (draw_all), drawn and on the screen at
   once, its whole rows (the screen had another page there) */
static void
lay_line(unsigned char j)
{
  if(ly[j] < ph) {
    unsigned short y1 = ly[j] + lh[j] > ph ? ph : ly[j] + lh[j];
    update_now();                       /* (anything before it first) */
    draw_line(j);
    if(ctk_window_isfront(&window)) {   /* its own rows, not the cells they */
      ctk_gfx_bitmap_px((struct ctk_widget *)&canvas, 0, wc, ly[j], y1);   /* touch: */
      dx2 = 0;                          /* the cells shared with the next line */
    } else {                            /* went twice (lines of 21 rows, cells of 8) */
      dirty_px(ly[j], y1, 0, wc);
    }
  }
  need[j] = 0;
}
static void
layout_from(unsigned char r, unsigned char first, unsigned char last)
{
  unsigned char j, k, moved = 0, ended, oh, ob, orm, ofb, oce;
  unsigned short oy, ox, oq, ojl, opy, opg, cb = 0xffff;
  tpos e;
  struct st t;
  for(j = r, onv = nv; j <= MAXL; ++j) {
    need[j] = 0;
    if(j < onv && ls[j] != NONE) {
      ols[j] = j == ol_dead ? NONE - 1 : ls[j];
      oly[j] = ly[j];
      olh[j] = lh[j];
      osum[j] = line_sum(j);
      if(ol != NULL) {
        struct oline o;
        o.st = lst[j];
        o.ce = lce[j];
        o.up = lb[j] - lgp[j];
        o.fb = lfb[j];
        o.rm = lrm[j];
        o.lb = lb[j];
        o.gp = lgp[j];
        o.x = lx[j];
        o.q = lq[j];
        o.jl = ljl[j] ? ljl[j] - ls[j] : 0xffff;
        fcopy(ol + j, &o, sizeof o);
      }
    } else if(j < onv) {
      ols[j] = NONE;
    }
  }
  for(j = r; j < MAXL && ly[j] < ph; ++j) {
    if(ls[j] == NONE) {                 /* past the text: nothing below */
      cb = ly[j];
      if(j == curl) {
        cur_on = 0;
      }
      ls[j + 1] = NONE;
      nv = j;
      goto draw;
    }
    k = j > first ? old_line(r, j) : 255;  /* (past lo_ok: its text as before) */
    t = lst[j];
    if(k != 255) {                      /* as old line k, moved: its end */
      e = ols[k + 1];
      fcopy(&t, &ol[k + 1].st, sizeof t);
    } else {
      e = next_start(ls[j], &t);
    }
    ended = e != ls[j + 1] || !st_eq(&t, &lst[j + 1]);
    ls[j + 1] = e;
    lst[j + 1] = t;
    oh = lh[j];
    ob = lb[j];
    ox = lx[j];
    oq = lq[j];
    orm = lrm[j];
    ojl = ljl[j] ? ljl[j] - ls[j] : 0xffff;
    opy = lpy[j];
    opg = lpg[j];
    ofb = lfb[j];
    oce = lce[j];
    if(k != 255) {
      measure_as(j, k);
    } else {
      measure(j);
    }
    if(oh != lh[j] || ob != lb[j] || ox != lx[j] || oq != lq[j] || orm != lrm[j]
       || ojl != (ljl[j] ? ljl[j] - ls[j] : 0xffff)) {
      moved = 1;                        /* drawn again */
    }
    if(opy != lpy[j] || opg != lpg[j] || ofb != lfb[j] || oce != lce[j]) {
      ended = 1;                        /* the pages after move */
    }
    oy = ly[j + 1];
    ly[j + 1] = ly[j] + lh[j];
    if(ly[j + 1] != oy) {
      ended = 1;                        /* the lines below move */
    }
    if((moved || ended || (j >= first && j <= last)) && !(j == same_row && !moved)) {
      need[j] = 1;
      if(lay_now) {                     /* (a page drawn whole: each line drawn */
        lay_line(j);                    /* and shown as soon as it is measured) */
      }
    }
    moved = ended;
    if(!ended && j >= last) {
      /* from here on as before; the view may still end short of the bottom */
      while(j + 1 < MAXL && ly[j + 1] < ph && ls[j + 1] != NONE && j + 1 >= nv) {
        ++j;
        t = lst[j];
        ls[j + 1] = next_start(ls[j], &t);
        lst[j + 1] = t;
        measure(j);
        ly[j + 1] = ly[j] + lh[j];
        need[j] = 1;
        if(lay_now) {
          lay_line(j);
        }
      }
      if(j + 1 < MAXL && ls[j + 1] == NONE && ly[j + 1] < ph) {
        cb = ly[j + 1];                 /* (what was below the text before) */
      }
      break;
    }
  }
  for(nv = 0; nv < MAXL && ls[nv] != NONE && ly[nv] < ph; ++nv) ;
draw:
  move_lines(r, first, last);
  for(j = r; j < MAXL; ++j) {
    if(need[j]) {
      if(!shift_line(r, j)) {
        draw_line(j);
      }
      if(j + 1 < MAXL && !need[j + 1]) {
        update_now();                   /* (a run of lines drawn: shown alone) */
      }
    }
  }
  if(cb != 0xffff) {
    clear_below(cb);
  }
}
static void
draw_all(void)
{
  if(!pk_in) {
    pgs_n = 0;                          /* (another layout, maybe: the tops not sure) */
  }
  unsigned short y;
  /* the canvas not wiped first: each line wipes its rows as far as they
     hold ink (draw_line), the rows below the text are wiped after (a page
     up or down: the 16 KB cleared cost 20 ms on the XT before the first
     line could show) */
  cur_on = 0;
  nv = 0;
  ly[0] = 0;
  /* on the screen line by line as they are drawn (a page up or down, a
     jump: the first lines show while the others are drawn), then the
     rows below the text */
  lay_now = ctk_window_isfront(&window);
  layout_from(0, 0, MAXL);
  y = nv > 0 ? ly[nv - 1] + lh[nv - 1] : 0;
  if(y < ph) {
    clear_below(y);
  }
  if(lay_now) {
    lay_now = 0;
    if(y < ph) {
      dirty_px(y, ph, 0, wc);
    }
    return;
  }
  dx1 = dy1 = 0;
  dx2 = wc;
  dy2 = crows;
}
/* the view from the line starting at s, with formatting s0 */
static void
view_from(tpos s, struct st s0)
{
  ls[0] = s;
  lst[0] = s0;
  if(pgk_ok && pgk.t == s) {            /* a top kept: its page as it was */
    lpg[0] = pgk.pg;
    lpy[0] = pgk.py;
    tpe = pgk.pe;
    tpg = pgk.ppg;
    tfb = pgk.fb;
#ifdef WPTEST
    {                                   /* (the same as walked) */
      static struct pgent save[MAXPG];
      unsigned short g, y, e = tpe, gg = tpg, kn = npg;
      unsigned char b = tfb;
      dpos kd = pdirty;
      memcpy(save, pgt, sizeof save);   /* (its pages noted on the way left out, */
      pg_walk(WD(s), 0, &g, &y);        /* as without the walk) */
      memcpy(pgt, save, sizeof save);
      npg = kn;
      pdirty = kd;
      if(g != lpg[0] || y != lpy[0] || e != tpe || gg != tpg || b != tfb) {
        printf("view_from: kept page %u at %u (%u %u %u), walked %u at %u (%u %u %u)\n",
               lpg[0], lpy[0], e, gg, b, g, y, tpe, tpg, tfb);
        exit(1);
      }
      ++n_pgk;
      if(getenv("WPPGK")) printf("page known: %u at %u\n", lpg[0], lpy[0]);
    }
#endif
  } else {
    pg_walk(WD(s), 0, &lpg[0], &lpy[0]);
  }
  pgk_ok = 0;
  draw_all();
}
/* the line of position p in the view, or 255 */
static unsigned char
row_of(tpos p)
{
  unsigned char j;
  for(j = 0; j < nv && ls[j] != NONE; ++j) {
    if(p >= ls[j] && (ls[j + 1] == NONE || p < ls[j + 1])) {
      return j;
    }
  }
  return 255;
}
/* x of position p in line j; *s: the formatting there */
static tpos xc_ls, xc_p;       /* x_of's last walk: line, end */
static unsigned short xc_x;
static unsigned char xc_k;              /* the widened spaces passed */
static struct st xc_s;
static unsigned short
x_of(unsigned char j, tpos p, struct st *s)
{
  tpos q = ls[j];
  unsigned short x = lx[j];
  unsigned char k = 0, n;
  struct st t = lst[j];
  struct fset *f;
  /* the walk goes on from the last one in the same line when the text
     has not changed since: the cursor moving along the line, letters
     typed at its end, cost a letter each and not the whole line */
  if(xc_ok && xc_ls == q && xc_p <= p) {
    q = xc_p;
    x = xc_x;
    t = xc_s;
    k = xc_k;
  }
  f = get_set(&t);
  for(; q < p; ++q) {
    unsigned char c = char_at(q);
    if(ISCODE(c) && (n = code_at(q, &t)) != 0) {
      f = get_set(&t);
      q += n - 1;
      if(c == PIC) {
        x += PIC_W;
      }
      continue;
    }
    x += WID(f, c, x, &t, q);
    if(c == ' ' && q < ljl[j]) {
      x += lq[j] + (k++ < lrm[j]);
    }
  }
  xc_ok = 1;
  xc_ls = ls[j];
  xc_p = q;
  xc_x = x;
  xc_s = t;
  xc_k = k;
  if(s) {
    *s = t;
  }
  return x;
}
/* the position in line j nearest to x */
static tpos
at_x(unsigned char j, unsigned short want_)
{
  tpos q = ls[j], e = ls[j + 1] == NONE ? len : ls[j + 1] - 1;
  unsigned short x = lx[j], w;
  unsigned char k = 0, n;
  struct st t = lst[j];
  struct fset *f = get_set(&t);
  for(; q < e; ++q) {
    unsigned char c = char_at(q);
    if(ISCODE(c) && (n = code_at(q, &t)) != 0) {
      f = get_set(&t);
      if(c == PIC) {                    /* a picture: before or after it */
        if(x + PIC_W / 2 >= want_) {
          break;
        }
        x += PIC_W;
      }
      q += n - 1;
      continue;
    }
    w = WID(f, c, x, &t, q);
    if(c == ' ' && q < ljl[j]) {
      w += lq[j] + (k++ < lrm[j]);
    }
    if(x + w / 2 >= want_) {
      break;
    }
    x += w;
  }
  return q;
}
/* the view moved by one line: up (n > 0, the text goes up) or down */
/* line from's layout copied to line to (the view moved a line) */
static void
line_copy(unsigned char to, unsigned char from)
{
  ls[to] = ls[from];
  lst[to] = lst[from];
  lh[to] = lh[from];
  lb[to] = lb[from];
  lx[to] = lx[from];
  lq[to] = lq[from];
  lrm[to] = lrm[from];
  ljl[to] = ljl[from];
  lpy[to] = lpy[from];
  lpg[to] = lpg[from];
  lce[to] = lce[from];
  lgp[to] = lgp[from];
  lfb[to] = lfb[from];
}
static void
scroll(signed char n)
{
  unsigned char j, fast = ctk_window_isfront(&window), wmax, wend;
  unsigned short d, y;
  if(n > 0) {
    if(nv < 2 || ls[1] == NONE) {
      return;
    }
    d = lh[0];
    /* on the screen only as wide as the ink goes, the cells waiting sent
       first; the rows left at the bottom wiped as wide as they were inked */
    if(fast) {
      update();
    }
    for(j = 0, wmax = wend = 0, y = 0; y < ph; ++y) {
      if(ink[y] > wmax) wmax = ink[y];
      if(y >= ph - d && ink[y] > wend) wend = ink[y];
    }
    if(fast && wmax) {                  /* the screen first: what waits to be */
      unsigned char wx = window.x + 1, wy = window.y + 4;   /* sent is drawn from */
      ctk_gfx_scroll_px(wx, wx + wmax, wy, wy + crows, d);  /* the canvas before */
    }                                   /* it moves (ctk-gfx.c) */
    fmove(bm, bm + d * wc, (ph - d) * wc);
    fmove(ink, ink + d, ph - d);
    fzero(ink + ph - d, d);
    fzero(bm + (ph - d) * wc, d * wc);
    tpe = lpy[0] + lce[0];              /* the old top line is now the one above */
    tpg = lpg[0];
    tfb = lfb[0];
    for(j = 0; j < MAXL; ++j) {
      line_copy(j, j + 1);
    }
    for(j = 0, ly[0] = 0; j < MAXL; ++j) {
      ly[j + 1] = ly[j] + lh[j];
    }
    if(curl < MAXL) {
      --curl;
    }
    if(fast) {
      dirty_px(ph - d, ph, 0, wend);
    } else {
      dirty_px(0, ph, 0, wc);
    }
    /* the lines that were cut at the bottom, and new ones */
    for(j = 0; j < MAXL && ls[j] != NONE && lh[j] != 0 && ly[j] + lh[j] <= ph - d; ++j) ;
    if(j < MAXL) {
      nv = j;
      layout_from(j, j, MAXL);
    }
  } else {
    struct st s0;
    if(ls[0] == 0 || ls[0] == NONE) {
      return;
    }
    for(j = MAXL; j > 0; --j) {
      line_copy(j, j - 1);
    }
    ls[0] = line_start(ls[1] - 1, &s0);
    lst[0] = s0;
    {                                   /* its page: just above the old top, */
      struct st t = s0;                 /* or found from the page table */
      unsigned char up, pb, h;
      para_start(ls[0], &t);
      h = line_h(ls[0], ls[1], &t, &up, &pb);
      if(lpy[1] > h) {                  /* on the old top's page, the line above it too */
        lpy[0] = lpy[1] - h;
        lpg[0] = lpg[1];
        tpe = lpy[0];
        tpg = lpg[0];
        tfb = 0;
      } else {
        pg_walk(WD(ls[0]), 0, &lpg[0], &lpy[0]);
      }
    }
    measure(0);
    d = lh[0];
    ly[0] = 0;
    for(j = 1; j <= MAXL; ++j) {
      ly[j] = ly[j - 1] + lh[j - 1];
    }
    if(fast) {
      update();
    }
    for(wmax = wend = 0, y = 0; y < ph; ++y) {
      if(ink[y] > wmax) wmax = ink[y];
      if(y < d && ink[y] > wend) wend = ink[y];
    }
    if(fast && wmax) {                  /* (the screen first, as above) */
      unsigned char wx = window.x + 1, wy = window.y + 4;
      ctk_gfx_scroll_px(wx, wx + wmax, wy, wy + crows, -(short)d);
    }
    fmove(bm + d * wc, bm, (ph - d) * wc);
    fmove(ink + d, ink, ph - d);
    fzero(ink, d);
    fzero(bm, d * wc);
    if(curl < MAXL) {
      ++curl;
    }
    if(dx2 != 0) {
      unsigned short a = dy2 * ch + d;
      dy2 = (a + ch - 1) / ch > crows ? crows : (a + ch - 1) / ch;
    }
    if(fast) {
      dirty_px(0, d, 0, wend);
    } else {
      dirty_px(0, ph, 0, wc);
    }
    for(nv = 0; nv < MAXL && ls[nv] != NONE && ly[nv] < ph; ++nv) ;
    draw_line(0);
    if(nv > 0 && ly[nv - 1] + lh[nv - 1] > ph) {
      draw_line(nv - 1);                /* cut at the bottom now */
    }
  }
}

/*---------------------------------------------------------------------------*/
/* The cursor and the keys */

/* The toolbar, geoWrite's menu row: the words File, Font and Size between
   dotted lines, B, I and U, the four alignments as pictures (the one in
   force, as B, I and U when on, drawn inverted), the name of the file and
   the page; drawn by the program in a bitmap as the ruler (cell after
   cell), in the desktop's small bar font, a free pixel row at the top.
   A click on a word or picture does what its key does. */
#include "elks/font-bar.h"
static unsigned char __far *tb;
static void key(ctk_arch_key_t k);
static void file_menu(void) FARC;
static unsigned char set_al = 255;      /* Ctrl-E: this alignment, not the next */
static void
set_align(unsigned char a)
{
  set_al = a;
  key(0x05);
  set_al = 255;
}
enum { T_FILE, T_FONT, T_SIZE, T_B, T_I, T_U, T_AL, T_AC, T_AR, T_AJ, T_NAME };
static unsigned short tbx[T_NAME + 1];  /* where each starts on the bar */
static unsigned char tb_sty = 255, tb_al = 255;   /* the styles and alignment shown */
static char statuspage[8];
#define TB_Y (ch > 8 ? (ch - 8) / 2 : 0)
static void
tpix(unsigned short x, unsigned char y)
{
  if(x < pw && y < ch) {
    tb[(x >> 3) * ch + y] |= 0x80 >> (x & 7);
  }
}
/* the pixels from x0 to x1, rows y0 to y1, inverted */
static void
tinv(unsigned short x0, unsigned short x1, unsigned char y0, unsigned char y1)
{
  unsigned short x;
  unsigned char y;
  for(x = x0; x <= x1 && x < pw; ++x) {
    for(y = y0; y <= y1 && y < ch; ++y) {
      tb[(x >> 3) * ch + y] ^= 0x80 >> (x & 7);
    }
  }
}
/* a word in the bar font at x, 7 pixels a letter; where it ends */
static unsigned short
tword(unsigned short x, const char *t)
{
  unsigned char r, b;
  for(; *t; ++t, x += 7) {
    unsigned char c = (unsigned char)*t;
    const unsigned char *g = font_bar[(c < 32 || c >= 128 ? '?' : c) - 32];
    unsigned short o = (x >> 3) * ch + TB_Y;
    unsigned char s = x & 7;
    if(x + 8 > pw) {                    /* (at the right edge: a pixel at a time) */
      for(r = 1; r < 8; ++r) {
        for(b = 0; b < 8; ++b) {
          if(g[r] & (0x80 >> b)) {
            tpix(x + b, TB_Y + r);
          }
        }
      }
      continue;
    }
    for(r = 1; r < 8 && TB_Y + r < ch; ++r) {   /* a row a byte at a time */
      tb[o + r] |= g[r] >> s;
      if(s) {
        tb[o + ch + r] |= (unsigned char)(g[r] << (8 - s));
      }
    }
  }
  return x;
}
static unsigned short
tdots(unsigned short x)
{
  unsigned char y;
  for(y = TB_Y + 1; y < TB_Y + 8; y += 2) {
    tpix(x + 3, y);
  }
  return x + 8;
}
/* the styles and alignment at the cursor: B 1, I 2, U 4; align */
static void
tb_state(unsigned char *sty, unsigned char *al)
{
  struct st t;
  /* (x_of's memory kept as it was: this walk may come between a change
     and the layout that follows it) */
  unsigned char ok = xc_ok, k = xc_k;
  tpos ls0 = xc_ls, p0 = xc_p;
  unsigned short x0 = xc_x;
  struct st s0 = xc_s;
  x_of(curl, cur, &t);
  xc_ok = ok; xc_k = k; xc_ls = ls0; xc_p = p0; xc_x = x0; xc_s = s0;
  *sty = ((t.sty & S_BOLD) ? 1 : 0) | ((t.sty & S_ITALIC) ? 2 : 0) | ((t.sty & S_UNDER) ? 4 : 0);
  *al = t.r.align & 3;
}
static unsigned char
tb_changed(void)
{
  unsigned char a, b;
  if(curl >= nv) {
    return 0;
  }
  tb_state(&a, &b);
  return a != tb_sty || b != tb_al;
}
/* letters of room for the name and the page */
static unsigned short
tb_room(void)
{
  return pw > tbx[T_NAME] + 14 ? (pw - tbx[T_NAME] - 7) / 7 : 0;
}
static void
tb_draw(void)
{
  static const char *const words[] = {"File", "Font", "Size"};
  static const char biu[] = "BIU";
  /* the alignments: three lines each, (start, length) */
  static const unsigned char lines[4][6] = {
    {0, 13, 0, 8, 0, 11}, {0, 13, 3, 7, 1, 11}, {0, 13, 5, 8, 2, 11}, {0, 13, 0, 13, 0, 13}
  };
  unsigned short x = 4, i, k;
  unsigned char st = 0, al = 0, j;
  char one[2];
  if(tb == NULL) {
    return;
  }
  if(curl < nv) {
    tb_state(&st, &al);
  }
  if(st == tb_sty && al == tb_al) {     /* the buttons as they were: only the */
    unsigned short c = tbx[T_NAME] >> 3;    /* name and the page drawn again */
    unsigned char y, m = (unsigned char)(0xff << (8 - (tbx[T_NAME] & 7)));
    if(tbx[T_NAME] & 7) {
      for(y = 0; y < ch; ++y) {
        tb[c * ch + y] &= m;
      }
      ++c;
    }
    if(c < wc) {
      fzero(tb + c * ch, (wc - c) * ch);
    }
    x = tbx[T_NAME];
    goto name;
  }
  tb_sty = st;
  tb_al = al;
  fzero(tb, (unsigned short)wc * ch);
  for(i = 0; i < 3; ++i) {
    tbx[T_FILE + i] = x;
    x = tdots(tword(x, words[i]) + 3);
  }
  one[1] = 0;
  for(i = 0; i < 3; ++i) {
    tbx[T_B + i] = x;
    one[0] = biu[i];
    tword(x + 1, one);
    if(st & (1 << i)) {
      tinv(x, x + 9, TB_Y + 1, TB_Y + 7);
    }
    x += 12;
  }
  x = tdots(x);
  for(i = 0; i < 4; ++i) {
    tbx[T_AL + i] = x;
    for(j = 0; j < 3; ++j) {
      for(k = 0; k < lines[i][2 * j + 1]; ++k) {
        tpix(x + 1 + lines[i][2 * j] + k, TB_Y + 2 + 2 * j);
      }
    }
    if(al == i) {
      tinv(x, x + 14, TB_Y + 1, TB_Y + 7);
    }
    x += 17;
  }
  x = tdots(x);
  tbx[T_NAME] = x;
name:
  tword(x, statustext);
  if(statuspage[0]) {
    tword(pw - 4 - 7 * strlen(statuspage), statuspage);
  }
  CTK_WIDGET_REDRAW(&toolbar);
}
/* a click on the toolbar at x */
static void
tb_click(unsigned short x)
{
  unsigned char i;
  static const unsigned char keys[] = {0, 0x11, 0x07, 0x02, 0x0b, 0x15};
  for(i = T_NAME; i > 0 && x < tbx[i]; --i) ;
  if(x < tbx[T_FILE] || i == T_NAME) {
    return;
  }
  if(i == T_FILE) {
    file_menu();
  } else if(i < T_AL) {
    key(keys[i]);
  } else {
    set_align(i - T_AL);
  }
}
static void
status(void)
{
  const char *n = filename[0] ? filename : "(new)";
  unsigned short k, w = tb_room();
  char *q = statuspage;
  memset(statustext, 0, sizeof(statustext));
  *q = 0;
  if(message) {
    k = strlen(message);
    memcpy(statustext, message, k < w ? k : w);
    message = NULL;
    shown_modified = 255;               /* the name back at the next key */
  } else {
    unsigned short pg = lpg[curl < nv ? curl : 0] + pg1 - 1;
    char num[6];
    q = num + sizeof(num);
    *--q = 0;
    do {
      *--q = '0' + pg % 10;
    } while((pg /= 10) != 0);
    *--q = 'p';                         /* the page, at the right end */
    if(hf_on) {
      q = hf_on == 1 ? "Header" : "Footer";
    }
    strcpy(statuspage, q);
    unsigned short room = w > 10 ? w - 8 : w > 2 ? w - 2 : 0;
    k = strlen(n);
    if(k > room) {
      n += k - room;
      k = room;
    }
    memcpy(statustext, n, k);
    if(modified) {
      statustext[k] = ' ';
      statustext[k + 1] = '*';
    }
    shown_modified = modified;
    shown_page = lpg[curl < nv ? curl : 0];
  }
  tb_draw();
}
static void
flip_cursor(void)
{
  /* one pixel left of the letter: in the gap that ends the one before,
     so the bar does not eat a stem as letters have no left bearing */
  short sx = SX(curx) - 1;
  unsigned short y, y1 = ly[curl] + lh[curl], x = sx < 0 ? 0 : sx >= (short)pw ? pw - 1 : sx;
  unsigned char b = 0x80 >> (x & 7);
  if(y1 > ph) {
    y1 = ph;
  }
  unsigned short o = ly[curl] * wc + (x >> 3);  /* (a multiply once, not a row) */
  for(y = ly[curl]; y < y1; ++y, o += wc) {
    bm[o] ^= b;
    if(ink[y] <= (x >> 3)) {
      ink[y] = (x >> 3) + 1;            /* a scroll must carry the bar too */
    }
  }
  dirty_px(ly[curl], y1, x >> 3, (x >> 3) + 1);
}
static void
cursor_off(void)
{
  if(cur_on) {
    flip_cursor();
    cur_on = 0;
  }
}
/* the view's left edge moved so that doc x is in it, well inside (a
   quarter of the view kept on each side); 1 if it moved */
static unsigned char
hscroll_to(unsigned short x)
{
  unsigned short vw = VW, nx = hx, m = vw / 4;
  unsigned short most = pgw > vw ? pgw + 8 - vw : 0;   /* (the page fits: never) */
  if(x < hx + (hx ? m : 0) || x + m > hx + vw) {
    nx = x > vw / 2 ? x - vw / 2 : 0;
    nx &= ~7;
    if(nx > most) {
      nx = most;
    }
  }
  if(nx == hx) {
    return 0;
  }
  hx = nx;
#ifdef WPTEST
  ++hmoves;
#endif
  return 1;
}
static void ruler_again(void);
/* the cursor on the screen, the view moved to it if needed */
static void
cursor_show(void)
{
  unsigned char r;
  unsigned short n;
  for(n = 0; n < 2 * MAXL; ++n) {
    r = row_of(cur);
    if(r == 255) {
      scroll(cur < ls[0] ? -1 : 1);
    } else if(ly[r] + lh[r] > ph && r > 0) {
      scroll(1);                        /* the line cut at the bottom */
    } else {
      break;
    }
  }
  r = row_of(cur);
  if(r == 255) {                        /* far away: the view from there */
    struct st s0;
    tpos q = line_start(cur < len ? cur : (len ? len - 1 : 0), &s0);
    view_from(q, s0);
    r = row_of(cur);
    if(r == 255) {
      r = 0;
    }
  }
  curl = r;
  curx = x_of(r, cur, NULL);
  if(hscroll_to(curx)) {                /* the view moved sideways: drawn again */
    draw_all();
    r = row_of(cur);
    curl = r == 255 ? 0 : r;
    ruler_again();
  }
  flip_cursor();
  cur_on = 1;
}
/* n bytes put in at the cursor, in line r: the lines below move on */
static void
shift_lines(unsigned char r, unsigned char n)
{
  tpos *q = &ls[r + 1], *e = &ls[MAXL + 1];
  for(; q < e; ++q) {
    if(*q != NONE && *q > cur) {
      *q += n;
    }
  }
  /* and where the justified spaces end, a place in the text too (what a
     line only moved takes from before is counted from its start) */
  for(q = &ljl[r + 1], e = &ljl[MAXL + 1]; q < e; ++q) {
    if(*q && *q > cur) {
      *q += n;
    }
  }
}
/* after a change in the top line: if the line above it (off the screen)
   now takes some of its words, the view starts with that line; 1 if so */
/* a line starting at p starts inside a word (cut: too long for a line) */
static unsigned char
midword(tpos p)
{
  unsigned char c;
  if(p == 0 || p == NONE || p > len) {
    return 0;
  }
  c = char_at(p - 1);
  return c != ' ' && c != '\n' && c != '\t' && c != PB;
}
/* the view's top line was cut inside a word too long for the line above */
static unsigned char
cut_top(void)
{
  return ls[0] < len && midword(ls[0]);
}
static unsigned char
top_moved(void)
{
  tpos t;
  struct st s0;
  if(ls[0] == 0 || len == 0 || char_at((ls[0] < len ? ls[0] : len) - 1) == '\n') {
    return 0;
  }
  /* (at the text's end, after the new line that went: the last line) */
  t = line_start(ls[0] < len ? ls[0] : len - 1, &s0);
  if(t == ls[0]) {
    return 0;
  }
  view_from(t, s0);
  return 1;
}
static unsigned char
has_dec(const struct ruler *r)
{
  unsigned char i;
  for(i = 0; i < NTAB; ++i) {
    if(r->tab[i] & TAB_DEC) {
      return 1;
    }
  }
  return 0;
}
static void
typed(unsigned char c)
{
  unsigned char r = curl;
  tpos e = ls[r + 1];
  unsigned short x = curx;
  struct st s;
  struct fset *f;
  unsigned char fast, atend;
  /* at a paragraph's start the letter takes the paragraph's look: past
     the codes that open it (the bar stays where it was) */
  if(PSTART(cur)) {
    unsigned char n;
    while((n = code_at(cur, &s)) != 0 && char_at(cur) != PIC) {
      cur += n;
    }
  }
  x_of(r, cur, &s);
  f = get_set(&s);
  /* the fast way: a letter added at the end of a line, room left in it,
     the font no taller than the line */
  atend = e == NONE ? cur == len : (cur + 1 == e && char_at(cur) == '\n');
  fast = atend && c >= ' ' && f != NULL && x + cwidth(f, c) <= pgw - s.r.right
         && SX(x + cwidth(f, c)) + 4 < (short)pw   /* (in the view: else it scrolls) */
         && !has_dec(&s.r)                /* (a decimal tab: the word before moves) */
         && (s.r.align == A_LEFT || s.r.align == A_JUST)
         && f->base - vshift(f, s.sty) <= lb[r]
         && f->h - f->base + vshift(f, s.sty) <= lh[r] - lb[r]
         && ly[r] + lh[r] <= ph;
  if(!insert_at(cur, c)) {
    return;
  }
  shift_lines(r, 1);
  ++cur;
  if((r == 0 || (back_from(r) == 0 && (cut_top() || midword(ls[1])))) && top_moved()) {
    return;
  }
  if(fast) {
    unsigned short top;
    unsigned char w;
    f = get_set(&s);                    /* the cache may have changed since */
    top = ly[r] + lb[r] - f->base + vshift(f, s.sty);
    w = cwidth(f, c);
    glyph(f, s.sty, x, top, c);
    if(s.sty & S_UNDER) {
      hline(x, top + f->under, w);
    }
    {
      short a = SX(x) - 4, b = SX(x + w) + 8;
      if(b > 0) {
        dirty_px(ly[r], ly[r] + lh[r], a > 0 ? a >> 3 : 0, (b >> 3) + 1);
      }
    }
    /* nothing else moves: the letter fits, the line keeps its first
       word (a longer one cannot go back up) and its height */
    if(ls[r] != NONE && ls[r] <= cur - 1 && (ls[r + 1] == NONE || ls[r + 1] > cur)) {
      xc_ok = 1;                        /* the cursor's x known: one letter on */
      xc_ls = ls[r];
      xc_p = cur;
      xc_x = x + w;
      xc_s = s;
    }
  } else if(c == '\n' && atend) {
    /* Enter at the end of a line: the line keeps its letters, only the
       new one below is drawn */
    same_row = r;
    lo_ok = cur;                        /* (lines from here on only moved) */
    layout_from(r, r + 1, r + 1);
    same_row = 255;
  } else {
    lo_ok = cur;
    if(c == '\n' && (cur == 1 || char_at(cur - 2) == '\n')) {
      lo_eq = 1;                        /* (a new paragraph before one: the one after */
    }                                   /* moved as it was, its pixels with it) */
    if(c == '\n') {                    /* (a new line: lines past it shifted; after
                                           a letter drawing them is quicker since
                                           letters go a run at a time, XT measured:
                                           the third letter at the start 316 -> 264 ms) */
      ed_a = cur - 1;
      ed_b = cur;
      ed_w = 0;
    }
    layout_from(back_from(r), r, r);
    ed_a = NONE;
    lo_eq = 0;
  }
  lo_ok = NONE;
}
/* n bytes at p taken out (p in the cursor's line or the line before) */
static void
erased(tpos p, unsigned char n)
{
  unsigned char r = row_of(p), j, nl, pe;
  unsigned short ew;
  struct st s0;
  if(r == 255) {                        /* above the screen: from there */
    for(j = 0; j < n; ++j) {
      delete_at(p);
    }
    cur = p;
    p = line_start(p < len ? p : (len ? len - 1 : 0), &s0);
    view_from(p, s0);
    return;
  }
  nl = 0;
  ew = 0xffff;
  /* a paragraph's own new line taken out at its start (an empty one
     gone): the paragraph after it stays a first, its lines only move */
  pe = n == 1 && char_at(p) == '\n' && (p == 0 || char_at(p - 1) == '\n') && ls[r] == p;
  if(n == 1 && char_at(p) >= 32) {      /* a plain letter: its width, for the */
    struct st t;                        /* lines past it shifted */
    struct fset *f;
    x_of(r, p, &t);
    f = get_set(&t);
    if(f != NULL) {
      ew = cwidth(f, char_at(p));
    }
  } else if(n == 1 && char_at(p) == '\n') {
    ew = 0;                             /* (a new line: no width) */
  }
  for(j = 0; j < n; ++j) {
    nl |= char_at(p) == '\n';
    delete_at(p);
  }
  for(j = r + 1; j <= MAXL; ++j) {
    if(ls[j] != NONE && ls[j] > p) {
      ls[j] = ls[j] >= p + n ? ls[j] - n : p;
    }
    if(ljl[j] > p) {                    /* (as shift_lines) */
      ljl[j] = ljl[j] >= p + n ? ljl[j] - n : p;
    }
  }
  if(ls[r] != NONE && ls[r] > len) {
    ls[r] = len;
  }
  if((r == 0 || (back_from(r) == 0 && (cut_top() || midword(ls[1])))) && top_moved()) {
    return;
  }
  /* a new line gone: the line after it is no longer a paragraph's first */
  lo_ok = n == 1 ? p : p + 1;           /* (lines from here on only moved; one starting
                                           in what went is set at p) */
  if(ew != 0xffff) {
    ed_a = ed_b = p;
    ed_w = ew;
  }
  if(pe) {
    lo_eq = 1;
    ol_dead = r;
  }
  layout_from(back_from(r), r, nl && !lo_eq ? r + 1 : r);
  lo_ok = NONE;
  ed_a = NONE;
  lo_eq = 0;
  ol_dead = 255;
}
/* Formatting, for the cursor (format) and for a selection (format_sel):
   what: b i u o r d (bold ... subscript), t plain, f the next font, s the
   next size */
static const unsigned char pts[] = {9, 10, 12, 14, 18, 24};
/* the next family after fam whose file is there (on a floppy, only some) */
static unsigned char
next_fam(unsigned char fam)
{
  unsigned char k;
  for(k = 0; k < NFAM; ++k) {
    fam = (fam + 1) % NFAM;
    if(nsizes[fam] == 255) {
      read_sizes(fam);
    }
    if(nsizes[fam] != 0) {
      break;
    }
  }
  return fam;
}
/* what the change sets, seen from s: a style on (1) or off, a family, a size */
static unsigned char
change_to(unsigned char what, const struct st *s)
{
  static const char w[] = "biuord";
  static const unsigned char bit[] = {S_BOLD, S_ITALIC, S_UNDER, S_OUTLINE, S_SUPER, S_SUB};
  unsigned char k;
  for(k = 0; k < 6; ++k) {
    if(w[k] == what) {
      return !(s->sty & bit[k]);
    }
  }
  if(what == 'f') {
    return next_fam(s->fam);
  }
  for(k = 0; k < sizeof(pts) && pts[k] <= s->pt; ++k) ;
  return k < sizeof(pts) ? pts[k] : pts[0];
}
static void
change(struct st *x, unsigned char what, unsigned char v)
{
  switch(what) {
  case 'b': x->sty = v ? x->sty | S_BOLD : x->sty & ~S_BOLD; break;
  case 'i': x->sty = v ? x->sty | S_ITALIC : x->sty & ~S_ITALIC; break;
  case 'u': x->sty = v ? x->sty | S_UNDER : x->sty & ~S_UNDER; break;
  case 'o': x->sty = v ? x->sty | S_OUTLINE : x->sty & ~S_OUTLINE; break;
  case 'r': x->sty = v ? (x->sty | S_SUPER) & ~S_SUB : x->sty & ~S_SUPER; break;
  case 'd': x->sty = v ? (x->sty | S_SUB) & ~S_SUPER : x->sty & ~S_SUB; break;
  case 't': x->sty = 0; break;
  case 'f': x->fam = v; break;
  case 's': x->pt = v; break;
  }
}
/* p, or past the ruler that opens a paragraph there (a ruler stays first) */
static tpos
past_ruler(tpos p)
{
  if(p < len && PSTART(p) && char_at(p) == RULER) {
    p += RLEN;
  }
  return p;
}
/* the font code for s */
static void
make_code(unsigned char *cd, const struct st *s)
{
  cd[0] = ESC;
  cd[1] = s->fam + 32;
  cd[2] = s->pt + 32;
  cd[3] = s->sty + 64;
  cd[4] = END;
}
/* the formatting from the cursor on: a code put there, or the one just
   before it changed (taken out if the formatting is as before it again) */
static void
format(unsigned char what)
{
  struct st now, before;
  unsigned char r = curl;
  cur = past_ruler(cur);                /* the ruler stays first in its paragraph */
  x_of(r, cur, &now);
  if(code_before(cur, &now)) {
    cur -= CODE;                        /* the code just before: changed */
    before = state_at(cur);
    erased(cur, CODE);
    r = row_of(cur);
    if(r == 255) {
      cursor_show();
      cursor_off();
      r = curl;
    }
  } else {
    x_of(r, cur, &now);
    before = now;
  }
  change(&now, what, change_to(what, &now));
  if(font_eq(&now, &before)) {
    return;                             /* as before: no code */
  }
  {
    unsigned char cd[CODE];
    make_code(cd, &now);
    if(!ins(cur, cd, CODE)) {
      layout_from(back_from(r), r, r);  /* (the old code may have gone) */
      return;
    }
  }
  shift_lines(r, CODE);
  cur += CODE;
  if((r == 0 || (back_from(r) == 0 && (cut_top() || midword(ls[1])))) && top_moved()) {
    return;
  }
  layout_from(back_from(r), r, r);
}
/* Rulers. After a change that may reach far (a ruler set, paragraphs
   joined) the view is laid out again from its top. */
static void
refresh(tpos top)
{
  struct st s0;
  if(top >= len) {
    top = len ? len - 1 : 0;
  }
  top = len ? line_start(top, &s0) : 0;
  if(len == 0) {
    s0 = plain;
  }
  cursor_off();
  view_from(top, s0);
}
/* where the paragraph after the one holding p starts; NONE if none */
static tpos
para_after(tpos p)
{
  for(; p < len; ++p) {
    if(char_at(p) == '\n') {
      return p + 1;
    }
  }
  return NONE;
}
static unsigned char
put_ruler(tpos p, const struct ruler *r)
{
  unsigned char a[RLEN];
  struct st t;
  t.r = *r;
  ruler_put(&t.r, a);
  return ins(p, a, RLEN);
}
/* the paragraphs after the one holding p keep ruler r: a copy of it opens
   the next paragraph unless that has its own; how many bytes went in */
static unsigned char
pin_next(tpos p, const struct ruler *r)
{
  tpos n = para_after(p);
  if(n == NONE || (n < len && char_at(n) == RULER)) {
    return 0;
  }
  return put_ruler(n, r) ? RLEN : 0;
}
/* the new line at nl taken out, and the ruler opening the paragraph after
   it, which stays for the paragraphs after the joined one */
static void
join(tpos nl)
{
  struct st t;
  tpos top = ls[0];
  unsigned char k;
  sel = NONE;
  code_at(nl + 1, &t);
  pin_next(nl + 1 + RLEN, &t.r);
  for(k = 0; k <= RLEN; ++k) {
    delete_at(nl);
  }
  cur = nl;
  modified = 1;
  refresh(top > nl ? nl : top);
}
/* the ruler of the cursor's paragraph changed to *r (only that paragraph) */
static void
set_ruler(const struct ruler *r)
{
  tpos q = cur, top = ls[0];
  struct st t;
  q = para_back(q);
  if(!PSTART(q)) {
    message = "A paragraph too long for this";   /* (its start out of the window) */
    return;
  }
  sel = NONE;                           /* (positions move) */
  t = state_at(q);
  para_start(q, &t);
  if(memcmp(&t.r, r, sizeof(*r)) == 0) {
    return;
  }
  {
    tpos n = para_after(q);
    if(pin_next(q, &t.r) && n < top) {
      top += RLEN;
    }
  }
  if(q < len && char_at(q) == RULER) {
    unsigned char a[RLEN], k;
    ruler_put(r, a);
    for(k = 1; k < RLEN - 1; ++k) {     /* the same length: written over */
      put_at(q + k, a[k]);
    }
  } else {
    if(!put_ruler(q, r)) {
      message = "No memory";
      refresh(top);                     /* (the next paragraph may have its copy already) */
      return;
    }
    if(cur >= q) {
      cur += RLEN;
    }
    if(top > q) {
      top += RLEN;
    }
  }
  modified = 1;
  refresh(top);
}
/*---------------------------------------------------------------------------*/
/* The selection (from sel to the cursor), cut, copy and paste. The
   desktop's clipboard gets the plain letters, for any program; the word
   processor keeps the same text with its codes, and pastes that while
   the clipboard still holds what it put there. */

static unsigned char __far *rich;       /* the copy with its codes */
static unsigned short nrich, rich_ver;

static unsigned char
sel_range(tpos *a, tpos *b)
{
  if(sel == NONE || sel == cur) {
    return 0;
  }
  *a = sel < cur ? sel : cur;
  *b = sel < cur ? cur : sel;
  return 1;
}
/* the lines from position p0 to p1 drawn again (the selection changed) */
static void
sel_redraw(tpos p0, tpos p1)
{
  unsigned char ra, rb, j;
  tpos t;
  if(p0 > p1) {
    t = p0; p0 = p1; p1 = t;
  }
  ra = p0 < ls[0] ? 0 : row_of(p0);
  rb = row_of(p1);
  if(ra == 255) {
    return;                             /* below the view */
  }
  if(rb == 255) {
    rb = p1 < ls[0] ? 255 : nv > 0 ? nv - 1 : 0;
    if(rb == 255) {
      return;
    }
  }
  for(j = ra; j <= rb && j < nv; ++j) {
    draw_line(j);
  }
}
static void
sel_clear(void)
{
  tpos a, b;
  if(sel_range(&a, &b)) {
    sel = NONE;
    sel_redraw(a, b);
  }
  sel = NONE;
}
/* the font in force at p (the code at p not counted) */
static struct st
font_at(tpos p)
{
  return state_at(p);
}
/* bytes a .. b - 1 taken out; the text after them keeps its font, the
   paragraphs after keep their rulers, a ruler left inside a paragraph
   goes */
static void
cut_part(tpos a, tpos b)
{
  struct st fb, fa, t;
  tpos q, k;
  unsigned char c[CODE];
  fb = state_at(b);                     /* the font after the part */
  q = para_back(b);
  t = state_at(q);
  para_start(q, &t);                    /* the ruler of b's paragraph */
  pin_next(b, &t.r);                    /* the paragraphs after keep it */
  for(k = b - a; k; --k) {
    delete_at(a);
  }
  if(a < len && char_at(a) == RULER && !PSTART(a)) {
    for(k = 0; k < RLEN; ++k) {         /* a ruler inside a paragraph: gone */
      delete_at(a);
    }
  }
  q = a;
  q = past_ruler(q);
  fa = state_at(q);
  if(!font_eq(&fa, &fb) && !(q < len && char_at(q) == ESC)) {
    make_code(c, &fb);
    ins(q, c, CODE);
  }
  cur = a;
  sel = NONE;
  modified = 1;
}
static void
cut_range(tpos a, tpos b)
{
  tpos top = ls[0];
  if(a >= b) {
    return;
  }
  cut_part(a, b);
  refresh(top > a ? a : top);
  cursor_show();                        /* the cursor's line and x known again */
  cursor_off();
}
/* the selection cut, if there is one; 1 if there was */
static unsigned char
cut_sel(void)
{
  tpos a, b;
  if(sel_range(&a, &b)) {
    cut_range(a, b);
    return 1;
  }
  return 0;
}
/* n letters typed at once (geoWrite's way with keys that came while the
   screen was being drawn: put in together, the lines laid out and drawn
   once): as typed does in its general case */
static void
typed_n(const unsigned char *t, unsigned char n)
{
  unsigned char r = curl, i;
  struct st s;
  if(PSTART(cur)) {                     /* (past the codes opening a paragraph) */
    unsigned char k;
    while((k = code_at(cur, &s)) != 0 && char_at(cur) != PIC) {
      cur += k;
    }
  }
  for(i = 0; i < n && insert_at(cur + i, t[i]); ++i) ;
  if(!i) {
    return;
  }
  shift_lines(r, i);
  cur += i;
  if((r == 0 || (back_from(r) == 0 && (cut_top() || midword(ls[1])))) && top_moved()) {
    return;
  }
  lo_ok = cur;                          /* (plain letters: lines past them drawn,
                                           quicker than shifted, as in typed) */
  layout_from(back_from(r), r, r);
  lo_ok = NONE;
}
#define LETTER(k) (((k) >= 32 && (k) < 127) || ((k) >= 0xa0 && (k) <= 0xff))
/* c typed, in the selection's place; with the letters typed after it
   that wait already (a Backspace among them takes one back), all at once */
static void
type_over(unsigned char c)
{
  unsigned char t[32], n = 1;
  unsigned short k;
  cut_sel();
  t[0] = c;
  if(LETTER(c) && curl < nv) {
    while(n < sizeof t && (k = ctk_arch_peekkey()) != 0) {
      if(LETTER(k)) {
        t[n++] = (unsigned char)k;
      } else if(k == CH_DEL && n > 0) {
        --n;
      } else {
        break;                          /* (another key: the desktop's, after these) */
      }
      ctk_arch_getkey();
    }
  }
  if(n == 1) {
    typed(t[0]);
  } else if(n > 1) {
    typed_n(t, n);
  }
}
/* the selection to the clipboards; 0: none, or no memory */
FARS static unsigned char
copy_sel(void) __far
{
  tpos a, b, p;
  unsigned short n = 0, m = 0;
  unsigned char __far *pl;
  struct st t;
  unsigned char k;
  if(!sel_range(&a, &b)) {
    return 0;
  }
  if(b - a > 60000UL) {
    message = "Too much to copy";
    return 0;
  }
  if(rich != NULL) {
    fmemfree(rich);
    rich = NULL;
  }
  rich = fmemalloc((unsigned short)(b - a) + CODE);
  pl = fmemalloc((unsigned short)(b - a) + 1);
  if(rich == NULL || pl == NULL) {
    if(pl != NULL) fmemfree(pl);
    message = "No memory";
    return 0;
  }
  t = font_at(a);                       /* the font it starts with */
  {
    unsigned char cd[CODE];
    make_code(cd, &t);
    for(n = 0; n < CODE; ++n) {
      rich[n] = cd[n];
    }
  }
  for(p = a; p < b; ++p) {
    unsigned char c = char_at(p);
    rich[n++] = c;
    if(ISCODE(c) && (k = code_at(p, &t)) != 0) {
      for(++p, --k; k && p < b; --k, ++p) {
        rich[n++] = char_at(p);
      }
      --p;
      continue;
    }
    if(!ISFIELD(c)) {
      pl[m++] = c;
    }
  }
  nrich = n;
  if(!clip_put(pl, m)) {
    message = "No memory";
    fmemfree(pl);
    return 0;
  }
  fmemfree(pl);
  rich_ver = clip_version();
  return 1;
}
/* the clipboard put in at the cursor (the selection first taken out) */
FARS static void
paste(void) __far
{
  const unsigned char __far *src;
  unsigned short n, i = 0;
  unsigned char isrich, c, rulers = 0, cd[CODE];
  tpos p;
  dpos top;
  struct st fc, t, pr;
  cut_sel();
  top = WD(ls[0]);
  isrich = rich != NULL && clip_version() == rich_ver;
  if(isrich) {
    src = rich;
    n = nrich;
  } else {
    n = clip_get(&src);
  }
  if(n == 0) {
    return;
  }
  cur = past_ruler(cur);                /* the paragraph's ruler stays first */
  x_of(curl, cur, &fc);                 /* the font at the cursor */
  p = para_back(cur);
  pr = state_at(p);
  para_start(p, &pr);                   /* its paragraph's ruler */
  p = cur;
  if(isrich && n >= CODE + RLEN && src[CODE] == RULER) {
    i = CODE + RLEN;
    if(PSTART(p)) {
      if(!ins(p, src + CODE, RLEN)) {   /* a paragraph's start: its ruler first */
        goto full;
      }
      p += RLEN;
      rulers = 1;
    }                                   /* (not in the middle of a paragraph) */
    if(!ins(p, src, CODE)) {
      goto full;
    }
    p += CODE;
  }
  for(; i < n; ++i) {
    if(len > wmax + 3 * BLK && !hf_on) {   /* a long paste: the window moves on with it */
      dpos d = WD(p);
      w_move(d, 2);
      p = (tpos)(d - wbase);
    }
    c = src[i];
    if(!isrich && c != '\n' && c != '\t' && c != PB && c < 32) {
      continue;                         /* plain text: no control bytes */
    }
    if(c == PB && hf_on) {
      continue;                         /* no pages in a header */
    }
    if(c == RULER) {
      rulers = 1;
    }
    if(ISCODE(c) && isrich) {            /* a code whole, or not at all */
      unsigned char m = c == RULER ? RLEN : CODE;
      if(i + m > n || !ins(p, src + i, m)) {
        goto full;
      }
      p += m;
      i += m - 1;
      continue;
    }
    if(!insert_at(p++, c)) {
      --p;
      goto full;
    }
  }
  if(isrich) {                          /* the font after it as before */
    t = state_at(p);
    if(!font_eq(&t, &fc)) {
      make_code(cd, &fc);
      if(!ins(p, cd, CODE)) {
        goto full;
      }
      p += CODE;
    }
    if(rulers) {
      pin_next(p, &pr.r);               /* the paragraphs after keep theirs */
    }
  }
  cur = p;
  sel = NONE;
  modified = 1;
  refresh(w_in(top, cur));
  return;
full:
  message = "Memory full";
  cur = p;
  refresh(w_in(top, cur));
}
/* a style, font or size given to the whole selection: the codes inside
   changed in place, one at its start, one at its end for what follows */
FARS static void
format_sel(unsigned char what) __far
{
  tpos a, b, p, top = ls[0];
  struct st sa, sb, t;
  unsigned char n, v, cd[CODE];
  if(!sel_range(&a, &b)) {
    return;
  }
  sa = state_at(a);
  sb = state_at(b);
  v = change_to(what, &sa);
  for(p = a; p < b; ++p) {              /* the codes inside: changed in place */
    if(char_at(p) == ESC && (n = code_at(p, &t)) == CODE) {
      change(&t, what, v);
      put_at(p + 1, t.fam + 32);
      put_at(p + 2, t.pt + 32);
      put_at(p + 3, t.sty + 64);
      p += CODE - 1;
    } else if(char_at(p) == RULER && code_at(p, &t)) {
      p += RLEN - 1;
    }
  }
  xc_ok = 0;
  make_code(cd, &sb);                   /* after: as before */
  p = b;
  p = past_ruler(p);
  if(!ins(p, cd, CODE)) {
    refresh(top > a ? a : top);
    return;
  }
  a = past_ruler(a);                    /* the ruler stays first */
  change(&sa, what, v);
  make_code(cd, &sa);
  if(!ins(a, cd, CODE)) {
    refresh(top > a ? a : top);
    return;
  }
  if(sel > cur) {                       /* the selection over the same letters */
    sel += CODE;
  } else {
    cur += CODE;
  }
  modified = 1;
  refresh(top > a ? a : top);
}
/*---------------------------------------------------------------------------*/
/* Search and replace, as geoWrite 2.1 has it: the letters matched
   whatever their fonts (codes between them skipped), upper and lower
   case alike; whole words or any part of one; in all the text or in the
   cursor's page. Found: selected. */

static unsigned char
lower(unsigned char c)
{
  return (c >= 'A' && c <= 'Z') || (c >= 0xc0 && c <= 0xde && c != 0xd7) ? c + 32 : c;
}
static unsigned char
wordch(unsigned char c)
{
  return (c >= '0' && c <= '9') || (lower(c) >= 'a' && lower(c) <= 'z') || c >= 0xc0;
}
/* the letter before p, codes skipped; 0 if none */
static unsigned char
letter_before(tpos p)
{
  while(p > 0) {
    unsigned char c = char_at(p - 1);
    if(c != END) {
      return c;
    }
    p -= p >= CODE && (char_at(p - CODE) == ESC || char_at(p - CODE) == PIC) ? CODE : RLEN;
  }
  return 0;
}
/* the letter at p or after it, codes skipped; 0 if none */
static unsigned char
letter_at(tpos p)
{
  struct st t;
  unsigned char n;
  while(p < len && (n = code_at(p, &t)) != 0) {
    p += n;
  }
  return p < len ? char_at(p) : 0;
}
/* the search word matched at p (a letter): where the match ends; NONE */
FARS static tpos
match_at(tpos p, tpos e) __far
{
  const unsigned char *w = (const unsigned char *)ftext;
  struct st t;
  unsigned char n;
  if(lower(char_at(p)) != lower(*w)) {
    return NONE;
  }
  for(++p, ++w; *w; ++w) {
    while(p < e && (n = code_at(p, &t)) != 0) {
      p += n;
    }
    if(p >= e || lower(char_at(p)) != lower(*w)) {
      return NONE;
    }
    ++p;
  }
  return p;
}
/* the next match from document place d on, before e: its start (DNONE:
   none), *end; the window goes along */
FARS static dpos
find_from(dpos d, dpos e, dpos *end) __far
{
  struct st t;
  unsigned char n;
  tpos m, p, q;
  if(ftext[0] == 0) {
    return DNONE;
  }
  while(d < e) {
    if((p = w_fwd(d)) == NONE) {
      break;
    }
    q = e - wbase < len ? (tpos)(e - wbase) : len;
    if(wafter && len > wmax / 8 && q > len - wmax / 8) {
      q = len - wmax / 8;               /* (the window moves on before the end) */
    }
    while(p < q) {
      if((n = code_at(p, &t)) != 0) {
        p += n;
        continue;
      }
      if((m = match_at(p, (tpos)(e - wbase < len ? e - wbase : len))) != NONE
         && (!fwhole || (!wordch(letter_before(p)) && !wordch(letter_at(m))))) {
        *end = WD(m);
        return WD(p);
      }
      ++p;
    }
    d = WD(p);
  }
  return DNONE;
}
/* where the search goes: all the text, or the cursor's page */
FARS static void
find_scope(dpos *s, dpos *e) __far
{
  *s = 0;
  *e = DLEN;
  if(fpage && !hf_on) {
    struct st st;
    unsigned short n = lpg[curl < nv ? curl : 0];
    *s = page_start(n, &st);
    if(page_start(n + 1, &st) > *s) {
      *e = page_start(n + 1, &st);
    }
  }
}
/* the match a .. b (in the document) shown selected */
FARS static void
find_show(dpos a, dpos b) __far
{
  tpos top;
  cursor_off();
  sel = NONE;
  cur = w_at(a);
  top = ls[0];
  sel = cur;
  cur = (tpos)(b - wbase);
  if(top == NONE || row_of(sel) == 255 || row_of(cur) == 255) {
    top = sel;                          /* out of the view: from its line */
  }
  refresh(top);
}
/* the next match after the cursor (from the scope's start past its
   end); 0 if none */
FARS static unsigned char
find_next(void) __far
{
  dpos s, e, a, b, from = WD(cur);
  find_scope(&s, &e);
  if(from < s || from > e) {
    from = s;
  }
  w_park();
  a = find_from(from, e, &b);
  if(a == DNONE && from > s) {
    a = find_from(s, e, &b);            /* round again from the start */
  }
  w_unpark();
  if(a == DNONE) {
    message = "Not found";
    return 0;
  }
  find_show(a, b);
  return 1;
}
/* the match a .. b replaced (no drawing); where the replacement ends */
FARS static tpos
replace_at(tpos a, tpos b) __far
{
  unsigned char k;
  cut_part(a, b);
  for(k = 0; rtext[k]; ++k) {
    if(!insert_at(a + k, (unsigned char)rtext[k])) {
      break;
    }
  }
  return a + k;
}
/* the selection replaced if it is a match, then the next one found */
FARS static void
find_replace(void) __far
{
  tpos a, b, top = ls[0];
  dpos m = DNONE, f = DNONE;
  if(sel_range(&a, &b)) {
    w_park();
    f = find_from(WD(a), WD(b), &m);
    w_unpark();
    if(f != WD(a) || m != WD(b)) {
      f = DNONE;
    }
  }
  if(f != DNONE) {
    cursor_off();
    cur = replace_at(a, b);
    sel = NONE;
    refresh(top > a ? a : top);
  }
  find_next();
}
/* every match in the scope replaced; how many said */
/* (through the document: the window goes along, the view's places kept
   as the document's and put back after) */
FARS static void
find_all(void) __far
{
  static char said[24];
  dpos s, e, a, b, top = WD(ls[0]), first = DNONE, c = WD(cur);
  unsigned short n = 0;
  long d;
  char *q;
  find_scope(&s, &e);
  cursor_off();
  sel_clear();                          /* (drawn again: none may be found) */
  for(a = s; (a = find_from(a, e, &b)) != DNONE; ++n) {
    dpos l0 = DLEN;
    if(first == DNONE) {
      first = a;
    }
    a = WD(replace_at((tpos)(a - wbase), (tpos)(b - wbase)));
    d = (long)DLEN - (long)l0;
    e += d;
    if(c > b) {
      c += d;
    } else if(c > a) {
      c = a;
    }
  }
  cur = w_at(c);
  if(n == 0) {
    message = "Not found";
    return;
  }
  if(top > first) {
    top = first;
  }
  refresh(w_in(top, cur));
  q = said + sizeof(said);
  *--q = 0;
  memcpy(q -= 9, " replaced", 9);
  do {
    *--q = '0' + n % 10;
  } while((n /= 10) != 0);
  message = q;
}
FARS static void
find_dialog(void) __far
{
  tpos a, b;
  if(sel_range(&a, &b) && b - a <= FINDLEN) {     /* a short selection: the word to find */
    unsigned char k = 0;
    struct st t;
    unsigned char n;
    for(; a < b && k < FINDLEN; ) {
      if((n = code_at(a, &t)) != 0) {
        a += n;
        continue;
      }
      ftext[k++] = char_at(a++);
    }
    ftext[k] = 0;
  }
  fte.xpos = strlen(ftext);
  rte.xpos = strlen(rtext);
  fte.state = rte.state = CTK_TEXTENTRY_NORMAL;
  fwbut.text = fwhole ? "Whole" : "Parts";
  fpbut.text = fpage ? "Page  " : "All   ";
  ctk_dialog_new(&fdlg, 28, 6);
  CTK_WIDGET_ADD(&fdlg, &flab1);
  CTK_WIDGET_ADD(&fdlg, &fte);
  CTK_WIDGET_ADD(&fdlg, &flab2);
  CTK_WIDGET_ADD(&fdlg, &rte);
  CTK_WIDGET_ADD(&fdlg, &flab3);
  CTK_WIDGET_ADD(&fdlg, &fwbut);
  CTK_WIDGET_ADD(&fdlg, &flab4);
  CTK_WIDGET_ADD(&fdlg, &fpbut);
  CTK_WIDGET_ADD(&fdlg, &fnext);
  CTK_WIDGET_ADD(&fdlg, &frep);
  CTK_WIDGET_ADD(&fdlg, &fall);
  CTK_WIDGET_ADD(&fdlg, &fback);
  CTK_WIDGET_FOCUS(&fdlg, &fte);
  ctk_dialog_open(&fdlg);
  fopen_ = 1;
}

/* an action starts a step (typing: letters typed one after another
   stay in one step) */
static void
u_step(unsigned char typing)
{
  if(typing && utyping && !upend) {
    return;
  }
  utyping = typing;
  upend = 1;
  ufull = 0;
  upcur = WD(cur);
}
/* a step played back (undo) or forward (redo); its changes may be
   anywhere in the document: the window goes to each */
FARS static void
u_play(unsigned char back) __far
{
  unsigned long e;
  dpos p, lo = DNONE, c = WD(cur), top = ls[0] != NONE ? WD(ls[0]) : c;
  tpos q;
  unsigned char t;
  upend = utyping = 0;
  if(ulog == NULL || (back ? uhead == utail : uhead == utop)) {
    message = back ? "Nothing to undo" : "Nothing to redo";
    return;
  }
  urec = 0;
  if(!back) {
    uhead = (uhead + 1) % ULOG;         /* past the step's mark */
  }
  for(;;) {
    if(back) {
      if(uhead == utail) {
        break;                          /* (nothing older kept) */
      }
      uhead = (uhead + ULOG - 1) % ULOG;
    } else if(uhead == utop || U_TYPE(ulog[uhead]) == U_MARK) {
      break;
    }
    e = ulog[uhead];
    t = (unsigned char)U_TYPE(e);
    p = U_POS(e);
    if(t == U_MARK) {
      c = p;                            /* (back) the cursor as it was */
      break;
    }
    if((q = w_at(p)) == NONE) {
      message = "Memory full";
      break;
    }
    if(t == U_PUT) {
      put_at(q, char_at(q) ^ U_BYTE(e));
      c = p;
    } else if((t == U_INS) == back) {   /* put in: taken out again, and the reverse */
      delete_at(q);
      c = p;
    } else {
      insert_at(q, U_BYTE(e));
      c = p + 1;
    }
    if(p < lo) {
      lo = p;
    }
    if(!back) {
      uhead = (uhead + 1) % ULOG;
    }
  }
  urec = 1;
  if(c > DLEN) {
    c = DLEN;
  }
  cur = w_at(c);
  sel = NONE;
  modified = 1;
  if(top > lo) {
    top = lo;
  }
  refresh(w_in(top, cur));
}

/* a picture (w by h pixels, rows of bits taken over) put in at the
   cursor */
FARS static void
pic_put(unsigned char __far *bits, unsigned short w, unsigned char h) __far
{
  unsigned char cd[CODE];
  tpos a, b, top = ls[0];
  if(npic == MAXPIC) {
    fmemfree(bits);
    message = "Too many pictures";
    return;
  }
  if(sel_range(&a, &b)) {
    cut_range(a, b);
    top = ls[0];
  }
  cur = past_ruler(cur);                /* (the ruler stays first in its paragraph) */
  pics[npic].bits = bits;
  pics[npic].w = w;
  pics[npic].h = h;
  cd[0] = PIC;
  cd[1] = 32 + npic / 64;
  cd[2] = 32 + npic % 64;
  cd[3] = 32;
  cd[4] = END;
  ++npic;
  cursor_off();
  if(ins(cur, cd, CODE)) {
    cur += CODE;
  }
  refresh(top);
}

static struct ruler shown;             /* the ruler bar shows this one */
static unsigned char shown_ok, grab;    /* grab: 1 left, 2 first line, 3 right, 4 + tab */
static unsigned char rtf = 1;           /* the file is RTF */
/* a new text: only its first page known */
static void
pages_reset(void)
{
  npg = 1;
  pgt[0].pos = 0;
  pgt[0].st = plain;
  pdirty = DNONE;
}
/* The header or the footer edited (w 1 or 2) in the window instead of
   the text, or (w 0, or the one being edited again) the text back as it
   was left: its view, its cursor, its pages. A header has no pages: it
   lies in the page's top margin, the footer in its bottom one, as many
   lines as there is room for. */
static dpos hv_cur, hv_top, hv_pdirty;   /* (the text's, in the document) */
static struct st hv_topst;
static unsigned short hv_npg, hv_pbh;
static void refresh(tpos top);
/* the text's view as it was left */
FARS static void
hf_back(void) __far
{
  tpos top = w_in(hv_top, NONE);
  if(top == NONE) {
    refresh(cur);
  } else {
    view_from(top, hv_topst);
  }
}
FARS static void
hf_view(unsigned char w) __far
{
  unsigned char was = hf_on;
  sel = NONE;
  u_clear();                            /* (the history is the text's in the engine) */
  cursor_off();
  if(was) {
    hf_swap_out();
    npg = hv_npg;
    pdirty = hv_pdirty;
    pbh = hv_pbh;
    cur = w_at(hv_cur);
    if(w == was) {
      w = 0;
    }
    if(w == 0) {
      hf_back();
      shown_ok = 0;
      return;
    }
  }
  if(w == 0) {
    return;
  }
  if(!was) {                            /* (from the other one: the text's as kept) */
    hv_cur = WD(cur);
    hv_top = WD(ls[0]);
    hv_topst = lst[0];
    hv_npg = npg;
    hv_pdirty = pdirty;
    hv_pbh = pbh;
  }
  if(!hf_swap_in(w)) {
    message = "No memory";
    hf_back();
    return;
  }
  npg = 1;                              /* one long page */
  pdirty = DNONE;
  pbh = 0xffff;
  if(fields_now()) {
    hv_pdirty = 0;                      /* (fields in the text may now be wider) */
  }
  cur = 0;
  view_from(0, plain);
  shown_ok = 0;
}
FARS static void
start_over(void) __far
{
  if(hf_on) {
    hf_view(0);
  }
  sel = NONE;
  u_clear();
  if(!start_text()) {
    message = "No memory";
  }
  cur = 0;
  want = MARGIN;
  modified = 0;
  rtf = 1;
  titlepg = 0;
  pg1 = 1;
  pages_reset();
  view_from(0, plain);
  curl = 0;
}
/*---------------------------------------------------------------------------*/
/* Files. RTF is the word processor's own format: what it keeps (fonts,
   sizes, styles, rulers) written as RTF says it, so that Word,
   LibreOffice, AbiWord and WordPad open it; their RTF read back as far as
   it maps (the rest skipped). Sizes stay in points; the text area stands
   for an A4 page, margins and tabs scaled to it. Plain text (a name
   ending in .txt, or a file that was plain text when opened) is the
   letters only. A new name without an extension gets .rtf. */

static char iob[256];                   /* the file's bytes through here */
static unsigned short ion, iop;
static int iofd;
static unsigned char iobad;

/* the name ends in .e (e: three lower-case letters) */
FARS static unsigned char
ends(const char *n, const char *e) __far
{
  unsigned short k = strlen(n);
  return k > 4 && n[k - 4] == '.' && (n[k - 3] | 32) == e[0] && (n[k - 2] | 32) == e[1]
    && (n[k - 1] | 32) == e[2];
}
static unsigned long iocount;           /* bytes written so far */
FARS static void
out(char c) __far
{
  ++iocount;
  iob[ion++] = c;
  if(ion == sizeof(iob)) {
    if(write(iofd, iob, ion) != (int)ion) {
      iobad = 1;
    }
    ion = 0;
  }
}
FARS static void
outs(const char *t) __far
{
  while(*t) {
    out(*t++);
  }
}
/* a control word with its number */
FARS static void
outw(const char *w, long v) __far
{
  char d[12], *q = d + sizeof(d);
  unsigned char neg = v < 0;
  out('\\');
  outs(w);
  if(neg) {
    v = -v;
  }
  *--q = 0;
  do {
    *--q = '0' + (char)(v % 10);
  } while((v /= 10) != 0);
  if(neg) {
    out('-');
  }
  outs(q);
}
FARS static void
out_font(const struct st *t) __far
{
  outw("plain\\f", t->fam);
  outw("fs", t->pt * 2);
  if(t->sty & S_BOLD) outs("\\b");
  if(t->sty & S_ITALIC) outs("\\i");
  if(t->sty & S_UNDER) outs("\\ul");
  if(t->sty & S_OUTLINE) outs("\\outl");
  if(t->sty & S_SUPER) outs("\\super");
  if(t->sty & S_SUB) outs("\\sub");
  if(!(t->sty & (S_SUPER | S_SUB))) {
    outs("\\nosupersub");             /* (LibreOffice keeps a raised text raised
                                           past \plain, and loses what follows) */
  }
  out(' ');
}
/* the text area stands for an A4 page, 11906 twips wide (no page margins
   in the file: they are the paragraphs' indents) */
#define PAPERW 11906L
FARS static long
px_tw(long px) __far
{
  return (px * PAPERW + pgw / 2) / pgw;
}
FARS static void
out_ruler(const struct ruler *r) __far
{
  static const char *const q[] = {"\\ql", "\\qc", "\\qr", "\\qj"};
  unsigned char i;
  outs("\\pard");
  outs(q[r->align & 3]);
  outw("li", px_tw(r->left));
  outw("fi", px_tw(r->indent) - px_tw(r->left));
  outw("ri", px_tw(r->right));
  if(r->spacing) {
    outw("sl", r->spacing == 1 ? 360 : 480);
    outs("\\slmult1");
  }
  for(i = 0; i < NTAB && r->tab[i]; ++i) {
    if(r->tab[i] & TAB_DEC) {
      outs("\\tqdec");
    }
    outw("tx", px_tw(TABPOS(r->tab[i])));
  }
}
/* picture pic_n as RTF: a PNG (the deflate blocks stored, not packed:
   Word, LibreOffice and the others read it), in hexadecimal */
static unsigned long pcrc, padl;
static unsigned char pnl;
FARS static void
png_b(unsigned char b, unsigned char z) __far
{
  static const char hex[] = "0123456789abcdef";
  unsigned char k;
  pcrc ^= b;
  for(k = 0; k < 8; ++k) {
    pcrc = pcrc & 1 ? (pcrc >> 1) ^ 0xedb88320UL : pcrc >> 1;
  }
  if(z) {                               /* the zlib data's Adler-32 */
    unsigned long a = (padl & 0xffff) + b, c = padl >> 16;
    if(a >= 65521UL) {
      a -= 65521UL;
    }
    c += a;
    if(c >= 65521UL) {
      c -= 65521UL;
    }
    padl = c << 16 | a;
  }
  out(hex[b >> 4]);
  out(hex[b & 15]);
  if(++pnl == 39) {
    out('\n');
    pnl = 0;
  }
}
FARS static void
png_w(unsigned long v) __far
{
  png_b((unsigned char)(v >> 24), 0);
  png_b((unsigned char)(v >> 16), 0);
  png_b((unsigned char)(v >> 8), 0);
  png_b((unsigned char)v, 0);
}
FARS static void
png_chunk(unsigned long n, const char *type) __far
{
  png_w(n);
  pcrc = 0xffffffffUL;
  while(*type) {
    png_b(*type++, 0);
  }
}
FARS static void
out_pic(void) __far
{
  static const unsigned char sig[] = {0x89, 'P', 'N', 'G', 13, 10, 26, 10};
  struct pic *q = &pics[pic_n];
  unsigned short bw = (q->w + 7) >> 3, raw = (bw + 1) * q->h, r, i;
  unsigned char __far *row = q->bits;
  outs("{\\pict\\pngblip");
  outw("picw", q->w);
  outw("pich", q->h);
  outw("picwgoal", px_tw(q->w));
  outw("pichgoal", px_tw(q->h));
  out('\n');
  pnl = 0;
  for(i = 0; i < 8; ++i) {
    png_b(sig[i], 0);
  }
  png_chunk(13, "IHDR");
  png_w(q->w);
  png_w(q->h);
  png_b(1, 0);                          /* 1 bit, grey, no interlace */
  for(i = 0; i < 4; ++i) {
    png_b(0, 0);
  }
  png_w(pcrc ^ 0xffffffffUL);
  png_chunk(2 + 5 + raw + 4, "IDAT");
  png_b(0x78, 0);
  png_b(0x01, 0);
  png_b(0x01, 0);                       /* the last block, stored */
  png_b((unsigned char)raw, 0);
  png_b((unsigned char)(raw >> 8), 0);
  png_b((unsigned char)~raw, 0);
  png_b((unsigned char)(~raw >> 8), 0);
  padl = 1;
  for(r = 0; r < q->h; ++r, row += bw) {
    png_b(0, 1);                        /* no filter */
    for(i = 0; i < bw; ++i) {
      png_b(~row[i], 1);                /* (in PNG 1 is white) */
    }
  }
  png_w(padl);
  png_w(pcrc ^ 0xffffffffUL);
  png_chunk(0, "IEND");
  png_w(pcrc ^ 0xffffffffUL);
  outs("}");
}
static void write_text(void) FARC;
FARS static void
write_rtf(void) __far
{
  /* the faces other programs have that look most like them, read back as
     the GEOS ones by their number when \generator says Alci Write (the
     GEOS names once went in \falt groups inside the table, which simple
     readers, os8088's WORD and SCRIBE, take for its end) */
  static const char *const names[NFAM] = {
    "\\fswiss Verdana",
    "\\fswiss Arial",
    "\\fswiss Arial Narrow",
    "\\fmodern Courier New",
    "\\fswiss Arial",
    "\\froman Times New Roman",
    "\\fmodern Courier New"
  };
  unsigned char f;
  outs("{\\rtf1\\ansi\\ansicpg1252\\deff1{\\*\\generator Alci Write;}{\\fonttbl");
  for(f = 0; f < NFAM; ++f) {
    out('{');
    outw("f", f);
    outs(names[f]);
    outs(";}");
  }
  outs("}\n");
  outw("paperw", PAPERW);
  outs("\\margl0\\margr0");
  if(titlepg) {
    outs("\\titlepg");
  }
  if(pg1 != 1) {
    outw("pgnstarts", pg1);
    outs("\\pgnrestart");
  }
  out('\n');
  for(f = 0; f < 2; ++f) {              /* the header, the footer */
    if(hf_len(f) && hf_swap_in(f + 1)) {
      outs(f ? "{\\footer " : "{\\header ");
      write_text();
      outs("\\par}\n");
      hf_swap_out();
    }
  }
  write_text();
  outs("}\n");
}
/* the text in the engine, paragraph after paragraph (the window going
   through the document) */
FARS static void
write_text(void) __far
{
  tpos p, lim;
  unsigned char c, n, start = 1;
  struct st t = plain;
  for(p = w_fwd(0), iobad |= p == NONE, lim = w_lim(); p < len; ++p) {
    if(p >= lim) {                      /* (near the window's end: it moves on) */
      if((p = w_fwd(WD(p))) == NONE) {
        iobad = 1;                      /* (no memory for the window) */
        break;
      }
      lim = w_lim();
    }
    c = char_at(p);
    if(start) {                         /* a paragraph's start: its ruler, the font */
      code_at(p, &t);
      out_ruler(&t.r);
      out_font(&t);
      start = 0;
    }
    if(ISCODE(c) && (n = code_at(p, &t)) != 0) {
      if(c == ESC) {
        out_font(&t);
      } else if(c == PIC && PIC_W) {
        out_pic();
      }
      p += n - 1;
      continue;
    }
    if(c == '\n') {
      outs("\\par\n");
      start = 1;
    } else if(c == PB) {
      outs("\\page\n");
    } else if(ISFIELD(c)) {
      static const char *const inst[] = {"PAGE", "DATE \\\\@ \"d MMM yyyy\"", "TIME \\\\@ \"HH:mm\""};
      outs("{\\field{\\*\\fldinst ");
      outs(inst[c - F_PAGE]);
      outs("}{\\fldrslt ");
      outs(fld_text(c));
      outs("}}");
    } else if(c == '\t') {
      outs("\\tab ");
    } else if(c == '\\' || c == '{' || c == '}') {
      out('\\');
      out(c);
    } else if(c >= 0x80) {
      static const char hex[] = "0123456789abcdef";
      outs("\\'");
      out(hex[c >> 4]);
      out(hex[c & 15]);
    } else {
      out(c);
    }
  }
}
FARS static void
write_txt(void) __far
{
  tpos p, lim;
  unsigned char c, n;
  struct st t;
  for(p = w_fwd(0), iobad |= p == NONE, lim = w_lim(); p < len; ++p) {
    if(p >= lim) {
      if((p = w_fwd(WD(p))) == NONE) {
        iobad = 1;
        break;
      }
      lim = w_lim();
    }
    c = char_at(p);
    if(ISCODE(c) && (n = code_at(p, &t)) != 0) {
      p += n - 1;
      continue;
    }
    if(ISFIELD(c)) {
      outs(fld_text(c));
      continue;
    }
    out(c);
  }
}
FARS static void
store(void) __far
{
  {
    char *d = strrchr(filename, '/');
    if(strchr(d ? d : filename, '.') == NULL && strlen(filename) + 4 < sizeof(filename)) {
      strcat(filename, ".rtf");
      rtf = 1;
    }
  }
  iofd = open(filename, O_WRONLY | O_CREAT | O_TRUNC, 0644);
  if(iofd < 0) {
    message = "Cannot save";
    return;
  }
  if(ends(filename, "txt")) {
    rtf = 0;
  } else if(ends(filename, "rtf")) {
    rtf = 1;
  }
  ion = 0;
  iobad = 0;
  {
    unsigned char w = hf_on;            /* (a header being edited: put back first) */
    if(w) {
      hf_swap_out();
    }
    w_park();
    if(rtf) {
      write_rtf();
    } else {
      write_txt();
    }
    w_unpark();
    if(w) {
      hf_swap_in(w);
    }
  }
  if(ion && write(iofd, iob, ion) != (int)ion) {
    iobad = 1;
  }
  close(iofd);
  if(iobad) {
    message = "Disk full?";
    return;
  }
  modified = 0;
  message = rtf ? "Saved (RTF)" : "Saved (plain text)";
}

/* reading: the bytes one at a time; -1 at the end */
FARS static int
in(void) __far
{
  if(iop == ion) {
    int k = read(iofd, iob, sizeof(iob));
    if(k <= 0) {
      return -1;
    }
    ion = k;
    iop = 0;
  }
  return (unsigned char)iob[iop++];
}
static unsigned short lb_;              /* the block being filled */
static dpos ldoc;                       /* the document's length, as it is read */
FARS static unsigned char
emit(unsigned char c) __far
{
  if(dblen[lb_] == LFILL) {
    if(an == MAXBLK) {
      return 0;
    }
    wkeep = lb_;                        /* (not written out: being filled) */
    dblk[an] = new_block();
    wkeep = 0xffff;
    if(dblk[an] == NULL) {
      return 0;
    }
    dblen[an] = 0;
    lb_ = an++;
  }
  dblk[lb_][dblen[lb_]++] = c;
  ++ldoc;
  return 1;
}

FARS static void
load(char *name) __far
{
  int c;
  unsigned char ok = 1;
  iofd = open(name, O_RDONLY);
  if(iofd < 0) {
    message = "Cannot open";
    return;
  }
  if(hf_on) {
    hf_view(0);
  }
  if(!start_text()) {
    close(iofd);
    message = "No memory";
    return;
  }
  u_clear();
  sel = NONE;
  titlepg = 0;
  pg1 = 1;
  lb_ = 0;
  ldoc = 0;
  ion = iop = 0;
  c = in();
  rtf = 0;
  if(c == '{' || c == 'P') {
    static const char sig[] = "\\rtf", zip[] = "K\003\004";
    unsigned char k, z = c == 'P';
    const char *g = z ? zip : sig;
    for(k = 0; g[k] && in() == g[k]; ++k) ;
    if(g[k] == 0) {                     /* RTF, .docx: read by the importer (wpin.c) */
      static struct wpin rq;
      rtf = 1;
      memset(&rq, 0, sizeof(rq));
      rq.magic = WPIN_MAGIC;
      rq.what = z ? WPIN_DOCX : WPIN_RTF;
      rq.name = name;
      rq.blk = dblk;
      rq.blen = dblen;
      rq.nblk = &an;
      rq.len = &ldoc;
      rq.area = area;
      rq.nareas = &nareas;
      rq.freelist = &freelist;
      rq.wf = &wf;
      rq.hf = hf;
      rq.pics = pics;
      rq.npic = &npic;
      rq.titlepg = &titlepg;
      rq.pg1 = &pg1;
      rq.pgw = pgw;
      rq.err = "No importer (wpin.prg)";
      close(iofd);
      iofd = -1;
      LOADER_LOAD("wpin.prg", (char *)&rq);
      if(rq.err != NULL) {
        message = rq.err;
      }
    } else {                            /* not RTF after all: from the start */
      lseek(iofd, 0L, SEEK_SET);
      ion = iop = 0;
      c = in();
    }
  }
  if(!rtf) {
    for(; c >= 0 && ok; c = in()) {     /* plain text: no control bytes but */
      if(c == '\n' || c == '\t' || c == PB || c >= 32) {       /* lines, tabs, pages */
        ok = emit((unsigned char)c);
      }
    }
  }
  if(!ok) {
    message = "Too long: cut";
  }
  if(iofd >= 0) {
    close(iofd);
  }
  if(name != filename) {
    strcpy(filename, name);
  }
  {
    unsigned short k = strlen(filename);
    if(rtf && k > 5 && filename[k - 5] == '.' && (filename[k - 4] | 32) == 'd'
       && (filename[k - 1] | 32) == 'x') {
      strcpy(filename + k - 4, "rtf");  /* x.docx: saved as x.rtf */
      if(message == NULL) {
        message = "Read from .docx: saved as .rtf";
      }
    }
  }
  w_start(ldoc);                        /* the window from the start */
  cur = 0;
  want = MARGIN;
  modified = 0;
  pages_reset();
  view_from(0, plain);
  curl = 0;
  shown_ok = 0;
}
/*---------------------------------------------------------------------------*/
/* Pages as printed: the whole page with its header and footer, seen
   smaller in the window (Ctrl-W, geoWrite's preview) or written as PDF
   (Ctrl-P in the preview). The page as on the screen: A4, the text's
   lines where the layout puts them, the header in the top margin, the
   footer in the bottom one; in the PDF the letters are the standard
   fonts (Helvetica for the three sans fonts, Courier for Bison), each
   word put where the screen has it and stretched to its width. */

#define PGH ((unsigned short)((unsigned long)pgw * 297 / 210))  /* the paper */
#define TOPM ((PGH - pbh) / 2)                  /* the margins */
static unsigned char pr_pdf;            /* lines out: 0 drawn (preview), 1 PDF; (no
                                           function pointer: a program's own functions
                                           are reached through the desktop's slots) */
static void pv_line(unsigned short y);
static void pdf_line(unsigned short y) FARC;

/* the lines of page n (n 0: the header or footer in the engine), each
   given out with its top on the paper; the view's line arrays
   used for it (the view is drawn again after) */
FARS static void
pr_lines(unsigned short n, unsigned short y0, unsigned short ymax) __far
{
  struct st t;
  w_park();                             /* (the window goes along the page) */
  if(n) {
    ls[0] = w_fwd(page_start(n, &lst[0]));
    tpe = 0;
    tpg = n;
  } else {
    ls[0] = 0;
    lst[0] = plain;
    tpe = 0;
    tpg = 1;
  }
  tfb = 0;
  for(; len;) {
    if((ls[0] = w_fwd(WD(ls[0]))) == NONE) {
      break;
    }
    t = lst[0];
    ls[1] = next_start(ls[0], &t);
    lst[1] = t;
    measure(0);
    if(n && lpg[0] != n) {
      break;                            /* the next page */
    }
    lb[0] -= lgp[0];                    /* (no gap on paper) */
    lh[0] = lce[0];
    if(y0 + lpy[0] + lce[0] > ymax) {
      break;                            /* (a header: as much as fits) */
    }
    if(pr_pdf) {
      pdf_line(y0 + lpy[0]);
    } else {
      pv_line(y0 + lpy[0]);
    }
    if(ls[1] == NONE) {
      break;
    }
    tpe = lpy[0] + lce[0];
    tpg = lpg[0];
    tfb = lfb[0];
    ls[0] = ls[1];
    lst[0] = lst[1];
  }
  w_unpark();
}
/* page n, header, text and footer, line after line */
FARS static void
pr_page(unsigned short n) __far
{
  unsigned char i;
  unsigned short save = pbh, m = TOPM, h = PGH;
  fld_page = n + pg1 - 1;
  pr_lines(n, m, m + pbh);
  if(n > 1 || !titlepg) {
    for(i = 0; i < 2; ++i) {
      if(hf_len(i) && hf_swap_in(i + 1)) {
        pbh = 0xffff;                   /* one long page */
        if(i == 0) {
          pr_lines(0, m / 3, m);
        } else {
          pr_lines(0, m + save + m / 3, h);
        }
        pbh = save;
        hf_swap_out();
      }
    }
  }
  fld_page = 0;
}
/* how many pages */
FARS static unsigned short
pr_count(void) __far
{
  struct st st;
  unsigned short n = 1;
  while(n < MAXPG && page_start(n + 1, &st) != page_start(n, &st)) {
    ++n;
  }
  return n;
}
/* the view back as it was */
static tpos pr_top;
static struct st pr_topst;
static tpos pr_sel;
static unsigned short pr_hx;
FARS static void
pr_begin(void) __far
{
  if(hf_on) {
    hf_view(0);
  }
  cursor_off();
  pr_top = ls[0];
  pr_topst = lst[0];
  pr_sel = sel;
  sel = NONE;
  pr_hx = hx;
  hx = 0;                               /* printed a pixel a point */
  zn = 4;
}
FARS static void
pr_end(void) __far
{
  sel = pr_sel;
  hx = pr_hx;
  zn = zx ? 8 : znar;
  view_from(pr_top, pr_topst);
}

/* The preview: the page drawn whole in far memory, then shrunk into the
   canvas (a pixel for every d by d, inked if enough of them are) */
static unsigned char pv_on;
static unsigned short pv_page, pv_pages;
static void
pv_line(unsigned short y)
{
  ly[0] = y;
  draw_line(0);
}
FARS static void
pv_draw(void) __far
{
  unsigned char __far *page;
  unsigned char __far *keepbm = bm;
  unsigned char __far *keepink = ink;
  unsigned char keepwc = wc;
  unsigned short keepph = ph, pbw = (pgw + 7) >> 3, d, dx, x, y, w, h, x0;
  page = fmemalloc((unsigned long)pbw * PGH + PGH + 2 * pgw);    /* the page, its ink, the counts */
  if(page == NULL) {
    message = "No memory";
    return;
  }
  ink = page + pbw * PGH;
  fzero(page, pbw * PGH + PGH);
  /* d rows into one, dx pixels across: the screen's pixels are taller
     than wide on CGA (2.4 times) and EGA */
  for(d = 1; (PGH + d - 1) / d > ph - 2; ++d) ;
  {
    unsigned short a = (unsigned short)ctk_draw_width() * 8 * 75 /
      ((unsigned short)(ctk_draw_height() - ctk_gfx_bar) * ch);
    dx = (d * 100 + a / 2) / a;
    if(dx < 1) {
      dx = 1;
    }
  }
  for(; (pgw + dx - 1) / dx > pw - 2; ++dx) ;
  bm = page;
  wc = (unsigned char)pbw;
  ph = PGH;
  pr_pdf = 0;
  pv_d = d;
  pv_dx = dx;
  {
    unsigned char hid = pic_hide;
    pic_hide = 0;
    pr_page(pv_page);
    pic_hide = hid;
  }
  pv_d = pv_dx = 0;
  bm = keepbm;
  ink = keepink;
  wc = keepwc;
  ph = keepph;
  w = (pgw + dx - 1) / dx;
  h = (PGH + d - 1) / d;
  x0 = (pw - w) / 2;
  fzero(bm, ph * wc);
  fzero(ink, ph);
  {
    /* inked source pixels counted per pixel of the row shrunk (white
       bytes skipped: most of a page) */
    unsigned char __far *col = page + pbw * PGH + PGH;
    unsigned char __far *cnt = col + pgw;
    unsigned char need = (d * dx + 3) / 4;
    {
      for(x = 0; x < pgw; ++x) {
        col[x] = (unsigned char)(x / dx);
      }
      for(y = 0; y < h; ++y) {
        unsigned short b;
        unsigned char __far *q = bm + (y + 1) * wc;
        fzero(cnt, w);
        for(b = y * d; b < y * d + d && b < PGH; ++b) {
          unsigned char __far *r = page + b * pbw;
          for(x = 0; x < pbw; ++x) {
            unsigned char v = r[x], i;
            if(v) {
              for(i = 0; i < 8; ++i, v <<= 1) {
                if((v & 0x80) && (x << 3) + i < pgw) {
                  ++cnt[col[(x << 3) + i]];
                }
              }
            }
          }
        }
        for(x = 0; x < w; ++x) {
          if(cnt[x] >= need) {
            q[(x0 + x) >> 3] |= 0x80 >> ((x0 + x) & 7);
          }
        }
      }
    }
  }
  fmemfree(page);
  for(x = x0 - 1; x <= x0 + w; ++x) {   /* the paper's edge */
    bm[(x >> 3)] |= 0x80 >> (x & 7);
    bm[(h + 1) * wc + (x >> 3)] |= 0x80 >> (x & 7);
  }
  for(y = 0; y <= h + 1; ++y) {
    bm[y * wc + ((x0 - 1) >> 3)] |= 0x80 >> ((x0 - 1) & 7);
    bm[y * wc + ((x0 + w) >> 3)] |= 0x80 >> ((x0 + w) & 7);
  }
  for(y = 0; y < ph; ++y) {
    ink[y] = wc;
  }
  dx1 = dy1 = 0;
  dx2 = wc;
  dy2 = crows;
}
FARS static void
pv_status(void) __far
{
  static char said[24];
  char *q = said + 9;
  unsigned short n = pv_page + pg1 - 1, m;
  memcpy(said, "Preview p", 9);
  for(m = 10000; m > 1 && m > n; m /= 10) ;
  for(; m; m /= 10) {
    *q++ = '0' + n / m % 10;
  }
  strcpy(q, ", ^P PDF");
  message = said;
}
FARS static void
pv_show(void) __far
{
  pr_begin();
  pv_pages = pr_count();
  pv_page = lpg[curl < nv ? curl : 0];
  if(pv_page > pv_pages) {
    pv_page = pv_pages;
  }
  pv_on = 1;
  pv_status();
  pv_draw();
}
FARS static void
pv_leave(void) __far
{
  pv_on = 0;
  pr_end();
  shown_ok = 0;
}

/* Widths of the PDF standard fonts Helvetica and Times-Roman (their
   other styles are a little wider or narrower: the stretch takes it),
   letters 32 to 255 in WinAnsi (Latin-1), in quarters of a thousandth of
   the size, from the Adobe Core 14 font metrics (tools/pdfwidths.py);
   Courier's are 600 each */
/* the PDF font of family fam: 0 Helvetica, 1 Times, 2 Courier */
#define PDFKIND(fam) ((fam) == 3 || (fam) == 6 ? 2 : (fam) == 5 ? 1 : 0)
#define PDFW(fam, c) (PDFKIND(fam) == 2 ? 150 : pdfw[PDFKIND(fam)][(c) - 32])
static const unsigned char pdfw[2][224] = {
  {
    70, 70, 89, 139, 139, 222, 167, 48, 83, 83, 97, 146, 70, 83, 70, 70,
    139, 139, 139, 139, 139, 139, 139, 139, 139, 139, 70, 70, 146, 146, 146, 139,
    254, 167, 167, 181, 181, 167, 153, 195, 181, 70, 125, 167, 139, 208, 181, 195,
    167, 195, 181, 167, 153, 181, 167, 236, 167, 167, 153, 70, 70, 70, 117, 139,
    83, 139, 139, 125, 139, 139, 70, 139, 139, 56, 56, 125, 56, 208, 139, 139,
    139, 139, 83, 125, 70, 139, 125, 181, 125, 125, 125, 84, 65, 84, 146, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    70, 83, 139, 139, 139, 139, 65, 139, 83, 184, 93, 139, 146, 83, 184, 83,
    100, 146, 83, 83, 83, 139, 134, 70, 83, 83, 91, 139, 209, 209, 209, 153,
    167, 167, 167, 167, 167, 167, 250, 181, 167, 167, 167, 167, 70, 70, 70, 70,
    181, 181, 195, 195, 195, 195, 195, 146, 195, 181, 181, 181, 181, 167, 167, 153,
    139, 139, 139, 139, 139, 139, 222, 125, 139, 139, 139, 139, 70, 70, 70, 70,
    139, 139, 139, 139, 139, 139, 139, 146, 153, 139, 139, 139, 139, 125, 139, 125
  },
  {
    63, 83, 102, 125, 125, 208, 195, 45, 83, 83, 125, 141, 63, 83, 63, 70,
    125, 125, 125, 125, 125, 125, 125, 125, 125, 125, 70, 70, 141, 141, 141, 111,
    230, 181, 167, 167, 181, 153, 139, 181, 181, 83, 97, 181, 153, 222, 181, 181,
    139, 181, 167, 139, 153, 181, 181, 236, 181, 181, 153, 83, 70, 83, 117, 125,
    83, 111, 125, 111, 125, 111, 83, 125, 125, 70, 70, 125, 70, 195, 125, 125,
    125, 125, 83, 97, 70, 125, 125, 181, 125, 125, 111, 120, 50, 120, 135, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    63, 83, 125, 125, 125, 125, 50, 125, 83, 190, 69, 125, 141, 83, 190, 83,
    100, 141, 75, 75, 83, 125, 113, 63, 83, 75, 78, 125, 188, 188, 188, 111,
    181, 181, 181, 181, 181, 181, 222, 167, 153, 153, 153, 153, 83, 83, 83, 83,
    181, 181, 181, 181, 181, 181, 181, 141, 181, 181, 181, 181, 181, 181, 139, 125,
    111, 111, 111, 111, 111, 111, 167, 111, 111, 111, 111, 111, 70, 70, 70, 70,
    125, 125, 125, 125, 125, 125, 125, 141, 125, 125, 125, 125, 125, 125, 125, 125
  }
};
/* PDF: the file written through out(), every object's place kept */
static unsigned long __far *pdfoff;     /* where object k starts, k from 1 */
FARS static void
pdf_num(long v) __far                   /* v hundredths */
{
  char d[14], *q = d + sizeof(d);
  unsigned char neg = v < 0;
  if(neg) {
    v = -v;
  }
  *--q = 0;
  if(v % 100) {
    *--q = '0' + (char)(v % 10);
    *--q = '0' + (char)(v / 10 % 10);
    *--q = '.';
  }
  v /= 100;
  do {
    *--q = '0' + (char)(v % 10);
  } while((v /= 10) != 0);
  if(neg) {
    *--q = '-';
  }
  outs(q);
  out(' ');
}
FARS static void
pdf_obj(unsigned short k) __far
{
  pdfoff[k] = iocount;
  pdf_num(k * 100L);
  outs("0 obj\n");
}
FARS static long
pdf_pt(long px) __far                   /* pixels to hundredths of a point */
{
  return px * 59528L / pgw;
}
/* a run of letters (a word in one font) at x, y on the paper, w wide */
static unsigned char pr_run[64], pr_n;
static unsigned short pr_x, pr_y, pr_w;
static struct st pr_st;
static struct fset *pr_f;
/* the size the PDF's font takes to be as wide as set f's letters */
FARS static unsigned short
pdf_size(struct fset *f) __far
{
  if(f->pdfsz == 0) {
    unsigned char c;
    unsigned long bw = 0, hw = 0;
    for(c = 'A'; c <= 'z'; ++c) {
      if(c <= 'Z' || c >= 'a') {
        bw += cwidth(f, c);
        hw += PDFW(f->fam, c);
      }
    }
    f->pdfsz = hw ? (unsigned short)(bw * 25000UL / hw) : 1200;
  }
  return f->pdfsz;
}
static unsigned char pr_ul, pr_under;
FARS static void
pdf_run(void) __far
{
  unsigned char k, fi, c;
  long nat = 0, size, z;
  if(pr_n == 0) {
    return;
  }
  fi = PDFKIND(pr_st.fam) * 4 + 1 + (pr_st.sty & S_BOLD ? 1 : 0) + (pr_st.sty & S_ITALIC ? 2 : 0);
  for(k = 0; k < pr_n; ++k) {
    c = pr_run[k];
    nat += PDFW(pr_st.fam, c);
  }
  size = pdf_pt(pdf_size(pr_f)) / 100;         /* hundredths of a point */
  nat = nat * 4 * size / 1000;                  /* the natural width, hundredths */
  z = nat > 0 ? pdf_pt(pr_w) * 100 / nat : 100;
  if(z < 80) z = 80;                            /* (a little narrower or wider) */
  if(z > 125) z = 125;
  if(pr_st.sty & S_OUTLINE) {
    outs("0.3 w ");
  }
  outs("BT /F");
  pdf_num(fi * 100L);
  pdf_num(size);
  outs("Tf ");
  pdf_num(z * 100);
  outs("Tz ");
  if(pr_st.sty & S_OUTLINE) {
    outs("1 Tr ");
  }
  outs("1 0 0 1 ");
  pdf_num(pdf_pt(pr_x));
  pdf_num(pdf_pt(PGH) - pdf_pt(pr_y));
  outs("Tm (");
  for(k = 0; k < pr_n; ++k) {
    c = pr_run[k];
    if(c == '(' || c == ')' || c == '\\') {
      out('\\');
      out(c);
    } else if(c >= 0x80) {
      out('\\');
      out('0' + (c >> 6));
      out('0' + ((c >> 3) & 7));
      out('0' + (c & 7));
    } else {
      out(c);
    }
  }
  outs(") Tj ET\n");
  if(pr_ul) {                           /* underlined: a thin bar */
    pdf_num(pdf_pt(pr_x));
    pdf_num(pdf_pt(PGH) - pdf_pt(pr_under) - 60);
    pdf_num(pdf_pt(pr_w));
    outs("0.6 re f\n");
  }
  pr_n = 0;
}
/* line 0 (laid out by pr_lines) as runs, its top at y */
FARS static void
pdf_line(unsigned short y) __far
{
  tpos p = ls[0], e = ls[1] == NONE ? len : ls[1];
  unsigned short x = lx[0], o, b, k;
  unsigned char c, nsp = 0;
  struct st s = lst[0];
  struct fset *f = get_set(&s);
  pr_n = 0;
  if(p == NONE || p >= len) {
    return;
  }
  b = find(p, &o);
  while(p < e) {
    while(o >= blen[b]) {
      ++b;
      o = 0;
    }
    c = blk[b][o];
    if(ISCODE(c)) {
      pdf_run();
      p += read_code(&b, &o, &s);
      f = get_set(&s);
      ++o;
      if(c == PIC && PIC_W) {           /* a picture: an image mask in place */
        struct pic *q = &pics[pic_n];
        unsigned short n = ((q->w + 7) >> 3) * q->h, i;
        outs("q ");
        pdf_num(pdf_pt(q->w));
        outs("0 0 ");
        pdf_num(pdf_pt(q->h));
        pdf_num(pdf_pt(x));
        pdf_num(pdf_pt(PGH) - pdf_pt(y + lb[0]));
        outs("cm BI /IM true /W ");
        pdf_num(q->w * 100L);
        outs("/H ");
        pdf_num(q->h * 100L);
        outs("/D [1 0] ID ");
        for(i = 0; i < n; ++i) {
          out(q->bits[i]);
        }
        outs("\nEI Q\n");
        x += q->w;
      }
      continue;
    }
    k = WID(f, c, x, &s, p);
    if(c == ' ' && p < ljl[0]) {
      k += lq[0] + (nsp++ < lrm[0]);
    }
    if((c > ' ' || ISFIELD(c)) && f != NULL) {
      const char *q = NULL;
      if(ISFIELD(c)) {
        q = fld_text(c);
      }
      if(pr_n == 0) {
        pr_x = x;
        pr_w = 0;
        pr_st = s;
        pr_f = f;
        pr_y = y + lb[0] + vshift(f, s.sty);
        pr_ul = (s.sty & S_UNDER) != 0;
        pr_under = y + lb[0] + vshift(f, s.sty) - f->base + f->under;
      }
      if(q) {
        while(*q && pr_n < sizeof(pr_run)) {
          pr_run[pr_n++] = *q++;
        }
      } else if(c >= 32) {
        pr_run[pr_n++] = c;
      }
      pr_w += k;
      if(pr_n >= sizeof(pr_run) - 8) {
        pdf_run();
      }
    } else {
      pdf_run();                        /* a space, a tab: the word ends */
    }
    x += k;
    ++p;
    ++o;
  }
  pdf_run();
}
/* the PDF of the whole text into file name; 0: it could not be written */
FARS static unsigned char
write_pdf(const char *name) __far
{
  static const char *const fonts[12] = {
    "Helvetica", "Helvetica-Bold", "Helvetica-Oblique", "Helvetica-BoldOblique",
    "Times-Roman", "Times-Bold", "Times-Italic", "Times-BoldItalic",
    "Courier", "Courier-Bold", "Courier-Oblique", "Courier-BoldOblique"
  };
  unsigned short n, np, k, nobj;
  unsigned long start;
  np = pr_count();
  nobj = 15 + 3 * np;
  pdfoff = fmemalloc((unsigned long)(nobj + 1) * sizeof(unsigned long));
  if(pdfoff == NULL) {
    message = "No memory";
    return 0;
  }
  iofd = open(name, O_WRONLY | O_CREAT | O_TRUNC, 0644);
  if(iofd < 0) {
    fmemfree(pdfoff);
    message = "Cannot write";
    return 0;
  }
  ion = 0;
  iobad = 0;
  iocount = 0;
  outs("%PDF-1.4\n%\xe2\xe3\xcf\xd3\n");
  pdf_obj(1);
  outs("<< /Type /Catalog /Pages 2 0 R >>\nendobj\n");
  for(k = 0; k < 12; ++k) {
    pdf_obj(3 + k);
    outs("<< /Type /Font /Subtype /Type1 /BaseFont /");
    outs(fonts[k]);
    outs(" /Encoding /WinAnsiEncoding >>\nendobj\n");
  }
  pr_pdf = 1;
  for(n = 1; n <= np; ++n) {
    k = 15 + 3 * (n - 1);
    pdf_obj(k);
    outs("<< /Type /Page /Parent 2 0 R /Contents ");
    pdf_num((k + 1) * 100L);
    outs("0 R >>\nendobj\n");
    pdf_obj(k + 1);
    outs("<< /Length ");
    pdf_num((k + 2) * 100L);
    outs("0 R >>\nstream\n");
    start = iocount;
    pr_page(n);
    start = iocount - start;
    outs("endstream\nendobj\n");
    pdf_obj(k + 2);
    pdf_num(start * 100);
    outs("\nendobj\n");
  }
  pdf_obj(2);
  outs("<< /Type /Pages /Count ");
  pdf_num(np * 100L);
  outs("/MediaBox [0 0 595.28 841.89] /Resources << /Font <<");
  for(k = 0; k < 12; ++k) {
    outs(" /F");
    pdf_num((k + 1) * 100L);
    out(' ');
    pdf_num((3 + k) * 100L);
    outs("0 R");
  }
  outs(" >> >>\n/Kids [");
  for(n = 1; n <= np; ++n) {
    pdf_num((15 + 3 * (n - 1)) * 100L);
    outs("0 R ");
  }
  outs("] >>\nendobj\n");
  start = iocount;
  outs("xref\n0 ");
  pdf_num((nobj) * 100L);
  outs("\n0000000000 65535 f \n");
  for(k = 1; k < nobj; ++k) {
    char d[11];
    unsigned long v = pdfoff[k];
    unsigned char i;
    for(i = 10; i-- > 0; v /= 10) {
      d[i] = '0' + (char)(v % 10);
    }
    d[10] = 0;
    outs(d);
    outs(" 00000 n \n");
  }
  outs("trailer\n<< /Size ");
  pdf_num(nobj * 100L);
  outs("/Root 1 0 R >>\nstartxref\n");
  pdf_num(start * 100);
  outs("\n%%EOF\n");
  if(ion && write(iofd, iob, ion) != (int)ion) {
    iobad = 1;
  }
  close(iofd);
  fmemfree(pdfoff);
  if(iobad) {
    message = "Disk full?";
    return 0;
  }
  message = "Printed to PDF";
  return 1;
}

FARS static void
save(void) __far
{
  if(filename[0] == 0) {
    dialog = 2;
    filedlg_open("Save as", "Save", filename);
  } else {
    store();
  }
}
static void
line_up(void) __far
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
line_down(void) __far
{
  unsigned char r = row_of(cur);
  if(r == 255 || ls[r + 1] == NONE) {
    return;
  }
  if(r + 1 >= nv || ly[r + 1] + lh[r + 1] > ph) {
    scroll(1);
    r = row_of(cur);
    if(r == 255 || ls[r + 1] == NONE) {
      return;
    }
  }
  cur = at_x(r + 1, want);
}
/* the start of the line n lines above the one starting at s (or the
   text's start), and its formatting: each paragraph above laid out once
   from its start, the last n line starts kept (line_start for each line
   laid out its paragraph again each time) */
static tpos lb_ring[MAXL];
static tpos
lines_back(tpos s, unsigned char n, struct st *s0)
{
  tpos q, q0, e, end = s, got = s;
  struct st t;
  unsigned char k, h;
  while(n > 0 && end > 0) {
    q0 = para_back(end - 1);
    t = state_at(q0);
    for(q = q0, k = h = 0; q < end; q = e) {
      if(pp_cut == 3 && key_now()) {
        pp_cut = 4;                     /* (a page made ahead: a key first) */
        return s;
      }
      lb_ring[h] = q;
      h = h + 1 == n ? 0 : h + 1;
      if(k < n) {
        ++k;
      }
      e = line_end(q, &t);
      if(e <= q) {
        break;
      }
    }
    if(k >= n) {
      got = lb_ring[h];                 /* the oldest of the last n */
      break;
    }
    n -= k;
    got = end = q0;
  }
  return line_start(got, s0);
}
/* a page up or down: the view starts again the lines whole on the screen
   less one further on (or back), drawn once, the cursor on the same row
   (scrolled a line at a time, each line cost a layout and a move of the
   canvas and of the screen: 11 s on the XT) */
/* where a page down (or up) starts the view: the lines whole on the
   screen less one further on (or back); 0 at the last (first) page */
/* the start n lines above the view's top, from a top a page down left
   (pgs): 1 if found so */
static unsigned char
pg_top(unsigned char n, tpos *s, struct st *s0)
{
  tpos q, e, top = ls[0];
  struct st t;
  unsigned char k, i;
  if(hf_on || pgs_zn != zn || pgs_wb != wbase) {
    pgs_n = 0;
  }
  while(pgs_n > 0 && pgs[pgs_n - 1].t >= top) {
    --pgs_n;                            /* (below the view now) */
  }
  if(pgs_n == 0) {
    return 0;
  }
  /* its lines down to the top: k of them, or it is not one of its lines */
  t = pgs[pgs_n - 1].s0;
  for(q = pgs[pgs_n - 1].t, k = 0; q < top && k < 255; q = e, ++k) {
    e = line_end(q, &t);
    if(e <= q) {
      break;
    }
  }
  if(q != top) {
    pgs_n = 0;                          /* (not sure: the long way) */
    return 0;
  }
  if(k < n) {                           /* (fewer: the rest the long way, from */
    *s = lines_back(pgs[pgs_n - 1].t, n - k, s0);   /* there) */
    return 1;
  }
  t = pgs[pgs_n - 1].s0;
  for(q = pgs[pgs_n - 1].t, i = 0; i < k - n; ++i) {
    q = line_end(q, &t);                /* (more: so many on) */
  }
  if(k == n) {
    pgk = pgs[pgs_n - 1];               /* (the top itself: its page known) */
    pgk_ok = 1;
  }
  *s = q;
  *s0 = t;
  return 1;
}
static unsigned char
page_target(unsigned char down, tpos *s, struct st *s0)
{
  unsigned char n;
  for(n = 0; n < nv && ls[n] != NONE && ly[n] + lh[n] <= ph; ++n) ;
  if(n > 1) {
    --n;                                /* (one line seen again) */
  }
  if(down) {
    if(ls[n] == NONE || n == 0) {
      return 0;
    }
    *s = ls[n];
    *s0 = lst[n];
    return 1;
  }
  if(ls[0] == 0) {
    return 0;
  }
  if(pg_top(n, s, s0)) {
#ifdef WPTEST
    {                                   /* (the same as the long way) */
      struct st t2;
      unsigned char c = pp_cut;
      tpos s2;
      pp_cut = 0;                       /* (not given up for a key here) */
      s2 = lines_back(ls[0], n, &t2);
      pp_cut = c;
      ++n_pgtop;
      if(c != 4 && (s2 != *s || !st_eq(&t2, s0))) {   /* (4: given up for a key) */
        printf("pg_top: %u, the long way %u\n", (unsigned)*s, (unsigned)s2);
        exit(1);
      }
    }
#endif
    return 1;
  }
  *s = lines_back(ls[0], n, s0);
  return 1;
}

/* The next page and the one before made while the desktop waits (its idle
   call, one line at a time, so a key is not kept waiting): their canvases
   and line tables in far memory, taken when there is room and given back
   as soon as the text needs it; a page down or up then shows one at once. A
   page is good while nothing it depends on changed (gen: the text and its
   formats; the view's zoom, sideways place, size; the selection; the window
   on the document; the target). */
struct ppage {
  unsigned char state;                  /* 0 none, 1 being made, 2 made */
  unsigned char j;                      /* its next line */
  tpos s;                               /* its top line's start */
  struct st s0;
  struct ppkey {                        /* what it depends on */
    unsigned short gen, hx, wc, ph;
    unsigned char zn;
    tpos sel, top;
    dpos wbase;
  } k;
  unsigned char __far *bm;
  unsigned char __far *ink;
  unsigned char __far *tab;             /* its line tables (tab_put) */
};
static struct ppage pp[2];              /* the page down, the page up */
static unsigned short pp_last;          /* the last key's time (ms): pages are made
                                           only after a pause, so typing is not slowed */
static unsigned char __far *pp_live;    /* the view's tables, while one is made */
static unsigned char pp_up;             /* the last page key went up: that way first */
#define TABSIZE (sizeof ls + sizeof lst + sizeof ly + sizeof lh + sizeof lb + sizeof lx + sizeof lq \
  + sizeof lrm + sizeof ljl + sizeof lpy + sizeof lpg + sizeof lce + sizeof lgp + sizeof lfb + 6 + 1)
/* the line tables to far memory and back */
static void * const tabs[] = { ls, lst, ly, lh, lb, lx, lq, lrm, ljl, lpy, lpg, lce, lgp, lfb, &nv, &tpe, &tpg, &tfb };
static const unsigned short tabn[] = { sizeof ls, sizeof lst, sizeof ly, sizeof lh, sizeof lb, sizeof lx, sizeof lq,
  sizeof lrm, sizeof ljl, sizeof lpy, sizeof lpg, sizeof lce, sizeof lgp, sizeof lfb, 1, 2, 2, 1 };
/* Only the lines in use go: up to the first with no start (ls[] NONE),
   which ends every walk of the tables, or the first below the view (its
   start is the next page's), their count kept in the last byte. (A
   NONE alone left most copies at all 65: the lines past the view keep
   their old starts.) All 65 were some 3 KB a time, four times for every
   line of a page made ahead, and a key waited for them (XT) */
static void
tab_io(unsigned char __far *t, unsigned char out)
{
  unsigned char i, n;
  unsigned short m;
  if(out) {
    for(n = 0; n < MAXL && ls[n] != NONE && (n == 0 || ly[n] < ph); ++n) ;
    t[TABSIZE - 1] = ++n;
  } else {
    n = t[TABSIZE - 1];
  }
  for(i = 0; i < sizeof tabn / sizeof tabn[0]; t += tabn[i++]) {
    unsigned char __far *a = (unsigned char __far *)tabs[i];
    m = tabn[i];
    if(i < 14) {
      m = m / (MAXL + 1) * n;           /* (a table: its lines in use) */
    }
    if(out) {
      fcopy(t, a, m);                   /* (near and far: two segments) */
    } else {
      fcopy(a, t, m);
    }
  }
}
static void
pp_drop(struct ppage *q)
{
  if(q->bm != NULL) {
    fmemfree(q->bm);
    fmemfree(q->ink);
    fmemfree(q->tab);
    q->bm = q->ink = q->tab = NULL;
  }
  q->state = 0;
}
/* all given back; 1 if there was any */
static unsigned char
pp_free(void)
{
  unsigned char had = pp[0].bm != NULL || pp[1].bm != NULL || pp_live != NULL;
  pp_drop(&pp[0]);
  pp_drop(&pp[1]);
  if(pp_live != NULL) {
    fmemfree(pp_live);
    pp_live = NULL;
  }
  return had;
}
/* what a page made now would depend on */
static void
pp_key(struct ppkey *k)
{
  k->gen = gen_text;
  k->hx = hx;
  k->wc = wc;
  k->ph = ph;
  k->zn = zn;
  k->sel = sel;
  k->top = ls[0];
  k->wbase = wbase;
}
/* q still the page the view would go to: as when it was begun */
static unsigned char
pp_good(struct ppage *q)
{
  struct ppkey k;
  memset(&k, 0, sizeof k);
  pp_key(&k);
  return q->state != 0 && !memcmp(&k, &q->k, sizeof k);
}
/* one step of making q: begun, or its next line laid out and drawn, with
   its tables and canvas put in the view's place meanwhile */
static void
pp_step1(unsigned char down)
{
  struct ppage *q = &pp[down ? 0 : 1];
  unsigned char __far *vb = bm;
  unsigned char __far *vi = ink;
  unsigned char ocur = cur_on, ocurl = curl, osame = same_row, j;
  unsigned char od[4];                  /* the cells the view has to send */
  unsigned char oxok = xc_ok, oxk = xc_k;
  tpos oxls = xc_ls, oxp = xc_p;
  unsigned short oxx = xc_x;
  struct st oxs = xc_s;
  unsigned short npe, npg, npy, npp;
  unsigned char nfb;
  dpos ob = wbase;
  if(q->state == 0) {
    if(sel != NONE || (!down && ls[0] == 0)) {
      return;                           /* (no page above the first) */
    }
    if(q->bm != NULL && (q->k.wc != wc || q->k.ph != ph)) {
      pp_drop(q);                       /* (the view's size changed) */
    }
    if(q->bm == NULL) {
      if(wf.fd >= 0 || pp_live == NULL && (pp_live = fmemalloc(TABSIZE)) == NULL) {
        return;                         /* (the text is larger than memory: not) */
      }
      q->bm = fmemalloc(ph * wc);
      q->ink = fmemalloc(ph);
      q->tab = fmemalloc(TABSIZE);
      if(q->bm == NULL || q->ink == NULL || q->tab == NULL || !spare()) {
        if(q->bm != NULL) fmemfree(q->bm);
        if(q->ink != NULL) fmemfree(q->ink);
        if(q->tab != NULL) fmemfree(q->tab);
        q->bm = q->ink = q->tab = NULL;
        return;
      }
    }
    memset(&q->k, 0, sizeof q->k);
    pp_key(&q->k);
  }
  if(q->state == 0) {
    pp_cut = 3;                         /* (given up for a key, and begun again) */
    j = page_target(down, &q->s, &q->s0);
    if(pp_cut == 4) {
      j = 0;
    }
    pp_cut = 0;
    if(!j) {
      return;
    }
    if(down) {
      for(j = 1; j < nv && ls[j] != q->s; ++j) ;   /* the line above it is in */
      if(j >= nv) {                     /* the view: its page and place, no */
        return;                         /* walk through the pages */
      }
    } else {
      j = 1;                            /* (up: found by a walk, below) */
    }
    npe = lpy[j - 1] + lce[j - 1];
    npg = lpg[j - 1];
    nfb = lfb[j - 1];
    npy = lpy[j];
    npp = lpg[j];
  }
  tab_io(pp_live, 1);                   /* the view's tables kept */
  od[0] = dx1; od[1] = dy1; od[2] = dx2; od[3] = dy2;
  w_park();
  if(q->state == 0) {
    ls[0] = q->s;
    lst[0] = q->s0;
    if(down) {
      tpe = npe;
      tpg = npg;
      tfb = nfb;
      lpy[0] = npy;
      lpg[0] = npp;
    } else {
      pp_cut = 3;
      pg_walk(WD(q->s), 0, &lpg[0], &lpy[0]);      /* (as view_from) */
    }
    if(pp_cut == 4) {
      j = MAXL;                         /* (given up: nothing made) */
    } else {
      ly[0] = 0;
      nv = 0;
      fzero(q->bm, ph * wc);
      fzero(q->ink, ph);
      q->j = 0;
      q->state = 1;
    }
    pp_cut = 0;
  } else {
    tab_io(q->tab, 0);
  }
  bm = q->bm;
  ink = q->ink;
  cur_on = 0;
  curl = 255;
  same_row = 255;
  if(q->state == 0) {
    /* (the walk given up for a key: the view's tables back, below) */
  } else if((j = q->j) >= MAXL || ls[j] == NONE || ly[j] >= ph) {
    for(nv = 0; nv < MAXL && ls[nv] != NONE && ly[nv] < ph; ++nv) ;
    q->state = 2;
  } else {
    struct st t = lst[j];
    ls[j + 1] = next_start(ls[j], &t);
    lst[j + 1] = t;
    measure(j);
    ly[j + 1] = ly[j] + lh[j];
    pp_cut = 1;
    draw_line(j);
    q->j = pp_cut == 2 ? j : j + 1;
    pp_cut = 0;
  }
  tab_io(q->tab, 1);
  bm = vb;
  ink = vi;
  cur_on = ocur;
  curl = ocurl;
  same_row = osame;
  tab_io(pp_live, 0);
  dx1 = od[0]; dy1 = od[1]; dx2 = od[2]; dy2 = od[3];   /* (its lines not sent) */
  w_unpark();
  xc_ok = oxok;                         /* (x_of's last walk, the view's) */
  xc_k = oxk;
  xc_ls = oxls;
  xc_p = oxp;
  xc_x = oxx;
  xc_s = oxs;
  if(wbase != ob) {
    q->state = 0;                       /* (the window moved: begun again) */
  }
}
/* (lines found while a page is made ahead kept: line_end) */
static void
pp_step(unsigned char down)
{
  pp_in = 1;
  pp_step1(down);
  pp_in = 0;
}
/* the desktop's idle call: the next page made, then the one before */
static void
pp_idle(void)
{
  unsigned char d;
#ifndef WPTEST
  if(id == EK_ID_NONE) {
    return;
  }
#endif
  if(pv_on || hf_on || !ctk_window_isfront(&window)) {
    return;
  }
#ifndef WPTEST
  if((unsigned short)clock_time() - pp_last < 700) {
    desk_wake_soon = 1;                 /* (a pause first) */
    return;
  }
#endif
  for(d = 0; d < 2; ++d) {
    struct ppage *q = &pp[d ^ pp_up];
    if(q->state != 0 && !pp_good(q)) {
      q->state = 0;
    }
    if(q->state != 2) {
      if(ctk_arch_keyavail()) {         /* (a key first) */
        return;
      }
      pp_step(q == &pp[0]);
      if(q->state != 0) {
        desk_wake_soon = 1;             /* (the next line soon) */
        return;
      }                                 /* (not begun: the other one) */
    }
  }
}
/* a page down or up: a page made shown at once, else the view drawn
   from the new top; the cursor on the same row */
static void page_move(unsigned char down, unsigned char r, struct ppage *q);
static void
page_key(unsigned char down)
{
  unsigned char r = row_of(cur);
  struct ppage *q = &pp[down ? 0 : 1];
  tpos old = ls[0];
  struct st olds = lst[0];
  dpos wb = wbase;
  unsigned short opg = lpg[0], opy = lpy[0], ope = tpe, oppg = tpg;
  unsigned char ofb = tfb;
  pp_up = !down;
  pk_in = 1;
  page_move(down, r, q);
  pk_in = 0;
  if(down && !hf_on && wbase == wb && ls[0] != NONE && old != NONE && ls[0] > old) {
    if(pgs_n > 0 && (pgs_zn != zn || pgs_wb != wbase)) {
      pgs_n = 0;
    }
    if(pgs_n == PGS) {                  /* (the oldest goes) */
      memmove(pgs, pgs + 1, (PGS - 1) * sizeof pgs[0]);
      --pgs_n;
    }
    pgs[pgs_n].t = old;                 /* (where this view started) */
    pgs[pgs_n].s0 = olds;
    pgs[pgs_n].pg = opg;
    pgs[pgs_n].py = opy;
    pgs[pgs_n].pe = ope;
    pgs[pgs_n].ppg = oppg;
    pgs[pgs_n].fb = ofb;
    ++pgs_n;
    pgs_zn = zn;
    pgs_wb = wbase;
  }
}
static void
page_move(unsigned char down, unsigned char r, struct ppage *q)
{
  unsigned char j;
  tpos s;
  struct st s0;
  if(r == 255) {
    r = 0;
  }
  if(q->state != 0 && pp_good(q)) {     /* made, or begun: shown at once */
    unsigned char __far *t = bm;
    unsigned char part = q->state == 1;
    bm = q->bm;                         /* its canvas and tables the view's */
    canvas.bitmap = bm;                 /* (the widget draws from it) */
    q->bm = t;
    t = ink;
    ink = q->ink;
    q->ink = t;
    tab_io(q->tab, 0);
    q->state = 0;
    cur_on = 0;
    xc_ok = 0;
    dx1 = dy1 = 0;
    dx2 = wc;
    dy2 = crows;
    if(part) {                          /* its lines made so far on the screen */
      update_now();                     /* at once, the others drawn here and */
      for(j = q->j; j < MAXL && ls[j] != NONE && ly[j] < ph; ++j) {   /* shown */
        struct st t = lst[j];           /* one by one */
        ls[j + 1] = next_start(ls[j], &t);
        lst[j + 1] = t;
        measure(j);
        ly[j + 1] = ly[j] + lh[j];
        draw_line(j);
        update_now();
      }
      for(nv = 0; nv < MAXL && ls[nv] != NONE && ly[nv] < ph; ++nv) ;
    }
  } else if(page_target(down, &s, &s0)) {
    view_from(s, s0);
  } else {
    cur = down ? len : 0;               /* the last page: to the end (first: start) */
    return;
  }
  for(j = r; j > 0 && (j >= nv || ls[j] == NONE); --j) ;
  cur = at_x(j, want);
}
/* The scroll bars, drawn by the program as the ruler is: on the right,
   where the view is in the document (by its bytes); below, where it is
   across the page. The arrows at the ends move the view a line (a few
   points sideways), the track a page (most of the view), the thumb
   dragged takes it there when let go. The cursor stays in the view. */
static unsigned char __far *vbm;        /* one cell wide, the text's height */
static unsigned char __far *hbm;        /* the text's width, a cell tall: cell after cell */
static unsigned short sb_v[2], sb_h[2]; /* the thumbs drawn: start on the track, length */
static unsigned char sb_drag;           /* its thumb held: 1 the right bar, 2 the lower one */
static unsigned char let_go;            /* the button just let go: the activation that
                                           follows is the click's, not Enter */
static short sb_grab;                   /* where in the thumb */
static dpos sb_to;                      /* SB_JUMP's place */
static unsigned short sb_hx;            /* SB_SIDE's left edge */
static const unsigned char sb_arrow[4][7] = {
  {0x10, 0x38, 0x7c, 0xfe, 0x38, 0x38, 0x38},   /* up */
  {0x38, 0x38, 0x38, 0xfe, 0x7c, 0x38, 0x10},   /* down */
  {0x10, 0x30, 0x7e, 0xfe, 0x7e, 0x30, 0x10},   /* left */
  {0x10, 0x18, 0xfc, 0xfe, 0xfc, 0x18, 0x10}    /* right */
};
/* the document's length and the view's part of it (bytes) */
static void
sb_vpart(dpos *tot, dpos *top, dpos *vis)
{
  *tot = DLEN;
  *top = WD(ls[0]);
  *vis = (nv > 0 && ls[nv] != NONE ? WD(ls[nv]) : WD(len)) - *top;
}
/* a thumb on a track t long, for a part v of a whole w at place p */
static void
sb_geom(unsigned short t, unsigned long w, unsigned long v, unsigned long p,
        unsigned short *a, unsigned short *n)
{
  unsigned short m = ch > 8 ? ch / 2 : 4;
  if(w <= v || w == 0) {
    *a = 0;
    *n = t;
    return;
  }
  *n = (unsigned short)((unsigned long)t * v / w);
  if(*n < m) {
    *n = m;
  }
  if(*n > t) {
    *n = t;
  }
  *a = p >= w - v ? t - *n : (unsigned short)((unsigned long)(t - *n) * p / (w - v));
}
static void
sb_vthumb(unsigned short *a, unsigned short *n)
{
  dpos tot, top, vis;
  sb_vpart(&tot, &top, &vis);
  sb_geom(ph - 2 * ch, tot, vis, top, a, n);
}
static void
sb_hthumb(unsigned short *a, unsigned short *n)
{
  sb_geom(pw - 16, pgw + 8, VW, hx, a, n);
}
/* the right bar drawn with its thumb at a, n long */
static void
sb_vdraw(unsigned short a, unsigned short n)
{
  unsigned short y, o = (ch - 7) >> 1;
  for(y = 0; y < ph; ++y) {
    vbm[y] = y < ch || y >= ph - ch ? 0 : (y & 1) ? 0x81 : 0xa5;
  }
  for(y = 0; y < 7; ++y) {
    vbm[o + y] = sb_arrow[0][y];
    vbm[ph - ch + o + y] = sb_arrow[1][y];
  }
  for(y = ch + a; y < ch + a + n; ++y) {
    vbm[y] = 0xff;
  }
  CTK_WIDGET_REDRAW(&vbar);
}
/* the lower one */
static void
sb_hdraw(unsigned short a, unsigned short n)
{
  unsigned short c, y, o = (ch - 7) >> 1, x0 = 8 + a, x1 = 8 + a + n - 1;
  unsigned char __far *q;
  unsigned char m;
  fzero(hbm, (unsigned short)wc * ch);
  for(c = 1; c + 1 < wc; ++c) {
    q = hbm + c * ch;
    q[0] = q[ch - 1] = 0xff;
    for(y = 2; y + 2 < ch; y += 2) {
      q[y] = y & 2 ? 0x55 : 0xaa;
    }
  }
  for(y = 0; y < 7; ++y) {
    hbm[o + y] = sb_arrow[2][y];
    hbm[(wc - 1) * ch + o + y] = sb_arrow[3][y];
  }
  for(c = x0 >> 3; n && c <= x1 >> 3; ++c) {
    m = 0xff;
    if(c == x0 >> 3) {
      m &= 0xff >> (x0 & 7);
    }
    if(c == x1 >> 3) {
      m &= 0xff << (7 - (x1 & 7));
    }
    for(q = hbm + c * ch, y = 0; y < ch; ++y) {
      q[y] |= m;
    }
  }
  CTK_WIDGET_REDRAW(&hbar);
}
/* after a change (update): the thumbs drawn again where they moved */
static void
sb_show(void)
{
  unsigned short a, n;
  if(vbm == NULL || pv_on || sb_drag) {
    return;
  }
  sb_vthumb(&a, &n);
  if(a != sb_v[0] || n != sb_v[1]) {
    sb_v[0] = a;
    sb_v[1] = n;
    sb_vdraw(a, n);
  }
  sb_hthumb(&a, &n);
  if(a != sb_h[0] || n != sb_h[1]) {
    sb_h[0] = a;
    sb_h[1] = n;
    sb_hdraw(a, n);
  }
}
/* SB_UP, SB_DOWN: the view a line up or down; the cursor, if it left
   the view (or would be cut at its bottom), on the nearest whole line */
static void
sb_line(unsigned char down)
{
  unsigned char r;
  scroll(down ? 1 : -1);
  r = row_of(cur);
  if(r == 255 || (r > 0 && ly[r] + lh[r] > ph)) {
    r = 0;
    if(!down) {
      for(r = nv ? nv - 1 : 0; r > 0 && (ls[r] == NONE || ly[r] + lh[r] > ph); --r) ;
    }
    cur = at_x(r, want);
  }
}
/* SB_SIDE: the view's left edge to sb_hx; the cursor kept inside it */
static void
sb_side(void)
{
  unsigned short vw = VW, m = vw / 4, x = curx;
  unsigned short most = pgw > vw ? pgw + 8 - vw : 0;
  if(sb_hx > most) {
    sb_hx = most;
  }
  sb_hx &= ~7;
  if(sb_hx != hx) {
    hx = sb_hx;
    xc_ok = 0;
    draw_all();
    shown_ok = 0;
  }
  if(x < hx + (hx ? m : 0)) {
    x = hx + m;
  }
  if(x + m > hx + vw) {
    x = hx + vw - m;
  }
  cur = at_x(curl, x);
}
static void key(ctk_arch_key_t k);
/* sideways by d points (as a key) */
static void
sb_by(short d)
{
  sb_hx = d < 0 && (unsigned short)-d > hx ? 0 : hx + d;
  key(SB_SIDE);
}
/* a click on bar lower (0 the right one, 1 the lower) at pixel p along it */
static void
sb_click(unsigned char lower, unsigned short p)
{
  unsigned short s = lower ? 8 : ch, e = lower ? pw - 8 : ph - ch;
  unsigned short a = s + (lower ? sb_h[0] : sb_v[0]), n = lower ? sb_h[1] : sb_v[1];
  unsigned short pg = (VW * 3 / 4) & ~7;
  if(p < s) {
    lower ? sb_by(-32) : key(SB_UP);
  } else if(p >= e) {
    lower ? sb_by(32) : key(SB_DOWN);
  } else if(p < a) {
    lower ? sb_by(-(short)pg) : key(CH_PGUP);
  } else if(p >= a + n) {
    lower ? sb_by(pg) : key(CH_PGDN);
  } else {
    sb_drag = 1 + lower;                /* the thumb taken */
    sb_grab = p - a;
  }
}
/* the pointer along the bar held, its thumb's start on the track */
static unsigned short
sb_at(void)
{
  unsigned char lower = sb_drag == 2;
  short p = lower ? (int)ctk_mouse_x() - (window.x + 1) * 8 - 8
                  : (int)ctk_mouse_y() - (int)(window.y + 4) * ch - ch;
  short t = lower ? pw - 16 : ph - 2 * ch, n = lower ? sb_h[1] : sb_v[1];
  p -= sb_grab;
  return p < 0 ? 0 : p > t - n ? t - n : p;
}
/* the thumb held moved with the pointer */
static void
sb_move(void)
{
  unsigned short a = sb_at();
  if(sb_drag == 2 && a != sb_h[0]) {
    sb_h[0] = a;
    sb_hdraw(a, sb_h[1]);
  } else if(sb_drag == 1 && a != sb_v[0]) {
    sb_v[0] = a;
    sb_vdraw(a, sb_v[1]);
  }
}
/* let go: the view to where the thumb is */
static void
sb_let_go(void)
{
  unsigned short a = sb_at();
  unsigned char lower = sb_drag == 2;
  sb_drag = 0;
  if(lower) {
    unsigned short t = pw - 16 - sb_h[1], w = pgw + 8, v = VW;
    sb_hx = t && w > v ? (unsigned short)((unsigned long)(w - v) * a / t) : 0;
    sb_h[1] = 0;                        /* (drawn again after) */
    key(SB_SIDE);
  } else {
    dpos tot, top, vis;
    unsigned short t = ph - 2 * ch - sb_v[1];
    sb_vpart(&tot, &top, &vis);
    sb_to = t && tot > vis ? (dpos)((unsigned long)(tot - vis) * a / t) : 0;
    if(a >= t) {
      sb_to = tot > vis ? tot - vis : 0;
    }
    sb_v[1] = 0;
    key(SB_JUMP);
  }
}
static void ruler_show(void);
static char fontmsg[24];
/* the cursor moved by key k; 1: keep the x wanted (up and down) */
static unsigned char
move_key(ctk_arch_key_t k)
{
  unsigned char r, keep = 0;
  struct st s;
  switch(k) {
  case CH_CURS_LEFT:
    for(;;) {                           /* codes stepped over */
      if(code_before(cur, &s)) {
        cur -= CODE;
      } else if(ruler_before(cur)) {
        cur -= RLEN;
      } else {
        break;
      }
    }
    if(cur > 0) {
      --cur;
    }
    break;
  case CH_CURS_RIGHT:
    while((r = code_at(cur, &s)) != 0) {
      cur += r;
    }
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
  case CH_PGDN:
    page_key(k == CH_PGDN);
    keep = 1;
    break;
  case CH_HOME:
    cur = ls[curl];
    break;
  case CH_END:
    cur = ls[curl + 1] == NONE ? len : ls[curl + 1] - 1;
    break;
  case SB_UP:
  case SB_DOWN:
    sb_line(k == SB_DOWN);
    keep = 1;
    break;
  case SB_JUMP:
    cur = w_at(sb_to);                  /* the view from that place's line, */
    refresh(cur);
    cur = ls[0];                        /* the cursor at its start */
    break;
  case SB_SIDE:
    sb_side();
    keep = 1;
    break;
  }
  return keep;
}
static char pdfname[FILEDLG_PATHLEN + 1];
/* a key in the preview: pages, the PDF, or back to the text (any other
   key goes on to the text) */
FARS static unsigned char
pv_key(ctk_arch_key_t k) __far
{
  switch(k) {
  case CH_PGDN:
  case CH_CURS_DOWN:
  case CH_CURS_RIGHT:
  case CH_F8:
    if(pv_page < pv_pages) {
      ++pv_page;
      pv_draw();
    }
    break;
  case CH_PGUP:
  case CH_CURS_UP:
  case CH_CURS_LEFT:
  case CH_F7:
    if(pv_page > 1) {
      --pv_page;
      pv_draw();
    }
    break;
  case CH_HOME:
    pv_page = 1;
    pv_draw();
    break;
  case CH_END:
    pv_page = pv_pages;
    pv_draw();
    break;
  case 0x10: {                          /* Ctrl-P: the PDF, its name asked */
      char *d, *e;
      strcpy(pdfname, filename[0] ? filename : "text");
      d = strrchr(pdfname, '/');
      e = strrchr(d ? d : pdfname, '.');
      if(e != NULL) {
        *e = 0;
      }
      if(strlen(pdfname) + 4 < sizeof(pdfname)) {
        strcat(pdfname, ".pdf");
      }
      dialog = 3;
      filedlg_open("Print to PDF", "Print", pdfname);
      return 1;
    }
  default:
    pv_leave();
    return k == CH_ESC || k == 0x17;    /* (Esc, Ctrl-W: only that) */
  }
  pv_status();
  update();
  status();
  return 1;
}
static void
key(ctk_arch_key_t k)
{
  unsigned char r, keep = 0;
  tpos a, b;
  struct st s;
  let_go = 0;
#ifndef WPTEST
  pp_last = (unsigned short)clock_time();
#endif
  if(pv_on) {
    if(pv_key(k)) {
      if(!pv_on) {                      /* back: the cursor again */
        cursor_show();
        ruler_show();
        update();
        status();
      }
      return;
    }
    cursor_show();                      /* (its line and x known again) */
  }
  w_keep();                             /* (the window moved on, if needed) */
  u_step((k >= 32 && k < 127) || (k >= 0xa0 && k <= 0xff));
  cursor_off();
  if(k >= CH_SHIFT_UP && k <= CH_SHIFT_END) {
    static const ctk_arch_key_t to[] = {
      CH_CURS_UP, CH_CURS_DOWN, CH_CURS_LEFT, CH_CURS_RIGHT, CH_HOME, CH_END
    };
    tpos old = cur;
    if(sel == NONE) {
      sel = cur;                        /* the selection starts here */
    }
    keep = move_key(to[k - CH_SHIFT_UP]);
    cur = out_of_code(cur);
    cursor_show();                      /* (the view may move) */
    cursor_off();
    sel_redraw(old, cur);
    goto shown;
  }
  if(sel == cur) {
    sel = NONE;                         /* nothing selected */
  }
  switch(k) {
  case CH_CURS_LEFT:
  case CH_CURS_RIGHT:
  case CH_CURS_UP:
  case CH_CURS_DOWN:
  case CH_PGUP:
  case CH_PGDN:
  case CH_HOME:
  case CH_END:
  case SB_UP:
  case SB_DOWN:
  case SB_JUMP:
  case SB_SIDE:
    sel_clear();
    keep = move_key(k);
    break;
  case 0x01:                            /* Ctrl-A: everything selected (a long text: */
    if(DLEN <= wmax) {                  /* as much as the window holds) */
      if(wbase || wafter) {
        w_move(0, 0);                   /* (all of it in the window) */
      }
      sel = 0;
      cur = len;
    } else {
      sel = wbase ? WM : 0;
      cur = wafter ? len - WM : len;
      sel = out_of_code(sel);
      cur = out_of_code(cur);
      message = "A long text: part selected";
    }
    cursor_show();
    cursor_off();
    sel_redraw(ls[0], len);
    break;
  case 0x03:                            /* Ctrl-C */
    if(copy_sel()) {
      message = "Copied";
    }
    break;
  case 0x18:                            /* Ctrl-X */
    if(copy_sel() && sel_range(&a, &b)) {
      cut_range(a, b);
      message = "Cut";
    }
    break;
  case 0x16:                            /* Ctrl-V */
    paste();
    break;
  case CH_F2:                           /* a page break; in a header the page's number */
    type_over(hf_on ? F_PAGE : PB);
    break;
  case 0x17:                            /* Ctrl-W: the whole page, as printed */
    sel_clear();
    pv_show();
    update();
    status();
    return;
  case 0x06:                            /* Ctrl-F: search and replace */
    find_dialog();
    break;
  case 0x1d:                            /* Ctrl-]: the wide view and the narrow one */
    zoom(!zx);
    break;
  case CH_F4:                           /* the page dialog */
    sel_clear();
    pg_dialog();
    break;
  case CH_F9:                           /* the header, the footer: edited, or left */
  case CH_F10:
    hf_view(k == CH_F9 ? 1 : 2);
    message = hf_on ? "F2 page, F7 date, F8 time" : "The text";
    break;
  case CH_F7:                           /* the page before, the page after */
  case CH_F8:
    if(hf_on) {                         /* in a header: the date, the time */
      type_over(k == CH_F7 ? F_DATE : F_TIME);
      break;
    }
    {
      unsigned short n = lpg[curl];
      struct st st;
      sel_clear();
      n = k == CH_F7 ? (n > 1 ? n - 1 : 1) : n + 1;
      cur = w_at(page_start(n, &st));
      view_from(cur, st);
    }
    break;
  case CH_ENTER:
    type_over('\n');                    /* what is typed takes the selection's place */
    break;
  case CH_TAB:
    type_over('\t');
    break;
  case CH_ESC:                          /* nothing to undo: the File menu */
    if(sel == NONE && !grab) {
      file_menu();
      break;
    }
    sel_clear();
    if(grab) {
      grab = 0;                         /* the mark taken stays */
      message = " ";
    }
    break;
  case 0x05:                            /* Ctrl-E: the alignment */
  case 0x10: {                          /* Ctrl-P: the line spacing */
      static const char *const said[] = {
        "Left", "Centred", "Right", "Justified", "Single", "One and a half", "Double"
      };
      struct st t;
      x_of(curl, cur, &t);
      para_start(ls[curl], &t);         /* (the cursor may be before the ruler) */
      if(k == 0x05) {
        t.r.align = (set_al < 4 ? set_al : t.r.align + 1) & 3;
        message = said[t.r.align];
      } else {
        t.r.spacing = t.r.spacing == 2 ? 0 : t.r.spacing + 1;
        message = said[4 + t.r.spacing];
      }
      set_ruler(&t.r);
    }
    break;
  case CH_DEL:
    if(cut_sel()) {
      break;
    }
    if(code_before(cur, &s) || (cur >= CODE && char_at(cur - 1) == END && char_at(cur - CODE) == PIC)) {
      cur -= CODE;                      /* a font code or a picture before: it goes */
      erased(cur, CODE);
      break;
    }
    if(ruler_before(cur)) {
      cur -= RLEN;                      /* a ruler stays: the new line before it goes */
    }
    if(cur > 0 && char_at(cur - 1) == '\n' && cur < len && char_at(cur) == RULER) {
      join(cur - 1);
    } else if(cur > 0) {
      --cur;
      erased(cur, 1);
    }
    break;
  case CH_DELFWD:
    if(cut_sel()) {
      break;
    }
    while(char_at(cur) == RULER && cur + RLEN < len && code_at(cur, &s)) {
      cur += RLEN;                      /* the letter after the ruler */
    }
    if(code_at(cur, &s) == CODE) {
      erased(cur, CODE);
    } else if(cur + 1 < len && char_at(cur) == '\n' && char_at(cur + 1) == RULER) {
      join(cur);
    } else if(cur < len) {
      erased(cur, 1);
    }
    break;
  case 0x02:                            /* Ctrl-B bold */
  case 0x0b:                            /* Ctrl-K italic */
  case 0x15:                            /* Ctrl-U underline */
  case 0x0c:                            /* Ctrl-L outline */
  case 0x12:                            /* Ctrl-R superscript */
  case 0x04:                            /* Ctrl-D subscript */
  case 0x14:                            /* Ctrl-T plain */
  case 0x11:                            /* Ctrl-Q the next font */
  case 0x07: {                          /* Ctrl-G the next size */
      static const unsigned char kk[] = {0x02, 0x0b, 0x15, 0x0c, 0x12, 0x04, 0x14, 0x11, 0x07};
      static const char wh[] = "biuordtfs";
      for(r = 0; kk[r] != k; ++r) ;
      if(sel_range(&a, &b)) {
        format_sel(wh[r]);              /* the whole selection */
      } else {
        format(wh[r]);                  /* from the cursor on */
      }
    }
    break;
  case 0x0f:                            /* Ctrl-O (the text not saved: asked first) */
    sel = NONE;
    ask(3);
    break;
  case 0x13:                            /* Ctrl-S */
    save();
    break;
  case 0x0e:                            /* Ctrl-N */
    sel = NONE;
    ask(2);
    break;
  case 0x1a:                            /* Ctrl-Z undo, Ctrl-Y redo */
  case 0x19:
    sel_clear();
    u_play(k == 0x1a);
    break;
  default:
    if((k >= 32 && k < 127) || (k >= 0xa0 && k <= 0xff)) {   /* Latin-1 */
      type_over((unsigned char)k);
    }
    break;
  }
shown:
  if(cur > len) {
    cur = len;
  }
  cur = out_of_code(cur);
  cursor_show();
  ruler_show();
  if(!keep) {
    want = curx;
  }
  update();
  if((k == 0x11 || k == 0x07) && sel == NONE) {      /* the font and size now */
    const char *n;
    char *q = fontmsg;
    struct fset *f;
    x_of(curl, cur, &s);
    f = get_set(&s);                    /* the one drawn, if not that one */
    for(n = famname[f != NULL ? f->fam : s.fam < NFAM ? s.fam : 0]; *n; ) {
      *q++ = *n++;
    }
    *q++ = ' ';
    if(s.pt >= 10) {
      *q++ = '0' + s.pt / 10;
    }
    *q++ = '0' + s.pt % 10;
    *q = 0;
    message = fontmsg;
  }
  if(message || modified != shown_modified || lpg[curl] != shown_page || tb_changed()) {
    status();
  }
}
/* The ruler bar above the text: the cursor's paragraph's ruler drawn
   as geoWrite draws it, and changed with the pointer: a click near a
   mark takes it (the first line's mark in the upper half, the left
   margin's in the lower), a second click on the ruler puts it there,
   anywhere else takes a tab away; a click away from the marks sets a
   tab. */
static void
rpix(unsigned short x0, unsigned char y)
{
  short x = SX(x0), e = SX(x0 + 1);
  do {                                  /* (the point's one pixel or two) */
    if(x >= 0 && x < (short)pw && y < ch) {
      rb[(x >> 3) * ch + y] |= 0x80 >> (x & 7);
    }
  } while(++x < e);
}
static void
rvline(unsigned short x, unsigned char y1, unsigned char y2)
{
  short p = SX(x), e = SX(x + 1);       /* (its pixels worked out once, not */
  unsigned char y;                      /* a row at a time: the scale's ticks */
  do {                                  /* in a view moved sideways, XT) */
    if(p >= 0 && p < (short)pw) {
      unsigned char __far *q = rb + (p >> 3) * ch;
      unsigned char m = 0x80 >> (p & 7);
      for(y = y1; y <= y2 && y < ch; ++y) {
        q[y] |= m;
      }
    }
  } while(++p < e);
}
/* 1 if a number at x would touch a mark at m */
static unsigned char
touches(unsigned short x, unsigned short m)
{
  return m + 4 >= x && m <= x + 10;
}
#ifdef WPTEST
/* (the ruler as drawn before 3zf, a pixel at a time: the check of ruler_draw) */
static void
rvline_ref(unsigned short x, unsigned char y1, unsigned char y2)
{
  for(; y1 <= y2; ++y1) {
    rpix(x, y1);
  }
}
static void
ruler_draw_ref(const struct ruler *r)
{
  unsigned short x, right = pgw - r->right, i;
  unsigned char b = ch - 1, k;          /* the bottom row */
  for(i = 0; i < (unsigned short)wc * ch; ++i) {
    rb[i] = 0;
  }
  for(x = r->left > hx ? r->left : hx; x <= right && x < hx + VW; ++x) {
    if(zn == 4 && hx == 0 && (x & 7) == 0 && x + 8 <= right) {        /* the line */
      rb[(x >> 3) * ch + b] = 0xff;
      x += 7;
    } else {
      rpix(x, b);
    }
  }
  for(x = hx; x <= pgw && x < hx + VW; x += 8) {   /* the scale, as wide as the page: */
    rvline_ref(x, b - ((x & 31) ? 1 : 3), b);       /* every 8 points, longer every 32 */
  }
  if(SX(pgw) < (short)pw) {
    rvline_ref(pgw, 0, b);                  /* the page's right edge */
  }
  for(k = 1; 72U * k < pgw; ++k) {      /* the inches numbered, as geoWrite's */
    unsigned short ix = 72U * k;
    short px = SX(ix) + 2;
    unsigned char rr, bb;
    const unsigned char *g = font_bar['0' + k - 32];
    if(touches(ix, r->left) || touches(ix, right) || touches(ix, r->indent)
       || px < 0 || px + 8 > (short)pw || b < 7) {
      continue;
    }
    for(rr = 1; rr < 6; ++rr) {
      for(bb = 0; bb < 8; ++bb) {
        if(g[rr] & (0x80 >> bb)) {
          rb[((px + bb) >> 3) * ch + b - 8 + rr] |= 0x80 >> ((px + bb) & 7);
        }
      }
    }
  }
  for(k = 0; k < 4; ++k) {              /* left margin: a wedge pointing right */
    rvline_ref(r->left + k, b - 6 + k, b - k);
  }
  for(k = 0; k < 4; ++k) {              /* right margin: pointing left */
    rvline_ref(right - k, b - 6 + k, b - k);
  }
  for(k = 0; k < 3; ++k) {              /* first line: pointing down, at the top */
    rpix(r->indent - k, b - 7 + k > b ? 0 : b - 7 + k);
    rpix(r->indent + k, b - 7 + k > b ? 0 : b - 7 + k);
  }
  rvline_ref(r->indent, b > 7 ? b - 7 : 0, b > 5 ? b - 5 : 0);
  for(i = 0; i < NTAB && r->tab[i]; ++i) {      /* tabs: an L, decimal with a dot */
    x = TABPOS(r->tab[i]);
    rvline_ref(x, b - 5, b - 1);
    rpix(x + 1, b - 1);
    rpix(x + 2, b - 1);
    if(r->tab[i] & TAB_DEC) {
      rpix(x + 2, b - 4);
    }
  }
}
#endif
static void
ruler_draw(const struct ruler *r)
{
  unsigned short x, right = pgw - r->right, i, vw = VW;   /* (VW divides: once) */
  unsigned char b = ch - 1, k;          /* the bottom row */
  fzero(rb, (unsigned short)wc * ch);
  x = r->left > hx ? r->left : hx;      /* the line, from its first pixel to past */
  if(x <= right && x < hx + vw) {       /* its last (each point's one or two, */
    short p = SX(x), e = SX((right < hx + vw - 1 ? right : hx + vw - 1) + 1);   /* side */
    if(p < 0) {                         /* by side: rpix's, without its products, */
      p = 0;                            /* a sum and a division a point; the view */
    }                                   /* moved sideways: 300 ms on the XT) */
    if(e > (short)pw) {
      e = pw;
    }
    if(p < e) {
      unsigned char __far *q = rb + (p >> 3) * ch + b;
      unsigned char m = 0x80 >> (p & 7);
      for(; p < e; ++p) {
        *q |= m;
        if((m >>= 1) == 0) {
          m = 0x80;
          q += ch;
        }
      }
    }
  }
  for(x = hx; x <= pgw && x < hx + vw; x += 8) {   /* the scale, as wide as the page: */
    rvline(x, b - ((x & 31) ? 1 : 3), b);       /* every 8 points, longer every 32 */
  }
  if(SX(pgw) < (short)pw) {
    rvline(pgw, 0, b);                  /* the page's right edge */
  }
  for(k = 1; 72U * k < pgw; ++k) {      /* the inches numbered, as geoWrite's */
    unsigned short ix = 72U * k;
    short px = SX(ix) + 2;
    unsigned char rr, bb;
    const unsigned char *g = font_bar['0' + k - 32];
    if(touches(ix, r->left) || touches(ix, right) || touches(ix, r->indent)
       || px < 0 || px + 8 > (short)pw || b < 7) {
      continue;
    }
    for(rr = 1; rr < 6; ++rr) {
      for(bb = 0; bb < 8; ++bb) {
        if(g[rr] & (0x80 >> bb)) {
          rb[((px + bb) >> 3) * ch + b - 8 + rr] |= 0x80 >> ((px + bb) & 7);
        }
      }
    }
  }
  for(k = 0; k < 4; ++k) {              /* left margin: a wedge pointing right */
    rvline(r->left + k, b - 6 + k, b - k);
  }
  for(k = 0; k < 4; ++k) {              /* right margin: pointing left */
    rvline(right - k, b - 6 + k, b - k);
  }
  for(k = 0; k < 3; ++k) {              /* first line: pointing down, at the top */
    rpix(r->indent - k, b - 7 + k > b ? 0 : b - 7 + k);
    rpix(r->indent + k, b - 7 + k > b ? 0 : b - 7 + k);
  }
  rvline(r->indent, b > 7 ? b - 7 : 0, b > 5 ? b - 5 : 0);
  for(i = 0; i < NTAB && r->tab[i]; ++i) {      /* tabs: an L, decimal with a dot */
    x = TABPOS(r->tab[i]);
    rvline(x, b - 5, b - 1);
    rpix(x + 1, b - 1);
    rpix(x + 2, b - 1);
    if(r->tab[i] & TAB_DEC) {
      rpix(x + 2, b - 4);
    }
  }
#ifdef WPTEST
  {                                     /* (the same as drawn a pixel at a time) */
    static unsigned char mine[100 * 16];
    unsigned short n = (unsigned short)wc * ch;
    memcpy(mine, rb, n);
    ruler_draw_ref(r);
    if(memcmp(mine, rb, n)) {
      printf("ruler_draw differs from the pixel-at-a-time drawing (hx %u zn %u)\n", hx, zn);
      exit(1);
    }
    ++n_ruler;
  }
#endif
  shown = *r;
  shown_ok = 1;
  CTK_WIDGET_REDRAW(&rulerbar);
}
/* the ruler drawn again (the view moved sideways) */
static void ruler_show(void);
static void
ruler_again(void)
{
  shown_ok = 0;
  ruler_show();
}
/* the ruler of the cursor's paragraph */
static void
cur_ruler(struct ruler *r)
{
  struct st t;
  t.r = lst[curl].r;                    /* the line's, or the code opening it */
  para_start(ls[curl], &t);
  *r = t.r;
}
static void
ruler_show(void)
{
  struct ruler r;
  cur_ruler(&r);
  if(!shown_ok || memcmp(&r, &shown, sizeof(r)) != 0) {
    ruler_draw(&r);
  }
}
static unsigned char
near(unsigned short a, unsigned short b)
{
  return a + 4 >= b && a <= b + 4;
}
static void
ruler_set(struct ruler *r)
{
  unsigned char i, j;
  unsigned short t;
  for(i = 0; i < NTAB; ++i) {           /* the tabs in order, the 0s last */
    for(j = i + 1; j < NTAB; ++j) {
      if(r->tab[j] && (!r->tab[i] || TABPOS(r->tab[j]) < TABPOS(r->tab[i]))) {
        t = r->tab[i];
        r->tab[i] = r->tab[j];
        r->tab[j] = t;
      }
    }
  }
  cursor_off();
  set_ruler(r);
  cursor_show();
  ruler_show();
  update();
}
static void
ruler_drop(void)
{
  struct ruler r;
  cur_ruler(&r);
  if(grab >= 4) {
    r.tab[grab - 4] = 0;
    grab = 0;
    message = "Tab taken away";
    ruler_set(&r);
  }
  grab = 0;
  status();
}
FARS static void
ruler_click(unsigned short x, unsigned char y) __far
{
  const char *said = " ";
  struct ruler r;
  unsigned short right;
  unsigned char i;
  cur_ruler(&r);
  right = pgw - r.right;
  x &= ~1;
  if(grab) {                            /* the mark taken: put here */
    switch(grab) {
    case 1:
      if(x + 16 < right) r.left = x;
      break;
    case 2:
      if(x + 16 < right) r.indent = x;
      break;
    case 3:
      if(x > r.left + 16 && x > r.indent + 16 && x <= pgw) r.right = pgw - x;
      break;
    default: {
        unsigned short *tp = &r.tab[grab - 4];
        if(near(x, TABPOS(*tp))) {      /* clicked on it again: left or decimal */
          *tp ^= TAB_DEC;
          said = *tp & TAB_DEC ? "Decimal tab" : "Left tab";
        } else if(x > 0 && x < pgw) {
          *tp = x | (*tp & TAB_DEC);
        }
      }
      break;
    }
    grab = 0;
    message = said;
    ruler_set(&r);
    status();
    return;
  }
  if(y < ch / 2 && near(x, r.indent)) {
    grab = 2;
  } else if(near(x, r.left)) {
    grab = 1;
  } else if(near(x, r.indent)) {
    grab = 2;
  } else if(near(x, right)) {
    grab = 3;
  } else {
    for(i = 0; i < NTAB && r.tab[i]; ++i) {
      if(near(x, TABPOS(r.tab[i]))) {
        grab = 4 + i;
        break;
      }
    }
  }
  if(grab) {
    message = grab >= 4 ? "Click where it goes (again: decimal), off: none" : "Click where it goes";
    status();
    return;
  }
  for(i = 0; i < NTAB && r.tab[i]; ++i) ;
  if(i == NTAB) {
    message = "No more tabs";
  } else {
    r.tab[i] = x;                       /* a new tab */
    message = "Tab set";
    ruler_set(&r);
  }
  status();
}
/* the pointer: a click in the text puts the cursor there, held down and
   moved it selects; on the ruler it takes and puts marks */
static unsigned char dragging;
static unsigned char
at_pointer(int *py, tpos *p)
{
  int y = (int)ctk_mouse_y() - (int)(window.y + 4) * ch;
  int x = (int)ctk_mouse_x() - (window.x + 1) * 8;
  unsigned char j;
  *py = y;
  if(x < 0 || x >= (int)pw || y < 0) {
    return 0;
  }
  x = (short)(((unsigned short)x << 2) / zn) + hx;   /* in points on the page */
  for(j = 0; j < nv && ls[j] != NONE; ++j) {
    if((unsigned short)y >= ly[j] && (unsigned short)y < ly[j] + lh[j]) {
      *p = at_x(j, (unsigned short)x);
      return 1;
    }
  }
  if(j > 0 && (unsigned short)y >= ly[j - 1]) {
    *p = ls[j] == NONE ? len : ls[j];   /* below the last line */
    return 1;
  }
  return 0;
}
static void
click(void)
{
  int y;
  tpos p;
  int x = (int)ctk_mouse_x() - (window.x + 1) * 8;
  unsigned char in;
  if(pv_on) {
    return;
  }
  in = at_pointer(&y, &p);
  if(x >= (int)pw && x < (int)pw + 8 && y >= 0 && y < (int)ph) {
    sb_click(0, (unsigned short)y);     /* the bar on the right */
    return;
  }
  if(y >= (int)ph && y < (int)(ph + ch) && x >= 0 && x < (int)pw) {
    sb_click(1, (unsigned short)x);     /* the bar below */
    return;
  }
  if(x < 0 || x >= (int)pw) {
    return;
  }
  if(y < 0 && y >= -(int)ch) {          /* on the ruler */
    ruler_click((unsigned short)((((unsigned short)x << 2) / zn) + hx), (unsigned char)(y + ch));
    return;
  }
  if(y < -(int)ch && y >= -2 * (int)ch) {        /* on the toolbar */
    tb_click((unsigned short)x);
    return;
  }
  if(grab) {                            /* a tab taken off the ruler: gone */
    ruler_drop();
  }
  if(!in) {
    return;
  }
  cursor_off();
  sel_clear();
  cur = out_of_code(p);
  sel = cur;                            /* held down and moved: selecting */
  dragging = 1;
  cursor_show();
  ruler_show();
  want = curx;
  update();
}
static void
drag(void)
{
  int y;
  tpos p, old = cur;
  if(pv_on) {
    return;
  }
  if(sb_drag) {
    sb_move();
    return;
  }
  if(!dragging || !at_pointer(&y, &p)) {
    return;
  }
  p = out_of_code(p);
  if(p == cur) {
    return;
  }
  cursor_off();
  cur = p;
  cursor_show();
  cursor_off();
  sel_redraw(old, cur);
  cursor_show();
  want = curx;
  update();
}
static void
release(void)
{
  if(sb_drag) {
    sb_let_go();
    return;
  }
  dragging = 0;
  if(sel == cur) {
    sel = NONE;
  }
}

/*---------------------------------------------------------------------------*/
unsigned char wp_unsaved(void);
static void pp_idle(void);
static struct desk_hook hook = {NULL, "The text is not saved.", wp_unsaved, pp_idle, NULL, NULL};

/* the font sets given back */
static void
fonts_free(void)
{
  unsigned char i;
  for(i = 0; i < nfs; ++i) {
    if(fs[i].strip != NULL) {
      fmemfree(fs[i].strip);
    }
    drop_s5(&fs[i]);
    fmemfree(fs[i].offs);
  }
  nfs = 0;
  stripmem = 0;
}
/* the canvas, the bars, the page table, the save buffer given back */
static void
bufs_free(void)
{
  if(bm != NULL) {
    fmemfree(bm);
    bm = NULL;
  }
  if(rb != NULL) {
    fmemfree(rb);
    rb = NULL;
  }
  if(tb != NULL) {
    fmemfree(tb);
    tb = NULL;
  }
  if(vbm != NULL) {
    fmemfree(vbm);
    vbm = NULL;
  }
  if(hbm != NULL) {
    fmemfree(hbm);
    hbm = NULL;
  }
  if(pgt != NULL) {
    fmemfree(pgt);
    pgt = NULL;
  }
  if(ol != NULL) {
    fmemfree(ol);
    ol = NULL;
  }
  if(ink != NULL) {
    fmemfree(ink);
    ink = NULL;
  }
  if(bslot != NULL) {
    fmemfree(bslot);
    bslot = NULL;
  }
  if(dbuf != NULL) {
    fmemfree(dbuf);
    dbuf = NULL;
  }
}
static void
wp_quit(void)
{
  desk_hook_remove(&hook);
  ctk_gfx_bitmap_rows(NULL);
  ctk_tabkey_window = NULL;
  free_all();
  if(wf.fd >= 0) {                      /* the work file goes */
    close(wf.fd);
    unlink(wf.name);
    wf.fd = -1;
  }
  fonts_free();
  bufs_free();
  pp_free();
  hf_on = 0;
  ek_exit();
  id = EK_ID_NONE;
  LOADER_UNLOAD();
}
/* what was asked for done (the text saved or thrown out): 1 quit, 2 a
   new text, 3 another file, 4 the file as saved */
static void
act(unsigned char a)
{
  quitting = 0;
  if(a == 1) {
    ctk_window_close(&window);
    wp_quit();
    return;
  }
  if(a == 2) {
    start_over();
    filename[0] = 0;
  } else if(a == 3) {
    dialog = 1;
    filedlg_open("Open a file", "Open", filename);
    return;
  } else if(a == 4) {
    load(filename);
  }
  redisplay();
}
static void ask_before_closing(void) FARC;
/* a with the text not saved: asked first */
static void
ask(unsigned char a)
{
  if(!modified) {
    act(a);
    return;
  }
  quitting = a;
  ask_before_closing();
}
FARS static void
ask_before_closing(void) __far
{
  if(quitting == 1) {
    ctk_window_open(&window);           /* CTK has closed it: back it comes */
  }
  ctk_dialog_new(&confirm, 24, 3);
  CTK_WIDGET_ADD(&confirm, &confirmlabel);
  CTK_WIDGET_ADD(&confirm, &csavebutton);
  CTK_WIDGET_ADD(&confirm, &cdropbutton);
  CTK_WIDGET_ADD(&confirm, &ccancelbutton);
  CTK_WIDGET_FOCUS(&confirm, &csavebutton);
  ctk_dialog_open(&confirm);
}
FARS static void
pg_dialog(void) __far
{
  unsigned short n = pg1;
  char *q = pgfirst + sizeof(pgfirst);
  *--q = 0;
  do {
    *--q = '0' + n % 10;
  } while((n /= 10) != 0);
  memmove(pgfirst, q, strlen(q) + 1);
  pgto[0] = 0;
  pgtitle = titlepg;
  pgtbut.text = pgtitle ? "Yes" : "No ";
  pghide = pic_hide;
  pgpbut.text = pghide ? "Frame" : "Shown";
  pgtoe.xpos = 0;
  pgfe.xpos = strlen(pgfirst);
  pgtoe.state = pgfe.state = CTK_TEXTENTRY_NORMAL;
  pgfresh = 1;
  ctk_dialog_new(&pgdlg, 22, 7);
  CTK_WIDGET_ADD(&pgdlg, &pglab1);
  CTK_WIDGET_ADD(&pgdlg, &pgtoe);
  CTK_WIDGET_ADD(&pgdlg, &pglab2);
  CTK_WIDGET_ADD(&pgdlg, &pgfe);
  CTK_WIDGET_ADD(&pgdlg, &pglab3);
  CTK_WIDGET_ADD(&pgdlg, &pgtbut);
  CTK_WIDGET_ADD(&pgdlg, &pglab4);
  CTK_WIDGET_ADD(&pgdlg, &pglab5);
  CTK_WIDGET_ADD(&pgdlg, &pgpbut);
  CTK_WIDGET_ADD(&pgdlg, &pgok);
  CTK_WIDGET_ADD(&pgdlg, &pgback);
  CTK_WIDGET_FOCUS(&pgdlg, &pgtoe);
  ctk_dialog_open(&pgdlg);
  pgopen = 1;
}
/* the dialog's answer taken (ok) or not */
FARS static void
pg_done(unsigned char ok) __far
{
  ctk_dialog_close();
  pgopen = 0;
  if(ok) {
    long f = atol(pgfirst), g = atol(pgto);
    if(f < 1) {
      f = 1;
    }
    if(f > 9999) {
      f = 9999;
    }
    if(pghide != pic_hide) {            /* pictures shown, or only their frames */
      pic_hide = pghide;
      if(!hf_on || g <= 0) {
        cursor_off();
        refresh(ls[0]);
      }
    }
    if(f != pg1 || pgtitle != titlepg) {
      pg1 = (unsigned short)f;
      titlepg = pgtitle;
      modified = 1;
    }
    if(g > 0) {                         /* the number as printed */
      struct st st;
      unsigned short n = g >= pg1 ? (unsigned short)(g - pg1 + 1) : 1;
      if(hf_on) {
        hf_view(0);
      }
      sel = NONE;
      cursor_off();
      cur = w_at(page_start(n, &st));
      view_from(cur, st);
    }
  }
}
FARS static void
file_menu(void) __far
{
  ctk_dialog_new(&fmenu, 9, NMENU);
  CTK_WIDGET_ADD(&fmenu, &m_open);
  CTK_WIDGET_ADD(&fmenu, &m_save);
  CTK_WIDGET_ADD(&fmenu, &m_saveas);
  CTK_WIDGET_ADD(&fmenu, &m_rename);
  CTK_WIDGET_ADD(&fmenu, &m_revert);
  CTK_WIDGET_ADD(&fmenu, &m_new);
  CTK_WIDGET_ADD(&fmenu, &m_print);
  CTK_WIDGET_ADD(&fmenu, &m_pict);
  CTK_WIDGET_ADD(&fmenu, &m_zoom);
  CTK_WIDGET_ADD(&fmenu, &m_back);
  fmsel = 0;
  CTK_WIDGET_FOCUS(&fmenu, &m_open);
  ctk_dialog_open(&fmenu);
  fmenu_open = 1;
}
/* an entry of the File menu chosen */
FARS static void
file_item(struct ctk_button *b) __far
{
  if(b == &m_open) {
    key(0x0f);
  } else if(b == &m_save) {
    key(0x13);
  } else if(b == &m_saveas) {
    dialog = 2;
    filedlg_open("Save as", "Save", filename);
  } else if(b == &m_rename) {
    if(filename[0] == 0) {
      dialog = 2;                       /* not saved yet: a name for it */
      filedlg_open("Save as", "Save", filename);
    } else {
      strcpy(pdfname, filename);
      dialog = 4;
      filedlg_open("Rename to", "Rename", pdfname);
    }
  } else if(b == &m_revert) {
    if(filename[0] == 0) {
      message = "Not saved yet";
      status();
    } else {
      ask(4);
    }
  } else if(b == &m_new) {
    key(0x0e);
  } else if(b == &m_print) {
    key(0x17);                          /* the preview, where Ctrl-P prints */
  } else if(b == &m_pict) {
    pdfname[0] = 0;
    dialog = 5;
    filedlg_open("A picture (PNG, BMP, PBM)", "Put in", pdfname);
  } else if(b == &m_zoom) {
    key(0x1d);
  }
}
static void
redisplay(void)
{
  if(pv_on) {
    dx1 = dy1 = 0;                      /* the page drawn again whole */
    dx2 = wc;
    dy2 = crows;
    update();
    status();
    return;
  }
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
      } else if(dialog == 3) {
        write_pdf(pdfname);
        pv_draw();                      /* (the page table walked) */
      } else if(dialog == 5) {        /* a picture, read by the importer */
        static struct wpin rq;
        memset(&rq, 0, sizeof(rq));
        rq.magic = WPIN_MAGIC;
        rq.what = WPIN_PICTURE;
        rq.name = pdfname;
        rq.maxw = pgw - 16;
        rq.maxh = 200;
        rq.err = "No importer (wpin.prg)";
        LOADER_LOAD("wpin.prg", (char *)&rq);
        if(rq.err != NULL) {
          message = rq.err;
        } else {
          u_step(0);
          pic_put(rq.bits, rq.w, rq.h);
        }
      } else if(dialog == 4) {
        if(rename(filename, pdfname) == 0) {
          strcpy(filename, pdfname);
          message = "Renamed";
        } else {
          message = "Cannot rename";
        }
      } else {
        store();
      }
    }
    if(r != FILEDLG_BUSY) {
      dialog = 0;
      if(quitting && !modified) {
        act(quitting);                  /* saved: then what was asked for */
        return;
      }
      quitting = 0;
      redisplay();
    }
    return;
  }
  if(fmenu_open) {
    ctk_arch_key_t k = ev == ctk_signal_keypress ? (ctk_arch_key_t)(unsigned short)data : 0;
    if(k == CH_CURS_DOWN || k == CH_CURS_UP) {   /* the arrows move in the menu */
      fmsel = (fmsel + (k == CH_CURS_DOWN ? 1 : NMENU - 1)) % NMENU;
      CTK_WIDGET_FOCUS(&fmenu, mitems[fmsel]);
      CTK_WIDGET_REDRAW(mitems[(fmsel + 1) % NMENU]);
      CTK_WIDGET_REDRAW(mitems[(fmsel + NMENU - 1) % NMENU]);
      CTK_WIDGET_REDRAW(mitems[fmsel]);
    } else if(ev == ctk_signal_widget_activate || k == CH_ENTER || k == CH_ESC) {
      ctk_dialog_close();
      fmenu_open = 0;
      redisplay();
      if(ev == ctk_signal_widget_activate) {
        file_item((struct ctk_button *)data);
      } else if(k == CH_ENTER) {
        file_item(mitems[fmsel]);
      }
    }
    if(ev == ctk_signal_keypress || ev == ctk_signal_pointer_button
       || ev == ctk_signal_widget_activate || ev == ctk_signal_pointer_move) {
      return;
    }
  }
  if(fopen_) {
    if(ev == ctk_signal_widget_activate) {
      if(data == (ek_data_t)&fwbut) {
        fwhole = !fwhole;
        fwbut.text = fwhole ? "Whole" : "Parts";
        CTK_WIDGET_REDRAW(&fwbut);
      } else if(data == (ek_data_t)&fpbut) {
        fpage = !fpage;
        fpbut.text = fpage ? "Page  " : "All   ";
        CTK_WIDGET_REDRAW(&fpbut);
      } else if(data == (ek_data_t)&fback) {
        ctk_dialog_close();
        fopen_ = 0;
        redisplay();
      } else {
        cursor_off();
        if(data == (ek_data_t)&frep) {
          find_replace();
        } else if(data == (ek_data_t)&fall) {
          find_all();
        } else {
          find_next();                  /* Next, or Enter in the word */
        }
        cursor_show();
        update();                       /* (what it says: when the dialog closes) */
      }
    } else if(ev == ctk_signal_keypress && (ctk_arch_key_t)(unsigned short)data == CH_ESC) {
      ctk_dialog_close();
      fopen_ = 0;
      redisplay();
    }
    if(ev == ctk_signal_keypress || ev == ctk_signal_pointer_button
       || ev == ctk_signal_widget_activate || ev == ctk_signal_pointer_move) {
      return;
    }
  }
  if(pgopen) {
    if(ev == ctk_signal_widget_activate) {
      if(data == (ek_data_t)&pgtbut) {
        pgtitle = !pgtitle;
        pgtbut.text = pgtitle ? "Yes" : "No ";
        CTK_WIDGET_REDRAW(&pgtbut);
        return;
      }
      if(data == (ek_data_t)&pgpbut) {
        pghide = !pghide;
        pgpbut.text = pghide ? "Frame" : "Shown";
        CTK_WIDGET_REDRAW(&pgpbut);
        return;
      }
      pg_done(data != (ek_data_t)&pgback);
      redisplay();
    } else if(ev == ctk_signal_keypress && (ctk_arch_key_t)(unsigned short)data == CH_ESC) {
      pg_done(0);
      redisplay();
    }
    if(ev == ctk_signal_keypress || ev == ctk_signal_pointer_button
       || ev == ctk_signal_widget_activate || ev == ctk_signal_pointer_move) {
      return;
    }
  }
  if(quitting && ev == ctk_signal_widget_activate) {
    ctk_dialog_close();
    if(data == (ek_data_t)&cdropbutton) {
      act(quitting);
    } else if(data == (ek_data_t)&csavebutton) {
      save();                           /* asks for a name if there is none */
      if(!dialog && !modified) {
        act(quitting);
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
    ctk_window_new(&window, wc + 1, hc, "Alci Write");
    CTK_BITMAP_NEW(&toolbar, 0, 0, wc, 1, tb);
    CTK_WIDGET_ADD(&window, &toolbar);
    CTK_BITMAP_NEW(&rulerbar, 0, 1, wc, 1, rb);
    CTK_WIDGET_ADD(&window, &rulerbar);
    CTK_BITMAP_NEW(&canvas, 0, 2, wc, crows, bm);
    CTK_WIDGET_ADD(&window, &canvas);
    ctk_gfx_bitmap_rows((struct ctk_widget *)&canvas);
    CTK_BITMAP_NEW(&vbar, wc, 2, 1, crows, vbm);
    CTK_WIDGET_ADD(&window, &vbar);
    CTK_BITMAP_NEW(&hbar, 0, 2 + crows, wc, 1, hbm);
    CTK_WIDGET_ADD(&window, &hbar);
    sb_v[1] = sb_h[1] = 0;              /* (drawn at the first update) */
    ctk_tabkey_window = &window;        /* Tab types a tab */
    if(filename[0]) {
      load(filename);
    } else {
      start_over();
    }
    cursor_show();
    shown_ok = 0;
    ruler_show();
    dx2 = 0;                            /* the window is drawn whole */
    status();
    sb_show();
    ctk_window_open(&window);
    CTK_WIDGET_FOCUS(&window, NULL);
  } else if(ev == ctk_signal_keypress) {
    key((ctk_arch_key_t)(unsigned short)data);
  } else if(ev == ctk_signal_pointer_button) {
    if(data != 0) {
      click();
    } else {
      release();
      let_go = 1;                       /* (the widget under it is activated next) */
    }
  } else if(ev == ctk_signal_pointer_move) {
    let_go = 0;
    drag();
  } else if(ev == ctk_signal_widget_activate) {
    CTK_WIDGET_FOCUS(&window, NULL);    /* Enter goes back to the text */
    if(let_go) {
      let_go = 0;                       /* a click: done (click, release) */
    } else if(data == (ek_data_t)&canvas || data == (ek_data_t)&rulerbar || data == (ek_data_t)&toolbar
              || data == (ek_data_t)&vbar || data == (ek_data_t)&hbar) {
      key(CH_ENTER);                    /* the pointer over the text took the focus */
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

/* the wide view (1) or the narrow one: the fonts read again from their
   other files, the text drawn again (laid out the same) */
static void
zoom(unsigned char z)
{
  unsigned char i;
  if(pv_on) {
    return;
  }
  fonts_free();
  for(i = 0; i < NFAM; ++i) {
    nsizes[i] = 255;
  }
  zx = z;
  zn = z ? 8 : znar;
  zfile = zn != 4;
  hx = 0;
  xc_ok = 0;
  draw_all();                           /* (the cursor and the ruler: after the key) */
  shown_ok = 0;
  message = z ? "Wide view" : "Narrow view";
}
/* arg: a file to open, or nothing */
LOADER_INIT_FUNC(wp_init, arg)
{
  if(id == EK_ID_NONE) {
    unsigned char i;
    wc = ctk_draw_width() - 3;          /* (a cell for the scroll bar on the right) */
    hc = ctk_draw_height() - 4;
    ch = ctk_draw_cellh();
    crows = hc - 3;                     /* the buttons, the ruler, the text, the bar below */
    pw = (unsigned short)wc * 8;
    ph = (unsigned short)crows * ch;
    pgw = pw >= 512 ? 496 : pw;
    pbh = (unsigned short)((unsigned long)pgw * 297 / 210 * 5 / 6);
    bm = fmemalloc((unsigned long)wc * ph);
    ink = fmemalloc(ph);
    rb = fmemalloc((unsigned short)wc * ch);
    tb = fmemalloc((unsigned short)wc * ch);
    tb_sty = 255;                       /* (the bar drawn whole first) */
    vbm = fmemalloc(ph);
    hbm = fmemalloc((unsigned short)wc * ch);
    pgt = fmemalloc(MAXPG * sizeof(struct pgent));
    ol = fmemalloc((MAXL + 1) * sizeof(struct oline));     /* (none: measured) */
    if(bm == NULL || ink == NULL || rb == NULL || tb == NULL || pgt == NULL || vbm == NULL || hbm == NULL) {
      bufs_free();
      arg_free(arg);
      LOADER_UNLOAD();
      return;                           /* no memory: no word processor */
    }
    fzero(bm, ph * wc);                 /* (drawn on from now: a page wipes only */
    fzero(ink, ph);                     /* the rows it inks, draw_all) */
    for(i = 0; i < NFAM; ++i) {
      nsizes[i] = 255;
    }
    {                                   /* the work file's name: /tmp/wp<pid>.tmp */
      char *q = wf.name + 7;
      unsigned short n = getpid(), m;
      memcpy(wf.name, "/tmp/wp", 7);
      for(m = 10000; m > 1 && m > n; m /= 10) ;
      for(; m; m /= 10) {
        *q++ = '0' + n / m % 10;
      }
      strcpy(q, ".tmp");
    }
    /* pixels twice as tall as wide or more (640 by 200: CGA, Tandy) and
       a window wide enough: the wide view */
    if(ch <= 8 && pw >= 512
       && (unsigned short)ctk_draw_width() * 8 >= 3U * (ctk_draw_height() - ctk_gfx_bar) * ch) {
      znar = 5;
      zx = 1;
    }
    zn = zx ? 8 : znar;
    zfile = zn != 4;
    fields_now();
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
