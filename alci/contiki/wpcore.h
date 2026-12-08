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
#define MAXBLK 192                      /* blocks of the document: 384 KB of text read from a file */
#define MAXAREA (MAXBLK * (unsigned long)BLK / AREA)
#define LFILL BLK                       /* a block filled from a file (full: a key in it splits it) */
#define FILL (BLK * 3 / 4)              /* a header's block filled from a file */


/* The work file (docs/wp.md, the text in pieces, P4): when far memory runs
   short, blocks of the document away from the window are written there,
   a slot of BLK bytes each, and their memory given back; such a block's
   pointer holds its slot (segment 0) until the window comes back to it.
   A block read back keeps its slot while it is not changed (bs, its
   slot + 1): written out again, nothing is written.
   The text never takes the last RESERVE bytes of far memory (the fonts,
   the undo log and the clipboard need them). Shared with the importer
   (wpin.c), which fills the text. */
#define ONDISK(b) ((unsigned long)(b) < 0x10000UL)
#define DSLOT(b) ((unsigned short)(unsigned long)(b) - 1)
#define DISKP(s) ((char __far *)(unsigned long)((s) + 1))
#define RESERVE 49152UL
#define NSLOT (MAXBLK - 1)              /* (a slot + 1 fits a byte) */
struct wfile {
  int fd;                               /* -1: not open yet */
  unsigned short wr;                    /* the slot written last */
  unsigned char used[MAXBLK / 8];       /* slots in use */
  char name[20];
#ifdef WPTEST
  unsigned long writes;                 /* (tools/wptest: blocks written) */
#endif
};
#ifndef area_alloc
#define area_alloc fmemalloc            /* (tools/wptest counts these) */
#endif
/* far memory for blocks, an AREA (the text has n): if RESERVE stays free
   after it, or one of the first two (the text needs a little to work) */
static char __far *
mem_area(unsigned char n)
{
  char __far *a = area_alloc(AREA);
  char __far *r;
  if(a == NULL || n < 2) {
    return a;
  }
  if((r = fmemalloc(RESERVE)) == NULL) {
    fmemfree(a);
    return NULL;
  }
  fmemfree(r);
  return a;
}
/* one block of b (lengths l, n blocks; not keep, not lo .. hi - 1: one
   still in its slot if any, the farthest from that range) written to the work file (unless its slot in
   bs still holds it), its memory put on the free list; 0 if none can be.
   chunk: csize bytes of near memory the bytes go through */
static unsigned char
wf_spill(struct wfile *w, char __far **b, unsigned short *l, unsigned short n,
         unsigned short lo, unsigned short hi, unsigned short keep, char __far **freelist,
         unsigned char __far *bs, char *chunk, unsigned short csize)
{
  unsigned short i, s, k, best = 0xffff, bd = 0, d;
  unsigned char clean = 0, c;
  char __far *q;
  for(i = 0; i < n; ++i) {
    if(!ONDISK(b[i]) && i != keep && (i < lo || i >= hi)) {
      d = i < lo ? lo - i : i - hi;
      c = bs != NULL && bs[i] != 0;     /* (a clean copy first: nothing to write) */
      if(best == 0xffff || c > clean || (c == clean && d >= bd)) {
        best = i;
        bd = d;
        clean = c;
      }
    }
  }
  if(best == 0xffff) {
    return 0;
  }
  q = b[best];
  if(bs != NULL && bs[best] != 0) {
    s = bs[best] - 1;                   /* (its slot still holds it) */
    bs[best] = 0;
    goto out;
  }
  if(w->fd < 0 && (w->fd = open(w->name, O_RDWR | O_CREAT | O_TRUNC, 0600)) < 0) {
    return 0;
  }
  for(s = 0; s < NSLOT && (w->used[s >> 3] & (1 << (s & 7))); ++s) ;
  if(s == NSLOT || lseek(w->fd, (long)s * BLK, SEEK_SET) < 0) {
    return 0;
  }
  for(i = 0; i < l[best]; i += k) {
    k = l[best] - i < csize ? l[best] - i : csize;
    for(d = 0; d < k; ++d) {
      chunk[d] = q[i + d];
    }
    if(write(w->fd, chunk, k) != (int)k) {
      return 0;
    }
  }
  w->used[s >> 3] |= 1 << (s & 7);
  w->wr = s;
#ifdef WPTEST
  ++w->writes;
#endif
out:
  *(char __far * __far *)q = *freelist;
  *freelist = q;
  b[best] = DISKP(s);
  return 1;
}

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
