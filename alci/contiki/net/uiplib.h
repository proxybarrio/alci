#ifndef __UIPLIB_H__
#define __UIPLIB_H__
#include "uip.h"
/* 1 and the address in addr if str is a dotted IP address, else 0 */
unsigned char uiplib_ipaddrconv(char *str, unsigned char *addr);
#endif
