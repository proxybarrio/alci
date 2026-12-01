/*
 * SNTP client (RFC 4330): sets the system clock in UTC once the network
 * is configured. Servers are tried in order: those given with -t, then the
 * local network's: the NTP server given by DHCP (option 42), else the
 * gateway. Each server gets SNTP_TRIES requests SNTP_TIMEOUT apart; each
 * silent one is reported, the first valid answer sets the clock and the
 * client stops. Uses the internal UDP of ktcp (see udp.c).
 *
 * ktcp -b with a clock older than the build: the parent waits (sntp_wait)
 * until the child has set the time or given up (sntp_done closes the
 * pipe), so the boot asks for the date only when the network could not
 * give it. Enter skips the wait.
 */
#include <stdio.h>
#include <unistd.h>
#include <fcntl.h>
#include <string.h>
#include <sys/time.h>
#include <arpa/inet.h>
#include "config.h"
#include "ip.h"
#include "udp.h"
#include "timer.h"
#include "netconf.h"
#include "sntp.h"

#ifndef BUILD_TIME
#define BUILD_TIME	0L
#endif

#define NTP_PORT	123
#define SNTP_PORT	1123		/* local port */
#define SNTP_LEN	48
#define SNTP_TIMEOUT	(2 << 4)	/* 2 s in 1/16 s units */
#define SNTP_TRIES	2
#define SNTP_MAXJUMP	1000L		/* report corrections above this (s) */
#define NTP_UNIX	2208988800UL	/* 1900 to 1970 in seconds */
#define SNTP_WAIT	30		/* longest wait at boot (s) */

char sntp_timer_active;
ipaddr_t sntp_servers[SNTP_MAX_SERVERS];
int sntp_nservers;
int sntp_fd = -1;			/* pipe to the waiting parent */

static int sntp_cur;			/* server index */
static int sntp_tries;
static timeq_t sntp_sent;		/* when the request left */
static __u32 sntp_nonce;		/* our transmit timestamp, echoed back */

static void sntp_send(void)
{
    __u32 pkt[SNTP_LEN / 4];

    memset(pkt, 0, SNTP_LEN);
    pkt[0] = htonl(0x23000000UL);	/* LI 0, version 4, mode 3 (client) */
    sntp_nonce = (Now << 16) ^ (__u32)local_ip ^ sntp_tries;
    pkt[10] = htonl(sntp_nonce);	/* transmit timestamp, seconds */
    sntp_sent = Now;
    udp_send(sntp_servers[sntp_cur], NTP_PORT, SNTP_PORT,
	(unsigned char *)pkt, SNTP_LEN, local_ip);
    sntp_timer_active = 1;
}

/* time set or given up: let the waiting parent go */
void sntp_done(void)
{
    if (sntp_fd >= 0) {
	close(sntp_fd);
	sntp_fd = -1;
    }
}

static void sntp_stop(void)
{
    sntp_timer_active = 0;
    udp_unregister(SNTP_PORT);
    sntp_done();
}

/* clock older than the build: worth waiting for the network time */
int sntp_clock_old(void)
{
    struct timeval tv;

    gettimeofday(&tv, NULL);
    return tv.tv_sec < BUILD_TIME;
}

/*
 * parent of ktcp -b: wait for the child, at most SNTP_WAIT s or until Enter.
 * ELKS pipes have no select, so the pipe is polled without blocking: -1
 * while the child holds it, 0 once the child has closed it.
 */
void sntp_wait(int fd)
{
    fd_set fds;
    struct timeval tv;
    char buf[16];
    int n = SNTP_WAIT * 4;

    printf("ktcp: waiting for network time (Enter skips)\n");
    fcntl(fd, F_SETFL, O_NONBLOCK);
    do {
	FD_ZERO(&fds);
	FD_SET(0, &fds);
	tv.tv_sec = 0;
	tv.tv_usec = 250000L;
	if (select(1, &fds, NULL, NULL, &tv) > 0) {
	    read(0, buf, sizeof(buf));	/* eat the line, it is not a date */
	    break;
	}
    } while (read(fd, buf, 1) < 0 && --n);
}

static void sntp_input(struct iphdr_s *iph, __u16 src_port, unsigned char *data, int len)
{
    __u32 *pkt = (__u32 *)data;
    unsigned long secs, frac;
    unsigned char b0, stratum;
    struct timeval tv, old;
    long diff;

    if (!sntp_timer_active || src_port != NTP_PORT || len < SNTP_LEN ||
	iph->saddr != sntp_servers[sntp_cur])
	return;
    b0 = data[0];
    stratum = data[1];
    if ((b0 & 7) != 4 || (b0 >> 6) == 3 ||	/* server mode, clock in sync */
	stratum == 0 || stratum > 15 ||
	ntohl(pkt[6]) != sntp_nonce || pkt[7] != 0)	/* our request */
	return;
    secs = ntohl(pkt[10]);			/* server transmit timestamp */
    frac = ntohl(pkt[11]);
    if (secs < NTP_UNIX + BUILD_TIME) {
	printf("sntp: %s: time too old\n", in_ntoa(iph->saddr));
	return;
    }
    tv.tv_sec = secs - NTP_UNIX;
    /* fraction to microseconds, plus half the round trip (60 ms units) */
    tv.tv_usec = (long)(((frac >> 16) * 15625UL) >> 10) +
	(long)(get_time() - sntp_sent) * 30000L;
    while (tv.tv_usec >= 1000000L) {
	tv.tv_usec -= 1000000L;
	tv.tv_sec++;
    }
    gettimeofday(&old, NULL);
    diff = tv.tv_sec - old.tv_sec;
    if (settimeofday(&tv, NULL) < 0) {
	printf("sntp: can't set time\n");
    } else {
	printf("sntp: time from %s", in_ntoa(iph->saddr));
	if (old.tv_sec >= BUILD_TIME && (diff > SNTP_MAXJUMP || diff < -SNTP_MAXJUMP))
	    printf(", corrected by %ld s", diff);
	printf("\n");
    }
    sntp_stop();
}

/*
 * start once the network is configured (static address, or DHCP bound);
 * ntp is the server given by DHCP, or 0. The local network's server goes
 * after the -t list, and is asked only when there is a list or DHCP gave one.
 */
void sntp_start(ipaddr_t ntp)
{
    if (sntp_nservers || ntp) {
	sntp_add_server(ntp ? ntp : gateway_ip);
	if (udp_register(SNTP_PORT, sntp_input)) {
	    sntp_cur = 0;
	    sntp_tries = 0;
	    sntp_send();
	    return;
	}
    }
    sntp_done();
}

void sntp_timer(void)
{
    if (!TIME_GEQ(Now, sntp_sent + SNTP_TIMEOUT))
	return;
    if (++sntp_tries >= SNTP_TRIES) {
	sntp_tries = 0;
	printf("sntp: no answer from %s\n", in_ntoa(sntp_servers[sntp_cur]));
	if (++sntp_cur >= sntp_nservers) {
	    printf("sntp: no time server answered, clock not set\n");
	    sntp_stop();
	    return;
	}
    }
    sntp_send();
}

/* add a server at the end of the list, once */
void sntp_add_server(ipaddr_t ip)
{
    int i;

    for (i = 0; i < sntp_nservers; i++)
	if (sntp_servers[i] == ip)
	    return;
    if (ip && sntp_nservers < SNTP_MAX_SERVERS)
	sntp_servers[sntp_nservers++] = ip;
}
