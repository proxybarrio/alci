#ifndef SNTP_H
#define SNTP_H

#define SNTP_MAX_SERVERS	4	/* three with -t, and the local network's */

extern char sntp_timer_active;
extern int sntp_nservers;
extern int sntp_fd;

void sntp_start(ipaddr_t ntp);
void sntp_timer(void);
void sntp_add_server(ipaddr_t ip);
void sntp_done(void);
int sntp_clock_old(void);
void sntp_wait(int fd);

#endif
