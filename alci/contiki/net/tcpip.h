/* tcpip.h for Alci: the event a network application gets when its socket
 * has data (watch_fd), see net-elks.c. */
#ifndef __TCPIP_H__
#define __TCPIP_H__
#include "ek.h"
#include "uip.h"
extern ek_event_t tcpip_event;
void net_init(void);
#endif
