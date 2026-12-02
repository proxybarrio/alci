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
struct ctk_button { int x; }; struct ctk_label { int w; char *t; }; struct ctk_bitmap { int x; };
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
#define CH_ENTER '\n'
#define CH_DEL 8
#define CH_DELFWD 127
#define CH_ESC 27
#define ctk_arch_isprint(c) ((c) >= 32 && (c) < 127)
#define CTK_WIDGET_REDRAW(w)
#define CTK_WIDGET_ADD(a,b)
#define CTK_WIDGET_FOCUS(a,b)
#define CTK_BITMAP_NEW(a,b,c,d,e,f)
#define LOADER_INIT_FUNC(n, a) void n(char *a)
#define LOADER_UNLOAD()
#define fmemalloc(n) malloc(n)
#define fmemfree(p) free(p)
#define fmemset memset
static inline void arg_free(char *a) {}
static int ctk_signal_keypress = 1, ctk_signal_pointer_button = 2, ctk_signal_widget_activate = 3, ctk_signal_window_close = 4;
#define EK_EVENT_INIT 5
#define EK_EVENT_REQUEST_EXIT 6
static unsigned char font[256][16];
static const unsigned char *ctk_gfx_glyph(unsigned char c) { return font[c]; }
static void ctk_gfx_bitmap_part(struct ctk_widget *w, unsigned char a, unsigned char b, unsigned char c, unsigned char d) {}
static unsigned char ctk_draw_cellh(void) { return 8; }
static unsigned char ctk_draw_width(void) { return 40; }
static unsigned char ctk_draw_height(void) { return 25; }
static unsigned char ctk_window_isfront(struct ctk_window *w) { return 1; }
static void ctk_gfx_scroll(unsigned char a, unsigned char b, unsigned char c, unsigned char d, signed char n) {}
static unsigned short ctk_mouse_x(void){return 0;} static unsigned short ctk_mouse_y(void){return 0;}
static unsigned char ctk_mouse_ytoc(unsigned short y){return 0;}
static void ek_exit(void){} static int ek_start(void *p){return 1;}
static void ctk_window_new(void *w, int a, int b, const char *t){} static void ctk_window_open(void *w){} static void ctk_window_close(void *w){}
static void ctk_dialog_new(void *w,int a,int b){} static void ctk_dialog_open(void *w){} static void ctk_dialog_close(void){}
static void filedlg_open(char *a, char *b, char *c){} static unsigned char filedlg_event(int e, void *d){return 0;}

