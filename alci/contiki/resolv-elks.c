/*
 * resolv-elks.c: what Contiki's network applications need from uIP for
 * names and addresses, on the ELKS network (ktcp and sockets) instead:
 * name lookup (in_gethostbyname, which answers at once) and dotted address
 * parsing. The events are the desktop's (net-elks.c).
 */
#include <string.h>
#include <stdlib.h>
#include <arpa/inet.h>
#include "ek.h"
#include "net/tcpip.h"
#include "net/resolv.h"
#include "net/uiplib.h"

static char lastname[40];
static u16_t lastaddr[2];

unsigned char
uiplib_ipaddrconv(char *str, unsigned char *addr)
{
  unsigned char i, n;
  unsigned int v;

  for(i = 0; i < 4; ++i) {
    v = 0;
    n = 0;
    while(*str >= '0' && *str <= '9') {
      v = v * 10 + (*str++ - '0');
      ++n;
    }
    if(n == 0 || v > 255 || (i < 3 && *str++ != '.')) {
      return 0;
    }
    addr[i] = v;
  }
  return *str == 0 || *str == '/' || *str == ':';
}

u16_t *
resolv_lookup(char *host)
{
  static char name[40];
  ipaddr_t a;
  char *p;

  /* the host part of a URL may end with ":port" */
  strncpy(name, host, sizeof(name) - 1);
  name[sizeof(name) - 1] = 0;
  p = strchr(name, ':');
  if(p != NULL) {
    *p = 0;
  }

  if(strcmp(name, lastname) == 0) {
    return lastaddr;
  }
  a = in_gethostbyname(name);
  if(a == 0) {
    return NULL;
  }
  strncpy(lastname, name, sizeof(lastname) - 1);
  memcpy(lastaddr, &a, 4);
  return lastaddr;
}

void
resolv_query(char *name)
{
  /* resolv_lookup already asked ELKS: tell the application, which looks
     the name up again and reports it unknown */
  ek_post(EK_PROC_ID(EK_CURRENT()), resolv_event_found, name);
}
