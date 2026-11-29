/* resolv.h for Alci: names are resolved by ELKS (in_gethostbyname), at once. */
#ifndef __RESOLV_H__
#define __RESOLV_H__
#include "ek.h"
#include "uip.h"
extern ek_event_t resolv_event_found;
u16_t *resolv_lookup(char *name);
void resolv_query(char *name);
#endif
