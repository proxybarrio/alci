/* letters drawn into a RAM canvas: the current column loop (per letter, its
   rows or-ed two bytes a row) against a row loop over a run (every row of a
   whole run of letters gathered in a register, each canvas byte or-ed once).
   Timed by the kernel's ticks. Synthetic font: 96 letters, 12 rows, widths
   5..9, advance = width. */
#include <stdio.h>
#include <fcntl.h>
#include <unistd.h>
#include <string.h>
#include <sys/ioctl.h>
#include <linuxmt/mem.h>
static volatile unsigned short __far *jp;
static unsigned short ticks(void) { return *jp; }
#define H 12
#define NL 96
#define WC 80
static unsigned char strip[NL * 9 / 8 * H + 64];   /* stride bytes a row */
static unsigned short stride, soffs[NL + 1];
static unsigned char wid[NL];
static unsigned char canvas[WC * H + 16];
static unsigned short rcache[H * NL];               /* row-major: row r, letter c */
static unsigned char line[72];
/* column loop, as gr_cols: rows n, strip word at si masked from bit ss,
   moved to bit sd, or-ed at di */
static void cols(unsigned short si, unsigned short di, unsigned char ss, unsigned char sd,
                 unsigned char w, unsigned char rows)
{
  unsigned short m16 = (0xffffu >> ss) & ~(0xffffu >> (ss + w));
  unsigned short cx2 = ((unsigned short)rows << 8) | (sd >= ss ? sd - ss : ss - sd);
  unsigned short st = stride, wc = WC;
  if(sd >= ss) {
    __asm__ volatile ("push %%bp\n\tmov %%ax,%%bp\n"
                      "0:\tmov (%%si),%%ax\n\txchg %%al,%%ah\n\tand %%bx,%%ax\n\tjz 1f\n\t"
                      "shr %%cl,%%ax\n\tor %%ah,(%%di)\n\tor %%al,1(%%di)\n"
                      "1:\tadd %%bp,%%si\n\tadd %%dx,%%di\n\tdec %%ch\n\tjnz 0b\n\tpop %%bp"
                      : "+S" (si), "+D" (di), "+c" (cx2), "+a" (st)
                      : "b" (m16), "d" (wc) : "memory", "cc");
  } else {
    __asm__ volatile ("push %%bp\n\tmov %%ax,%%bp\n"
                      "0:\tmov (%%si),%%ax\n\txchg %%al,%%ah\n\tand %%bx,%%ax\n\tjz 1f\n\t"
                      "shl %%cl,%%ax\n\tor %%ah,(%%di)\n\tor %%al,1(%%di)\n"
                      "1:\tadd %%bp,%%si\n\tadd %%dx,%%di\n\tdec %%ch\n\tjnz 0b\n\tpop %%bp"
                      : "+S" (si), "+D" (di), "+c" (cx2), "+a" (st)
                      : "b" (m16), "d" (wc) : "memory", "cc");
  }
}
static void draw_cols(void)
{
  unsigned short x = 0, k;
  for(k = 0; k < sizeof line; ++k) {
    unsigned char c = line[k];
    unsigned short o = soffs[c];
    unsigned char w = wid[c];
    cols((unsigned short)strip + (o >> 3), (unsigned short)canvas + (x >> 3), o & 7, x & 7, w > 8 ? 8 : w, H);
    if(w > 8) cols((unsigned short)strip + (o >> 3) + 1, (unsigned short)canvas + (x >> 3) + 1, o & 7, x & 7, w - 8, H);
    x += wid[c];
  }
}
/* row loop: a table of (letter word offset, shift | step << 8) per letter,
   then for every row the letters' words gathered in dx, each byte or-ed once */
unsigned short rcnt;
static unsigned short tab[2 * sizeof line + 2];
static void draw_rows(void)
{
  unsigned short x = 0, k, b = 0, *t = tab;
  unsigned short n = sizeof line;
  for(k = 0; k < n; ++k) {
    unsigned char c = line[k];
    *t++ = c * 2;
    *t++ = (x & 7) | ((x >> 3) - b) << 8;
    b = x >> 3;
    x += wid[c];
  }
  {
    unsigned short rb = (unsigned short)rcache, di0 = (unsigned short)canvas, r;
    for(r = 0; r < H; ++r, rb += NL * 2, di0 += WC) {
      unsigned short si = (unsigned short)tab, di = di0, rbb = rb;
      rcnt = n;
      __asm__ volatile ("push %%bp\n\tmov %%ax,%%bp\n\txor %%dx,%%dx\n"
                        "0:\tlodsw\n\tadd %%bp,%%ax\n\txchg %%ax,%%bx\n\tmov (%%bx),%%bx\n"
                        "\tlodsw\n\txchg %%ax,%%cx\n\tshr %%cl,%%bx\n"
                        "\tor %%ch,%%ch\n\tjz 2f\n"
                        "\tdec %%ch\n\tjnz 3f\n"
                        "\tor %%dh,(%%di)\n\tinc %%di\n\tmov %%dl,%%dh\n\txor %%dl,%%dl\n\tjmp 2f\n"
                        "3:\tor %%dh,(%%di)\n\tor %%dl,1(%%di)\n\tinc %%ch\n\tmov %%ch,%%cl\n\txor %%ch,%%ch\n\tadd %%cx,%%di\n\txor %%dx,%%dx\n"
                        "2:\tor %%bx,%%dx\n\tdecw rcnt\n\tjnz 0b\n"
                        "\tor %%dh,(%%di)\n\tor %%dl,1(%%di)\n\tpop %%bp"
                        : "+S" (si), "+D" (di), "+a" (rbb)
                        : : "bx", "cx", "dx", "memory", "cc");
    }
  }
}

static unsigned short lcache[NL * 2 * H];   /* letter c, chunk j (0,1), row r */
#define UNR 16
#define BLK_C "\tlodsw\n\tshr %cl,%ax\n\tor %ah,%es:(%di)\n\tor %al,%es:1(%di)\n\tadd %dx,%di\n"
#define BLK_S "\tmov (%si),%ax\n\txchg %al,%ah\n\tand %bx,%ax\n\tshr %cl,%ax\n\tor %ah,%es:(%di)\n\tor %al,%es:1(%di)\n\tadd %bp,%si\n\tadd %dx,%di\n"
#define R4(x) x x x x
#define R16(x) R4(x) R4(x) R4(x) R4(x)
extern void uc_end(void), us_end(void);
__asm__(".text\n"
 "uc_beg:\n" R16(BLK_C) "\t.global uc_end\nuc_end:\n\tret\n"
 "us_beg:\n" R16(BLK_S) "\t.global us_end\nus_end:\n\tret\n");
/* rows of the cache from si into di, from bit sd: jump into the unrolled run */
static void cols_c(unsigned short si, unsigned short di, unsigned char sd, unsigned char rows)
{
  unsigned short ent = (unsigned short)uc_end - rows * 12;
  __asm__ volatile ("push %%es\n\tpush %%ds\n\tpop %%es\n\tcall *%%bx\n\tpop %%es"
                    : "+S" (si), "+D" (di) : "b" (ent), "c" (sd), "d" (WC) : "ax", "memory", "cc");
}
unsigned short us_ent;
static void cols_s(unsigned short si, unsigned short di, unsigned char ss, unsigned char sd,
                   unsigned char w, unsigned char rows)
{
  unsigned short m16 = (0xffffu >> ss) & ~(0xffffu >> (ss + w));
  us_ent = (unsigned short)us_end - rows * 19;
  unsigned short st = stride;
  if(sd < ss) { cols(si, di, ss, sd, w, rows); return; }
  __asm__ volatile ("push %%bp\n\tpush %%es\n\tpush %%ds\n\tpop %%es\n\tmov %%ax,%%bp\n\tcall *us_ent\n\tpop %%es\n\tpop %%bp"
                    : "+S" (si), "+D" (di), "+a" (st) : "b" (m16), "c" (sd - ss), "d" (WC) : "memory", "cc");
}
static void draw_c(void)
{
  unsigned short x = 0, k;
  for(k = 0; k < sizeof line; ++k) {
    unsigned char c = line[k], w = wid[c];
    unsigned short si = (unsigned short)(lcache + c * 2 * H), di = (unsigned short)canvas + (x >> 3);
    cols_c(si, di, x & 7, H);
    if(w > 8) cols_c(si + 2 * H, di + 1, x & 7, H);
    x += w;
  }
}
static void draw_s(void)
{
  unsigned short x = 0, k;
  for(k = 0; k < sizeof line; ++k) {
    unsigned char c = line[k];
    unsigned short o = soffs[c];
    unsigned char w = wid[c];
    cols_s((unsigned short)strip + (o >> 3), (unsigned short)canvas + (x >> 3), o & 7, x & 7, w > 8 ? 8 : w, H);
    if(w > 8) cols_s((unsigned short)strip + (o >> 3) + 1, (unsigned short)canvas + (x >> 3) + 1, o & 7, x & 7, w - 8, H);
    x += w;
  }
}
int main(int argc, char **argv)
{
  int fd = open("/dev/kmem", O_RDONLY);
  unsigned short kds, ja, t0, t, i, k, r, reps = 100;
  unsigned long ra, rr;
  FILE *f;
  unsigned short bits = 0;
  if(fd < 0 || ioctl(fd, MEM_GETDS, &kds) || ioctl(fd, MEM_GETJIFFADDR, &ja)) { printf("no kmem\n"); return 1; }
  jp = (volatile unsigned short __far *)(((unsigned long)kds << 16) | ja);
  for(k = 0; k < NL; ++k) { wid[k] = 5 + k % 5; soffs[k] = bits; bits += wid[k]; }
  soffs[NL] = bits;
  stride = (bits + 7) / 8 + 2;
  for(r = 0; r < H; ++r) for(k = 0; k < stride; ++k) strip[r * stride + k] = (unsigned char)(0x5a ^ (r * 37 + k * 11));
  /* the row cache: letter c's row r left-justified in a word (high byte first) */
  for(r = 0; r < H; ++r) for(k = 0; k < NL; ++k) {
    unsigned short o = soffs[k], v = 0, j;
    for(j = 0; j < wid[k]; ++j) {
      unsigned short bb = o + j;
      if(strip[r * stride + (bb >> 3)] & (0x80 >> (bb & 7))) v |= 0x8000u >> j;
    }
    rcache[r * NL + k] = v;
  }
  for(k = 0; k < NL; ++k) for(r = 0; r < H; ++r) {
    unsigned short v = rcache[r * NL + k];
    lcache[k * 2 * H + r] = v & 0xff00u;
    lcache[k * 2 * H + H + r] = (v << 8) & 0xff00u;
  }
  for(k = 0; k < sizeof line; ++k) line[k] = (unsigned char)((k * 29 + 7) % NL);
#define T(res, body) t0 = ticks(); while((t = ticks()) == t0) ; t0 = t; for(i = 0; i < reps; ++i) { body; } res = ticks() - t0;
  T(ra, memset(canvas, 0, sizeof canvas); draw_cols())
  {
    static unsigned char ca[sizeof canvas];
    memcpy(ca, canvas, sizeof canvas);
    T(rr, memset(canvas, 0, sizeof canvas); draw_rows())
    k = memcmp(ca, canvas, sizeof canvas) != 0;
  }
  {
    static unsigned char ca[sizeof canvas];
    unsigned long rc, rs;
    unsigned short d1, d2;
    memset(canvas, 0, sizeof canvas); draw_cols(); memcpy(ca, canvas, sizeof canvas);
    T(rc, memset(canvas, 0, sizeof canvas); draw_c())
    d1 = memcmp(ca, canvas, sizeof canvas) != 0;
    T(rs, memset(canvas, 0, sizeof canvas); draw_s())
    d2 = memcmp(ca, canvas, sizeof canvas) != 0;
    f = fopen(argc > 1 ? argv[1] : "/mnt/gb.txt", "w");
    fprintf(f ? f : stdout, "cache-unrolled %lu us (differ %u), strip-unrolled %lu us (differ %u)\n",
            rc * 10000UL / reps, d1, rs * 10000UL / reps, d2);
    if(f) fclose(f);
  }
  f = fopen(argc > 1 ? argv[1] : "/mnt/gb.txt", "a");
  fprintf(f ? f : stdout, "cols %lu us a line, rows %lu us a line, differ %u\n",
          ra * 10000UL / reps, rr * 10000UL / reps, k);
  if(f) fclose(f);
  return 0;
}
