/*
 * wptest: the word processor engine (wp.c) on a PC, against itself.
 * Random keys; after each one the line table must equal a layout made
 * from scratch, the canvas a drawing made from scratch, and the cursor
 * must be on the screen.  make -C alci/contiki/tools/wptest
 */
#include "stub.h"
#include "../../wp.c"
void desk_hook_add(struct desk_hook *h){} void desk_hook_remove(struct desk_hook *h){}
/* check: the line table equals a fresh layout from ls[0], and every row's text matches */
static unsigned long ref[MAXL+1];
static int check(int step) {
  unsigned char j; unsigned long s = ls[0];
  ref[0] = s;
  for (j = 0; j < nl; ++j) ref[j+1] = next_start(ref[j]);
  for (j = 0; j <= nl; ++j) if (ref[j] != ls[j]) { printf("step %d: row %d ls %lu ref %lu (len %lu cur %lu)\n", step, j, ls[j], ref[j], len, cur); return 1; }
  /* the canvas rows equal a fresh drawing, made aside */
  { static unsigned char fresh[80*32*16], mine[80*32*16]; unsigned short n = wc*nl*ch;
    unsigned char *keep = bm, su[MAXL], co = cur_on, a1=dx1,a2=dx2,a3=dy1,a4=dy2, cl = curl;
    memcpy(mine, bm, n); if (cur_on) { unsigned char r; for (r=0;r<ch;++r) mine[((unsigned)curl*wc+(curx>>3))*ch+r] ^= 0x80>>(curx&7); }
    memcpy(su, used, sizeof(used));
    bm = fresh; memset(used, 0, sizeof(used)); cur_on = 0; draw_all();
    bm = keep; memcpy(used, su, sizeof(used)); cur_on = co; dx1=a1;dx2=a2;dy1=a3;dy2=a4; curl = cl;
    if (memcmp(mine, fresh, n)) { int rr, cc; printf("step %d: canvas differs, curl %d cur %lu len %lu\n", step, curl, cur, len);
      for (rr = 0; rr < nl; ++rr) if (memcmp(mine + rr*wc*ch, fresh + rr*wc*ch, wc*ch)) { printf(" row %d ls %lu..%lu:", rr, ls[rr], ls[rr+1]); for (cc=0;cc<wc;++cc) if (memcmp(mine+(rr*wc+cc)*ch, fresh+(rr*wc+cc)*ch, ch)) printf(" %d", cc); printf("\n"); }
      return 1; }
  }
  /* cursor visible */
  if (row_of(cur) == 255) { printf("step %d: cursor not on screen\n", step); return 1;}
  return 0;
}
int main(int argc, char **argv) {
  int i, seed = argc > 1 ? atoi(argv[1]) : 1, steps = argc > 2 ? atoi(argv[2]) : 20000;
  unsigned c; srand(seed);
  for (c = 33; c < 127; ++c) { int w = 1 + (c * 7) % 7; font[c][0] = (unsigned char)(0xff << (8 - w)); }
  wp_init(NULL);
  wp_eventhandler(EK_EVENT_INIT, NULL);
  for (i = 0; i < steps; ++i) {
    int r = rand() % 100; unsigned short k;
    if (r < 55) k = "abcdefghij klmnop qrstuvwxyz ABC.,"[rand() % 34];
    else if (r < 62) k = ' ';
    else if (r < 66) k = CH_ENTER;
    else if (r < 74) k = CH_DEL;
    else if (r < 78) k = CH_DELFWD;
    else if (r < 82) k = CH_CURS_LEFT;
    else if (r < 86) k = CH_CURS_RIGHT;
    else if (r < 90) k = CH_CURS_UP;
    else if (r < 94) k = CH_CURS_DOWN;
    else if (r < 95) k = CH_PGUP;
    else if (r < 96) k = CH_PGDN;
    else if (r < 98) k = CH_HOME;
    else k = CH_END;
    key(k);
    if (check(i)) { printf("seed %d after key %u\n", seed, k); return 1; }
  }
  printf("seed %d ok, len %lu blocks %u\n", seed, len, nblk);
  return 0;
}
