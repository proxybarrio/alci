/* Web browser settings for Alci: the page as wide as the screen allows
 * (GFX_SW columns less the window frame), as tall as fits under the
 * buttons, address and status rows. */
#ifndef __WWW_CONF_H__
#define __WWW_CONF_H__
#define WWW_CONF_WEBPAGE_WIDTH  (GFX_SW - 4)
#define WWW_CONF_WEBPAGE_HEIGHT (GFX_SH - 9)
#define WWW_CONF_HISTORY_SIZE 8
#define WWW_CONF_MAX_URLLEN 100
#define WWW_CONF_MAX_NUMPAGEWIDGETS 40
#define WWW_CONF_RENDERSTATE 1
#define WWW_CONF_FORMS       1
#define WWW_CONF_MAX_FORMACTIONLEN  60
#define WWW_CONF_MAX_FORMNAMELEN    20
#define WWW_CONF_MAX_INPUTNAMELEN   20
#define WWW_CONF_MAX_INPUTVALUELEN  (WWW_CONF_WEBPAGE_WIDTH - 1)
#define WWW_CONF_HOMEPAGE "http://10.0.2.2/"
#endif
