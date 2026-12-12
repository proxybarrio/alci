/*
 * Contiki 1.x desktop (CTK) on ELKS/Alci, CGA prototype (task D7).
 * Main loop, keyboard, mouse and clock for ELKS. Ctrl-Q quits.
 */
#include <stdio.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <malloc.h>
#include <termios.h>
#include <sys/time.h>
#include <sys/types.h>
#include <sys/select.h>

#include "ek.h"
#include "ctk.h"
#include "ctk-draw.h"
#include "program-handler.h"
#include "clock.h"

#include "dsc.h"
#include "tcpip.h"
#include "desk.h"
#include "gfx.h"
#include "ctk-mouse.h"
#include "mouse.h"

/* the window moved, copied if it is in front; no window or dialog open
   (patches/ctk-window-move.patch) */
void ctk_window_moveto(struct ctk_window *w, unsigned char x, unsigned char y);
unsigned char ctk_desktop_empty(void);

void ctk_cga_exit(void);

/* the programs built into the desktop, started without loading (none
   now: they are all loaded from /lib/ctk when opened, loader-elks.c) */
struct ldr_builtin {
  const char *name;
  void (*init)(char *arg);
};
const struct ldr_builtin ldr_builtin[] = {
  {NULL, NULL}
};

/* The benchmarks' reports: %u and %lu only, without printf's 2 KB of
   code in the desktop (the programs do not use it either). */
static void
say(int fd, const char *f, ...)
{
  char b[100], d[12], *o = b, *q;
  unsigned long v;
  va_list ap;

  va_start(ap, f);
  for(; *f && o < b + sizeof(b) - 12; ++f) {
    if(*f != '%') {
      *o++ = *f;
      continue;
    }
    if(*++f == 'l') {
      ++f;
      v = va_arg(ap, unsigned long);
    } else {
      v = va_arg(ap, unsigned);
    }
    q = d + sizeof(d);
    do {
      *--q = '0' + v % 10;
    } while((v /= 10) != 0);
    while(q < d + sizeof(d)) {
      *o++ = *q++;
    }
  }
  va_end(ap);
  write(fd, b, o - b);
}

/* The Alci drawings of the desktop icons, read at start from the file of
   this screen type (icons/tools/mkgfx.py --bin) into far memory, as the C64
   read its programs' descriptions from disk; without it the icons show
   their titles only. */
#define NICONS 8
static struct gfx_icon icons[NICONS];
static char iconnames[NICONS][12];
static unsigned char nicons;
int ldr_open(const char *name);                         /* loader-elks.c */
extern unsigned ldr_size;
void ldr_set_dir(const char *argv0);
unsigned int lzsa1_decompress(unsigned src_seg, unsigned dst_seg,  /* elks/fs */
                              unsigned src_len, unsigned dst_len);

static void
load_icons(void)
{
  static unsigned char buf[256];
  struct { char magic[2]; unsigned n, dlen, clen; } h;
  struct { char name[12]; unsigned w, h, off; } e[NICONS];
  unsigned short seg;
  unsigned start = 0, size, left, at, k, i;
  unsigned char __far *d;
  int fd = ldr_open("icons-" GFX_NAME ".bin");

  if(fd < 0) {
    return;
  }
  if(read(fd, &h, sizeof(h)) != sizeof(h) || h.magic[0] != 'C' || h.magic[1] != 'I' ||
     h.n > NICONS || read(fd, e, h.n * sizeof(e[0])) != (int)(h.n * sizeof(e[0]))) {
    goto out;
  }
  /* packed: read near the top and decoded in place, as exec does */
  if(h.clen && h.dlen + (h.clen >> 8) + 32 > h.clen) {
    start = (h.dlen + (h.clen >> 8) + 32 - h.clen + 15) & ~15;
  }
  size = (h.clen ? start + h.clen : h.dlen) + 32;
  if(_fmemalloc((size + 15) >> 4, &seg) != 0) {
    goto out;
  }
  d = (unsigned char __far *)((unsigned long)seg << 16);
  for(left = h.clen ? h.clen : h.dlen, at = start; left > 0; left -= k, at += k) {
    k = left < sizeof(buf) ? left : sizeof(buf);
    if(read(fd, buf, k) != (int)k) {
      _fmemfree(seg);
      goto out;
    }
    for(i = 0; i < k; ++i) {
      d[at + i] = buf[i];
    }
  }
  if(h.clen && lzsa1_decompress(seg + (start >> 4), seg, h.clen, h.dlen) != h.dlen) {
    _fmemfree(seg);
    goto out;
  }
  for(i = 0; i < h.n; ++i) {
    memcpy(iconnames[i], e[i].name, sizeof(iconnames[i]));
    icons[i].w = e[i].w;
    icons[i].h = e[i].h;
    icons[i].px = d + e[i].off;
  }
  nicons = h.n;
out:
  close(fd);
}

/* Give a program's desktop icon the Alci drawing of the same name. */
static void
set_icon(struct ctk_icon *icon, const char *name)
{
  unsigned char i;
  /* the area the mouse finds it in: the drawing's cells and the title row
     under them (CTK counts both ends) */
  icon->w = GFX_ICON_CW - 1;
  icon->h = GFX_ICON_RH;
  for(i = 0; i < nicons; ++i) {
    if(strncmp(iconnames[i], name, sizeof(iconnames[i])) == 0) {
      icon->bitmap = (unsigned char *)&icons[i];
      return;
    }
  }
  icon->bitmap = NULL;                  /* title only */
}

/* The desktop's programs, read at start from "programs" in any.lib, as
   Contiki on the C64 read its .dsc files: one a line,
     menu name|description|program file|icon|1 on the desktop, 0 menu only
   ('#' starts a comment). The icons are placed from the bottom of the
   column up in the reverse of this order. Without that file, this list. */
#define MAXPROGS 10                     /* program-handler.c MAX_NUMDSCS */
static const char programs_builtin[] =
  "About|About Contiki|about.prg|about|1\n"
  "Files|File manager|files.prg|directory|1\n"
  "Editor|Text editor|edit.prg|editor|1\n"
  "Shell|Shell|term.prg|shell|1\n"
  "Calculator|Calculator|calc.prg|calculator|1\n"
  "Web browser|The Contiki web browser|www.prg|www|1\n";
static struct dsc progs[MAXPROGS];
static struct ctk_icon progicons[MAXPROGS];
static char progtext[640];

/* the next field of a line, cut at '|' or the line's end */
static char *
field(char **s)
{
  char *f = *s;
  while(**s && **s != '|' && **s != '\n') {
    ++*s;
  }
  if(**s == '|') {
    *(*s)++ = 0;
  }
  return f;
}
static void
load_programs(void)
{
  int fd = ldr_open("programs");
  unsigned n = 0;
  unsigned char k = 0;
  char *s, *menu, *icon, *end;

  if(fd >= 0) {
    n = ldr_size < sizeof(progtext) - 1 ? ldr_size : sizeof(progtext) - 1;
    n = read(fd, progtext, n);
    close(fd);
  }
  if(fd < 0 || (int)n <= 0) {
    strcpy(progtext, programs_builtin);
    n = sizeof(programs_builtin) - 1;
  }
  progtext[n] = 0;
  for(s = progtext; *s && k < MAXPROGS; s = end) {
    for(end = s; *end && *end != '\n'; ++end) {
    }
    if(*end) {
      *end++ = 0;                       /* the line ends here */
    }
    if(*s == '#' || *s == 0 || *s == '\r') {
      continue;
    }
    menu = field(&s);
    progs[k].description = field(&s);
    progs[k].prgname = field(&s);
    icon = field(&s);
    progs[k].icon = &progicons[k];
    progicons[k].type = CTK_WIDGET_ICON;
    progicons[k].title = menu;
    progicons[k].owner = EK_ID_NONE;
    set_icon(&progicons[k], icon);
    program_handler_add(&progs[k], menu, *s != '0');
    ++k;
  }
}

extern unsigned char ctk_cga_wallpaper;
unsigned char ctk_cga_wallpaper_find(const char *name);

static struct termios saved;
static unsigned char keybuf[16];
static unsigned char khead, ktail;

/*---------------------------------------------------------------------------*/
/* Mouse (mouse.c): a Microsoft serial mouse on /dev/ttyS0 unless MOUSE_TYPE
   (ms, pc, ps2, none) and MOUSE_PORT say otherwise. The pointer appears with
   the first movement, so a port with no mouse changes nothing. */
void ctk_gfx_pointer(unsigned short x, unsigned short y);
void ctk_gfx_pointer_off(void);
#define MPW ((unsigned short)GFX_SW * 8)        /* screen, pixels */
#define MPH ((unsigned short)GFX_SH * GFX_CH)
/* the position in half pixels; a mouse count is a pixel across on 640
   pixel screens, half a pixel on 320; a pixel down on 200 lines, two on
   taller screens, about the same distance either way on the glass */
#if GFX_SW * 8 >= 640
#define MDX 2
#else
#define MDX 1
#endif
#if GFX_SH * GFX_CH > 200
#define MDY 2
#else
#define MDY 1
#endif
static int mfx = MPW, mfy = MPH;        /* half pixels: the middle of the screen */
static unsigned char mbut, mseen, mwant, mreal;   /* mreal: a mouse has moved */

/* The pointer from the keyboard, for a machine with no mouse: F6 or Alt-M
   turns it on and off; the arrows move it a cell at a time, Space or Enter
   click, Esc leaves. CTK finds things by cell, so a cell is enough. */
static unsigned char kmode;             /* arrows move the pointer */
static unsigned char kclick;            /* 1: press given, 2: seen by CTK */
static void
kmode_toggle(void)
{
  kmode = !kmode;
  if(kmode) {
    /* where the mouse is, or the middle of the screen, on a cell */
    mfx = ((mfx >> 4) << 4) + 6;        /* 3 pixels into the cell */
    mfy = (mfy / (2 * GFX_CH)) * 2 * GFX_CH + GFX_CH / 2 * 2;
    mseen = 1;
    mwant = 1;
  }
}
static void
kmode_move(int dx, int dy)
{
  mfx += dx * 16;                       /* half pixels: 8 pixels a cell */
  mfy += dy * 2 * GFX_CH;
  if(mfx < 0) {
    mfx += 16;
  } else if(mfx > 2 * MPW - 1) {
    mfx -= 16;
  }
  if(mfy < 0) {
    mfy += 2 * GFX_CH;
  } else if(mfy > 2 * MPH - 1) {
    mfy -= 2 * GFX_CH;
  }
  mwant = 1;
}

void
ctk_mouse_init(void)
{
  /* the port is opened once the desktop is on the screen (main): on a
     floppy, finding /dev/ttyS0 can take a second */
}
/* 0, 0 until the mouse first moves, where CTK starts it: no movement (and
   no redraw) for the desktop to act on before that */
unsigned short ctk_mouse_x(void) { return mseen ? mfx >> 1 : 0; }
/* (the bar at the bottom: the screen's last row is CTK's row 0) */
extern unsigned char ctk_gfx_bar;
void ctk_gfx_bar_clock(void);
unsigned short
ctk_mouse_y(void)
{
  unsigned short y = mseen ? mfy >> 1 : 0;
  if(ctk_gfx_bar && mseen) {
    y = y >= (GFX_SH - 1) * GFX_CH ? y - (GFX_SH - 1) * GFX_CH : y + GFX_CH;
  }
  return y;
}
unsigned char ctk_mouse_xtoc(unsigned short x) { return x >> 3; }
unsigned char ctk_mouse_ytoc(unsigned short y) { return y / GFX_CH; }
unsigned char
ctk_mouse_button(void)
{
  if(kclick == 1) {
    kclick = 2;                         /* CTK has seen the press */
  }
  return mbut;
}
void ctk_mouse_hide(void) { mwant = 0; }
void ctk_mouse_show(void) { mwant = 1; }

/* the packets waiting; stops at a change of the buttons, so that the
   desktop sees each press and each release */
static void
mouse_read(void)
{
  int dx, dy, dz, b;
  while(read_mouse(&dx, &dy, &dz, &b) == 1) {
    if(dx != 0 || dy != 0 || b != 0) {
      mseen = 1;
      mreal = 1;
    }
    mfx += dx * MDX;
    mfy += dy * MDY;
    if(mfx < 0) {
      mfx = 0;
    } else if(mfx > 2 * MPW - 1) {
      mfx = 2 * MPW - 1;
    }
    if(mfy < 0) {
      mfy = 0;
    } else if(mfy > 2 * MPH - 1) {
      mfy = 2 * MPH - 1;
    }
    if(b != mbut) {
      mbut = b;
      break;
    }
  }
}
/* the pointer drawn where the mouse is, once the desktop has drawn */
static void
mouse_sync(void)
{
  if(kclick == 2) {                     /* a click from the keyboard: release */
    kclick = 0;
    mbut = 0;
  }
  if(mseen && mwant && (mreal || kmode)) {
    ctk_gfx_pointer(mfx >> 1, mfy >> 1);
  } else {
    ctk_gfx_pointer_off();
  }
}

/*---------------------------------------------------------------------------*/
clock_time_t
clock_time(void)
{
  struct timeval tv;
  gettimeofday(&tv, NULL);
  return (clock_time_t)tv.tv_sec * 1000 + tv.tv_usec / 1000;
}
/*---------------------------------------------------------------------------*/
/* for the programs' descriptors watched by the loop (watch.h): allocated
   once, as a program loaded again would take a new event each time */
ek_event_t desk_watch_event;

/* the programs' hooks (desk.h) */
static struct desk_hook *hooks;

void
desk_hook_add(struct desk_hook *h)
{
  desk_hook_remove(h);
  h->next = hooks;
  hooks = h;
}

void
desk_hook_remove(struct desk_hook *h)
{
  struct desk_hook **p;
  for(p = &hooks; *p != NULL; p = &(*p)->next) {
    if(*p == h) {
      *p = h->next;
      return;
    }
  }
}

/* a program with work to lose */
static unsigned char
desk_busy(void)
{
  struct desk_hook *h;
  for(h = hooks; h != NULL; h = h->next) {
    if(h->busy != NULL && h->busy()) {
      return 1;
    }
  }
  return 0;
}

/* set by a program's idle call when it wants the next one soon */
unsigned char desk_wake_soon;
static void
desk_idle(void)
{
  struct desk_hook *h;
  desk_wake_soon = 0;
  for(h = hooks; h != NULL; h = h->next) {
    if(h->idle != NULL) {
      h->idle();
    }
  }
}

static unsigned short
desk_activity(void)
{
  struct desk_hook *h;
  unsigned short n = 0;
  for(h = hooks; h != NULL; h = h->next) {
    if(h->activity != NULL) {
      n += *h->activity;
    }
  }
  return n;
}

static void
quit(void)
{
  struct desk_hook *h;
  for(h = hooks; h != NULL; h = h->next) {
    if(h->stop != NULL) {
      h->stop();
    }
  }
  close_mouse();
  ctk_cga_exit();
  tcsetattr(0, TCSANOW, &saved);
  exit(0);
}
/*---------------------------------------------------------------------------*/
static void
push(unsigned char c)
{
  unsigned char n = (khead + 1) & 15;
  if(n != ktail) {
    keybuf[khead] = c;
    khead = n;
  }
}
/* Letters beyond ASCII reach the programs in Latin-1 (0xa0 .. 0xff; the
   desktop's own keys, CH_CURS_UP and the like, are 0x80 .. 0x9f). The
   console sends code page 437 (the kernel's national keymaps): turned
   into Latin-1 here, 0 where Latin-1 has no such letter. */
static const unsigned char cp437[128] = {
  0xc7,0xfc,0xe9,0xe2,0xe4,0xe0,0xe5,0xe7,0xea,0xeb,0xe8,0xef,0xee,0xec,0xc4,0xc5,
  0xc9,0xe6,0xc6,0xf4,0xf6,0xf2,0xfb,0xf9,0xff,0xd6,0xdc,0xa2,0xa3,0xa5,0,0,
  0xe1,0xed,0xf3,0xfa,0xf1,0xd1,0xaa,0xba,0xbf,0,0xac,0xbd,0xbc,0xa1,0xab,0xbb,
  0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,
  0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,
  0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,
  0,0xdf,0,0,0,0,0xb5,0,0,0,0,0,0,0,0,0,
  0,0xb1,0,0,0,0,0xf7,0,0xb0,0xb7,0xb7,0,0,0xb2,0,0xa0
};
/* On any keyboard, accents as dead keys: Alt and the accent, then the
   letter (Alt-` e: è, Alt-' e: é, Alt-^ o: ô, Alt-" u: ü, Alt-~ n: ñ,
   Alt-, c: ç); the accent then a space gives the accent itself. The
   kernel sends Alt and a sign as the sign with bit 7 set. */
static const char marks[] = "`'^\"~,";
static const char *const bases[] = {
  "aeiouAEIOU", "aeiouyAEIOUY", "aeiouAEIOU", "aeiouyAEIOU", "aonAON", "cC"
};
static const unsigned char *const made[] = {
  (const unsigned char *)"\xe0\xe8\xec\xf2\xf9\xc0\xc8\xcc\xd2\xd9",
  (const unsigned char *)"\xe1\xe9\xed\xf3\xfa\xfd\xc1\xc9\xcd\xd3\xda\xdd",
  (const unsigned char *)"\xe2\xea\xee\xf4\xfb\xc2\xca\xce\xd4\xdb",
  (const unsigned char *)"\xe4\xeb\xef\xf6\xfc\xff\xc4\xcb\xcf\xd6\xdc",
  (const unsigned char *)"\xe3\xf5\xf1\xc3\xd5\xd1",
  (const unsigned char *)"\xe7\xc7"
};
static unsigned char dead;              /* 1 + the accent waiting, or 0 */
static void
key_in(unsigned char c)
{
  const char *m;
  if(c >= 0xa0 && (m = strchr(marks, c & 0x7f)) != NULL && (c & 0x7f) != 0) {
    dead = (unsigned char)(m - marks) + 1;
    return;
  }
  if(c >= 0x80) {
    c = cp437[c - 0x80];
    if(c == 0) {
      return;
    }
  }
  if(dead) {
    unsigned char d = dead - 1;
    const char *b = strchr(bases[d], c);
    dead = 0;
    if(c != 0 && b != NULL) {
      c = made[d][b - bases[d]];
    } else {
      push((unsigned char)marks[d]);
      if(c == ' ') {
        return;
      }
    }
  }
  push(c);
}
/* The clipboard (desk.h): far memory of its own, in paragraphs */
static unsigned short clip_seg, clip_n, clip_ver;
unsigned char
clip_put(const unsigned char __far *p, unsigned short n)
{
  unsigned short seg;
  unsigned char __far *q;
  if(_fmemalloc(((unsigned long)n + 16) >> 4, &seg) != 0) {
    return 0;
  }
  if(clip_seg) {
    _fmemfree(clip_seg);
  }
  clip_seg = seg;
  clip_n = n;
  ++clip_ver;
  for(q = (unsigned char __far *)((unsigned long)seg << 16); n; --n) {
    *q++ = *p++;
  }
  return 1;
}
unsigned short
clip_get(const unsigned char __far **p)
{
  *p = (const unsigned char __far *)((unsigned long)clip_seg << 16);
  return clip_seg ? clip_n : 0;
}
unsigned short
clip_version(void)
{
  return clip_ver;
}
/* for -B: runs the desktop until nothing is left to do or to draw (CTK
   draws in its poll, after the events) */
static void
settle(void)
{
  do {
    while(ek_run() || khead != ktail) ;
  } while(ek_run());
  ek_run();
}
/* for -B: runs the desktop until the shells have been quiet for 1.5 s;
   the time of their last output */
static void poll_keys(int ms);
static clock_time_t
quiet_reads(clock_time_t last)
{
  unsigned short r = desk_activity();
  for(;;) {
    while(ek_run()) ;
    desk_idle();
    poll_keys(20);
    if(desk_activity() != r) {
      r = desk_activity();
      last = clock_time();
    } else if(clock_time() - last > 1500) {
      return last;
    }
  }
}

/*---------------------------------------------------------------------------*/
/* Ctrl-Q with a text not saved or programs in the shells: a question first
   (Quit, Cancel; Ctrl-Q again also quits) */
static unsigned char quit_wanted, quit_asking;
static struct ctk_window quitdialog;
static struct ctk_label quitlabel = {CTK_LABEL(0, 0, 26, 1, "Leave the desktop?")};
static struct ctk_label warnlabels[3];
static struct ctk_button quitbutton = {CTK_BUTTON(0, 4, 4, "Quit")};
static struct ctk_button cancelbutton = {CTK_BUTTON(18, 4, 6, "Cancel")};
EK_EVENTHANDLER(quit_eventhandler, ev, data);
EK_PROCESS(quitp, "Quit", EK_PRIO_NORMAL, quit_eventhandler, NULL, NULL);

EK_EVENTHANDLER(quit_eventhandler, ev, data)
{
  if(ev == EK_EVENT_INIT) {
    struct desk_hook *h;
    unsigned char n = 0;
    ctk_dialog_new(&quitdialog, 27, 5);
    CTK_WIDGET_ADD(&quitdialog, &quitlabel);
    for(h = hooks; h != NULL && n < 2; h = h->next) {
      if(h->busy != NULL && h->warning != NULL && h->busy()) {
        CTK_LABEL_NEW(&warnlabels[n], 0, n + 1, 26, 1, (char *)h->warning);
        CTK_WIDGET_ADD(&quitdialog, &warnlabels[n]);
        ++n;
      }
    }
    CTK_WIDGET_ADD(&quitdialog, &quitbutton);
    CTK_WIDGET_ADD(&quitdialog, &cancelbutton);
    CTK_WIDGET_FOCUS(&quitdialog, &cancelbutton);
    ctk_dialog_open(&quitdialog);
    quit_asking = 1;
  } else if((ev == ctk_signal_widget_activate && data == (ek_data_t)&quitbutton)) {
    quit();
  } else if((ev == ctk_signal_widget_activate && data == (ek_data_t)&cancelbutton) ||
            (ev == ctk_signal_keypress && (ctk_arch_key_t)(unsigned short)data == CH_ESC)) {
    ctk_dialog_close();
    quit_asking = 0;
    ek_exit();
  }
}

/*---------------------------------------------------------------------------*/
/* Other descriptors the loop waits on (a terminal's pty, watch.h): when one
   has data its event is posted to its process, and it is left out of the
   wait until the process asks again, once it has read. */
#define NWATCH 4
static struct {
  int fd;
  ek_id_t id;
  ek_event_t ev;
} watched[NWATCH];
static unsigned char nwatched;

void
watch_fd(int fd, ek_id_t id, ek_event_t ev)
{
  if(nwatched < NWATCH) {
    watched[nwatched].fd = fd;
    watched[nwatched].id = id;
    watched[nwatched].ev = ev;
    ++nwatched;
  }
}
void
unwatch_fd(int fd)
{
  unsigned char i;
  for(i = 0; i < nwatched; ++i) {
    if(watched[i].fd == fd) {
      watched[i] = watched[--nwatched];
      return;
    }
  }
}

/* Read whatever the console has, without blocking longer than "ms".
   ELKS console: arrows are ESC [ A..D, Home and End ESC [ H and F, PgUp and
   PgDn ESC [ 5 ~ and 6 ~, F1..F10 ESC a..j, Delete 0x7f, Backspace 0x08. */
static void
poll_keys(int ms)
{
  fd_set fds;
  struct timeval tv;
  unsigned char b[16];
  int n, i;

  int maxfd = 0;

  FD_ZERO(&fds);
  FD_SET(0, &fds);
  if(mouse_fd >= 0) {
    FD_SET(mouse_fd, &fds);
    maxfd = mouse_fd;
  }
  for(i = 0; i < nwatched; ++i) {
    FD_SET(watched[i].fd, &fds);
    if(watched[i].fd > maxfd) {
      maxfd = watched[i].fd;
    }
  }
  tv.tv_sec = 0;
  tv.tv_usec = (long)ms * 1000;
  if(select(maxfd + 1, &fds, NULL, NULL, &tv) <= 0) {
    return;
  }
  if(mouse_fd >= 0 && FD_ISSET(mouse_fd, &fds)) {
    mouse_read();
  }
  for(i = 0; i < nwatched; ++i) {
    if(FD_ISSET(watched[i].fd, &fds)) {
      ek_post(watched[i].id, watched[i].ev, NULL);
      watched[i] = watched[--nwatched];
      --i;
    }
  }
  if(!FD_ISSET(0, &fds)) {
    return;
  }
  n = read(0, b, sizeof(b));
  for(i = 0; i < n; ++i) {
    unsigned char c = b[i];
    if(c == 0x11) {                      /* Ctrl-Q */
      if(quit_asking || !desk_busy()) {
        quit();                         /* nothing to lose, or asked twice */
      }
      quit_wanted = 1;                  /* the loop opens the question */
      continue;
    }
    if(c == 0x1b && i + 1 < n) {
      unsigned char d = b[i + 1];
      if(d == '[' && i + 2 < n && kmode) {
        switch(b[i + 2]) {
        case 'A': kmode_move(0, -1); break;
        case 'B': kmode_move(0, 1); break;
        case 'C': kmode_move(1, 0); break;
        case 'D': kmode_move(-1, 0); break;
        }
        i += 2;
        continue;
      }
      if(d == 'f' || d == 'M') {        /* F6, Alt-M: the pointer from the keys */
        kmode_toggle();
        i += 1;
        continue;
      }
      if(d == '[' && i + 5 < n && b[i + 2] == '1' && b[i + 3] == ';' && b[i + 4] == '2') {
        switch(b[i + 5]) {              /* Shift and a key: ESC [ 1 ; 2 A */
        case 'A': push(CH_SHIFT_UP); break;
        case 'B': push(CH_SHIFT_DOWN); break;
        case 'C': push(CH_SHIFT_RIGHT); break;
        case 'D': push(CH_SHIFT_LEFT); break;
        case 'H': push(CH_SHIFT_HOME); break;
        case 'F': push(CH_SHIFT_END); break;
        }
        i += 5;
        continue;
      }
      if(d == '[' && i + 2 < n) {
        switch(b[i + 2]) {
        case 'A': push(CH_CURS_UP); break;
        case 'B': push(CH_CURS_DOWN); break;
        case 'C': push(CH_CURS_RIGHT); break;
        case 'D': push(CH_CURS_LEFT); break;
        case 'H': push(CH_HOME); break;
        case 'F': push(CH_END); break;
        case '5': push(CH_PGUP); break;
        case '6': push(CH_PGDN); break;
        }
        i += 2;
        if(i + 1 < n && b[i + 1] == '~') {    /* ESC [ 5 ~ and the like */
          ++i;
        }
        continue;
      }
      if(d == 0x1b && i + 2 < n) {
        /* the desktop keys of the Alci kernel, ESC ESC and a letter:
           Alt and a function key a .. j (when no console is switched),
           Alt-Tab t, Shift-Alt-Tab T, Alt let go after it r, Alt-Esc x,
           Alt-Space s,
           the Windows key w */
        switch(b[i + 2]) {
        case 'd':                       /* Alt-F4: the window closed, or
                                           with none open the question */
          if(ctk_desktop_empty()) {
            quit_wanted = 1;
          } else {
            push(CH_CLOSEWIN);
          }
          break;
        case 't': push(CH_ALTTAB); break;
        case 'T': push(CH_ALTTAB_BACK); break;
        case 'r': push(CH_ALTUP); break;
        case 'x': push(CH_ALTESC); break;
        case 's': push(CH_ALTSPACE); break;
        case 'w': push(CTK_CONF_MENU_KEY); break;
        }
        i += 2;
        continue;
      }
      if(d >= 'a' && d <= 'e') {
        push(CH_F1 + (d - 'a'));
        i += 1;
        continue;
      }
      if(d >= 'g' && d <= 'j') {        /* F7 .. F10 */
        push(CH_F7 + (d - 'g'));
        i += 1;
        continue;
      }
    }
    if(kmode && c == 0x1b) {            /* Esc alone leaves */
      kmode = 0;
      continue;
    }
    if(kmode && (c == ' ' || c == '\r' || c == '\n')) {
      if(kclick == 0) {                 /* press now, release once CTK has seen it */
        mbut = BUTTON_L;
        kclick = 1;
      }
      continue;
    }
    if(c == '\n') {
      c = '\r';
    }
    if(c == 0x7f) {                     /* the Delete key on the console */
      push(CH_DELFWD);
      continue;
    }
    key_in(c);
  }
}
/*---------------------------------------------------------------------------*/
unsigned char
ctk_arch_keyavail(void)
{
  /* CTK asks at every turn of its loop; a select is a system call, so the
     keys are read once every 8 questions while the desktop is busy (the
     idle loop waits for them in poll_keys anyway) */
  static unsigned char n;
  if(khead == ktail && (++n & 7) == 0) {
    poll_keys(0);
  }
  return khead != ktail;
}
/*---------------------------------------------------------------------------*/
ctk_arch_key_t
ctk_arch_getkey(void)
{
  unsigned char c;
  if(khead == ktail) {
    return 0;
  }
  c = keybuf[ktail];
  ktail = (ktail + 1) & 15;
  return c;
}
/*---------------------------------------------------------------------------*/
/* the next key without taking it (0: none): an editor takes the letters
   typed while it was drawing all at once (geoWrite's trick), and leaves
   the first other key to the desktop */
ctk_arch_key_t
ctk_arch_peekkey(void)
{
  if(khead == ktail) {
    poll_keys(0);
  }
  return khead == ktail ? 0 : keybuf[ktail];
}
/*---------------------------------------------------------------------------*/
int
main(int argc, char **argv)
{
  struct termios t;

  ldr_set_dir(argv[0]);
  if(getenv("CTK_TOPBAR") != NULL ||
     (argc > 1 && strcmp(argv[1], "-T") == 0)) {
    ctk_gfx_bar = 0;                    /* the menu bar on top, as before */
    if(argc > 1 && strcmp(argv[1], "-T") == 0) {
      ++argv;
      --argc;
    }
  }
  {
    /* wallpaper: ctk -w dots|pairs|slash|none, or CTK_WALLPAPER in the
       environment; dots by default, none on Hercules */
    const char *wp = getenv("CTK_WALLPAPER");
    if(argc > 2 && strcmp(argv[1], "-w") == 0) {
      wp = argv[2];
      argv += 2;
      argc -= 2;
    }
    if(wp != NULL) {
      unsigned char n = ctk_cga_wallpaper_find(wp);
      if(n == 255) {
        say(2, "ctk: unknown wallpaper\n");
        return 1;
      }
      ctk_cga_wallpaper = n;
    }
  }
  tcgetattr(0, &saved);
  t = saved;
  t.c_lflag &= ~(ICANON | ECHO | ISIG);
  t.c_iflag &= ~(ICRNL | IXON);
  t.c_cc[VMIN] = 0;
  t.c_cc[VTIME] = 0;
  tcsetattr(0, TCSANOW, &t);

  ek_init();
  desk_watch_event = ek_alloc_event();
  net_init();
  ctk_init();
  program_handler_init();
  load_icons();
  load_programs();

  if(argc > 1 && strcmp(argv[1], "-b") == 0) {
    /* Benchmark: timings in ms, printed after going back to text mode. */
    clock_time_t t[8], again, keys_end;
    const char *keys = "2*21=";
    t[0] = clock_time();                /* desktop drawn by ctk_init */
    while(ek_run()) ;
    t[1] = clock_time();
    LOADER_LOAD("calc.prg", NULL);      /* load and open the calculator */
    settle();
    t[2] = clock_time();
    while(*keys) {                      /* five keys into the calculator */
      push((unsigned char)*keys++);
      while(ek_run() || khead != ktail) ;
    }
    t[3] = clock_time();
    {                                   /* closed and opened again (kept) */
      clock_time_t c;
      push(CH_CLOSEWIN);
      settle();
      loader_arch_free();
      c = clock_time();
      LOADER_LOAD("calc.prg", NULL);
      settle();
      again = clock_time() - c;
    }
    keys_end = t[3];
    t[3] = clock_time();                /* the About time from here */
    LOADER_LOAD("about.prg", NULL);     /* open the About dialog */
    while(ek_run()) ;
    t[4] = clock_time();
    ctk_draw_clear(0, ctk_draw_height());   /* repaint the whole background */
    t[5] = clock_time();
    ctk_draw_clear(1, ctk_draw_height() - 1);   /* the desktop rows alone */
    t[6] = clock_time();
    ctk_draw_clear(ctk_draw_height() - 1, ctk_draw_height());   /* the status bar */
    t[7] = clock_time();
    ctk_cga_exit();
    tcsetattr(0, TCSANOW, &saved);
    say(1, "ctk ms: settle %lu calc %lu keys %lu again %lu\n", t[1] - t[0], t[2] - t[1],
           keys_end - t[2], again);
    say(1, "ctk ms: dialog %lu background %lu\n", t[4] - t[3], t[5] - t[4]);
    say(1, "ctk ms: rows %lu status %lu\n", t[6] - t[5], t[7] - t[6]);
    return 0;
  }
  if(argc > 1 && strcmp(argv[1], "-G") == 0) {
    /* D2 GUI benchmark (alci/tests/guibench): the operations of nxbench
       and gembench, ms averaged over GN rounds, printed in text mode */
#define GN 4
    static struct ctk_window bw;
    static struct ctk_label bl[24];
    static char btext[80];
    static const char line[] =
      "The quick brown fox jumps over the lazy dog 0123456789 ABCDE";
    clock_time_t t, ts = 0, to = 0, tc = 0, tm = 0, tl = 0, tf = 0, tk = 0,
                 tn = 0;
    unsigned char k, i, w, h;
    w = ctk_draw_width() * 3 / 4 - 2;
    h = ctk_draw_height() * 2 / 3 - 2;
    if(h > 24) h = 24;
    for(i = 0; i < w && i < sizeof(btext) - 1; ++i)
      btext[i] = line[i % (sizeof(line) - 1)];
    settle();
    for(k = 0; k < GN; ++k) {
      t = clock_time();               /* the whole desktop */
      ctk_desktop_redraw(NULL);
      settle();
      ts += clock_time() - t;

      ctk_window_new(&bw, w, h, "Bench");
      for(i = 0; i < h; ++i) {
        bl[i].type = CTK_WIDGET_LABEL;
        bl[i].x = 0; bl[i].y = i; bl[i].w = w; bl[i].h = 1;
        bl[i].text = (char *)"";
        CTK_WIDGET_ADD(&bw, &bl[i]);
      }
      bw.x = ctk_draw_width() / 16;
      bw.y = ctk_draw_height() / 8;
      t = clock_time();
      ctk_window_open(&bw);
      settle();
      to += clock_time() - t;

      t = clock_time();               /* a line of text */
      bl[0].text = btext;
      CTK_WIDGET_REDRAW(&bl[0]);
      settle();
      tl += clock_time() - t;

      t = clock_time();               /* the window full of text */
      for(i = 0; i < h; ++i)
        bl[i].text = btext;
      ctk_window_redraw(&bw);
      settle();
      tf += clock_time() - t;

      t = clock_time();               /* one character */
      bl[1].text = (char *)"a";
      bl[1].w = 1;
      CTK_WIDGET_REDRAW(&bl[1]);
      settle();
      tk += clock_time() - t;
      bl[1].w = w;

      t = clock_time();               /* the window moved */
      ctk_window_moveto(&bw, bw.x + ctk_draw_width() / 8,
                        bw.y + ctk_draw_height() / 16);
      settle();
      tm += clock_time() - t;

      t = clock_time();               /* the menu opened */
      push(CTK_CONF_MENU_KEY);
      settle();
      tn += clock_time() - t;
      push(CH_ESC);
      settle();

      t = clock_time();
      ctk_window_close(&bw);
      settle();
      tc += clock_time() - t;
    }
    ctk_cga_exit();
    tcsetattr(0, TCSANOW, &saved);
    say(1, "guibench ctk %ux%u: screen %lu open %lu close %lu move %lu\n",
           ctk_draw_width(), ctk_draw_height(), ts / GN, to / GN, tc / GN,
           tm / GN);
    say(1, "guibench ctk: line %lu full %lu (%u rows) char %lu menu %lu\n",
           tl / GN, tf / GN, h, tk / GN, tn / GN);
    return 0;
  }
  if(argc > 1 && strncmp(argv[1], "-B", 2) == 0) {
    /* Benchmark of the editor and the shell (a text file named, or
       /bin/long.txt): ms, printed after going back to text mode. -Be
       times the editor alone, -Bt the shell alone. */
    char part = argv[1][2];
    clock_time_t t[12];
    unsigned char k;
    const char *cmd = "cat /bin/long.txt\r";
    const char *p;
    while(ek_run()) ;
    memset(t, 0, sizeof(t));
    t[0] = clock_time();
    if(part == 'w') {
      /* -Bw: the word processor (D8): open; letters at the end of a line;
         Enter; a paragraph of five lines, then letters at its start, which
         move every line of it */
      const char *s = "The quick brown fox jumps over the dogs. ";
#ifdef WPBENCH_FILE
      /* (a test build only: a file opened, and saved at the end) */
      LOADER_LOAD("wp.prg", argc > 2 ? argv[2] : NULL);
#else
      LOADER_LOAD("wp.prg", NULL);
#endif
      t[6] = clock_time();              /* (read and started; then drawn) */
      settle();
      t[1] = clock_time();
      for(p = s; *p; ++p) {
        push((unsigned char)*p);
        settle();
      }
      t[2] = clock_time();
      for(k = 0; k < 10; ++k) {
        push(CH_ENTER);
        settle();
      }
      t[3] = clock_time();
      for(k = 0; k < 8; ++k) {
        for(p = s; *p; ++p) {
          push((unsigned char)*p);
          settle();
        }
      }
      for(k = 0; k < 6; ++k) {
        push(CH_CURS_UP);
        settle();
      }
      push(CH_HOME);
      settle();
      t[4] = clock_time();
      for(p = s; *p; ++p) {
        push((unsigned char)*p);
        settle();
      }
      t[5] = clock_time();
#ifdef WPBENCH_FILE
      if(argc > 2) {
        push(0x13);                     /* Ctrl-S */
        settle();
        t[7] = clock_time();
        say(1, "ctk ms: wp save %lu\n", t[7] - t[5]);
      }
#endif
      ctk_cga_exit();
      tcsetattr(0, TCSANOW, &saved);
      say(1, "ctk ms: wp open %lu (loaded %lu) key %lu enter %lu key-at-paragraph-start %lu\n",
          t[1] - t[0], t[6] - t[0], (t[2] - t[1]) / strlen(s), (t[3] - t[2]) / 10,
          (t[5] - t[4]) / strlen(s));
      return 0;
    }
    if(part != 't') {
    LOADER_LOAD("edit.prg", argc > 2 ? argv[2] : "/bin/long.txt");   /* load, open, read, draw */
    settle();
    t[1] = clock_time();
    for(k = 0; k < 10; ++k) {           /* ten letters typed */
      push('x');
      settle();
    }
    t[2] = clock_time();
    for(k = 0; k < 10; ++k) {           /* ten lines down */
      push(CH_CURS_DOWN);
      settle();
    }
    t[3] = clock_time();
    for(k = 0; k < 3; ++k) {            /* three pages down */
      push(CH_PGDN);
      settle();
    }
    t[4] = clock_time();
    for(k = 0; k < GFX_SH; ++k) {       /* up to the top row (not timed) */
      push(CH_CURS_UP);
      settle();
    }
    t[9] = clock_time();
    for(k = 0; k < 10; ++k) {           /* ten lines up at the top: the view scrolls */
      push(CH_CURS_UP);
      settle();
    }
    t[10] = clock_time() - t[9];
    }
    if(part != 'e') {
    t[11] = clock_time();
    LOADER_LOAD("term.prg", NULL);   /* a shell, until its prompt */
    t[5] = quiet_reads(t[11]);
    for(k = 0; k < 2; ++k) {            /* the file shown twice: from the disk, then from the cache */
      for(p = cmd; *p; ++p) {
        push(*p == '\r' ? CH_ENTER : (unsigned char)*p);
        while(ek_run() || khead != ktail) ;
      }
      t[6 + 2 * k] = clock_time();
      t[7 + 2 * k] = quiet_reads(t[6 + 2 * k]);
    }
    }
    {
      struct desk_hook *h;
      for(h = hooks; h != NULL; h = h->next) {
        if(h->stop != NULL) {
          h->stop();
        }
      }
    }
    ctk_cga_exit();
    tcsetattr(0, TCSANOW, &saved);
    if(part != 't')
    say(1, "ctk ms: edit open %lu key %lu down %lu page %lu scroll %lu\n", t[1] - t[0],
           (t[2] - t[1]) / 10, (t[3] - t[2]) / 10, (t[4] - t[3]) / 3, t[10] / 10);
    if(part != 'e')
    say(1, "ctk ms: shell prompt %lu cat %lu cat again %lu\n", t[5] - t[11],
           t[7] - t[6], t[9] - t[8]);
    return 0;
  }
  if(argc > 1 && strcmp(argv[1], "-d") == 0) {
    /* Demonstration: the calculator already open */
    while(ek_run()) ;
    LOADER_LOAD("calc.prg", NULL);
  }
  if(argc > 1 && strcmp(argv[1], "-e") == 0) {
    /* the editor open, on a file if one is named */
    while(ek_run()) ;
    LOADER_LOAD("edit.prg", argc > 2 ? argv[2] : NULL);
  }
  if(argc > 1 && strcmp(argv[1], "-W") == 0) {
    while(ek_run()) ;                   /* the word processor open (D8), on a file if one is named */
    LOADER_LOAD("wp.prg", argc > 2 ? argv[2] : NULL);
  }
  if(argc > 1 && strcmp(argv[1], "-a") == 0) {
    while(ek_run()) ;                   /* the About window open */
    LOADER_LOAD("about.prg", NULL);
  }
  if(argc > 1 && strcmp(argv[1], "-f") == 0) {
    while(ek_run()) ;                   /* the file manager open, on a directory if one is named */
    LOADER_LOAD("files.prg", argc > 2 ? argv[2] : NULL);
  }
  if(argc > 1 && strcmp(argv[1], "-t") == 0) {
    while(ek_run()) ;                   /* a terminal open */
    LOADER_LOAD("term.prg", NULL);
  }
  if(argc > 1 && strcmp(argv[1], "-q") == 0) {
    while(ek_run()) ;                   /* draw the desktop, then quit */
    if(argc > 2)                        /* -q N: after N seconds (D2) */
      sleep(atoi(argv[2]));
    quit();
  }

  while(ek_run()) ;                     /* the desktop first, then the mouse */
  open_mouse();                         /* no mouse: mouse_fd stays -1 */
  for(;;) {
    if(quit_wanted) {
      quit_wanted = 0;
      if(!quit_asking) {
        ek_start(&quitp);
      }
    }
    if(ek_run() == 0 && khead == ktail) {
      loader_arch_free();               /* programs that quit */
      ctk_gfx_bar_clock();              /* the time on the bar */
      desk_idle();
      mouse_sync();
      /* idle: wait for a key, the mouse or a program's descriptor, no
         busy loop; a second at most (the clock, CTK's timer), 50 ms when
         a program still has work for its idle call (desk_wake_soon); no
         wait when the idle call has read a key (ctk_arch_keyavail) */
      if(khead == ktail) {
        poll_keys(desk_wake_soon ? 50 : 1000);
      }
    }
  }
  return 0;
}
