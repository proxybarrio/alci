/*
 * net-elks.c: the events of Contiki's network applications on the ELKS
 * network, allocated once by the desktop (a program loaded again would
 * take new ones each time). The rest, name lookup and address parsing,
 * is in resolv-elks.c, part of the web browser program.
 */
#include "ek.h"
#include "net/tcpip.h"
#include "net/resolv.h"

ek_event_t tcpip_event, resolv_event_found;

void
net_init(void)
{
  tcpip_event = ek_alloc_event();
  resolv_event_found = ek_alloc_event();
}
