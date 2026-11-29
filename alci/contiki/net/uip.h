/* uip.h for Alci: Contiki's applications use uIP's types; on Alci the
 * network is ELKS's own (ktcp and sockets), see net-elks.c. */
#ifndef __UIP_H__
#define __UIP_H__
typedef unsigned char u8_t;
typedef unsigned short u16_t;
#ifndef HTONS
#define HTONS(n) ((u16_t)((((u16_t)(n)) << 8) | (((u16_t)(n)) >> 8)))
#endif
void uip_abort(void);                   /* the web client's connection */
#endif
