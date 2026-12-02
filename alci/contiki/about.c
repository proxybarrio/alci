/*
 * About Alci: what Alci is made of and whom it owes. Written for Alci in
 * place of Contiki's apps/about.c (Copyright (c) 2002-2003, Adam Dunkels,
 * BSD licence), whose dialog it follows; the full licence notices are in
 * /lib/ctk/CREDITS on the disks.
 */

#include <string.h>

#include "ek.h"
#include "ctk.h"
#include "ctk-draw.h"
#include "loader.h"
#include "arg.h"

#define W 36                            /* the dialog's width on 80 columns */

static const char *const lines[] = {
  "Alci: a small Unix for the",
  "PC XT (8088) and up",
  "",
  "Kernel and C library: ELKS, the",
  "  ELKS developers (GNU GPL)",
  "Desktop: Contiki 1.x and its CTK,",
  "  Adam Dunkels (BSD licence),",
  "  with its web browser",
  "Alci Write: ideas from geoWrite",
  "  for the C64 and PC/GEOS",
  "Fonts: GEOS fonts from FreeGEOS",
  "  (Apache 2.0); Alci Sans, Serif,",
  "  Mono from Liberation (OFL 1.1);",
  "  Schumacher Clean (c) 1989 Dale",
  "  Schumacher; 8x8 font by Daniel",
  "  Hepper (public domain)",
  "Packer: LZSA, Emmanuel Marty",
  "",
  "Licences: /lib/ctk/CREDITS",
};
#define NL (sizeof(lines) / sizeof(lines[0]))

static struct ctk_window dialog;
static struct ctk_label label[NL];
static struct ctk_button closebutton = {CTK_BUTTON(0, 0, 5, "Close")};

EK_EVENTHANDLER(about_eventhandler, ev, data);
EK_PROCESS(p, "About Alci", EK_PRIO_NORMAL, about_eventhandler, NULL, NULL);
static ek_id_t id = EK_ID_NONE;

LOADER_INIT_FUNC(about_init, arg)
{
  arg_free(arg);
  if(id == EK_ID_NONE) {
    id = ek_start(&p);
  }
}

static void
about_quit(void)
{
  ctk_dialog_close();
  ek_exit();
  id = EK_ID_NONE;
  LOADER_UNLOAD();
}

EK_EVENTHANDLER(about_eventhandler, ev, data)
{
  unsigned char w, h, i, n;
  EK_EVENTHANDLER_ARGS(ev, data);

  if(ev == EK_EVENT_INIT) {
    w = ctk_desktop_width(NULL) - 2;
    h = ctk_desktop_height(NULL) - 2;
    if(w > W) {
      w = W;
    }
    n = NL + 2 <= h ? NL : h - 2;       /* a small screen: the first lines */
    ctk_dialog_new(&dialog, w, n + 2);
    for(i = 0; i < n; ++i) {
      CTK_LABEL_NEW(&label[i], 0, i, w, 1, (char *)lines[i]);
      CTK_WIDGET_ADD(&dialog, &label[i]);
    }
    CTK_WIDGET_SET_XPOS(&closebutton, (w - 7) / 2);
    CTK_WIDGET_SET_YPOS(&closebutton, n + 1);
    CTK_WIDGET_ADD(&dialog, &closebutton);
    CTK_WIDGET_FOCUS(&dialog, &closebutton);
    ctk_dialog_open(&dialog);
  } else if(ev == EK_EVENT_REQUEST_EXIT) {
    about_quit();
  } else if(ev == ctk_signal_button_activate) {
    if(data == (ek_data_t)&closebutton) {
      about_quit();
    }
  }
}
