/*
 * wpin.h: what Alci Write (wp.c) asks of its importer (wpin.c, a program
 * of its own loaded when needed: its code stays out of the word
 * processor's 64 KB). The request is passed as the importer's argument;
 * both programs share the desktop's data segment, so near pointers hold.
 */
#ifndef WPIN_H
#define WPIN_H

#define WPIN_MAGIC 0x5749               /* "WI" */
#define WPIN_PICTURE 1                  /* a picture file to a 1-bit picture */
#define WPIN_RTF 2                      /* an RTF file into the text */
#define WPIN_DOCX 3                     /* a Word .docx file into the text */

#include "wpcore.h"

struct wpin {
  unsigned short magic;
  unsigned char what;
  const char *name;                     /* the file */
  unsigned short maxw;                  /* the largest picture wanted */
  unsigned char maxh;
  /* the answer */
  unsigned char __far *bits;            /* rows of (w + 7) / 8 bytes, 1 is ink;
                                           taken over by the caller */
  unsigned short w;
  unsigned char h;
  const char *err;                      /* NULL: done */
  /* RTF: the word processor's text (one empty block), filled here */
  char __far **blk;
  unsigned short *blen, *nblk;
  unsigned long *len;
  char __far **area;                    /* where blocks come from */
  unsigned char *nareas;
  char __far **freelist;
  struct wfile *wf;                     /* the work file, for blocks when memory is short */
  struct hftext *hf;                    /* the header, the footer */
  struct pic *pics;
  unsigned char *npic;
  unsigned char *titlepg;
  unsigned short *pg1;
  unsigned short pgw;                   /* the page's width in pixels */
};

#endif
