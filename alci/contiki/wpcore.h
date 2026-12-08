/*
 * wpcore.h: what Alci Write's text is made of (wp.c), shared with its
 * importer (wpin.c), which fills the same text.
 */
#ifndef WPCORE_H
#define WPCORE_H

/* A place in the text in the engine, counted in bytes from the start of
   the window it works in (docs/wp.md, the text in pieces): 16-bit, the
   window is at most WCAP bytes; 0xffff is no place (NONE) */
typedef unsigned short tpos;
/* A place in the whole document (the text in the engine is a window on
   it): what must outlive a move of the window (the page table, undo,
   search, printing) */
typedef unsigned long dpos;
#define DNONE 0xffffffffUL

/* The text: blocks of far memory taken from areas */
#define BLK 2048                        /* a block of text */
#define AREA 16384U                     /* far memory taken at a time */
#define MAXBLK 192                      /* blocks: up to 384 KB of text */
#define MAXAREA (MAXBLK * (unsigned long)BLK / AREA)
#define FILL (BLK * 3 / 4)              /* a block filled from a file */


/* The header and the footer: texts of their own */
#define HMB 8                           /* a header or footer: up to 8 blocks */
struct hftext {
  char __far *b[HMB];
  unsigned short l[HMB];
  unsigned char n;                      /* blocks; 0: none yet */
};

#define PIC 0x1c                        /* a picture: PIC, its number (2 bytes, 6 bits
                                           each + 32), 32, END: as long as a font code */
#define MAXPIC 64
#define PICBUF 16384U                   /* a picture's file read from RTF, at most */
struct pic {
  unsigned char __far *bits;            /* rows of (w + 7) / 8 bytes, 1 is ink */
  unsigned short w;
  unsigned char h;
};

/*---------------------------------------------------------------------------*/
/* Formatting in the text (geoWrite's way): ESC, font + 32, point size + 32,
   style + 64, END. The bytes inside are never below 32, so a search for a
   new line never stops in one; the two marks at its ends let the cursor
   step over a code either way and tell where one starts and ends. */

#define ESC 0x17                        /* a code starts */
#define END 0x18                        /* and ends */
#define RULER 0x19                      /* a ruler code starts */
#define CODE 5
#define S_BOLD 1
#define S_ITALIC 2
#define S_UNDER 4
#define S_OUTLINE 8
#define S_SUPER 16                      /* raised, a smaller size */
#define S_SUB 32                        /* lowered, a smaller size */

/* The ruler of a paragraph (geoWrite's ruler escape): in pixels, left
   margin and first line from the page's left edge, the right margin from
   its right edge; alignment and spacing; tab stops (0: none). In the
   text: RULER, each value in two bytes of six bits + 64, END (25 bytes,
   no byte inside below 64). A ruler code only ever opens a paragraph and
   holds for the paragraphs after it up to the next one. */
#define NTAB 8
#define TAB_DEC 0x800                   /* a decimal tab stop (in the position's top bit) */
#define TABPOS(t) ((t) & 0x7ff)
#define RLEN 25
#define A_LEFT 0
#define A_CENTER 1
#define A_RIGHT 2
#define A_JUST 3
struct ruler {
  unsigned short left, right, indent;
  unsigned char align, spacing;         /* spacing: 0 single, 1 one and a half, 2 double */
  unsigned short tab[NTAB];             /* left to right, 0s at the end */
};
struct st {
  unsigned char fam, pt, sty;
  struct ruler r;
};
static const struct st plain = {1, 12, 0, {8, 8, 8, A_LEFT, 0, {0}}};  /* University 12 */

static unsigned char
font_eq(const struct st *a, const struct st *b)
{
  return a->fam == b->fam && a->pt == b->pt && a->sty == b->sty;
}

static void
ruler_put(const struct ruler *r, unsigned char *a)
{
  unsigned char i;
  a[0] = RULER;
  a[1] = 64 + (r->left >> 6); a[2] = 64 + (r->left & 63);
  a[3] = 64 + (r->right >> 6); a[4] = 64 + (r->right & 63);
  a[5] = 64 + (r->indent >> 6); a[6] = 64 + (r->indent & 63);
  a[7] = 64 + r->align + (r->spacing << 2);
  for(i = 0; i < NTAB; ++i) {
    a[8 + 2 * i] = 64 + (r->tab[i] >> 6);
    a[9 + 2 * i] = 64 + (r->tab[i] & 63);
  }
  a[RLEN - 1] = END;
}

/* Bytes of the text with a meaning of their own */
#define PB 0x0c                         /* a page break in the text */
/* fields, a byte each, shown as what they stand for: the page's number
   ("#" while edited), today's date, the time */
#define F_PAGE 0x1d
#define F_DATE 0x1e
#define F_TIME 0x1f
#define ISFIELD(c) ((c) >= F_PAGE && (c) <= F_TIME)
#define ISCODE(c) ((c) == ESC || (c) == RULER || (c) == PIC)

#endif
