/*
 * wpin.c: Alci Write's importer, a program of its own that the word
 * processor loads when it needs it (wpin.h), so that this code stays out
 * of the word processor's 64 KB. It reads a picture file (PNG, BMP, or
 * the Netpbm PBM, PGM and PPM) into a picture of one bit a pixel, shrunk
 * to the size asked for and dithered (Floyd and Steinberg).
 *
 * The inflate decoder follows RFC 1951 the way Mark Adler's puff does
 * (decoding a code bit by bit from the counts of each length): written
 * here, nothing copied.
 */
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <malloc.h>

#include "loader.h"
#include "wpin.h"
#include <stdlib.h>

static struct wpin *rq;
static int fd;
static unsigned char ib[256];
static unsigned short in_n, in_p;
static unsigned char bad;

static int
in_byte(void)
{
  if(in_p == in_n) {
    int k = read(fd, ib, sizeof(ib));
    if(k <= 0) {
      return -1;
    }
    in_n = k;
    in_p = 0;
  }
  return ib[in_p++];
}
static unsigned long
in_be32(void)
{
  unsigned long v = 0;
  unsigned char k;
  for(k = 0; k < 4; ++k) {
    v = v << 8 | (unsigned char)in_byte();
  }
  return v;
}
static void
fzero(unsigned char __far *p, unsigned short n)
{
  while(n--) {
    *p++ = 0;
  }
}

/*---------------------------------------------------------------------------*/
/* The picture made: source rows of grey (255 white) summed f by f into
   one row out, dithered to one bit */
static unsigned short sw, sh, f, ow, oh, obw, orow, inblk;
static unsigned long __far *acc;
static short __far *e0;
static short __far *e1;
static unsigned char __far *out;
static unsigned char __far *grey;

static unsigned char
make(unsigned short w, unsigned short h)
{
  unsigned long n;
  if(w == 0 || h == 0) {
    rq->err = "Empty picture";
    return 0;
  }
  sw = w;
  sh = h;
  for(f = 1; (w + f - 1) / f > rq->maxw || (h + f - 1) / f > rq->maxh; ++f) ;
  ow = (w + f - 1) / f;
  oh = (h + f - 1) / f;
  obw = (ow + 7) >> 3;
  n = (unsigned long)obw * oh;
  acc = fmemalloc(ow * sizeof(*acc));
  e0 = fmemalloc((ow + 2) * 2);
  e1 = fmemalloc((ow + 2) * 2);
  out = fmemalloc(n);
  grey = fmemalloc(w);
  if(acc == NULL || e0 == NULL || e1 == NULL || out == NULL || grey == NULL) {
    rq->err = "No memory";
    return 0;
  }
  fzero((unsigned char __far *)acc, ow * sizeof(*acc));
  fzero((unsigned char __far *)e0, (ow + 2) * 2);
  fzero((unsigned char __far *)e1, (ow + 2) * 2);
  fzero(out, (unsigned short)n);
  orow = inblk = 0;
  return 1;
}
/* a source row in grey[] */
static void
row(void)
{
  unsigned short x, ox, cols, rows;
  short __far *t;
  if(orow >= oh) {
    return;
  }
  for(x = 0; x < sw; ++x) {
    acc[x / f] += grey[x];
  }
  if(++inblk < f && (unsigned short)(orow * f + inblk) < sh) {
    return;
  }
  rows = inblk;
  for(ox = 0; ox < ow; ++ox) {
    short v, e;
    cols = sw - ox * f < f ? sw - ox * f : f;
    v = (short)(acc[ox] / (cols * rows)) + e0[ox + 1];
    acc[ox] = 0;
    if(v < 128) {
      out[orow * obw + (ox >> 3)] |= 0x80 >> (ox & 7);
      e = v;
    } else {
      e = v - 255;
    }
    e0[ox + 2] += e * 7 / 16;
    e1[ox] += e * 3 / 16;
    e1[ox + 1] += e * 5 / 16;
    e1[ox + 2] += e / 16;
  }
  t = e0;
  e0 = e1;
  e1 = t;
  fzero((unsigned char __far *)e1, (ow + 2) * 2);
  inblk = 0;
  ++orow;
}

/*---------------------------------------------------------------------------*/
/* Netpbm: P1 to P6 */
static int pc = ' ';
static unsigned short
pnm_num(void)
{
  unsigned short v = 0;
  for(;;) {
    while(pc == ' ' || pc == '\t' || pc == '\r' || pc == '\n') {
      pc = in_byte();
    }
    if(pc != '#') {
      break;
    }
    while(pc >= 0 && pc != '\n') {
      pc = in_byte();
    }
  }
  if(pc < '0' || pc > '9') {
    bad = 1;
  }
  while(pc >= '0' && pc <= '9') {
    v = v * 10 + (pc - '0');
    pc = in_byte();
  }
  return v;
}
static void
pnm(unsigned char kind)
{
  unsigned short w, h, max = 1, x, y, s[3];
  unsigned char k, n = kind == 3 || kind == 6 ? 3 : 1, bits = 0, b = 0;
  pc = ' ';
  w = pnm_num();
  h = pnm_num();
  if(kind != 1 && kind != 4) {
    max = pnm_num();
  }
  if(bad || max == 0 || !make(w, h)) {
    if(!rq->err) rq->err = "Bad picture file";
    return;
  }
  for(y = 0; y < h; ++y) {
    bits = 0;
    for(x = 0; x < w; ++x) {
      if(kind == 4) {                   /* bits, 1 black */
        if(bits == 0) {
          b = (unsigned char)in_byte();
          bits = 8;
        }
        grey[x] = b & 0x80 ? 0 : 255;
        b <<= 1;
        --bits;
        continue;
      }
      for(k = 0; k < n; ++k) {
        if(kind <= 3) {
          s[k] = pnm_num();
        } else {
          s[k] = (unsigned char)in_byte();
          if(max > 255) {
            s[k] = s[k] << 8 | (unsigned char)in_byte();
          }
        }
      }
      if(kind == 1) {
        grey[x] = s[0] ? 0 : 255;
      } else if(n == 1) {
        grey[x] = (unsigned char)((unsigned long)s[0] * 255 / max);
      } else {
        grey[x] = (unsigned char)(((unsigned long)s[0] * 77 + (unsigned long)s[1] * 150
                                   + (unsigned long)s[2] * 29) / 256 * 255 / max);
      }
    }
    row();
  }
}

/*---------------------------------------------------------------------------*/
/* BMP: 1, 4, 8, 24 and 32 bits, not packed */
static unsigned char pal[256];          /* grey of each colour */

static void
bmp(void)
{
  unsigned char h[54], c[4];
  unsigned long off, hs;
  long w, ht;
  unsigned short bpp, x, y, stride, ncol, i;
  unsigned char __far *line;
  for(i = 2; i < 54; ++i) {
    h[i] = (unsigned char)in_byte();
  }
  off = h[10] | (unsigned long)h[11] << 8 | (unsigned long)h[12] << 16;
  hs = h[14] | (unsigned long)h[15] << 8;
  w = h[18] | (long)h[19] << 8 | (long)h[20] << 16;
  ht = h[22] | (long)h[23] << 8 | (long)h[24] << 16 | (long)h[25] << 24;
  bpp = h[28];
  ncol = h[46] | h[47] << 8;
  if((h[30] != 0 && !(h[30] == 3 && bpp == 32)) || hs < 40 || w <= 0 || w > 8000) {
    rq->err = "BMP packed or unknown";
    return;
  }
  if(ncol == 0 && bpp <= 8) {
    ncol = 1 << bpp;
  }
  lseek(fd, 14 + hs, SEEK_SET);
  in_n = in_p = 0;
  for(i = 0; i < ncol && i < 256; ++i) {
    c[0] = (unsigned char)in_byte();
    c[1] = (unsigned char)in_byte();
    c[2] = (unsigned char)in_byte();
    in_byte();
    pal[i] = (unsigned char)((c[2] * 77 + c[1] * 150 + c[0] * 29) >> 8);
  }
  if(!make((unsigned short)w, (unsigned short)(ht < 0 ? -ht : ht))) {
    return;
  }
  stride = (unsigned short)(((unsigned long)w * bpp + 31) / 32 * 4);
  if((line = fmemalloc(stride)) == NULL) {
    rq->err = "No memory";
    return;
  }
  for(y = 0; y < sh; ++y) {
    unsigned short r = ht < 0 ? y : sh - 1 - y;   /* (bottom up, mostly) */
    lseek(fd, off + (unsigned long)r * stride, SEEK_SET);
    in_n = in_p = 0;
    for(x = 0; x < stride; ++x) {
      line[x] = (unsigned char)in_byte();
    }
    for(x = 0; x < sw; ++x) {
      if(bpp == 24 || bpp == 32) {
        unsigned char __far *p = line + x * (bpp / 8);
        grey[x] = (unsigned char)((p[2] * 77 + p[1] * 150 + p[0] * 29) >> 8);
      } else if(bpp == 8) {
        grey[x] = pal[line[x]];
      } else if(bpp == 4) {
        grey[x] = pal[(line[x >> 1] >> (x & 1 ? 0 : 4)) & 15];
      } else {
        grey[x] = pal[(line[x >> 3] >> (7 - (x & 7))) & 1];
      }
    }
    row();
  }
  fmemfree(line);
}

/*---------------------------------------------------------------------------*/
/* PNG: its zlib stream inflated as it is read, across its IDAT chunks */
static unsigned long zleft;             /* bytes left in this IDAT */
static unsigned char zend;
static int
zin(void)
{
  while(zleft == 0) {
    unsigned char t[4], k;
    if(zend) {
      return -1;
    }
    in_be32();                          /* the CRC */
    zleft = in_be32();
    for(k = 0; k < 4; ++k) {
      t[k] = (unsigned char)in_byte();
    }
    if(t[0] != 'I' || t[1] != 'D') {
      zend = 1;
      return -1;
    }
  }
  --zleft;
  return in_byte();
}
static unsigned long bitbuf;
static unsigned char bitcnt;
static unsigned short
bits(unsigned char n)
{
  unsigned short v;
  while(bitcnt < n) {
    int c = zin();
    if(c < 0) {
      bad = 1;
      c = 0;
    }
    bitbuf |= (unsigned long)c << bitcnt;
    bitcnt += 8;
  }
  v = (unsigned short)bitbuf & ((1U << n) - 1);
  bitbuf >>= n;
  bitcnt -= n;
  return v;
}
struct huff {
  unsigned short count[16];
  unsigned short sym[288];
};
static struct huff *lit, *dst;
static void
huff_make(struct huff *h, const unsigned char *len, unsigned short n)
{
  unsigned short offs[16], i;
  memset(h->count, 0, sizeof(h->count));
  for(i = 0; i < n; ++i) {
    ++h->count[len[i]];
  }
  h->count[0] = 0;
  offs[1] = 0;
  for(i = 1; i < 15; ++i) {
    offs[i + 1] = offs[i] + h->count[i];
  }
  for(i = 0; i < n; ++i) {
    if(len[i]) {
      h->sym[offs[len[i]]++] = i;
    }
  }
}
static unsigned short
huff_get(const struct huff *h)
{
  unsigned short code = 0, first = 0, index = 0, k;
  unsigned char l;
  for(l = 1; l < 16; ++l) {
    code |= bits(1);
    k = h->count[l];
    if(code - first < k) {
      return h->sym[index + code - first];
    }
    index += k;
    first = (first + k) << 1;
    code <<= 1;
  }
  bad = 1;
  return 0;
}

/* the rows of the image, filtered, as they come out */
static unsigned char depth, ctype, bpp, chans;
static unsigned short stride, ri;
static unsigned char __far *cur;
static unsigned char __far *prev;
static unsigned short rows;
static void
png_rowgrey(void)
{
  unsigned short x;
  for(x = 0; x < sw; ++x) {
    unsigned short v[4];
    unsigned char k, a;
    for(k = 0; k < chans; ++k) {        /* the samples, 8 bits each */
      if(depth == 16) {
        v[k] = cur[(x * chans + k) * 2];
      } else if(depth == 8) {
        v[k] = cur[x * chans + k];
      } else {
        unsigned short bit = x * depth;
        v[k] = (cur[bit >> 3] >> (8 - depth - (bit & 7))) & ((1 << depth) - 1);
        if(ctype == 0) {
          v[k] = v[k] * 255 / ((1 << depth) - 1);
        }
      }
    }
    if(ctype == 3) {
      grey[x] = pal[v[0] & 255];
      continue;
    }
    if(ctype == 2 || ctype == 6) {
      v[0] = (v[0] * 77 + v[1] * 150 + v[2] * 29) >> 8;
    }
    a = ctype == 4 ? (unsigned char)v[1] : ctype == 6 ? (unsigned char)v[3] : 255;
    grey[x] = (unsigned char)((v[0] * a + 255 * (255 - a)) / 255);   /* on white */
  }
}
static void
png_byte(unsigned char c)
{
  unsigned short i;
  unsigned char __far *t;
  if(rows >= sh) {
    return;
  }
  if(ri < stride + 1) {
    cur[ri++] = c;                      /* cur[0]: the filter */
    if(ri <= stride) {
      return;
    }
  }
  for(i = 1; i <= stride; ++i) {
    unsigned char a = i > bpp ? cur[i - bpp] : 0, b = prev[i], d = i > bpp ? prev[i - bpp] : 0;
    switch(cur[0]) {
    case 1: cur[i] += a; break;
    case 2: cur[i] += b; break;
    case 3: cur[i] += (a + b) >> 1; break;
    case 4: {
        short p = a + b - d, pa = p - a, pb = p - b, pd = p - d;
        if(pa < 0) pa = -pa;
        if(pb < 0) pb = -pb;
        if(pd < 0) pd = -pd;
        cur[i] += pa <= pb && pa <= pd ? a : pb <= pd ? b : d;
      }
      break;
    }
  }
  ++cur;                                /* (the samples from cur[1] on) */
  png_rowgrey();
  --cur;
  row();
  t = cur;
  cur = prev;
  prev = t;
  ri = 0;
  ++rows;
}

static unsigned char __far *win;
static unsigned short wpos;
static void
zout(unsigned char c)
{
  win[wpos] = c;
  wpos = (wpos + 1) & 0x7fff;
  png_byte(c);
}
static const unsigned short lbase[29] = {
  3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31,
  35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258
};
static const unsigned char lext[29] = {
  0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0
};
static const unsigned short dbase[30] = {
  1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193,
  257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577
};
static const unsigned char dext[30] = {
  0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13
};
static void
inflate(void)
{
  static const unsigned char order[19] = {
    16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15
  };
  unsigned char last, type, len[320];
  unsigned short i, n;
  bits(16);                             /* the zlib header */
  do {
    last = (unsigned char)bits(1);
    type = (unsigned char)bits(2);
    if(type == 0) {                     /* stored */
      bitbuf = 0;
      bitcnt = 0;
      n = (unsigned short)zin() | (unsigned short)zin() << 8;
      zin();
      zin();
      while(n-- && !bad) {
        int c = zin();
        if(c < 0) {
          bad = 1;
          break;
        }
        zout((unsigned char)c);
      }
      continue;
    }
    if(type == 1) {                     /* the fixed codes */
      for(i = 0; i < 288; ++i) {
        len[i] = i < 144 ? 8 : i < 256 ? 9 : i < 280 ? 7 : 8;
      }
      huff_make(lit, len, 288);
      for(i = 0; i < 30; ++i) {
        len[i] = 5;
      }
      huff_make(dst, len, 30);
    } else if(type == 2) {              /* codes of its own */
      unsigned short nl = bits(5) + 257, nd = bits(5) + 1, nc = bits(4) + 4;
      memset(len, 0, 19);
      for(i = 0; i < nc; ++i) {
        len[order[i]] = (unsigned char)bits(3);
      }
      huff_make(lit, len, 19);
      for(i = 0; i < nl + nd && !bad; ) {
        unsigned short s = huff_get(lit), r = 0;
        unsigned char v = 0;
        if(s < 16) {
          len[i++] = (unsigned char)s;
          continue;
        }
        if(s == 16) {
          if(i == 0) {
            bad = 1;
            break;
          }
          v = len[i - 1];
          r = 3 + bits(2);
        } else if(s == 17) {
          r = 3 + bits(3);
        } else {
          r = 11 + bits(7);
        }
        while(r-- && i < nl + nd) {
          len[i++] = v;
        }
      }
      huff_make(lit, len, nl);
      huff_make(dst, len + nl, nd);
    } else {
      bad = 1;
    }
    while(!bad && rows < sh) {          /* the codes: letters, copies, the end */
      unsigned short s = huff_get(lit), l, d;
      if(s < 256) {
        zout((unsigned char)s);
        continue;
      }
      if(s == 256) {
        break;
      }
      s -= 257;
      if(s >= 29) {
        bad = 1;
        break;
      }
      l = lbase[s] + bits(lext[s]);
      s = huff_get(dst);
      if(s >= 30) {
        bad = 1;
        break;
      }
      d = dbase[s] + bits(dext[s]);
      while(l--) {
        zout(win[(wpos - d) & 0x7fff]);
      }
    }
  } while(!last && !bad && rows < sh);
}
static void
png(void)
{
  unsigned long l, w = 0, h = 0;
  unsigned char t[4], k, il = 0;
  unsigned short i;
  for(k = 1; k < 8; ++k) {
    in_byte();                          /* the rest of the signature */
  }
  for(;;) {
    l = in_be32();
    for(k = 0; k < 4; ++k) {
      t[k] = (unsigned char)in_byte();
    }
    if(t[0] == 'I' && t[1] == 'H') {
      w = in_be32();
      h = in_be32();
      depth = (unsigned char)in_byte();
      ctype = (unsigned char)in_byte();
      in_byte();
      in_byte();
      il = (unsigned char)in_byte();
      l -= 13;
    } else if(t[0] == 'P' && t[1] == 'L') {
      for(i = 0; i < 256 && l >= 3; ++i, l -= 3) {
        unsigned char r = (unsigned char)in_byte(), g = (unsigned char)in_byte();
        pal[i] = (unsigned char)((r * 77 + g * 150 + (unsigned char)in_byte() * 29) >> 8);
      }
    } else if(t[0] == 'I' && t[1] == 'D') {
      break;
    } else if(t[0] == 'I' && t[1] == 'E') {
      rq->err = "PNG without image";
      return;
    }
    while(l--) {
      if(in_byte() < 0) {
        rq->err = "Bad PNG";
        return;
      }
    }
    in_be32();                          /* the CRC */
  }
  if(il || w > 8000 || depth > 16 || ctype == 1 || ctype == 5 || ctype > 6) {
    rq->err = il ? "Interlaced PNG" : "Unknown PNG";
    return;
  }
  chans = ctype == 2 ? 3 : ctype == 4 ? 2 : ctype == 6 ? 4 : 1;
  bpp = (unsigned char)((chans * depth + 7) / 8);
  stride = (unsigned short)((w * chans * depth + 7) / 8);
  if(!make((unsigned short)w, (unsigned short)h)) {
    return;
  }
  cur = fmemalloc(stride + 1);
  prev = fmemalloc(stride + 1);
  win = fmemalloc(32768U);
  lit = malloc(sizeof(struct huff));
  dst = malloc(sizeof(struct huff));
  if(cur == NULL || prev == NULL || win == NULL || lit == NULL || dst == NULL) {
    rq->err = "No memory";
  } else {
    fzero(prev, stride + 1);
    zleft = l;
    zend = 0;
    bitbuf = 0;
    bitcnt = 0;
    rows = ri = wpos = 0;
    inflate();
    if(rows < sh) {
      rq->err = "Bad PNG";
    }
  }
  if(cur) fmemfree(cur);
  if(prev) fmemfree(prev);
  if(win) fmemfree(win);
  free(lit);
  free(dst);
}

/*---------------------------------------------------------------------------*/
/* RTF read into the word processor's text (wpin.h): what it keeps
   (fonts, sizes, styles, rulers, header, footer, fields, pictures) as its
   codes; the rest skipped. */
#define blk (rq->blk)
#define blen (rq->blen)
#define nblk (*rq->nblk)
#define len (*rq->len)
#define hf (rq->hf)
#define pics (rq->pics)
#define npic (*rq->npic)
#define titlepg (*rq->titlepg)
#define pg1 (*rq->pg1)
#define pgw (rq->pgw)
#define in() in_byte()

static char __far *
new_block(void)
{
  char __far *b;
  if(*rq->freelist == NULL) {
    unsigned short i;
    char __far *a;
    if(*rq->nareas == MAXAREA || (a = fmemalloc(AREA)) == NULL) {
      return NULL;
    }
    rq->area[(*rq->nareas)++] = a;
    for(i = 0; i < AREA / BLK; ++i) {
      *(char __far * __far *)(a + i * BLK) = *rq->freelist;
      *rq->freelist = a + i * BLK;
    }
  }
  b = *rq->freelist;
  *rq->freelist = *(char __far * __far *)b;
  return b;
}
static unsigned short lb_;              /* the block being filled */
static unsigned char
emit(unsigned char c)
{
  if(blen[lb_] == FILL) {
    if(nblk == MAXBLK || (blk[nblk] = new_block()) == NULL) {
      return 0;
    }
    blen[nblk] = 0;
    lb_ = nblk++;
  }
  blk[lb_][blen[lb_]++] = c;
  ++len;
  return 1;
}
static void
fmove(unsigned char __far *d, const unsigned char __far *s, unsigned short n)
{
  while(n--) {                          /* (forward: d never past s here) */
    *d++ = *s++;
  }
}

#define RDEPTH 24
struct rgroup {
  unsigned char fam, pt, sty, dest;     /* dest: 0 text, 1 skipped, 2 font table,
                                           3 header, 4 footer, 5 a field's instruction,
                                           6 a picture */
};
#define TEXTD(d) ((d) == 0 || (d) == 3 || (d) == 4)
struct rpara {                          /* a paragraph's look as read */
  long li, ri, fi;
  unsigned char align, spacing, ntab;
  long tab[NTAB];
  unsigned char tdec, tq;               /* decimal stops (a bit each); \tqdec read */
};
static struct {
  struct rgroup g[RDEPTH];
  unsigned char d;                      /* depth */
  struct st now, put;                   /* the font asked, the font last coded */
  struct ruler pr;                      /* the paragraph's ruler as read */
  struct rpara a, ba;                   /* the paragraph's look; the text's, in a header */
  long margl, margr, paperw;
  unsigned char start, deff, uc, skipn;
  struct st bput;                       /* the text's last code, in a header */
  unsigned char bstart, hd, hw, star;   /* hd: the header's group depth, hw: which */
  unsigned char __far *pb;              /* a picture's bytes as read */
  unsigned short pn, pv;                /* how many; a half byte waiting (256: none) */
  unsigned char png;
  unsigned char fmap[32][2];            /* font table: number, family */
  unsigned char nf, fnum, fclass;
  char fname[16], falt[16];             /* a font's name, its alternative (\falt) */
  unsigned char fnl, fal;
} *R;                                   /* while reading only (malloc) */

static unsigned short
twips_px(long v)
{
  long w = R->paperw > 0 ? R->paperw : 12240;
  v = (v * (long)pgw + w / 2) / w;
  return v < 0 ? 0 : v > 4000 ? 4000 : (unsigned short)v;
}
static unsigned char
fam_of(unsigned char n)
{
  unsigned char i;
  for(i = 0; i < R->nf; ++i) {
    if(R->fmap[i][0] == n) {
      return R->fmap[i][1];
    }
  }
  return plain.fam;
}
/* the font table's entry just read: a family for its name */
static void
font_entry(void)
{
  /* the GEOS fonts and Alci's own by their names (the alternative name
     first: Alci Write writes "Arial" with "University" as the
     alternative); the others by what they look like most */
  static const char *const known[] = {
    "berkel", "univer", "esquir", "bison", "alcisans", "alciserif", "alcimono",
    "verdan", "tahoma", "geneva", "narrow", "condens", "courier", "mono", "consol",
    "cousine", "arial", "helvet", "arimo", "liberationsans", "times", "tinos",
    "liberationserif", "georgia", "garamond", NULL
  };
  static const unsigned char fam[] = {
    0, 1, 2, 3, 4, 5, 6, 0, 0, 0, 2, 2, 6, 6, 6, 6, 4, 4, 4, 4, 5, 5, 5, 5, 5
  };
  unsigned char i, k = 255, t;
  R->fname[R->fnl] = 0;
  R->falt[R->fal] = 0;
  for(t = 0; t < 2 && k == 255; ++t) {
    for(i = 0; known[i] && k == 255; ++i) {
      if(strstr(t ? R->fname : R->falt, known[i]) != NULL) {
        k = fam[i];
      }
    }
  }
  if(k == 255) {                        /* the rest by their kind */
    k = R->fclass == 'm' ? 6 : R->fclass == 'r' ? 5 : 4;
  }
  if(R->nf < 32) {
    R->fmap[R->nf][0] = R->fnum;
    R->fmap[R->nf][1] = k;
    ++R->nf;
  }
  R->fnl = 0;
  R->fal = 0;
  R->fclass = 0;
}
static void
para_ruler(void)
{
  struct ruler *r = &R->pr;
  unsigned char i;
  long right = R->margr + R->a.ri;
  r->left = twips_px(R->margl + R->a.li);
  r->indent = twips_px(R->margl + R->a.li + R->a.fi);
  r->right = twips_px(right);
  if(r->left + r->right + 24 > pgw) {   /* too narrow here: as it fits */
    r->left = r->indent = 8;
    r->right = 8;
  }
  r->align = R->a.align;
  r->spacing = R->a.spacing;
  for(i = 0; i < NTAB; ++i) {
    unsigned short x = i < R->a.ntab ? twips_px(R->margl + R->a.tab[i]) : 0;
    r->tab[i] = (x > 2047 ? 2047 : x) | (x && (R->a.tdec >> i & 1) ? TAB_DEC : 0);
  }
}
/* a byte of header or footer i read (more than it can hold: dropped) */
static unsigned char
hemit(unsigned char i, unsigned char c)
{
  struct hftext *h = &hf[i];
  if(h->n == 0 || h->l[h->n - 1] == FILL) {
    if(h->n == HMB) {
      return 1;
    }
    if((h->b[h->n] = new_block()) == NULL) {
      return 0;
    }
    h->l[h->n++] = 0;
  }
  h->b[h->n - 1][h->l[h->n - 1]++] = c;
  return 1;
}
static unsigned char
put(unsigned char c)
{
  unsigned char d = R->g[R->d].dest;
  return d == 3 || d == 4 ? hemit(d - 3, c) : emit(c);
}
/* a header or footer group starts (i: which) */
static void
hf_begin(unsigned char i)
{
  struct rgroup *g = &R->g[R->d];
  if(R->hd) {
    g->dest = 1;                        /* (one inside another: skipped) */
    return;
  }
  g->dest = 3 + i;
  R->hd = R->d;
  R->hw = i;
  R->bput = R->put;
  R->bstart = R->start;
  R->ba = R->a;
  R->put = plain;
  R->start = 1;
  hf[i].n = 0;                          /* (a second one: the last wins) */
}
/* and ends: its last new line dropped, the text's state back */
static void
hf_end(unsigned char i)
{
  struct hftext *h = &hf[i];
  if(h->n && h->l[h->n - 1] && h->b[h->n - 1][h->l[h->n - 1] - 1] == '\n') {
    --h->l[h->n - 1];
  }
  R->hd = 0;
  R->put = R->bput;
  R->start = R->bstart;
  R->a = R->ba;
}
/* a letter of the text, with the codes it needs before it */
static unsigned char
text(unsigned char c)
{
  unsigned char a[RLEN], k;
  if(R->skipn) {                        /* the stand-in after \uN */
    --R->skipn;
    return 1;
  }
  if(c == PB && R->hd) {
    return 1;                           /* no pages in a header */
  }
  if(R->start) {
    struct st t;
    para_ruler();
    t.r = R->pr;
    if(memcmp(&R->put.r, &t.r, sizeof(t.r)) != 0) {
      ruler_put(&t.r, a);
      for(k = 0; k < RLEN; ++k) {
        if(!put(a[k])) return 0;
      }
      R->put.r = t.r;
    }
    R->start = 0;
  }
  if(!font_eq(&R->now, &R->put)) {
    if(!put(ESC) || !put(R->now.fam + 32) || !put(R->now.pt + 32)
       || !put(R->now.sty + 64) || !put(END)) {
      return 0;
    }
    R->put.fam = R->now.fam;
    R->put.pt = R->now.pt;
    R->put.sty = R->now.sty;
  }
  if(c == '\n') {
    R->start = 1;
  }
  if(c == PIC) {                        /* the picture just read */
    return put(PIC) && put(32 + (npic - 1) / 64) && put(32 + (npic - 1) % 64)
           && put(32) && put(END);
  }
  return put(c);
}
/* a control word (letters in w, its number v, has: there was one) */
static unsigned char
word(const char *w, long v, unsigned char has)
{
  struct rgroup *g = &R->g[R->d];
  static const char *const skip[] = {
    "colortbl", "stylesheet", "info", "pict", "headerl", "headerf", "footerl",
    "footerf", "footnote", "object", "xe", "tc", "listtable", "listoverridetable",
    "revtbl", NULL
  };
  unsigned char i, k, star = R->star;
  R->star = 0;
  if(!strcmp(w, "shppict") && R->d > 0) {
    g->dest = R->g[R->d - 1].dest;      /* (the picture inside is read) */
    return 1;
  }
  if(!strcmp(w, "pict") && TEXTD(g->dest)) {
    g->dest = 6;
    R->pn = 0;
    R->pv = 256;
    R->png = 0;
    if(R->pb == NULL) {
      R->pb = fmemalloc(PICBUF);
    }
    return 1;
  }
  if(g->dest == 6) {
    if(!strcmp(w, "pngblip")) {
      R->png = 1;
    }
    return 1;
  }
  if(!strcmp(w, "fldinst") && (star || g->dest != 1)) {
    g->dest = 5;                        /* a field's instruction: read for its name */
    R->fnl = 0;
    return 1;
  }
  if(star && !strcmp(w, "falt") && R->d > 0 && R->g[R->d - 1].dest == 2) {
    g->dest = 7;                        /* a font's alternative name: read */
    R->fal = 0;
    return 1;
  }
  if(g->dest == 1 || g->dest == 5 || g->dest == 7) {
    return 1;
  }
  if(g->dest == 2) {                    /* in the font table */
    if(!strcmp(w, "f")) {
      R->fnum = (unsigned char)v;
    } else if(!strcmp(w, "fmodern")) {
      R->fclass = 'm';
    } else if(!strcmp(w, "froman")) {
      R->fclass = 'r';
    }
    return 1;
  }
  if(!strcmp(w, "fonttbl")) {
    g->dest = 2;
    return 1;
  }
  for(i = 0; skip[i]; ++i) {
    if(!strcmp(w, skip[i])) {
      g->dest = 1;
      return 1;
    }
  }
  if(!strcmp(w, "header") || !strcmp(w, "headerr") || !strcmp(w, "footer") || !strcmp(w, "footerr")) {
    hf_begin(w[0] == 'f');
    return 1;
  }
  if(!strcmp(w, "fldrslt")) {           /* a field's shown result: the field instead */
    static const char *const fn[] = {"page", "date", "time"};
    R->fname[R->fnl < sizeof(R->fname) ? R->fnl : sizeof(R->fname) - 1] = 0;
    for(i = 0; i < 3; ++i) {
      if(!strncmp(R->fname, fn[i], 4)) {
        R->fnl = 0;
        k = text(F_PAGE + i);
        g->dest = 1;                    /* (its result shown here: skipped) */
        return k;
      }
    }
    R->fnl = 0;
    return 1;
  }
  if(!strcmp(w, "chpgn")) return text(F_PAGE);
  if(!strcmp(w, "titlepg")) {
    titlepg = 1;
    return 1;
  }
  if(!strcmp(w, "pgnstarts")) {
    pg1 = v < 1 ? 1 : v > 9999 ? 9999 : (unsigned short)v;
    return 1;
  }
  if(!strcmp(w, "par") || !strcmp(w, "line") || !strcmp(w, "row") || !strcmp(w, "sect")) {
    return text('\n');
  }
  if(!strcmp(w, "page")) {
    return text(PB);
  }
  if(!strcmp(w, "tab") || !strcmp(w, "cell")) return text('\t');
  if(!strcmp(w, "lquote") || !strcmp(w, "rquote")) return text('\'');
  if(!strcmp(w, "ldblquote") || !strcmp(w, "rdblquote")) return text('"');
  if(!strcmp(w, "emdash") || !strcmp(w, "endash")) return text('-');
  if(!strcmp(w, "bullet")) return text(0xb7);
  if(!strcmp(w, "u")) {                 /* Unicode: Latin-1 kept, a few mapped */
    unsigned short u = (unsigned short)v;
    unsigned char c = u < 256 ? (unsigned char)u : u == 8216 || u == 8217 ? '\'' :
      u == 8220 || u == 8221 ? '"' : u == 8211 || u == 8212 ? '-' : u == 8226 ? 0xb7 : '?';
    if(!text(c)) return 0;
    R->skipn = R->uc;
    return 1;
  }
  if(!strcmp(w, "uc")) R->uc = (unsigned char)v;
  else if(!strcmp(w, "deff")) R->deff = (unsigned char)v;
  else if(!strcmp(w, "paperw")) R->paperw = v;
  else if(!strcmp(w, "margl")) R->margl = v;
  else if(!strcmp(w, "margr")) R->margr = v;
  else if(!strcmp(w, "plain")) {
    R->now.fam = fam_of(R->deff);
    R->now.pt = 12;
    R->now.sty = 0;
  } else if(!strcmp(w, "f")) R->now.fam = fam_of((unsigned char)v);
  else if(!strcmp(w, "fs")) R->now.pt = v < 8 ? 4 : v > 144 ? 72 : (unsigned char)(v / 2);
  else if(!strcmp(w, "b")) R->now.sty = has && v == 0 ? R->now.sty & ~S_BOLD : R->now.sty | S_BOLD;
  else if(!strcmp(w, "i")) R->now.sty = has && v == 0 ? R->now.sty & ~S_ITALIC : R->now.sty | S_ITALIC;
  else if(!strcmp(w, "ul")) R->now.sty = has && v == 0 ? R->now.sty & ~S_UNDER : R->now.sty | S_UNDER;
  else if(!strcmp(w, "ulnone")) R->now.sty &= ~S_UNDER;
  else if(!strcmp(w, "outl")) R->now.sty = has && v == 0 ? R->now.sty & ~S_OUTLINE : R->now.sty | S_OUTLINE;
  else if(!strcmp(w, "super")) R->now.sty = (R->now.sty | S_SUPER) & ~S_SUB;
  else if(!strcmp(w, "sub")) R->now.sty = (R->now.sty | S_SUB) & ~S_SUPER;
  else if(!strcmp(w, "nosupersub")) R->now.sty &= ~(S_SUPER | S_SUB);
  else if(!strcmp(w, "pard")) {
    R->a.li = R->a.ri = R->a.fi = 0;
    R->a.align = A_LEFT;
    R->a.spacing = 0;
    R->a.ntab = 0;
    R->a.tdec = R->a.tq = 0;
  } else if(!strcmp(w, "li")) R->a.li = v;
  else if(!strcmp(w, "ri")) R->a.ri = v;
  else if(!strcmp(w, "fi")) R->a.fi = v;
  else if(!strcmp(w, "ql")) R->a.align = A_LEFT;
  else if(!strcmp(w, "qc")) R->a.align = A_CENTER;
  else if(!strcmp(w, "qr")) R->a.align = A_RIGHT;
  else if(!strcmp(w, "qj")) R->a.align = A_JUST;
  else if(!strcmp(w, "sl")) R->a.spacing = v >= 450 ? 2 : v >= 330 ? 1 : 0;
  else if(!strcmp(w, "tqdec")) R->a.tq = 1;
  else if(!strcmp(w, "tx") && R->a.ntab < NTAB) {
    if(R->a.tq) {
      R->a.tdec |= 1 << R->a.ntab;
    }
    R->a.tq = 0;
    R->a.tab[R->a.ntab++] = v;
  }
  return 1;
}
static unsigned char
hexv(int c)
{
  return c >= '0' && c <= '9' ? c - '0' : (c | 32) >= 'a' && (c | 32) <= 'f' ? (c | 32) - 'a' + 10 : 0;
}
/* the PNG just read (R->pb) made a picture: 1 bit grey, the zlib blocks
   stored and the rows not filtered (as written here); 0 if not */
static unsigned long
be32(const unsigned char __far *b)
{
  return (unsigned long)b[0] << 24 | (unsigned long)b[1] << 16 | (unsigned short)(b[2] << 8 | b[3]);
}
static unsigned char
pic_png(void)
{
  unsigned char __far *b = R->pb;
  unsigned char __far *d;
  unsigned short n = R->pn, i = 8, o = 0, w = 0, h = 0, bw, r, k;
  unsigned long l;
  struct pic *q;
  if(!R->png || b == NULL || n < 8 || b[1] != 'P' || npic == MAXPIC) {
    return 0;
  }
  while(i + 12 <= n) {                  /* the chunks: IHDR, the IDAT data packed down */
    l = be32(b + i);
    if(l > n - i - 12) {
      return 0;
    }
    if(b[i + 4] == 'I' && b[i + 5] == 'H') {
      w = (unsigned short)be32(b + i + 8);
      h = (unsigned short)be32(b + i + 12);
      if(b[i + 16] != 1 || b[i + 17] != 0 || b[i + 20] != 0) {
        return 0;                       /* not 1 bit grey */
      }
    } else if(b[i + 4] == 'I' && b[i + 5] == 'D') {
      fmove(b + o, b + i + 8, (unsigned short)l);
      o += (unsigned short)l;
    }
    i += (unsigned short)l + 12;
  }
  /* the zlib stream: its header, then stored blocks, packed down again */
  for(i = 2, n = 0; i + 5 <= o; ) {
    unsigned char t = b[i];
    l = b[i + 1] | b[i + 2] << 8;
    if((t & 6) != 0 || i + 5 + l > o) {
      return 0;                         /* packed: not read here */
    }
    fmove(b + n, b + i + 5, (unsigned short)l);
    n += (unsigned short)l;
    i += 5 + (unsigned short)l;
    if(t & 1) {
      break;
    }
  }
  bw = (w + 7) >> 3;
  if(w == 0 || h == 0 || n < (unsigned long)(bw + 1) * h) {
    return 0;
  }
  if(h > 200) {
    h = 200;                            /* (a line is at most 255 pixels high) */
  }
  q = &pics[npic];
  if((d = fmemalloc(bw * h)) == NULL) {
    return 0;
  }
  for(r = 0; r < h; ++r) {
    if(b[r * (bw + 1)] != 0) {
      fmemfree(d);
      return 0;                         /* a filtered row */
    }
    for(k = 0; k < bw; ++k) {
      d[r * bw + k] = ~b[r * (bw + 1) + 1 + k];
    }
  }
  q->bits = d;
  q->w = w;
  q->h = (unsigned char)h;
  ++npic;
  return 1;
}
/* the RTF of the open file into the text; 0: out of memory */
static unsigned char
read_rtf(int c)
{
  char w[20];
  unsigned char k, has;
  long v;
  R->margl = R->margr = 1800;
  R->paperw = 12240;
  R->uc = 1;
  R->deff = 0;
  R->now = plain;
  R->put = plain;
  R->start = 1;
  R->g[0].fam = 0;
  R->g[0].dest = 0;
  while(c >= 0) {
    struct rgroup *g = &R->g[R->d];
    if(c == '{') {
      if(R->d + 1 < RDEPTH) {
        R->g[R->d + 1] = *g;
        R->g[R->d].fam = R->now.fam;    /* the font to come back to */
        R->g[R->d].pt = R->now.pt;
        R->g[R->d].sty = R->now.sty;
        ++R->d;
      }
      c = in();
      continue;
    }
    if(c == '}') {
      if(R->d > 0) {
        unsigned char was = R->g[R->d].dest;
        --R->d;
        if(was == 6 && R->g[R->d].dest != 6 && pic_png() && !text(PIC)) {
          return 0;
        }
        R->now.fam = R->g[R->d].fam;
        R->now.pt = R->g[R->d].pt;
        R->now.sty = R->g[R->d].sty;
        if(R->hd && R->d < R->hd) {
          hf_end(R->hw);
        }
      }
      c = in();
      continue;
    }
    if(c == '\\') {
      c = in();
      if((c | 32) >= 'a' && (c | 32) <= 'z') {
        for(k = 0; (c | 32) >= 'a' && (c | 32) <= 'z'; c = in()) {
          if(k < sizeof(w) - 1) {
            w[k++] = c;
          }
        }
        w[k] = 0;
        has = 0;
        v = 0;
        if(c == '-' || (c >= '0' && c <= '9')) {
          unsigned char neg = c == '-';
          if(neg) {
            c = in();
          }
          for(; c >= '0' && c <= '9'; c = in()) {
            v = v * 10 + (c - '0');
          }
          if(neg) {
            v = -v;
          }
          has = 1;
        }
        if(c == ' ') {
          c = in();
        }
        if(!word(w, v, has)) {
          return 0;
        }
        continue;
      }
      if(c == '\'') {                   /* a byte in hex (code page 1252) */
        static const unsigned char w1252[32] = {
          'E', '?', ',', 'f', '"', '.', '+', '+', '^', '%', 'S', '<', 'O', '?', 'Z', '?',
          '?', '\'', '\'', '"', '"', 0xb7, '-', '-', '~', 'T', 's', '>', 'o', '?', 'z', 'Y'
        };
        unsigned char b = hexv(in()) << 4;
        b |= hexv(in());
        if(b >= 0x80 && b < 0xa0) {
          b = w1252[b - 0x80];
        }
        if(TEXTD(g->dest) && b >= 32 && !text(b)) {
          return 0;
        }
        c = in();
        continue;
      }
      if(c == '*') {
        g->dest = 1;                    /* an optional destination: skipped */
        R->star = 1;                    /* (but a field's instruction is read) */
      } else if(c == '~') {
        if(TEXTD(g->dest) && !text(0xa0)) return 0;
      } else if(c == '_') {
        if(TEXTD(g->dest) && !text('-')) return 0;
      } else if((c == '\\' || c == '{' || c == '}') && TEXTD(g->dest)) {
        if(!text((unsigned char)c)) return 0;
      } else if((c == '\n' || c == '\r') && TEXTD(g->dest)) {
        if(!text('\n')) return 0;       /* \ and a new line: \par */
      }
      c = in();
      continue;
    }
    if(c != '\n' && c != '\r') {
      if(TEXTD(g->dest)) {
        if((c >= 32 || c == '\t') && !text((unsigned char)c)) return 0;
      } else if(g->dest == 6) {         /* a picture's bytes, in hexadecimal */
        if((c >= '0' && c <= '9') || ((c | 32) >= 'a' && (c | 32) <= 'f')) {
          if(R->pv == 256) {
            R->pv = hexv(c);
          } else {
            if(R->pb != NULL && R->pn < PICBUF) {
              R->pb[R->pn++] = (unsigned char)(R->pv << 4 | hexv(c));
            }
            R->pv = 256;
          }
        }
      } else if(g->dest == 5) {         /* a field's name */
        if(R->fnl < sizeof(R->fname) - 1 && c != ' ') {
          R->fname[R->fnl++] = c | ((c >= 'A' && c <= 'Z') ? 32 : 0);
        }
      } else if(g->dest == 7) {         /* a font's alternative name */
        if(R->fal < sizeof(R->falt) - 1 && c != ' ') {
          R->falt[R->fal++] = c | ((c >= 'A' && c <= 'Z') ? 32 : 0);
        }
      } else if(g->dest == 2) {         /* a font's name, up to ; */
        if(c == ';') {
          font_entry();
        } else if(R->fnl < sizeof(R->fname) - 1 && c != ' ') {
          R->fname[R->fnl++] = c | ((c >= 'A' && c <= 'Z') ? 32 : 0);
        }
      }
    }
    c = in();
  }
  return 1;
}

static void
rtf(void)
{
  int c;
  R = malloc(sizeof(*R));
  if(R == NULL) {
    rq->err = "No memory";
    return;
  }
  memset(R, 0, sizeof(*R));
  lb_ = 0;
  for(c = in(); c >= 0 && c != '\\'; c = in()) ;     /* {\rtf1 */
  while((c = in()) >= 'a' && c <= 'z') ;
  while(c >= '0' && c <= '9') {
    c = in();
  }
  if(c == ' ') {
    c = in();
  }
  R->d = 1;                             /* inside the outer group */
  R->g[1] = R->g[0];
  if(!read_rtf(c)) {
    rq->err = "Too long: cut";
  }
  if(R->pb != NULL) {
    fmemfree(R->pb);
  }
  free(R);
}
#undef blk
#undef blen
#undef nblk
#undef len
#undef hf
#undef pics
#undef npic
#undef titlepg
#undef pg1
#undef pgw
/*---------------------------------------------------------------------------*/
LOADER_INIT_FUNC(wpin_init, arg)
{
  int c;
  rq = (struct wpin *)arg;
  if(rq == NULL || rq->magic != WPIN_MAGIC) {
    LOADER_UNLOAD();
    return;
  }
  rq->err = NULL;
  rq->bits = NULL;
  acc = NULL;
  e0 = e1 = NULL;
  out = grey = NULL;
  cur = prev = win = NULL;
  lit = dst = NULL;
  bad = 0;
  in_n = in_p = 0;
  fd = open(rq->name, O_RDONLY);
  if(fd < 0) {
    rq->err = "Cannot open";
  } else if(rq->what == WPIN_RTF) {
    rtf();
    close(fd);
    LOADER_UNLOAD();
    return;
  } else {
    c = in_byte();
    if(c == 0x89) {
      png();
    } else if(c == 'B' && in_byte() == 'M') {
      bmp();
    } else if(c == 'P' && (c = in_byte()) >= '1' && c <= '6') {
      pnm((unsigned char)(c - '0'));
    } else {
      rq->err = "Not a picture (PNG, BMP, PBM)";
    }
    close(fd);
  }
  if(rq->err == NULL && orow < oh) {
    rq->err = "Picture cut short";
  }
  if(rq->err == NULL) {
    rq->bits = out;
    rq->w = ow;
    rq->h = (unsigned char)oh;
    out = NULL;
  }
  if(out) fmemfree(out);
  if(acc) fmemfree(acc);
  if(e0) fmemfree(e0);
  if(e1) fmemfree(e1);
  if(grey) fmemfree(grey);
  LOADER_UNLOAD();
}
