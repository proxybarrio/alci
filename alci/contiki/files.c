/*
 * File manager for the CTK desktop on ELKS/Alci (task D7).
 *
 * One window as large as the screen: Open, Copy, Paste, Rename, Delete
 * and New folder, the directory's path, then its entries: directories first,
 * with a folder sign (character 127 of the desktop's fonts) and a "/",
 * a line, then files with their size. The list is read into far
 * memory when the window opens and given back when it closes; the
 * directory is kept as a path of its own, so the desktop's current
 * directory (which the file dialog moves) is not used.
 *
 * Keys: arrows, PgUp, PgDn, Home, End to choose, a letter to go to the
 * first name starting with it, Enter to open (a directory is entered, a
 * file goes to the editor), Backspace for the directory above, Delete to
 * delete, Ctrl-C to copy, Ctrl-X to cut, Ctrl-V to paste here, Ctrl-R
 * to rename, Ctrl-N for a new folder.
 * With the mouse a click chooses, a second click opens; an entry dragged
 * onto a folder is moved or copied there (asked, Move ready on the same
 * disk, Copy on another, as Windows does), with either button; the
 * right button clicked opens a menu of these operations.
 *
 * Copyright (c) 2026, the Alci contributors. BSD 3-clause licence, the
 * terms of Contiki 1.x.
 */
#include <string.h>
#include <stdio.h>
#include <unistd.h>
#include <fcntl.h>
#include <dirent.h>
#include <malloc.h>
#include <sys/stat.h>

#include "ek.h"
#include "ctk.h"
#include "ctk-mouse.h"
#include "loader.h"
#include "arg.h"
#include "ctk-draw.h"
#include "filedlg.h"

/* the window: columns and lines, from the screen when the program starts,
   so that one program serves every screen; arrays for the largest (90x30) */
static unsigned char tw, th;
#define TW tw
#define TH th
#define NL (TH - 2)                     /* lines of the list */
#define MAXW (90 - 2)
#define MAXNL (30 - 4 - 2)
#define MAXN 200                        /* entries kept */
#define NAMEW 31                        /* a name's characters */
#define SIZEW (TW >= 40 ? 9 : 7)        /* the size column */

struct entry {
  char name[NAMEW + 1];
  unsigned char dir;
  unsigned long size;
};

EK_EVENTHANDLER(files_eventhandler, ev, data);
EK_PROCESS(p, "Files", EK_PRIO_NORMAL, files_eventhandler, NULL, NULL);
static ek_id_t id = EK_ID_NONE;

static struct ctk_window window;
/* (their columns set at start: closer on a 40-column screen) */
static struct ctk_button openbutton = {CTK_BUTTON(0, 0, 4, "Open")};
static struct ctk_button copybutton = {CTK_BUTTON(7, 0, 4, "Copy")};
static struct ctk_button pastebutton = {CTK_BUTTON(14, 0, 5, "Paste")};
static struct ctk_button renbutton = {CTK_BUTTON(22, 0, 3, "Ren")};
static struct ctk_button delbutton = {CTK_BUTTON(28, 0, 3, "Del")};
static struct ctk_button mkdirbutton = {CTK_BUTTON(34, 0, 3, "New")};
static char pathtext[MAXW];
static struct ctk_label pathlabel = {CTK_LABEL(0, 1, 1, 1, pathtext)};
static char rows[MAXNL][MAXW];
static struct ctk_label rowlabels[MAXNL];

/* the question for a name (copy, rename, new directory) or for deleting */
static struct ctk_window ask;
static char asktext[34];
static struct ctk_label asklabel = {CTK_LABEL(0, 0, 34, 1, asktext)};
static char answer[FILEDLG_NAMELEN + 1];
static struct ctk_textentry answerentry =
  {CTK_TEXTENTRY(0, 1, 26, 1, answer, FILEDLG_NAMELEN)};
static struct ctk_button okbutton = {CTK_BUTTON(0, 3, 2, "OK")};
static struct ctk_button copy2button = {CTK_BUTTON(8, 3, 4, "Copy")};
static struct ctk_button cancelbutton = {CTK_BUTTON(26, 3, 6, "Cancel")};
/* 'r' rename, 'm' new folder, 'd' delete, 'p' paste under another name,
   'D' a drop (Move, Copy), 'M' the menu of the right button, or 0 */
static unsigned char asking;

/* the menu of the right button */
static struct ctk_button m_new = {CTK_BUTTON(0, 0, 10, "New folder")};
static struct ctk_button m_copy = {CTK_BUTTON(0, 1, 10, "Copy")};
static struct ctk_button m_cut = {CTK_BUTTON(0, 2, 10, "Cut")};
static struct ctk_button m_paste = {CTK_BUTTON(0, 3, 10, "Paste")};
static struct ctk_button m_ren = {CTK_BUTTON(0, 4, 10, "Rename")};
static struct ctk_button m_del = {CTK_BUTTON(0, 5, 10, "Delete")};
static struct ctk_button m_cancel = {CTK_BUTTON(0, 6, 10, "Cancel")};

/* the clipboard: a path copied or cut, pasted into the directory shown */
static char clip[FILEDLG_PATHLEN + 1];
static unsigned char clipcut;
/* a drag with the mouse: the entry pressed on, and the folder dropped on */
static unsigned char down = 0xff, downr = 0xff, downwassel, dropi, buttons;

static char path[FILEDLG_PATHLEN + 1];  /* the directory shown */
static struct entry __far *ents;        /* the entries, in far memory */
static unsigned char order[MAXN];       /* their order on the screen */
static unsigned char nents, sel, top;
/* the directories, first in the list, then a line, then the files: top
   counts rows of the list with that line */
static unsigned char ndirs, sep;
#define VPOS(i) ((i) + (sep && (i) >= ndirs))
static char *message;                   /* shown once instead of the path */
static char buf[256];                   /* copies go through it */

/*---------------------------------------------------------------------------*/
static void
far_name(char *d, unsigned char i)
{
  struct entry __far *e = &ents[order[i]];
  unsigned char k;
  for(k = 0; k <= NAMEW && (d[k] = e->name[k]) != 0; ++k) {
  }
}
/* the full path of entry i, or of a name, in d */
static void
full(char *d, const char *name)
{
  strcpy(d, path);
  if(d[strlen(d) - 1] != '/') {
    strcat(d, "/");
  }
  strncat(d, name, FILEDLG_PATHLEN - strlen(d));
}
static void
sel_path(char *d)
{
  char n[NAMEW + 1];
  far_name(n, sel);
  full(d, n);
}
/* directories first, then by name */
static int
before(unsigned char a, unsigned char b)
{
  struct entry __far *x = &ents[a];
  struct entry __far *y = &ents[b];
  unsigned char k;
  if(x->dir != y->dir) {
    return x->dir > y->dir;
  }
  for(k = 0; k < NAMEW && x->name[k] == y->name[k] && x->name[k]; ++k) {
  }
  return (unsigned char)x->name[k] < (unsigned char)y->name[k];
}

static void
read_dir(void)
{
  DIR *d;
  struct dirent *e;
  struct stat st;
  unsigned char i, j, t;
  char full_[FILEDLG_PATHLEN + NAMEW + 2];

  nents = sel = top = ndirs = sep = 0;
  d = opendir(path);
  if(d == NULL) {
    message = "Cannot read the directory";
    return;
  }
  while((e = readdir(d)) != NULL && nents < MAXN) {
    struct entry __far *n = &ents[nents];
    if(strcmp(e->d_name, ".") == 0 ||
       (strcmp(e->d_name, "..") == 0 && strcmp(path, "/") == 0)) {
      continue;
    }
    for(i = 0; i < NAMEW && e->d_name[i]; ++i) {
      n->name[i] = e->d_name[i];
    }
    n->name[i] = 0;
    full(full_, e->d_name);
    n->dir = stat(full_, &st) == 0 && S_ISDIR(st.st_mode);
    n->size = n->dir ? 0 : st.st_size;
    order[nents] = nents;
    ++nents;
  }
  closedir(d);
  for(i = 1; i < nents; ++i) {          /* insertion sort of the order */
    for(j = i; j > 0 && before(order[j], order[j - 1]); --j) {
      t = order[j];
      order[j] = order[j - 1];
      order[j - 1] = t;
    }
  }
  for(ndirs = 0; ndirs < nents && ents[order[ndirs]].dir; ++ndirs) {
  }
  sep = ndirs > 0 && ndirs < nents;
}

/*---------------------------------------------------------------------------*/
/* The window */
static void
put_size(char *o, unsigned long v)
{
  char d[10];
  unsigned char k = 0;
  do {
    d[k++] = '0' + v % 10;
    v /= 10;
  } while(v && k < SIZEW);
  while(k) {
    *o++ = d[--k];
  }
}
static void
show(void)
{
  char line[MAXW];
  unsigned char r, k, n;
  /* the path, or a message for once */
  memset(line, ' ', TW);
  {
    const char *s = message != NULL ? message : path;
    n = strlen(s);
    if(n > TW) {                        /* the end of a long path */
      s += n - TW;
      n = TW;
    }
    memcpy(line, s, n);
  }
  message = NULL;
  if(memcmp(line, pathtext, TW) != 0) {
    memcpy(pathtext, line, TW);
    CTK_WIDGET_REDRAW(&pathlabel);
  }
  if(VPOS(sel) < top) {
    top = sel == 0 ? 0 : VPOS(sel);
  } else if(VPOS(sel) >= top + NL) {
    top = VPOS(sel) - NL + 1;
  }
  for(r = 0; r < NL; ++r) {
    unsigned char v = top + r, i = v - (sep && v > ndirs);
    memset(line, ' ', TW);
    if(sep && v == ndirs) {             /* between directories and files */
      memset(line + 1, '-', TW - 2);
    } else if(i < nents) {
      struct entry __far *e = &ents[order[i]];
      unsigned char w = TW - SIZEW - 4;
      /* a directory: the folder sign of the desktop's fonts (127) */
      if(e->dir) {
        line[1] = 127;
      }
      for(k = 0; k < w && e->name[k]; ++k) {
        line[3 + k] = e->name[k];
      }
      if(e->dir) {
        line[3 + k] = '/';
      } else {
        char s[10];
        memset(s, ' ', sizeof(s));
        put_size(s, e->size);
        /* right-aligned in the last column */
        for(n = 0; n < SIZEW && s[n] != ' '; ++n) {
        }
        memcpy(line + TW - 1 - n, s, n);
      }
      if(i == sel) {
        for(k = 0; k < TW; ++k) {
          line[k] |= 0x80;
        }
      }
    }
    if(memcmp(line, rows[r], TW) != 0) {
      memcpy(rows[r], line, TW);
      CTK_WIDGET_REDRAW(&rowlabels[r]);
    }
  }
}
static void
choose(int n)
{
  if(nents == 0) {
    return;
  }
  if(n < 0) {
    n = 0;
  } else if(n >= nents) {
    n = nents - 1;
  }
  sel = n;
  show();
}

/*---------------------------------------------------------------------------*/
/* The operations */

static void
enter(const char *name)
{
  if(strcmp(name, "..") == 0) {
    char *s = strrchr(path, '/');
    if(s == path) {
      path[1] = 0;
    } else if(s != NULL) {
      *s = 0;
    }
  } else {
    char p2[FILEDLG_PATHLEN + 1];
    full(p2, name);
    strcpy(path, p2);
  }
  read_dir();
  show();
}
static void
open_sel(void)
{
  char n[NAMEW + 1], p2[FILEDLG_PATHLEN + 1];
  if(nents == 0) {
    return;
  }
  far_name(n, sel);
  if(ents[order[sel]].dir) {
    enter(n);
    return;
  }
  if(loader_arch_running("edit.prg")) {
    message = "The editor is open: close it first";
  } else {
    full(p2, n);
    LOADER_LOAD("edit.prg", p2);
  }
  show();
}
static unsigned char
copy_file(const char *from, const char *to)
{
  int in, out, k;
  struct stat st;
  in = open(from, O_RDONLY);
  if(in < 0) {
    return 0;
  }
  out = open(to, O_WRONLY | O_CREAT | O_TRUNC, 0644);
  if(out < 0) {
    close(in);
    return 0;
  }
  while((k = read(in, buf, sizeof(buf))) > 0) {
    if(write(out, buf, k) != k) {
      k = -1;
      break;
    }
  }
  close(in);
  close(out);
  if(k < 0) {
    unlink(to);
    return 0;
  }
  if(stat(from, &st) == 0) {
    chmod(to, st.st_mode & 07777);
  }
  return 1;
}
/* from to to: moved (renamed, or copied then deleted on another disk) or
   copied; the message */
static char *
put(const char *from, const char *to, unsigned char move)
{
  struct stat st;
  if(stat(to, &st) == 0) {
    return "That name is already there";
  }
  if(move) {
    if(rename(from, to) == 0) {
      return "Moved";
    }
    if(stat(from, &st) == 0 && S_ISDIR(st.st_mode)) {
      return "Cannot move it";          /* a directory to another disk */
    }
    if(!copy_file(from, to)) {
      return "Cannot move it";
    }
    unlink(from);
    return "Moved";
  }
  if(stat(from, &st) == 0 && S_ISDIR(st.st_mode)) {
    return "Folders are not copied";
  }
  return copy_file(from, to) ? "Copied" : "Cannot copy";
}
/* the last part of a path */
static const char *
base(const char *p)
{
  const char *s = strrchr(p, '/');
  return s != NULL ? s + 1 : p;
}
/* the clipboard into the directory shown, under its name or another */
static void
paste_as(const char *name)
{
  char to[FILEDLG_PATHLEN + NAMEW + 2];
  full(to, name);
  message = put(clip, to, clipcut);
  if(clipcut && message[0] == 'M') {
    clip[0] = 0;                        /* a cut is pasted once */
  }
}
static void question(unsigned char what);
static void
paste(void)
{
  char to[FILEDLG_PATHLEN + NAMEW + 2];
  struct stat st;
  if(clip[0] == 0) {
    message = "Nothing copied";
    return;
  }
  full(to, base(clip));
  if(stat(to, &st) == 0) {
    question('p');                      /* the same name: ask another */
    return;
  }
  paste_as(base(clip));
}
static void
reread(void)
{
  char *m = message;
  unsigned char s = sel;
  read_dir();
  message = m;
  sel = s < nents ? s : (nents ? nents - 1 : 0);
}

/* the answer to the question, then the list read again */
static void
act(unsigned char how)
{
  char from[FILEDLG_PATHLEN + 1], to[FILEDLG_PATHLEN + NAMEW + 2];
  char n[NAMEW + 1];
  if(nents > 0) {
    far_name(n, sel);
    sel_path(from);
  }
  if(asking == 'p') {
    if(answer[0] != 0) {
      paste_as(answer);
    }
    reread();
    return;
  }
  if(asking == 'D') {                   /* how: 1 move, 2 copy */
    char d[NAMEW + 1];
    far_name(d, dropi);
    full(to, d);
    strcat(to, "/");
    strcat(to, n);
    message = put(from, to, how == 1);
    reread();
    return;
  }
  if(asking != 'd') {
    if(answer[0] == 0) {
      return;
    }
    if(answer[0] == '/') {
      strcpy(to, answer);
    } else {
      full(to, answer);
    }
  }
  switch(asking) {
  case 'r':
    message = rename(from, to) == 0 ? "Renamed" : "Cannot rename";
    break;
  case 'm':
    message = mkdir(to, 0755) == 0 ? "Folder made" : "Cannot make it";
    break;
  case 'd':
    if(ents[order[sel]].dir) {
      message = rmdir(from) == 0 ? "Deleted" : "Cannot delete (not empty?)";
    } else {
      message = unlink(from) == 0 ? "Deleted" : "Cannot delete";
    }
    break;
  }
  reread();
}
static void
question(unsigned char what)
{
  char n[NAMEW + 1];
  unsigned char k;
  if(what != 'm' && what != 'p' &&
     (nents == 0 || strcmp((far_name(n, sel), n), "..") == 0)) {
    return;
  }
  asking = what;
  ctk_dialog_new(&ask, 34, 4);
  memset(asktext, ' ', sizeof(asktext));
  {
    const char *q = what == 'p' ? "There already; paste as:" :
                    what == 'r' ? "New name:" :
                    what == 'm' ? "New folder:" :
                    what == 'D' ? "Move or copy " : "Delete ";
    memcpy(asktext, q, strlen(q));
    if(what == 'D') {                   /* "Move or copy NAME to DIR?" */
      char d[NAMEW + 1];
      unsigned char at = 13;
      far_name(d, dropi);
      for(k = 0; n[k] && at < sizeof(asktext) - 1; ++k) {
        asktext[at++] = n[k];
      }
      for(k = 0; " to "[k] && at < sizeof(asktext) - 1; ++k) {
        asktext[at++] = " to "[k];
      }
      for(k = 0; d[k] && at < sizeof(asktext) - 2; ++k) {
        asktext[at++] = d[k];
      }
      asktext[at] = '?';
    } else if(what == 'd') {
      k = strlen(n);
      if(k > sizeof(asktext) - 8) {
        k = sizeof(asktext) - 8;
      }
      memcpy(asktext + 7, n, k);
      asktext[7 + k] = '?';
    }
  }
  CTK_WIDGET_ADD(&ask, &asklabel);
  if(what != 'd' && what != 'D') {
    /* a new name starts from the old one */
    strcpy(answer, what == 'r' ? n : what == 'p' ? base(clip) : "");
    answerentry.xpos = strlen(answer);
    answerentry.state = CTK_TEXTENTRY_EDIT;
    CTK_WIDGET_ADD(&ask, &answerentry);
    CTK_WIDGET_FOCUS(&ask, &answerentry);
  }
  CTK_BUTTON_NEW(&okbutton, 0, 3, what == 'd' ? 6 : what == 'D' ? 4 : 2,
                 what == 'd' ? "Delete" : what == 'D' ? "Move" : "OK");
  CTK_WIDGET_ADD(&ask, &okbutton);
  if(what == 'D') {
    CTK_WIDGET_ADD(&ask, &copy2button);
  }
  CTK_WIDGET_ADD(&ask, &cancelbutton);
  if(what == 'd') {
    CTK_WIDGET_FOCUS(&ask, &cancelbutton);
  } else if(what == 'D') {
    /* ready on what Windows does: Move on the same disk, Copy on another
       (the original stays); Enter takes it */
    char from[FILEDLG_PATHLEN + 1], d[NAMEW + 1], to[FILEDLG_PATHLEN + 1];
    struct stat a, b;
    sel_path(from);
    far_name(d, dropi);
    full(to, d);
    CTK_WIDGET_FOCUS(&ask, stat(from, &a) == 0 && stat(to, &b) == 0 &&
                     a.st_dev != b.st_dev ? &copy2button : &okbutton);
  }
  ctk_dialog_open(&ask);
}
static void
answered(unsigned char yes)
{
  ctk_dialog_close();
  if(yes) {
    act(yes);
  }
  asking = 0;
  show();
}
/* copy or cut: the entry chosen into the clipboard */
static void
to_clip(unsigned char cut)
{
  char n[NAMEW + 1];
  if(nents == 0 || strcmp((far_name(n, sel), n), "..") == 0) {
    return;
  }
  sel_path(clip);
  clipcut = cut;
  message = cut ? "Cut: Paste moves it" : "Copied: Paste puts a copy";
  show();
}
/* the menu of the right button */
static void
menu(void)
{
  asking = 'M';
  ctk_dialog_new(&ask, 12, 7);
  CTK_WIDGET_ADD(&ask, &m_new);
  CTK_WIDGET_ADD(&ask, &m_copy);
  CTK_WIDGET_ADD(&ask, &m_cut);
  CTK_WIDGET_ADD(&ask, &m_paste);
  CTK_WIDGET_ADD(&ask, &m_ren);
  CTK_WIDGET_ADD(&ask, &m_del);
  CTK_WIDGET_ADD(&ask, &m_cancel);
  CTK_WIDGET_FOCUS(&ask, &m_new);
  {
    /* by the pointer, as long as it fits on the screen (CTK centres a
       dialog) */
    unsigned char x = ctk_mouse_xtoc(ctk_mouse_x());
    unsigned char y = ctk_mouse_ytoc(ctk_mouse_y());
    unsigned char w = ctk_draw_width(), h = ctk_draw_height();
    if(x + 12 + 2 > w) {
      x = w - 12 - 2;
    }
    if(y + 7 + 4 > h) {
      y = h - 7 - 4;
    }
    ask.x = x;
    ask.y = y;
  }
  ctk_dialog_open(&ask);
}
static void
menu_chosen(ek_data_t w)
{
  ctk_dialog_close();
  asking = 0;
  if(w == (ek_data_t)&m_new) {
    question('m');
  } else if(w == (ek_data_t)&m_copy) {
    to_clip(0);
  } else if(w == (ek_data_t)&m_cut) {
    to_clip(1);
  } else if(w == (ek_data_t)&m_paste) {
    paste();
    if(!asking) {
      reread();
    }
  } else if(w == (ek_data_t)&m_ren) {
    question('r');
  } else if(w == (ek_data_t)&m_del) {
    question('d');
  }
  if(!asking) {
    show();
  }
}

static void
key(ctk_arch_key_t c)
{
  unsigned char i;
  char n[NAMEW + 1];
  switch(c) {
  case CH_CURS_UP: choose(sel - 1); return;
  case CH_CURS_DOWN: choose(sel + 1); return;
  case CH_PGUP: choose(sel - (NL - 1)); return;
  case CH_PGDN: choose(sel + (NL - 1)); return;
  case CH_HOME: choose(0); return;
  case CH_END: choose(nents - 1); return;
  case CH_ENTER: open_sel(); return;
  case CH_DEL: enter(".."); return;
  case CH_DELFWD: question('d'); return;
  case 0x03: to_clip(0); return;        /* Ctrl-C */
  case 0x18: to_clip(1); return;        /* Ctrl-X */
  case 0x16:                            /* Ctrl-V */
    paste();
    if(!asking) {
      reread();
      show();
    }
    return;
  case 0x12: question('r'); return;     /* Ctrl-R */
  case 0x0e: question('m'); return;     /* Ctrl-N */
  default:
    if(ctk_arch_isprint(c)) {
      /* the next name starting with that letter */
      for(i = 1; i <= nents; ++i) {
        unsigned char j = (sel + i) % nents;
        far_name(n, j);
        if((n[0] | 0x20) == (c | 0x20)) {
          choose(j);
          return;
        }
      }
    }
  }
}

/* the entry under the pointer, or 0xff */
static unsigned char
row_at(void)
{
  int r = (int)ctk_mouse_ytoc(ctk_mouse_y()) - (window.y + 2) - 2;
  int x = (int)ctk_mouse_xtoc(ctk_mouse_x()) - (window.x + 1);
  unsigned char v, i;
  if(r < 0 || r >= NL || x < 0 || x >= TW) {
    return 0xff;
  }
  v = top + r;
  i = v - (sep && v > ndirs);
  if((sep && v == ndirs) || i >= nents) {
    return 0xff;                        /* the line, or below the list */
  }
  return i;
}
/* the buttons now (CTK says when they change): a press chooses; the
   release on the same entry opens it if it was chosen already (a second
   click), on a folder asks to move or copy the entry there (a drag). The
   right button as on Windows: released where it was pressed, the menu;
   dragged onto a folder, the same question as a drag */
static void
pointer(unsigned char b)
{
  unsigned char i = row_at(), was = buttons, d;
  char n[NAMEW + 1];
  buttons = b;
  if((b & 2) && !(was & 2)) {           /* the right button down */
    downr = i;
    if(i != 0xff) {
      choose(i);
    }
    return;
  }
  if(!(b & 2) && (was & 2)) {           /* and up */
    d = downr;
    downr = 0xff;
    if(i == d) {
      menu();
    } else if(d != 0xff && i != 0xff && ents[order[i]].dir &&
              strcmp((far_name(n, d), n), "..") != 0) {
      sel = d;
      dropi = i;
      question('D');
    }
    return;
  }
  if((b & 1) && !(was & 1)) {
    down = i;
    downwassel = i == sel;
    if(i != 0xff && i != sel) {
      choose(i);
    }
  } else if(!(b & 1) && (was & 1) && down != 0xff) {
    if(i == down) {
      if(downwassel) {
        open_sel();
      }
    } else if(i != 0xff && ents[order[i]].dir &&
              strcmp((far_name(n, down), n), "..") != 0) {
      sel = down;
      dropi = i;
      question('D');
    }
    down = 0xff;
  }
}

static void
files_quit(void)
{
  if(ents != NULL) {
    fmemfree(ents);
    ents = NULL;
  }
  ek_exit();
  id = EK_ID_NONE;
  LOADER_UNLOAD();
}

EK_EVENTHANDLER(files_eventhandler, ev, data)
{
  unsigned char r;
  if(asking == 'M') {
    if(ev == ctk_signal_widget_activate) {
      menu_chosen(data);
    } else if(ev == ctk_signal_keypress &&
              (ctk_arch_key_t)(unsigned short)data == CH_ESC) {
      menu_chosen(NULL);
    }
    return;
  }
  if(asking) {
    if(ev == ctk_signal_widget_activate) {
      if(data == (ek_data_t)&cancelbutton) {
        answered(0);
      } else if(data == (ek_data_t)&copy2button) {
        answered(2);
      } else if(data == (ek_data_t)&okbutton || data == (ek_data_t)&answerentry) {
        answered(1);
      }
    } else if(ev == ctk_signal_keypress &&
              (ctk_arch_key_t)(unsigned short)data == CH_ESC) {
      answered(0);
    } else if(ev == ctk_signal_keypress &&
              (ctk_arch_key_t)(unsigned short)data == CH_ENTER) {
      /* Enter deletes and moves only from the button */
      answered(asking != 'd' && asking != 'D');
    }
    return;
  }
  if(ev == EK_EVENT_INIT) {
    ctk_window_new(&window, TW, TH, "Files");
    CTK_WIDGET_ADD(&window, &openbutton);
    CTK_WIDGET_ADD(&window, &copybutton);
    CTK_WIDGET_ADD(&window, &pastebutton);
    CTK_WIDGET_ADD(&window, &renbutton);
    CTK_WIDGET_ADD(&window, &delbutton);
    CTK_WIDGET_ADD(&window, &mkdirbutton);
    CTK_WIDGET_ADD(&window, &pathlabel);
    memset(pathtext, ' ', sizeof(pathtext));
    for(r = 0; r < NL; ++r) {
      CTK_LABEL_NEW(&rowlabels[r], 0, r + 2, TW, 1, rows[r]);
      CTK_WIDGET_ADD(&window, &rowlabels[r]);
    }
    memset(rows, ' ', sizeof(rows));
    read_dir();
    show();
    ctk_window_open(&window);
  } else if(ev == ctk_signal_keypress) {
    key((ctk_arch_key_t)(unsigned short)data);
  } else if(ev == ctk_signal_pointer_button) {
    pointer((unsigned char)(unsigned short)data);
  } else if(ev == ctk_signal_widget_activate) {
    CTK_WIDGET_FOCUS(&window, NULL);    /* the keys go back to the list */
    if(data == (ek_data_t)&openbutton) {
      open_sel();
    } else if(data == (ek_data_t)&copybutton) {
      to_clip(0);
    } else if(data == (ek_data_t)&pastebutton) {
      paste();
      if(!asking) {
        reread();
        show();
      }
    } else if(data == (ek_data_t)&renbutton) {
      question('r');
    } else if(data == (ek_data_t)&delbutton) {
      question('d');
    } else if(data == (ek_data_t)&mkdirbutton) {
      question('m');
    }
  } else if(ev == ctk_signal_window_close && data == (ek_data_t)&window) {
    files_quit();
  } else if(ev == EK_EVENT_REQUEST_EXIT) {
    ctk_window_close(&window);
    files_quit();
  }
}

/* arg: the directory to show, or the current one */
LOADER_INIT_FUNC(files_init, arg)
{
  if(id == EK_ID_NONE) {
    tw = ctk_draw_width() - 2;
    th = ctk_draw_height() - 4;
    pathlabel.w = TW;
    if(TW < 40) {                       /* buttons side by side */
      copybutton.x = 6;
      pastebutton.x = 12;
      renbutton.x = 19;
      delbutton.x = 24;
      mkdirbutton.x = 29;
    }
    ents = fmemalloc((unsigned long)MAXN * sizeof(struct entry));
    if(ents == NULL) {
      LOADER_UNLOAD();                  /* no memory: no window */
    } else {
      if(arg != NULL) {
        strncpy(path, arg, FILEDLG_PATHLEN);
        path[FILEDLG_PATHLEN] = 0;
      } else if(getcwd(path, sizeof(path)) == NULL) {
        strcpy(path, "/");
      }
      id = ek_start(&p);
    }
  }
  arg_free(arg);
}
