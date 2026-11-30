/* Web browser settings for Alci: the page as wide as the screen allows
 * (the screen's columns less the window frame), as tall as fits under the
 * buttons, address and status rows. Read from the screen when the browser
 * starts (patches/www-size.patch), so that one program serves every
 * screen; the arrays are sized for the largest, 90 by 30. */
#ifndef __WWW_CONF_H__
#define __WWW_CONF_H__
extern unsigned char www_w, www_h;
unsigned char ctk_draw_width(void), ctk_draw_height(void);     /* ctk-gfx.c */
#define WWW_CONF_WEBPAGE_WIDTH  www_w
#define WWW_CONF_WEBPAGE_HEIGHT www_h
#define WWW_CONF_WEBPAGE_MAXW   (90 - 4)
#define WWW_CONF_WEBPAGE_MAXH   (30 - 9)
#define WWW_CONF_SET_SIZE() \
  (www_w = ctk_draw_width() - 4, www_h = ctk_draw_height() - 9)
#define WWW_CONF_HISTORY_SIZE 8
#define WWW_CONF_MAX_URLLEN 100
#define WWW_CONF_MAX_NUMPAGEWIDGETS 40
#define WWW_CONF_RENDERSTATE 1
#define WWW_CONF_FORMS       1
#define WWW_CONF_MAX_FORMACTIONLEN  60
#define WWW_CONF_MAX_FORMNAMELEN    20
#define WWW_CONF_MAX_INPUTNAMELEN   20
#define WWW_CONF_MAX_INPUTVALUELEN  40      /* the text of a form field */
/* FrogFind: the web simplified for old computers, over HTTP */
#define WWW_CONF_HOMEPAGE "http://frogfind.com/"
/* https: pages through its reader (www.c; "reader=" in /etc/www.cfg) */
#define WWW_CONF_READER "http://frogfind.com/read.php?a="
#endif
