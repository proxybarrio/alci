/* The web browser in the desktop menu: its description and icon, with the
   name of the program for this text grid (Contiki's apps/www-dsc.c gives
   "www.prg"). Copyright (c) 2026, the Alci contributors. BSD 3-clause
   licence, the terms of Contiki 1.x. */
#include "dsc.h"

extern struct ctk_icon www_icon;

DSC(www_dsc, "The Contiki web browser", GFX_GEOM "/www.prg", www_init, &www_icon);

struct ctk_icon www_icon = {CTK_ICON("Web", NULL, NULL)};
