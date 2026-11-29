/* bigblk: the largest block of memory a program can get in one piece
   (fmemalloc), in KB, and the free memory in all: how fragmented memory
   is. Used for task C10 (2026-11-29). */
#include <stdio.h>
#include <malloc.h>

int
main(void)
{
  unsigned lo = 0, hi = 640, mid;       /* KB */
  unsigned short seg;
  unsigned long total = 0;
  unsigned short segs[64];
  int n = 0, pieces;

  while(lo < hi) {
    mid = (lo + hi + 1) / 2;
    if(_fmemalloc(mid * 64, &seg) == 0) {
      _fmemfree(seg);
      lo = mid;
    } else {
      hi = mid - 1;
    }
  }
  printf("largest block %u KB", lo);
  /* then all of it, the largest pieces first */
  for(mid = lo; mid > 0 && n < 64; ) {
    if(_fmemalloc(mid * 64, &seg) == 0) {
      segs[n++] = seg;
      total += mid;
    } else {
      --mid;
    }
  }
  pieces = n;
  while(n > 0) {
    _fmemfree(segs[--n]);
  }
  printf(", %lu KB free in %d pieces\n", total, pieces);
  return 0;
}
