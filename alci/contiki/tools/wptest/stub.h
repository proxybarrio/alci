#define WPTEST 1
/* Stand-ins for the desktop and the libc, so that wp.c builds on a PC (wptest.c). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define __far
#define EK_EVENTHANDLER(n, e, d) void n(int e, void *d)
#define EK_EVENTHANDLER_ARGS(e,d)
#define EK_PROCESS(a,b,c,d,e,f) static int a
#define EK_ID_NONE 0
typedef int ek_id_t; typedef int ek_event_t; typedef void *ek_data_t; typedef unsigned short ctk_arch_key_t;
struct ctk_widget { int x; }; struct ctk_window { int x, y; };
struct ctk_button { int x; char *text; }; struct ctk_textentry { int x; int xpos, state; char *text; };
#define CTK_TEXTENTRY(a,b,c,d,e,f) 0
#define CTK_TEXTENTRY_INPUT(a,b,c,d,e,f,g) 0
#define CTK_TEXTENTRY_NORMAL 0
#define CH_F4 1026
struct ctk_label { int w; char *t; }; struct ctk_bitmap { int x; unsigned char *bitmap; };
#define CTK_BUTTON(a,b,c,d) 0
#define CTK_LABEL(a,b,c,d,e) c, e
#define FILEDLG_PATHLEN 79
#define FILEDLG_NOTMINE 0
#define FILEDLG_BUSY 1
#define FILEDLG_OK 2

#define CH_CURS_LEFT 1001
#define CH_CURS_RIGHT 1002
#define CH_CURS_UP 1003
#define CH_CURS_DOWN 1004
#define CH_PGUP 1005
#define CH_PGDN 1006
#define CH_HOME 1007
#define CH_END 1008
#define CH_ENTER 13
#define CH_DEL 8
#define CH_DELFWD 0x8d
#define CH_ESC 27
#define CH_TAB 9
#define CH_SHIFT_UP 1011
#define CH_SHIFT_DOWN 1012
#define CH_SHIFT_LEFT 1013
#define CH_SHIFT_RIGHT 1014
#define CH_SHIFT_HOME 1015
#define CH_SHIFT_END 1016
#define CH_F2 1021
#define CH_F7 1022
#define CH_F8 1023
#define CH_F9 1024
#define CH_F10 1025
#define ctk_arch_isprint(c) ((c) >= 32 && (c) < 127)
#define CTK_WIDGET_REDRAW(w)
#define CTK_WIDGET_ADD(a,b)
#define CTK_WIDGET_FOCUS(a,b)
#define CTK_BITMAP_NEW(a,b,c,d,e,f) ((a)->bitmap = (f))   /* (the screen model draws from it) */
#define LOADER_INIT_FUNC(n, a) void n(char *a)
#define LOADER_UNLOAD()
/* the importer (wpin.c, linked in): started as the loader would */
void wpin_init(char *arg);
#define LOADER_LOAD(n, a) (strcmp(n, "wpin.prg") == 0 ? wpin_init(a) : (void)0)
/* far memory, WPMEM bytes of it at most (the work file when the text runs short) */
void *fmemalloc(unsigned long n);
void fmemfree(void *p);
void *area_alloc(unsigned long n);      /* (blocks of text: these count against WPMEM) */
#define area_alloc area_alloc
#define fmemset memset
static inline void arg_free(char *a) {}
static int ctk_signal_pointer_move = 7, ctk_signal_keypress = 1, ctk_signal_pointer_button = 2, ctk_signal_widget_activate = 3, ctk_signal_window_close = 4;
#define EK_EVENT_INIT 5
#define EK_EVENT_REQUEST_EXIT 6
/* A model of what the screen shows of the canvas, for the check after each key
   (scr_check in wptest.c): the cells asked for are joined until the desktop
   draws them (after the key, as ctk-gfx.c does at its next poll, or before
   a scroll), a scroll moves the screen's pixels at once (ctk_gfx_scroll_px). */
static unsigned char scr_m[160 * 1024], scr_on, scr_p, scr_x1, scr_y1, scr_x2, scr_y2;
static int scr_wx, scr_wy, scr_ch, scr_wc, scr_ph;
static void scr_now(void);
static void ctk_gfx_bitmap_part(struct ctk_widget *w, unsigned char a, unsigned char b, unsigned char c, unsigned char d) {
  if (!scr_p) { scr_x1 = a; scr_y1 = b; scr_x2 = c; scr_y2 = d; scr_p = 1; }
  else { if (a < scr_x1) scr_x1 = a; if (b < scr_y1) scr_y1 = b; if (c > scr_x2) scr_x2 = c; if (d > scr_y2) scr_y2 = d; }
}
static int envn(const char *n, int d) { const char *v = getenv(n); return v ? atoi(v) : d; }
static unsigned char ctk_draw_cellh(void) { return envn("WPC", 8); }
static void ctk_gfx_bitmap_rows(struct ctk_widget *w) {}
struct ctk_window *ctk_tabkey_window;
/* the desktop's clipboard */
static unsigned char *clipb; static unsigned short clipn, clipv;
static unsigned char clip_put(const unsigned char *p, unsigned short n) { free(clipb); clipb = malloc(n + 1); memcpy(clipb, p, n); clipn = n; ++clipv; return 1; }
static unsigned short clip_get(const unsigned char **p) { *p = clipb; return clipb ? clipn : 0; }
static unsigned short clip_version(void) { return clipv; }
static void ctk_gfx_bitmap_px(struct ctk_widget *w, unsigned char a, unsigned char c, unsigned short r1, unsigned short r2);
static void ctk_gfx_bitmap_now(struct ctk_widget *w, unsigned char a, unsigned char b, unsigned char c, unsigned char d) {
  scr_now();                            /* (ctk-gfx.c: what waits first, then these cells at once) */
  scr_x1 = a; scr_y1 = b; scr_x2 = c; scr_y2 = d; scr_p = 1;
  scr_now();
}
static void ctk_gfx_scroll_px(unsigned char x1, unsigned char x2, unsigned char y1, unsigned char y2, short n) {
  int top = (y1 - scr_wy) * scr_ch, bottom = (y2 - scr_wy) * scr_ch, a = x1 - scr_wx, l = x2 - x1, y, d = n > 0 ? n : -n;
  if (!scr_on) return;
  scr_now();                            /* (ctk-gfx.c: the cells waiting drawn before they move) */
  if (bottom > scr_ph) bottom = scr_ph;     /* (rows below the canvas: not modelled) */
  if (a < 0 || a + l > scr_wc) { printf("scroll outside the canvas: %d..%d of %d\n", a, a + l, scr_wc); exit(1); }
  if (n > 0) { for (y = top; y + d < bottom; ++y) memmove(scr_m + y * scr_wc + a, scr_m + (y + d) * scr_wc + a, l); }
  else { for (y = bottom; y-- > top + d; ) memmove(scr_m + y * scr_wc + a, scr_m + (y - d) * scr_wc + a, l); }
}
#include <fcntl.h>
#include <unistd.h>
/* WPNOFONT: no font files (the built-in font then) */
/* WPNOWIDE: no .wp2 files (as on the floppies: the wide view doubles the narrow letters) */
static int ldr_open(const char *name) { char p[256]; if (getenv("WPNOFONT")) return -1; if (getenv("WPNOWIDE") && strstr(name, ".wp2")) return -1; strcpy(p, "../../fonts/"); strcat(p, name); return open(p, O_RDONLY); }
/* a made-up window font: some ink for every letter, none for the space */
static const unsigned char *ctk_gfx_glyph(unsigned char c) {
  static unsigned char g[16]; int r;
  for (r = 0; r < 16; ++r) g[r] = (c == ' ' || r == 0 || r >= 7) ? 0 : (unsigned char)(((c * 2654435761u) >> (r * 3)) & 0x7e);
  return g;
}
static unsigned char ctk_draw_width(void) { return envn("WPW", 40); }
static unsigned char ctk_draw_height(void) { return envn("WPH", 25); }
unsigned char ctk_gfx_bar;
static unsigned char ctk_window_isfront(struct ctk_window *w) { return 1; }
unsigned char desk_wake_soon;
/* a key waiting: now and then, so that a line of a page made ahead is left and made again */
static unsigned char ctk_arch_keyavail(void) { static unsigned n; return ++n % 47 == 0; }   /* (not rand: the keys stay the same) */
/* keys waiting behind the one handled (WPBATCH): what peekkey shows and getkey takes */
static unsigned short stub_q[8]; static int stub_qn;
static unsigned short ctk_arch_peekkey(void) { return stub_qn ? stub_q[0] : 0; }
static unsigned short ctk_arch_getkey(void) { unsigned short k = stub_qn ? stub_q[0] : 0; if (stub_qn) { memmove(stub_q, stub_q + 1, (--stub_qn) * sizeof *stub_q); } return k; }
static void ctk_gfx_scroll(unsigned char a, unsigned char b, unsigned char c, unsigned char d, signed char n) {}
static unsigned short ctk_mouse_x(void){return 0;} static unsigned short ctk_mouse_y(void){return 0;}
static unsigned char ctk_mouse_ytoc(unsigned short y){return 0;}
static void ek_exit(void){} static int ek_start(void *p){return 1;}
static void ctk_window_new(void *w, int a, int b, const char *t){} static void ctk_window_open(void *w){} static void ctk_window_close(void *w){}
static void ctk_dialog_new(void *w,int a,int b){} static void ctk_dialog_open(void *w){} static void ctk_dialog_close(void){}
static void filedlg_open(char *a, char *b, char *c){} static unsigned char filedlg_event(int e, void *d){return 0;}

