/* CGA and RAM access costs, timed by the kernel's ticks (100 a second) */
#include <stdio.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <linuxmt/mem.h>
static volatile unsigned short __far *jp;
static unsigned short ticks(void) { return *jp; }
static unsigned char ram[16384 + 16];
static void setmode(unsigned char m)
{
  __asm__ volatile ("int $0x10" : : "a" ((unsigned short)m) : "bx", "cx", "dx", "si", "di", "memory", "cc");
}
#define SEGOF(p) ((unsigned short)((unsigned long)(p) >> 16))
static void stosw_n(unsigned short seg, unsigned short n)
{
  unsigned short di = 0, cx = n;
  __asm__ volatile ("push %%es\n\tmov %%dx,%%es\n\tcld\n\trep stosw\n\tpop %%es" : "+D" (di), "+c" (cx) : "d" (seg), "a" (0x5555) : "memory", "cc");
}
static void stosb_n(unsigned short seg, unsigned short n)
{
  unsigned short di = 0, cx = n;
  __asm__ volatile ("push %%es\n\tmov %%dx,%%es\n\tcld\n\trep stosb\n\tpop %%es" : "+D" (di), "+c" (cx) : "d" (seg), "a" (0x5555) : "memory", "cc");
}
static void movsw_n(unsigned short dseg, unsigned short sseg, unsigned short n)
{
  unsigned short di = 0, si = 0x2000, cx = n;
  __asm__ volatile ("push %%ds\n\tpush %%es\n\tmov %%dx,%%es\n\tmov %%ax,%%ds\n\tcld\n\trep movsw\n\tpop %%es\n\tpop %%ds" : "+D" (di), "+S" (si), "+c" (cx) : "d" (dseg), "a" (sseg) : "memory", "cc");
}
static void copynot_n(unsigned short dseg, unsigned short sseg, unsigned short n)
{
  unsigned short di = 0, si = 0, cx = n;
  __asm__ volatile ("push %%ds\n\tpush %%es\n\tmov %%dx,%%es\n\tmov %%bx,%%ds\n\tcld\n"
                    "1:\tlodsw\n\tnot %%ax\n\tstosw\n\tloop 1b\n\tpop %%es\n\tpop %%ds" : "+D" (di), "+S" (si), "+c" (cx) : "d" (dseg), "b" (sseg) : "ax", "memory", "cc");
}
static void movsw_ram_n(unsigned short dseg, unsigned short sseg, unsigned short n)
{
  unsigned short di = 0, si = 0, cx = n;
  __asm__ volatile ("push %%ds\n\tpush %%es\n\tmov %%dx,%%es\n\tmov %%ax,%%ds\n\tcld\n\trep movsw\n\tpop %%es\n\tpop %%ds" : "+D" (di), "+S" (si), "+c" (cx) : "d" (dseg), "a" (sseg) : "memory", "cc");
}
static void copynot8_n(unsigned short dseg, unsigned short sseg, unsigned short n)
{
  unsigned short di = 0, si = 0, cx = n >> 3;
  __asm__ volatile ("push %%ds\n\tpush %%es\n\tmov %%dx,%%es\n\tmov %%bx,%%ds\n\tcld\n"
                    "1:\tlodsw\n\tnot %%ax\n\tstosw\n\tlodsw\n\tnot %%ax\n\tstosw\n\tlodsw\n\tnot %%ax\n\tstosw\n\tlodsw\n\tnot %%ax\n\tstosw\n"
                    "\tlodsw\n\tnot %%ax\n\tstosw\n\tlodsw\n\tnot %%ax\n\tstosw\n\tlodsw\n\tnot %%ax\n\tstosw\n\tlodsw\n\tnot %%ax\n\tstosw\n\tloop 1b\n\tpop %%es\n\tpop %%ds" : "+D" (di), "+S" (si), "+c" (cx) : "d" (dseg), "b" (sseg) : "ax", "memory", "cc");
}
static void lodsw_n(unsigned short sseg, unsigned short n)
{
  unsigned short si = 0, cx = n;
  __asm__ volatile ("push %%ds\n\tmov %%dx,%%ds\n\tcld\n1:\tlodsw\n\tloop 1b\n\tpop %%ds" : "+S" (si), "+c" (cx) : "d" (sseg) : "ax", "memory", "cc");
}
static void ormem_n(unsigned short seg, unsigned short n)
{
  unsigned short di = 0, cx = n;
  __asm__ volatile ("push %%es\n\tmov %%dx,%%es\n1:\tor %%al,%%es:(%%di)\n\tinc %%di\n\tloop 1b\n\tpop %%es" : "+D" (di), "+c" (cx) : "d" (seg), "a" (0x11) : "memory", "cc");
}
int main(int argc, char **argv)
{
  int fd = open("/dev/kmem", O_RDONLY);
  unsigned short kds, ja, t0, t, i, rs, reps = 40;
  unsigned long r[10];
  FILE *f;
  if(fd < 0 || ioctl(fd, MEM_GETDS, &kds) || ioctl(fd, MEM_GETJIFFADDR, &ja)) { printf("no kmem\n"); return 1; }
  { unsigned short ds; __asm__ ("mov %%ds,%0" : "=r" (ds)); rs = ds + ((unsigned short)ram >> 4) + 1; }
  jp = (volatile unsigned short __far *)(((unsigned long)kds << 16) | ja);
  setmode(6);
#define T(k, body) t0 = ticks(); while((t = ticks()) == t0) ; t0 = t; for(i = 0; i < reps; ++i) { body; } r[k] = ticks() - t0;
  T(0, stosw_n(rs, 8192))
  T(1, stosw_n(0xb800, 8000))
  T(2, stosb_n(0xb800, 16000))
  T(3, copynot_n(0xb800, rs, 8000))
  T(4, movsw_n(0xb800, 0xb800, 4000))
  T(5, lodsw_n(0xb800, 8000))
  T(6, ormem_n(0xb800, 16000))
  T(7, ormem_n(rs, 16000))
  T(8, movsw_ram_n(0xb800, rs, 8000))
  T(9, copynot8_n(0xb800, rs, 8000))
  setmode(3);
  f = fopen(argc > 1 ? argv[1] : "/mnt/cgab.txt", "w");
  {
    static const char *nm[10] = {"RAM rep stosw", "CGA rep stosw", "CGA rep stosb", "RAM->CGA lodsw/not/stosw/loop", "CGA->CGA rep movsw", "CGA lodsw/loop", "CGA or [di] byte loop", "RAM or [di] byte loop", "RAM->CGA rep movsw", "RAM->CGA not-copy x8 unrolled"};
    static const unsigned long by[10] = {16384, 16000, 16000, 16000, 8000, 16000, 16000, 16000, 16000, 16000};
    for(i = 0; i < 10; ++i) {
      unsigned long us = r[i] * 10000UL / reps;   /* microseconds a pass */
      fprintf(f ? f : stdout, "%-32s %6lu us a pass, %lu.%02lu us a byte\n", nm[i], us, us / by[i], (us * 100 / by[i]) % 100);
    }
  }
  if(f) fclose(f);
  return 0;
}
