/*
 * wptest: the word processor engine (wp.c) on a PC, against itself.
 * Random keys, formatting among them; after each one the line table must
 * equal a layout made from scratch, the canvas a drawing made from
 * scratch, and the cursor must be on the screen and not inside a code.
 * make -C alci/contiki/tools/wptest
 */
#include "stub.h"
unsigned long fm_used, fm_limit, fm_peak;
/* the files a run writes, its own (runs in parallel): /tmp/wpt<pid>-<n> */
static char *
T(const char *n)
{
  static char b[4][64]; static int k;
  k = (k + 1) & 3;
  sprintf(b[k], "/tmp/wpt%d-%s", (int)getpid(), n);
  return b[k];
}
/* far memory (malloc, a word in front: an area of text or not) */
void *
fmemalloc(unsigned long n)
{
  size_t *p = malloc(n + 16);
  if (p == NULL) return NULL;
  p[0] = 0;
  return (char *)p + 16;
}
/* an area of text, WPMEM bytes of them at most (then the work file) */
void *
area_alloc(unsigned long n)
{
  size_t *p;
  if (!fm_limit) fm_limit = getenv("WPMEM") ? atol(getenv("WPMEM")) : ~0UL;
  if (fm_used + n > fm_limit || (p = malloc(n + 16)) == NULL) return NULL;
  p[0] = n; fm_used += n; if (fm_used > fm_peak) fm_peak = fm_used;
  return (char *)p + 16;
}
void
fmemfree(void *q)
{
  size_t *p = (size_t *)((char *)q - 16);
  fm_used -= p[0];
  free(p);
}
#include "../../wp.c"

/* WPSCR: the screen model of stub.h. scr_sync takes what the canvas holds as
   shown; scr_check draws what was asked for, as the desktop does after a key,
   and compares the screen with the canvas: a difference is something left
   on the screen that the canvas no longer has (or never sent). The screen
   is drawn from the widget's bitmap, the canvas is bm: a canvas swapped
   in (a page made in advance) and not given to the widget shows. */
static void scr_sync(void) {
  scr_wx = window.x + 1; scr_wy = window.y + 4; scr_ch = ch; scr_wc = wc; scr_ph = ph;
  memcpy(scr_m, canvas.bitmap, (size_t)wc * ph); scr_p = 0; scr_on = 1;
}
static void scr_now(void) {
  unsigned short y, y1 = scr_y1 * ch, y2 = scr_y2 * ch, x2 = scr_x2 > wc ? wc : scr_x2;
  if (!scr_on || !scr_p) return;
  if (y2 > ph) y2 = ph;
  for (y = y1; y < y2; ++y) if (scr_x1 < x2) memcpy(scr_m + y * wc + scr_x1, canvas.bitmap + y * wc + scr_x1, x2 - scr_x1);
  scr_p = 0;
}
/* (ctk-gfx.c: what waits first, then pixel rows r1 .. r2 of cells a .. c) */
static void ctk_gfx_bitmap_px(struct ctk_widget *w, unsigned char a, unsigned char c, unsigned short r1, unsigned short r2) {
  unsigned short y, x2 = c > wc ? wc : c;
  scr_now();
  if (!scr_on) return;
  if (r2 > ph) r2 = ph;
  for (y = r1; y < r2; ++y) if (a < x2) memcpy(scr_m + y * wc + a, canvas.bitmap + y * wc + a, x2 - a);
}
static int scr_check(int i) {
  unsigned short y, x, bad = 0, first = 0;
  if (!scr_on) return 0;
  update();                             /* (what the program has drawn and not yet sent: sent at the end of its event) */
  if (wc != scr_wc || ph != scr_ph) { scr_sync(); return 0; }   /* (a new canvas: drawn whole) */
  if (scr_p) {
    unsigned short y1 = scr_y1 * ch, y2 = scr_y2 * ch, x2 = scr_x2 > wc ? wc : scr_x2;
    if (y2 > ph) y2 = ph;
    for (y = y1; y < y2; ++y) if (scr_x1 < x2) memcpy(scr_m + y * wc + scr_x1, canvas.bitmap + y * wc + scr_x1, x2 - scr_x1);
    scr_p = 0;
  }
  for (y = 0; y < ph; ++y) for (x = 0; x < wc; ++x) if (scr_m[y * wc + x] != bm[y * wc + x]) { if (!bad++) first = y; break; }
  if (bad && getenv("WPSCRV")) for (y = 0; y < ph; ++y) { int a = -1, b = -1; for (x = 0; x < wc; ++x) if (scr_m[y * wc + x] != bm[y * wc + x]) { if (a < 0) a = x; b = x; } if (a >= 0) printf("  row %u: bytes %d..%d differ (ink %u)\n", y, a, b, ink[y]); }
  if (bad) { printf("step %d: the screen differs from the canvas on %u rows, from row %u\n", i, bad, first); scr_sync(); return getenv("WPSCRGO") ? 0 : 1; }
  return 0;
}
void desk_hook_add(struct desk_hook *h){} void desk_hook_remove(struct desk_hook *h){}

/* the window: a run of the document's blocks, its length and place right,
   its start a paragraph's (or out of any code), the formatting there as
   the document has it */
static unsigned long wmoves, spilled;
static int
window_bad(int step)
{
  unsigned short i; unsigned long n = 0, m = 0;
  for (i = 0; i < an; ++i) n += al[i];
  for (i = 0; i < nblk; ++i) m += blen[i];
  if (blk != ab + wb || blen != al + wb || wb + nblk > an) { printf("step %d: window blocks %u+%u of %u\n", step, wb, nblk, an); return 1; }
  if (n != DLEN || m != len) { printf("step %d: document %lu/%lu, window %lu/%lu\n", step, n, DLEN, m, (unsigned long)len); return 1; }
  for (n = 0, i = 0; i < wb; ++i) n += al[i];
  if (n != wbase) { printf("step %d: window at %lu, blocks say %lu\n", step, wbase, n); return 1; }
  for (i = 0; i < nblk; ++i) if (ONDISK(blk[i])) { printf("step %d: window block %u in the work file\n", step, i); return 1; }
  for (i = 0; i < an; ++i) if (ONDISK(ab[i])) ++spilled;
  if (!hf_on && wbase) {
    struct st s = d_state(wbase);
    if (!st_eq(&s, &wst)) {
      struct st b = plain; unsigned short keep = npg; npg = 1; b = d_state(wbase); npg = keep;
      printf("step %d: formatting at the window's start differs: wst %d/%d/%d L%u, d_state %d/%d/%d L%u, back %d/%d/%d L%u (wbase %lu)\n", step,
        wst.fam, wst.pt, wst.sty, wst.r.left, s.fam, s.pt, s.sty, s.r.left, b.fam, b.pt, b.sty, b.r.left, wbase); return 1; }
    if (d_clean(wbase) != wbase) { printf("step %d: window starts inside a code\n", step); return 1; }
  }
  if (!hf_on && wafter && d_clean(wbase + len) != wbase + len) { printf("step %d: window ends inside a code\n", step); return 1; }
  return 0;
}
static dpos lastbase, wsmall = WMAX;
/* the window as large as it gets (to compare with a small one) */
static void
whole(void)
{
  wmax = WMAX;
  if (!hf_on) w_move(WD(cur), wmax / 2);
}
static unsigned short *sx_lx, *sx_lq; static unsigned char *sx_lrm; static tpos *sx_ljl;   /* (mine, for a difference shown) */
static int
check(int step)
{
  static tpos sls[MAXL + 1]; static struct st slst[MAXL + 1];
  static unsigned short sly[MAXL + 1], spy[MAXL + 1], spg[MAXL + 1]; static unsigned char slh[MAXL + 1], slb[MAXL + 1];
  static unsigned char mine[90 * 480], fresh[90 * 480], sink[480];
  unsigned char snv = nv, scur_on = cur_on, scurl = curl, j, *keepink = ink;
  unsigned char a1 = dx1, a2 = dx2, a3 = dy1, a4 = dy2;
  unsigned char k_pgs = pgs_n;           /* (its own redraw keeps the tops kept) */
  unsigned char __far *keep = bm;
  unsigned short n = wc * ph, y;
  memcpy(sls, ls, sizeof(ls)); memcpy(slst, lst, sizeof(lst)); memcpy(sly, ly, sizeof(ly));
  memcpy(slh, lh, sizeof(lh)); memcpy(slb, lb, sizeof(lb));
  memcpy(spy, lpy, sizeof(lpy)); memcpy(spg, lpg, sizeof(lpg));
  { static unsigned short slx[MAXL + 1], slq[MAXL + 1]; static unsigned char slrm[MAXL + 1]; static tpos sljl[MAXL + 1];
    memcpy(slx, lx, sizeof(lx)); memcpy(slq, lq, sizeof(lq)); memcpy(slrm, lrm, sizeof(lrm)); memcpy(sljl, ljl, sizeof(ljl));
    sx_lx = slx; sx_lq = slq; sx_lrm = slrm; sx_ljl = sljl; }
  if (tb != NULL && curl < nv) {        /* the button bar as drawn whole */
    static unsigned char tsave[90 * 16]; unsigned short tn = wc * ch;
    tb_draw(); memcpy(tsave, tb, tn); tb_sty = 255; tb_draw();   /* (drawn as a key draws it, then whole) */
    if (memcmp(tsave, tb, tn)) { printf("step %d: the button bar differs from one drawn whole\n", step); return 1; }
  }
  memcpy(mine, bm, n);
  for (y = 0; y < ph; ++y) { unsigned short x; for (x = ink[y]; x < wc; ++x) if (bm[y * wc + x]) {   /* each row's ink a bound */
    printf("step %d: row %u inked at byte %u, past its ink %u\n", step, y, x, ink[y]); return 1; } }
  if (cur_on) {
    unsigned short y1 = ly[curl] + lh[curl] > ph ? ph : ly[curl] + lh[curl];
    short sx = SX(curx) - 1;            /* (as flip_cursor: the view's pixels) */
    unsigned short cx = sx < 0 ? 0 : sx >= (short)pw ? pw - 1 : sx;
    for (y = ly[curl]; y < y1; ++y) mine[y * wc + (cx >> 3)] ^= 0x80 >> (cx & 7);
  }
  if (step % 97 == 0 || getenv("WPRUL")) {                /* rulers only open paragraphs */
    unsigned long q; struct st t;
    for (q = 0; q < len; ++q) {
      if (char_at(q) == RULER) {
        if (q > 0 && char_at(q - 1) != '\n') { printf("step %d: ruler at %lu inside a paragraph\n", step, q); return 1; }
        if (code_at(q, &t) != RLEN) { printf("step %d: broken ruler at %lu\n", step, q); return 1; }
      }
    }
  }
  if (getenv("WPPG")) {                 /* the pages from scratch */
    static struct pgent save[MAXPG]; unsigned short pg, py, keepn = npg, a1 = tpe, a2 = tpg; unsigned char a3 = tfb, jj;
    unsigned long kd = pdirty;
    memcpy(save, pgt, sizeof(save));
    npg = 1; pdirty = DNONE;
    for (jj = 0; jj < nv; ++jj) {
      pg_walk(WD(ls[jj]), 0, &pg, &py);
      if (pg != lpg[jj] || py != lpy[jj]) { printf("step %d: line %d (%lu): page %u at %u, from scratch %u at %u\n", step, jj, (unsigned long)(ls[jj]), lpg[jj], lpy[jj], pg, py); return 1; }
    }
    memcpy(pgt, save, sizeof(save)); npg = keepn; pdirty = kd;
    tpe = a1; tpg = a2; tfb = a3;
  }
  if (out_of_code(cur) != cur) { printf("step %d: cursor %lu inside a code\n", step, (unsigned long)(cur)); return 1; }
  if (window_bad(step)) return 1;
  bm = fresh; ink = sink;
  view_from(sls[0], slst[0]);
  for (j = 0; j < snv; ++j) {
    if (lpy[j] != spy[j] || lpg[j] != spg[j]) {
      printf("step %d: line %d (start %lu): page %u/%u at %u/%u (len %lu cur %lu)\n", step, j, (unsigned long)(ls[j]), spg[j], lpg[j], spy[j], lpy[j], (unsigned long)(len), (unsigned long)(cur));
      return 1;
    }
    if (ls[j] != sls[j] || !st_eq(&lst[j], &slst[j]) || ly[j] != sly[j] || lh[j] != slh[j] || lb[j] != slb[j]) {
      printf("step %d: line %d: start %lu/%lu y %u/%u h %u/%u (len %lu cur %lu nv %d/%d)\n", step, j,
             (unsigned long)(sls[j]), (unsigned long)(ls[j]), sly[j], ly[j], slh[j], lh[j], (unsigned long)(len), (unsigned long)(cur), snv, nv);
      if (getenv("WPDBG")) { unsigned char i2; for (i2 = 0; i2 <= snv; ++i2) printf("  %d: mine %lu fresh %lu\n", i2, (unsigned long)(sls[i2]), (unsigned long)(ls[i2]));
        { unsigned long q; for (q = ls[0]; q < ls[0] + 300 && q < len; ++q) { unsigned char c = char_at(q); if (c < 32 || c > 126) printf("\\%x", c); else putchar(c);} printf("\n"); } }
      return 1;
    }
  }
  if (nv != snv) { printf("step %d: nv %d, fresh %d\n", step, snv, nv); return 1; }
  if (memcmp(mine, fresh, n)) {
    for (y = 0; y < ph; ++y) if (memcmp(mine + y * wc, fresh + y * wc, wc)) break;
    printf("step %d: canvas differs from row %u (line?) cur %lu len %lu\n", step, y, (unsigned long)(cur), (unsigned long)(len));
    for (j = 0; j < nv; ++j) printf("  line %d y %u h %u start %lu x %u/%u q %u/%u rm %u/%u jl %u/%u\n", j, ly[j], lh[j], (unsigned long)(ls[j]),
      sx_lx[j], lx[j], sx_lq[j], lq[j], sx_lrm[j], lrm[j], (unsigned)sx_ljl[j], (unsigned)ljl[j]);
    { unsigned long q; printf("  text: "); for (q = 0; q < len; ++q) { unsigned char c = char_at(q); if (c == ESC) printf("<"); else if (c == END) printf(">"); else if (c < 32) printf("\\%d", c); else putchar(c);} printf("\n"); }
    { unsigned short x, yy; for (yy = y; yy < y + 12 && yy < ph; ++yy) { printf("  %3u mine : ", yy); for (x = 0; x < wc; ++x) printf("%02x", mine[yy*wc+x]); printf("\n      fresh: "); for (x = 0; x < wc; ++x) printf("%02x", fresh[yy*wc+x]); printf("\n"); } }
    return 1;
  }
  bm = keep; ink = keepink;
  memcpy(ls, sls, sizeof(ls)); memcpy(lst, slst, sizeof(lst)); memcpy(ly, sly, sizeof(ly));
  memcpy(lh, slh, sizeof(lh)); memcpy(lb, slb, sizeof(lb));
  nv = snv; cur_on = scur_on; curl = scurl; dx1 = a1; dx2 = a2; dy1 = a3; dy2 = a4;
  pgs_n = k_pgs;
  if (row_of(cur) == 255) { printf("step %d: cursor not on screen\n", step); return 1; }
  return 0;
}

/* code_at in the whole document (the window aside) */
static unsigned char
dcode_at(dpos p, struct st *s)
{
  unsigned char c, a[RLEN], k;
  if (p >= DLEN) return 0;
  c = d_at(p);
  if (c == PIC && p + CODE <= DLEN && d_at(p + CODE - 1) == END) { pic_n = (d_at(p + 1) - 32) << 6 | (d_at(p + 2) - 32); return CODE; }
  if (c == ESC && p + CODE <= DLEN && d_at(p + CODE - 1) == END) { s->fam = d_at(p + 1) - 32; s->pt = d_at(p + 2) - 32; s->sty = d_at(p + 3) - 64; return CODE; }
  if (c == RULER && p + RLEN <= DLEN && d_at(p + RLEN - 1) == END) { for (k = 0; k < RLEN - 2; ++k) a[k] = d_at(p + 1 + k); ruler_get(&s->r, a); return RLEN; }
  return 0;
}
/* what the text says, letter by letter: the letter, its font, its ruler */
struct sg { unsigned char c, fam, pt, sty; struct ruler r; };
static struct sg *
signature(unsigned long *n)
{
  struct sg *a = malloc(sizeof(*a) * (DLEN + 1));
  unsigned long p, k = 0; unsigned char m; struct st t = plain;
  for (p = 0; p < DLEN; ++p) {
    if ((m = dcode_at(p, &t)) != 0) {
      if (d_at(p) == PIC && pic_n < npic) {   /* a picture: its size and a sum of its bits */
        struct pic *q = &pics[pic_n]; unsigned i, sum = 0;
        for (i = 0; i < ((q->w + 7) / 8) * q->h; ++i) sum = sum * 31 + q->bits[i];
        a[k].c = PIC; a[k].fam = q->w; a[k].pt = q->h; a[k].sty = sum; a[k].r = t.r; ++k;
      }
      p += m - 1; continue; }
    a[k].c = d_at(p); a[k].fam = t.fam; a[k].pt = t.pt; a[k].sty = t.sty; a[k].r = t.r; ++k;
  }
  *n = k;
  return a;
}
/* saved as RTF and read back: the same text, fonts and rulers */
static int
same_hf(int seed, struct sg **h, unsigned long *hn, int i)
{
  unsigned long n, k; struct sg *b;
  if (!hf_swap_in(i + 1)) { printf("seed %d: no memory for header\n", seed); return 1; }
  b = signature(&n);
  hf_swap_out();
  if (n != hn[i]) { printf("seed %d: header %d: %lu letters, %lu read back\n", seed, i, hn[i], n); return 1; }
  for (k = 0; k < n; ++k)
    if (b[k].c != h[i][k].c || b[k].fam != h[i][k].fam || b[k].pt != h[i][k].pt || b[k].sty != h[i][k].sty
        || memcmp(&b[k].r, &h[i][k].r, sizeof(b[k].r))) { printf("seed %d: header %d letter %lu differs (%02x/%02x) fam %d/%d pt %d/%d sty %d/%d L%u/%u I%u/%u R%u/%u A%d/%d S%d/%d\n", seed, i, k, h[i][k].c, b[k].c, h[i][k].fam, b[k].fam, h[i][k].pt, b[k].pt, h[i][k].sty, b[k].sty, h[i][k].r.left, b[k].r.left, h[i][k].r.indent, b[k].r.indent, h[i][k].r.right, b[k].r.right, h[i][k].r.align, b[k].r.align, h[i][k].r.spacing, b[k].r.spacing); return 1; }
  free(b);
  return 0;
}
static int
roundtrip(int seed)
{
  unsigned long n1, n2, i, hn[2]; struct sg *a, *b, *h[2]; unsigned char tp; unsigned short p1;
  if (hf_on) hf_view(0);
  for (i = 0; i < 2; ++i) { hf_swap_in(i + 1); h[i] = signature(&hn[i]);
    if (getenv("WPHD")) { unsigned long q; printf("hf %lu: ", i); for (q = 0; q < len && q < 400; ++q) { unsigned char c = char_at(q); if (c < 32 || c > 126) printf("\\%x", c); else putchar(c); } printf("\n"); }
    hf_swap_out(); }
  tp = titlepg = seed & 1; p1 = pg1 = 1 + seed % 3;
  { unsigned long q, h1 = 5381, h2 = 5381, l1 = DLEN; for (q = 0; q < DLEN; ++q) h1 = h1 * 33 + d_at(q);
  strcpy(filename, T("a.rtf")); rtf = 1; store();      /* (saved through the window) */
    for (q = 0; q < DLEN; ++q) h2 = h2 * 33 + d_at(q);
    if (h1 != h2 || l1 != DLEN) { printf("seed %d: saving changed the text (%lu -> %lu bytes)\n", seed, l1, DLEN); return 1; } }
  if (window_bad(99997)) return 1;
  a = signature(&n1);
  wmax = wsmall;
  load(filename);                       /* (read into the window) */
  if (window_bad(99998)) return 1;
  if (!rtf) { printf("seed %d: not read as RTF\n", seed); return 1; }
  b = signature(&n2);
  if (titlepg != tp || pg1 != p1) { printf("seed %d: title page %d/%d, first number %u/%u\n", seed, tp, titlepg, p1, pg1); return 1; }
  for (i = 0; i < 2; ++i) if (same_hf(seed, h, hn, i)) return 1;
  if (n1 != n2) printf("seed %d: %lu letters, %lu read back\n", seed, n1, n2);

  for (i = 0; i < n1 && i < n2; ++i)
    if (a[i].c != b[i].c || a[i].fam != b[i].fam || a[i].pt != b[i].pt || a[i].sty != b[i].sty
        || memcmp(&a[i].r, &b[i].r, sizeof(a[i].r))) {
      printf("seed %d: letter %lu differs: %02x %d %d %d L%u I%u R%u A%d S%d / %02x %d %d %d L%u I%u R%u A%d S%d\n", seed, i,
             a[i].c, a[i].fam, a[i].pt, a[i].sty, a[i].r.left, a[i].r.indent, a[i].r.right, a[i].r.align, a[i].r.spacing,
             b[i].c, b[i].fam, b[i].pt, b[i].sty, b[i].r.left, b[i].r.indent, b[i].r.right, b[i].r.align, b[i].r.spacing);
      return 1;
    }
  free(a); free(b);
  if (n1 != n2) return 1;
  /* everything copied and pasted at the end: the same letters twice, in the same fonts */
  if (DLEN > 28000) return check(99999);        /* (more than a copy takes, twice) */
  a = signature(&n1);
  whole();                              /* (all of it in the window: selected whole) */
  key(0x01); key(0x03); sel = NONE;
  wmax = wsmall;                        /* pasted at the end, through a small window */
  cur = w_at(DLEN); key(0x16);
  b = signature(&n2);
  if (n2 != 2 * n1) { printf("seed %d: pasted %lu letters to %lu\n", seed, n1, n2); return 1; }
  for (i = 0; i < n2; ++i) {
    struct sg *x = &a[i % n1], *y = &b[i];
    if (x->c != y->c || x->fam != y->fam || x->pt != y->pt || x->sty != y->sty) {
      printf("seed %d: pasted letter %lu differs: %02x %d %d %d / %02x %d %d %d\n", seed, i, x->c, x->fam, x->pt, x->sty, y->c, y->fam, y->pt, y->sty);
      return 1;
    }
  }
  free(a); free(b);
  return check(99999);
}

/* (seed 0 with WPBWOUT: the text saved there at the end, as ctk -Bw with a file does) */
static void
bw_save(void)
{
  strcpy(filename, getenv("WPBWOUT"));
  store();
  printf("saved %lu bytes: %s; moves %lu, windows set %lu, blocks out %lu (written %lu), read %lu, read by d_at %lu; wmax %lu\n", DLEN, message ? message : "", n_move, n_set, n_spill, wf.writes, n_load, n_dread, wmax);
}
int
main(int argc, char **argv)
{
  int i, seed = argc > 1 ? atoi(argv[1]) : 1, steps = argc > 2 ? atoi(argv[2]) : 20000;
  srand(seed);
  if (getenv("WPWIN")) wsmall = wmax = atol(getenv("WPWIN"));
  wp_init(NULL);
  wp_eventhandler(EK_EVENT_INIT, NULL);
  if (getenv("WPIMG")) {                /* a picture read by the importer, to /tmp/wpimg.pbm */
    static struct wpin rq; FILE *o;
    memset(&rq, 0, sizeof(rq)); rq.magic = WPIN_MAGIC; rq.what = WPIN_PICTURE; rq.name = getenv("WPIMG");
    rq.maxw = getenv("WPMW") ? atoi(getenv("WPMW")) : 480; rq.maxh = 200;
    wpin_init((char *)&rq);
    if (rq.err) { printf("%s\n", rq.err); return 1; }
    o = fopen("/tmp/wpimg.pbm", "wb"); fprintf(o, "P4\n%u %u\n", rq.w, rq.h); fwrite(rq.bits, (rq.w + 7) / 8, rq.h, o); fclose(o);
    printf("%u x %u\n", rq.w, rq.h); return 0;
  }
  if (getenv("WPLOAD")) {               /* a file opened, the view drawn to /tmp/wpview.pbm */
    FILE *o; unsigned long p;
    load(getenv("WPLOAD"));
    o = fopen("/tmp/wpview.pbm", "wb"); fprintf(o, "P4\n%u %u\n", wc * 8, ph); fwrite(bm, wc, ph, o); fclose(o);
    printf("%s, %lu bytes, rtf %d, header %u footer %u, title %d first %u\n", message ? message : "read", (unsigned long)(len), rtf, hf_len(0), hf_len(1), titlepg, pg1);
    for (p = 0; p < len && p < 600; ++p) { unsigned char c = char_at(p); if (c < 32 && c != '\n') printf("<%x>", c); else putchar(c); }
    printf("\n");
    if (getenv("WPPIC")) {              /* a picture put in at the cursor: a ring */
      unsigned short w = 80, h = 60, bw = 10, x, y; unsigned char *b = fmemalloc(bw * h); memset(b, 0, bw * h);
      for (y = 0; y < h; ++y) for (x = 0; x < w; ++x) { int dx = x - 40, dy = y - 30, r = dx * dx + dy * dy;
        if ((r > 400 && r < 800) || x == 0 || y == 0 || x == w - 1 || y == h - 1) b[y * bw + x / 8] |= 0x80 >> (x % 8); }
      cur = out_of_code(atoi(getenv("WPPIC"))); pic_put(b, w, h);
    }
    if (getenv("WPKEYS")) {             /* keys on the text opened: d u PgDn PgUp, n p down up, h e Home End,
                                           E Enter, B Backspace, the rest as letters; the screen model checked */
      const char *q; int i = 0; scr_sync();
      for (q = getenv("WPKEYS"); *q; ++q, ++i) {
        unsigned short k = *q == 'd' ? CH_PGDN : *q == 'u' ? CH_PGUP : *q == 'n' ? CH_CURS_DOWN : *q == 'p' ? CH_CURS_UP :
          *q == 'h' ? CH_HOME : *q == 'e' ? CH_END : *q == 'E' ? CH_ENTER : *q == 'B' ? CH_DEL : *q == 'Z' ? 0x1d : *q;
        if (getenv("WPIDLE")) { int n = atoi(getenv("WPIDLE")); while (n-- > 0) pp_idle(); }
        key(k);
        printf("key %c: cur %lu top %lu nv %d\n", *q, (unsigned long)cur, (unsigned long)ls[0], nv);
        scr_check(i);
      }
      { FILE *o = fopen("/tmp/wpscr.pbm", "wb"); fprintf(o, "P4\n%u %u\n", wc * 8, ph); fwrite(scr_m, wc, ph, o); fclose(o); }
    }
    if (getenv("WPSAVE")) { strcpy(filename, getenv("WPSAVE")); store(); }
    if (getenv("WPPDF")) { write_pdf(getenv("WPPDF")); printf("%s\n", message); }
    if (getenv("WPPV")) {               /* the preview of page WPPV to /tmp/wppv.pbm */
      FILE *o; key(0x17); while (pv_page < atoi(getenv("WPPV"))) key(CH_PGDN);
      o = fopen("/tmp/wppv.pbm", "wb"); fprintf(o, "P4\n%u %u\n", wc * 8, ph); fwrite(bm, wc, ph, o); fclose(o);
    }
    return 0;
  }
  if (seed == 0) {                     /* seed 0: the keys of ctk -Bw, for a profile
                                          (valgrind --tool=callgrind; WPB=n stops
                                          after part n) */
    const char *s = "The quick brown fox jumps over the dogs. ", *p; int k;
    int ph = getenv("WPB") ? atoi(getenv("WPB")) : 9;
    if (getenv("WPBWIN")) load(getenv("WPBWIN"));     /* (ctk -Bw with a file: its keys on that file) */
    if (getenv("WPBWOUT")) atexit(bw_save);
    if (getenv("WPBWIN")) printf("opened: moves %lu, windows set %lu, blocks out %lu (written %lu), read %lu, read by d_at %lu\n", n_move, n_set, n_spill, wf.writes, n_load, n_dread);
    if (ph < 1) return 0;
    for (p = s; *p; ++p) key(*p);
    if (ph < 2) return 0;
    for (k = 0; k < 10; ++k) key(CH_ENTER);
    if (ph < 3) return 0;
    for (k = 0; k < 8; ++k) for (p = s; *p; ++p) key(*p);
    for (k = 0; k < 6; ++k) key(CH_CURS_UP);
    key(CH_HOME);
    if (ph < 4) return 0;
    for (p = s; *p; ++p) key(*p);
    return 0;
  }
  if (getenv("WPBIG")) {                /* a long text to start from (WPBIG bytes), read as plain text */
    long n = atol(getenv("WPBIG")), m = 0; FILE *o = fopen(T("big.txt"), "w");
    while (m < n) {
      int w = 3 + rand() % 60, j, l;
      for (j = 0; j < w && m < n; ++j) {
        for (l = 1 + rand() % 9; l > 0; --l, ++m) fputc("etaoinshrdlucmfwypvbgkqjxz"[rand() % (rand() % 3 ? 10 : 26)], o);
        fputc(rand() % 40 ? ' ' : '\t', o); ++m;
      }
      fputc(rand() % 30 ? '\n' : '\f', o); ++m;
    }
    fclose(o);
    load(T("big.txt"));
    filename[0] = 0;
  }
  if (getenv("WPSCR")) scr_sync();
  for (i = 0; i < steps; ++i) {
    int r = rand() % 100; unsigned short k;
    if (getenv("WPPLAIN")) r = r % 92;   /* plain typing: letters, deletes, moves (no formatting) */
    if (getenv("WPBIG") && rand() % 200 == 0) {      /* a long way through the text */
      int j, m = 5 + rand() % 30; unsigned short kk = rand() % 3 ? CH_PGDN : CH_PGUP;
      if (rand() % 4 == 0) kk = rand() & 1 ? CH_F8 : CH_F7;
      for (j = 0; j < m; ++j) { if (getenv("WPLW")) printf("long way %d/%d: cur %lu top %lu nv %d len %lu wafter %lu\n", j, m, (unsigned long)cur, (unsigned long)ls[0], nv, (unsigned long)len, wafter);
        key(kk); if (check(i)) { printf("seed %d after a long way (%u)\n", seed, kk); return 1; } }
    }
    if (getenv("WPPLAIN") && rand() % 150 == 0) k = 0x1d;   /* (the other view now and then) */
    else if (r < 50) k = "abcdefghij klmnop qrstuvwxyz ABC.,WMi"[rand() % 37];
    else if (r < 52) k = (unsigned char)"\xe0\xe8\xe9\xec\xf2\xf9\xc8\xe7\xf1\xa3\xb0\xdf"[rand() % 12];
    else if (r < 59) k = ' ';
    else if (r < 62) k = CH_ENTER;
    else if (r < 69) k = CH_DEL;
    else if (r < 72) k = CH_DELFWD;
    else if (r < 76) k = CH_CURS_LEFT;
    else if (r < 80) k = CH_CURS_RIGHT;
    else if (r < 84) k = CH_CURS_UP;
    else if (r < 88) k = CH_CURS_DOWN;
    else if (r < 89) k = CH_PGUP;
    else if (r < 90) k = CH_PGDN;
    else if (r < 91) k = CH_HOME;
    else if (r < 92) k = CH_END;
    else if (r < 94) k = "\x02\x0b\x15\x11\x07\x07\x02\x11\x0c\x12\x04\x14"[rand() % 12];
    else if (r < 96) { static const unsigned short sk[] = {CH_SHIFT_UP, CH_SHIFT_DOWN, CH_SHIFT_LEFT, CH_SHIFT_RIGHT, CH_SHIFT_HOME, CH_SHIFT_END, CH_SHIFT_LEFT, CH_SHIFT_RIGHT, 0x03, 0x18, 0x16, 0x16, 0x01, 0x1a, 0x1a, 0x19};
      k = sk[rand() % 16]; if (k == 0x01 && rand() % 4) k = CH_SHIFT_RIGHT; }
    else if (r < 97) k = CH_TAB;
    else if (r < 98) { int q = rand() % 6; k = q < 2 ? 0x05 : q < 4 ? 0x10 : q == 4 ? CH_F2 : (rand() & 1 ? CH_F7 : CH_F8); }
    else if (r < 99) { int q = rand() % 24; k = q < 9 ? 2000 : q < 10 ? 0x1d : q < 12 ? 2001 : q < 13 ? CH_F4 : q < 14 ? 2002 : q < 16 ? 2003 : q < 17 ? 2004 : q >= 20 ? 2005 : rand() & 1 ? CH_F9 : CH_F10; }
    else k = rand() % 3 ? CH_HOME : CH_END;
    if (k == 2005) {                    /* the scroll bars: a line, sideways, a place in the document */
      int q = rand() % 4;
      if (q == 0) k = SB_UP; else if (q == 1) k = SB_DOWN;
      else if (q == 2) { sb_hx = rand() % (pgw + 8); k = SB_SIDE; }
      else { sb_to = (dpos)((unsigned long)rand() % (DLEN + 1)); k = SB_JUMP; }
    }
    if (k == 2000) {                    /* a ruler: margins and tabs at random */
      struct st t; int i, n = rand() % 4, x = 0;
      x_of(curl, cur, &t);
      t.r.left = 4 + rand() % 60; t.r.indent = 4 + rand() % 80; t.r.right = 4 + rand() % 60;
      for (i = 0; i < NTAB; ++i) t.r.tab[i] = 0;
      for (i = 0; i < n; ++i) { x += 10 + rand() % 60; t.r.tab[i] = x | (rand() % 3 ? 0 : TAB_DEC); }
      cursor_off(); set_ruler(&t.r); k = 0;
    }
    if (k == 2001) {                    /* search, replace, replace all */
      static const char *lt = "aeiou kmn.W"; int n = 1 + rand() % 3, m = rand() % 4, j, q = rand() % 3;
      for (j = 0; j < n; ++j) ftext[j] = lt[rand() % 11]; ftext[n] = 0;
      for (j = 0; j < m; ++j) rtext[j] = lt[rand() % 11]; rtext[m] = 0;
      fwhole = rand() % 3 == 0; fpage = rand() % 3 == 0;
      cursor_off();
      if (getenv("WPF")) printf("step %d: find op %d \"%s\" -> \"%s\" whole %d page %d sel %lu cur %lu\n", i, q, ftext, rtext, fwhole, fpage, (unsigned long)(sel), (unsigned long)(cur));
      { int got = 0; if (q == 0) got = find_next(); else if (q == 1) find_replace(); else find_all(); if (!got && q == 0) q = 3; }
      if (q == 0 && sel != NONE) {      /* what is selected is the word */
        unsigned long p, j = 0; struct st t; unsigned char m;
        for (p = sel; p < cur; ++p) { if ((m = code_at(p, &t)) != 0) { p += m - 1; continue; }
          if (lower(char_at(p)) != lower(ftext[j++])) break; }
        if (p != cur || ftext[j]) { printf("step %d: found %lu..%lu is not \"%s\"\n", i, (unsigned long)(sel), (unsigned long)(cur), ftext); return 1; }
        if (fwhole && (wordch(letter_before(sel)) || wordch(letter_at(cur)))) { printf("step %d: not a whole word\n", i); return 1; }
      }
      cursor_show(); cursor_off(); k = 0;
      if (cur > len) { printf("step %d: cursor %lu past %lu\n", i, (unsigned long)(cur), (unsigned long)(len)); return 1; }
    }
    if (getenv("WPK") && i >= atoi(getenv("WPK"))) printf("step %d: key %u cur %lu len %lu hf %d at %lu of %lu\n", i, k, (unsigned long)(cur), (unsigned long)(len), hf_on, wbase, DLEN);
    if (k == 2004) {                    /* a picture, made up */
      unsigned short w = 1 + rand() % 120, h = 1 + rand() % 60, bw = (w + 7) / 8, j;
      unsigned char *b = fmemalloc(bw * h);
      for (j = 0; j < bw * h; ++j) { unsigned char v = rand(); if (b) b[j] = v; }
      if (b) { cursor_off(); pic_put(b, w, h); cursor_show(); cursor_off(); }       /* (no memory: none) */
      k = 0;
      if (rand() % 4 == 0) { pic_hide = !pic_hide; refresh(ls[0]); cursor_show(); cursor_off(); }
    }
    if (k == 2003) {                    /* an action undone and redone: the text as before, as after */
      static const unsigned short ak[] = {CH_ENTER, CH_DEL, CH_DELFWD, 0x02, 0x16, 0x18, CH_TAB, 'x', 0x05, 0x10, 0x07, CH_F2};
      unsigned long n0 = DLEN, n1, j; unsigned char *t0 = malloc(DLEN + 1), *t1;
      for (j = 0; j < DLEN; ++j) t0[j] = d_at(j);
      { int a = ak[rand() % 12]; if (getenv("WPU")) printf("step %d: action %d, before len %lu cur %lu sel %lu hf %d utyping %d upend %d\n", i, a, (unsigned long)(len), (unsigned long)(cur), (unsigned long)(sel), hf_on, utyping, upend); utyping = 0; key(a); }
      n1 = DLEN; t1 = malloc(DLEN + 1); for (j = 0; j < DLEN; ++j) t1[j] = d_at(j);
      if ((n1 != n0 || memcmp(t0, t1, n0)) && !ufull) {   /* (a change longer than the log: no undo) */
        key(0x1a);
        if (DLEN != n0) { printf("step %d: undone to %lu bytes, was %lu\n", i, DLEN, n0); return 1; }
        for (j = 0; j < DLEN; ++j) if (d_at(j) != t0[j]) { printf("step %d: undone, byte %lu differs\n", i, j); return 1; }
        if (check(i)) { printf("after undo\n"); return 1; }
        key(0x19);
        if (DLEN != n1) { printf("step %d: redone to %lu bytes, was %lu\n", i, DLEN, n1); return 1; }
        for (j = 0; j < DLEN; ++j) if (d_at(j) != t1[j]) { printf("step %d: redone, byte %lu differs\n", i, j); return 1; }
      }
      free(t0); free(t1); k = 0;
    }
    if (k == 2002) {                    /* the preview, a few pages, back */
      int j, m = rand() % 4;
      key(0x17);
      if (!pv_on) { printf("step %d: no preview\n", i); return 1; }
      for (j = 0; j < m; ++j) key(rand() & 1 ? CH_PGDN : CH_PGUP);
      k = rand() % 3 ? CH_ESC : 'x';
    }
    if (k == CH_F4) {                   /* the page dialog: a page, a first number */
      if (getenv("WPF")) printf("step %d: F4\n", i);
      sprintf(pgto, "%d", rand() % 5); sprintf(pgfirst, "%d", 1 + rand() % 3); pgtitle = rand() & 1;
      cursor_off(); pg_done(1); cursor_show(); cursor_off(); k = 0;
    }
    if (getenv("WPDBG") && i == atoi(getenv("WPDBG"))) {
      unsigned long q; unsigned char jj;
      printf("before key %u: cur %lu len %lu curl %d hf %d\n", k, (unsigned long)(cur), (unsigned long)(len), curl, hf_on);
      { unsigned short yy; for (yy = 130; yy < ph; ++yy) { unsigned short x, b = 0; for (x = 0; x < wc; ++x) if (bm[yy*wc+x]) b = x + 1; printf("  row %u ink %u real %u\n", yy, ink[yy], b); } }
      printf(" top: pe %u pg %u fb %u; pages %u\n", tpe, tpg, tfb, npg);
      for (jj = 0; jj < nv + 1; ++jj) printf(" ls[%d]=%lu lx %u py %u pg %u ce %u gap %u fb %u\n", jj, (unsigned long)(ls[jj]), lx[jj], lpy[jj], lpg[jj], lce[jj], lgp[jj], lfb[jj]);
      for (q = ls[0]; q < cur + 60 && q < len; ++q) { unsigned char c = char_at(q); if (q == cur) printf("|"); if (c < 32 || c > 126) printf("\\%x", c); else putchar(c); }
      printf("\n");
    }
    if (getenv("WPHF") && (k == CH_F9 || k == CH_F10)) { unsigned long q, nf = 0; for (q = 0; q < len; ++q) nf += ISFIELD(char_at(q)); printf("step %d: F%d (in %d, fields %lu, top %lu)\n", i, k == CH_F9 ? 9 : 10, hf_on, nf, (unsigned long)(ls[0])); }
    if (getenv("WPKLOG") && i >= atoi(getenv("WPKLOG"))) printf("step %d key %u cur %lu curl %d len %lu\n", i, k, (unsigned long)cur, curl, (unsigned long)len);
    if (getenv("WPBATCH") && ((k >= 32 && k < 127))) {   /* letters that came while drawing: taken with it */
      int m = rand() % 5;
      stub_qn = 0;
      while (m-- > 0) { int r2 = rand() % 10; stub_q[stub_qn++] = r2 < 6 ? "abc defgh.WMi"[rand() % 13] : r2 < 8 ? CH_DEL : r2 < 9 ? CH_CURS_LEFT : CH_DELFWD; }
    }
    if (!(getenv("WPNOHF") && (k == CH_F9 || k == CH_F10))) key(k);
    while (stub_qn > 0) { unsigned short k2 = ctk_arch_getkey(); key(k2); }   /* (those left: one by one) */
    if (getenv("WPDBG") && i == atoi(getenv("WPDBG"))) {
      unsigned char jj;
      printf("after: top: pe %u pg %u fb %u; nv %d\n", tpe, tpg, tfb, nv);
      { unsigned short yy; for (yy = 130; yy < ph; ++yy) { unsigned short x, b = 0; for (x = 0; x < wc; ++x) if (bm[yy*wc+x]) b = x + 1; printf("  row %u ink %u real %u\n", yy, ink[yy], b); } }
      for (jj = 0; jj < nv + 1; ++jj) printf(" ls[%d]=%lu ly %u py %u pg %u ce %u gap %u fb %u\n", jj, (unsigned long)(ls[jj]), ly[jj], lpy[jj], lpg[jj], lce[jj], lgp[jj], lfb[jj]);
    }
    if (check(i)) { printf("seed %d after key %u\n", seed, k); return 1; }
    if (!getenv("WPNOIDLE") && rand() % 3 == 0) {   /* the desktop idle a while: pages made ahead */
      int n = rand() % 40; while (n-- > 0) pp_idle();
      if (check(i)) { printf("seed %d after idle, key %u\n", seed, k); return 1; }
    }
    if (scr_check(i)) { printf("seed %d after key %u\n", seed, k); return 1; }
    if (wbase != lastbase) { ++wmoves; lastbase = wbase; }
    if (getenv("WPHASH")) {             /* the document's hash after each key (to compare two runs) */
      unsigned long q, h = 5381;
      for (q = 0; q < DLEN; ++q) h = h * 33 + d_at(q);
      printf("hash %d %lu %lu %lu %lu pages %u pdirty %lu:", i, h, DLEN, wbase, (unsigned long)len, npg, pdirty);
      for (q = 0; q < npg; ++q) printf(" %lu", pgt[q].pos);
      printf("\n");
    }
  }
  if (getenv("WPWIN")) {                /* the whole document, read through the pieces, as it was saved */
    if (hf_on) hf_view(0);
    printf("seed %d: document %lu, window %lu at %lu, %lu moves, blocks in the work file %lu (key average), text areas %lu at most\n", seed, DLEN, (unsigned long)len, wbase, wmoves, spilled / (steps ? steps : 1), fm_peak);
  }
  if (roundtrip(seed)) return 1;
  wmax = wsmall;                        /* (printed through the window) */
  if (!write_pdf(T("a.pdf"))) { printf("seed %d: no PDF (%s)\n", seed, message); return 1; }
  { char c[200]; sprintf(c, "qpdf --check %s > %s 2>&1", T("a.pdf"), T("q.txt"));
    if (system(c) != 0) { printf("seed %d: PDF broken\n", seed); sprintf(c, "tail -5 %s", T("q.txt")); system(c); return 1; } }
  if (getenv("WPWIN")) {                /* the same file through the window as with all the text in it */
    strcpy(filename, T("b.rtf")); store();
    if (window_bad(99996)) return 1;
    whole();
    if (!write_pdf(T("c.pdf"))) { printf("seed %d: no PDF (%s)\n", seed, message); return 1; }
    strcpy(filename, T("c.rtf")); store();
    { char c[200]; sprintf(c, "cmp -s %s %s", T("a.pdf"), T("c.pdf"));
      if (system(c) != 0) { printf("seed %d: PDF through the window differs\n", seed); return 1; }
      sprintf(c, "cmp -s %s %s", T("b.rtf"), T("c.rtf"));
      if (system(c) != 0) { printf("seed %d: RTF through the window differs\n", seed); return 1; } }
  }
  { char c[100]; sprintf(c, "rm -f /tmp/wpt%d-*", (int)getpid()); system(c); }
  printf("seed %d ok, len %lu blocks %u sets %u, header %u footer %u, view %s, sideways %lu, shifted %lu, pages up from a top kept %lu, lines kept %lu, page known %lu, left of the view %lu, rulers %lu\n", seed, (unsigned long)(len), nblk, nfs, hf_len(0), hf_len(1), zx ? "wide" : znar == 5 ? "narrow 1.25" : "narrow", hmoves, n_shift, n_pgtop, n_lmemo, n_pgk, n_leftskip, n_ruler);
  return 0;
}
