/*
 * Copyright (c) 2002, Adam Dunkels.
 * All rights reserved. 
 *
 * Redistribution and use in source and binary forms, with or without 
 * modification, are permitted provided that the following conditions 
 * are met: 
 * 1. Redistributions of source code must retain the above copyright 
 *    notice, this list of conditions and the following disclaimer. 
 * 2. Redistributions in binary form must reproduce the above
 *    copyright notice, this list of conditions and the following
 *    disclaimer in the documentation and/or other materials provided
 *    with the distribution. 
 * 3. The name of the author may not be used to endorse or promote
 *    products derived from this software without specific prior
 *    written permission.  
 *
 * THIS SOFTWARE IS PROVIDED BY THE AUTHOR ``AS IS'' AND ANY EXPRESS
 * OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED
 * WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE
 * ARE DISCLAIMED.  IN NO EVENT SHALL THE AUTHOR BE LIABLE FOR ANY
 * DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL
 * DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE
 * GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
 * INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY,
 * WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING
 * NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THIS
 * SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.  
 *
 * This file is part of the "contiki" web browser.
 *
 * $Id: webclient.c,v 1.18 2004/07/04 17:50:39 adamdunkels Exp $
 *
 * Alci: the HTTP parsing of webclient.c kept, the connection made with
 * ELKS sockets (ktcp) instead of uIP: blocking connect and send, then
 * the reads come as tcpip events when the socket has data (watch_fd).
 *
 */

#include <string.h>
#include <stdlib.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include "ek.h"
#include "net/tcpip.h"
#include "net/resolv.h"
#include "net/uiplib.h"
#include "webclient.h"
#include "watch.h"
#include "www-conf.h"

#define WEBCLIENT_STATE_STATUSLINE 0
#define WEBCLIENT_STATE_HEADERS    1
#define WEBCLIENT_STATE_DATA       2
#define WEBCLIENT_STATE_CLOSE      3

#define HTTPFLAG_NONE   0
#define HTTPFLAG_OK     1
#define HTTPFLAG_MOVED  2
#define HTTPFLAG_ERROR  3

#define ISO_nl       0x0a
#define ISO_cr       0x0d
#define ISO_space    0x20

#define CONNECT_SECONDS 20

struct webclient_state {
  u8_t state;
  u8_t httpflag;

  u16_t port;
  char host[40];
  char file[WWW_CONF_MAX_URLLEN];

  char httpheaderline[200];
  u16_t httpheaderlineptr;

  char mimetype[32];
  u8_t https;                           /* moved to an https: address */
  u8_t redirects;                       /* followed for this page */
};

static struct webclient_state s;
void webclient_notfollowed(unsigned char https);  /* www.c says why */
static int fd = -1;
static ek_id_t owner;                   /* the process that asked (the browser) */
static char buf[512];                   /* request out, data in */
static char *uip_appdata;               /* where the parser reads (as in uIP) */

char *webclient_mimetype(void) { return s.mimetype; }
char *webclient_filename(void) { return s.file; }
char *webclient_hostname(void) { return s.host; }
unsigned short webclient_port(void) { return s.port; }
void webclient_init(void) { }

static void
drop(void)
{
  if(fd >= 0) {
    unwatch_fd(fd);
    close(fd);
    fd = -1;
  }
}

/* www.c stops a page that is too long with it, as with uIP */
void
uip_abort(void)
{
  drop();
}

void
webclient_close(void)
{
  if(fd >= 0) {
    drop();
    webclient_closed();
  }
  s.state = WEBCLIENT_STATE_CLOSE;
}

/* connect, send the request, then wait for data: 1 if the request went */
unsigned char
webclient_get(char *host, u16_t port, char *file)
{
  struct sockaddr_in addr;
  struct linger l;
  u16_t a[2], *ip;
  char *p;
  int n, len;
  static char name[40];

  drop();
  /* "host:port": Contiki's browser passes the host part of the URL whole
     and port 80 */
  strncpy(name, host, sizeof(name) - 1);
  name[sizeof(name) - 1] = 0;
  p = strchr(name, ':');
  if(p != NULL) {
    *p = 0;
    port = atoi(p + 1);
    if(port == 0) {
      port = 80;
    }
  }
  ip = a;
  if(uiplib_ipaddrconv(name, (unsigned char *)a) == 0) {
    ip = resolv_lookup(name);
    if(ip == NULL) {
      return 0;
    }
  }
  s.port = port;
  strncpy(s.file, file, sizeof(s.file) - 1);
  strncpy(s.host, host, sizeof(s.host) - 1);
  s.state = WEBCLIENT_STATE_STATUSLINE;
  s.httpflag = HTTPFLAG_NONE;
  s.httpheaderlineptr = 0;
  s.mimetype[0] = 0;
  s.https = 0;
  owner = EK_PROC_ID(EK_CURRENT());

  fd = socket(AF_INET, SOCK_STREAM, 0);
  if(fd < 0) {
    return 0;
  }
  /* ELKS wants a local port bound before connect, as urlget does;
     linger 0 makes close send a reset and free the connection at once */
  memset(&addr, 0, sizeof(addr));
  addr.sin_family = AF_INET;
  addr.sin_port = PORT_ANY;
  addr.sin_addr.s_addr = INADDR_ANY;
  l.l_onoff = 1;
  l.l_linger = 0;
  if(bind(fd, (struct sockaddr *)&addr, sizeof(addr)) < 0 ||
     setsockopt(fd, SOL_SOCKET, SO_LINGER, &l, sizeof(l)) < 0) {
    close(fd);
    fd = -1;
    return 0;
  }
  addr.sin_port = htons(port);
  memcpy(&addr.sin_addr.s_addr, ip, 4);
  if(in_connect(fd, (struct sockaddr *)&addr, sizeof(addr), CONNECT_SECONDS) < 0) {
    close(fd);
    fd = -1;
    webclient_timedout();
    return 1;                           /* the browser shows why */
  }

  /* the request: GET file HTTP/1.0, Host:, the user agent fields */
  p = buf;
  strcpy(p, http_get); p += strlen(p);
  strcpy(p, s.file); p += strlen(p);
  *p++ = ISO_space;
  strcpy(p, http_10); p += strlen(p);
  strcpy(p, http_crnl); p += strlen(p);
  strcpy(p, http_host); p += strlen(p);
  strcpy(p, s.host); p += strlen(p);
  strcpy(p, http_crnl); p += strlen(p);
  strcpy(p, http_user_agent_fields); p += strlen(p);
  len = p - buf;
  for(p = buf; len > 0; p += n, len -= n) {
    n = write(fd, p, len);
    if(n <= 0) {
      drop();
      webclient_aborted();
      return 1;
    }
  }
  webclient_connected();
  watch_fd(fd, owner, tcpip_event);
  return 1;
}

static u16_t
parse_statusline(u16_t len)
{
  char *cptr;
  
  while(len > 0 && s.httpheaderlineptr < sizeof(s.httpheaderline)) {
    s.httpheaderline[s.httpheaderlineptr] = *uip_appdata;
    ++uip_appdata;
    --len;
    if(s.httpheaderline[s.httpheaderlineptr] == ISO_nl) {

      if((strncmp(s.httpheaderline, http_10,
		  sizeof(http_10) - 1) == 0) ||
	 (strncmp(s.httpheaderline, http_11,
		  sizeof(http_11) - 1) == 0)) {
	cptr = &(s.httpheaderline[9]);
	s.httpflag = HTTPFLAG_NONE;
	if(strncmp(cptr, http_200, sizeof(http_200) - 1) == 0) {
	  /* 200 OK */
	  s.httpflag = HTTPFLAG_OK;
	  s.redirects = 0;
	} else if(cptr[0] == '3' && cptr[1] == '0' &&
		  (cptr[2] == '1' || cptr[2] == '2' || cptr[2] == '3' ||
		   cptr[2] == '7' || cptr[2] == '8')) {
	  /* 301 Moved permanently or 302 Found. Location: header line
	     will contain thw new location. */
	  s.httpflag = HTTPFLAG_MOVED;
	} else {
	  s.httpheaderline[s.httpheaderlineptr - 1] = 0;
	}
      } else {
	uip_abort();
	webclient_aborted();
	return 0;
      }
      
      /* We're done parsing the status line, so we reset the pointer
	 and start parsing the HTTP headers.*/
      s.httpheaderlineptr = 0;
      s.state = WEBCLIENT_STATE_HEADERS;
      break;
    } else {
      ++s.httpheaderlineptr;
    }
  }
  return len;
}
/*-----------------------------------------------------------------------------------*/
static char
casecmp(char *str1, const char *str2, char len)
{
  static char c;
  
  while(len > 0) {
    c = *str1;
    /* Force lower-case characters. */
    if(c & 0x40) {
      c |= 0x20;
    }
    if(*str2 != c) {
      return 1;
    }
    ++str1;
    ++str2;
    --len;
  }
  return 0;
}
/*-----------------------------------------------------------------------------------*/
static u16_t
parse_headers(u16_t len)
{
  char *cptr;
  static unsigned char i;
  
  while(len > 0 && s.httpheaderlineptr < sizeof(s.httpheaderline)) {
    s.httpheaderline[s.httpheaderlineptr] = *uip_appdata;
    ++uip_appdata;
    --len;
    if(s.httpheaderline[s.httpheaderlineptr] == ISO_nl) {
      /* We have an entire HTTP header line in s.httpheaderline, so
	 we parse it. */
      if(s.httpheaderline[0] == ISO_cr) {
	/* This was the last header line (i.e., and empty "\r\n"), so
	   we are done with the headers and proceed with the actual
	   data. */
	s.state = WEBCLIENT_STATE_DATA;
	return len;
      }

      s.httpheaderline[s.httpheaderlineptr - 1] = 0;
      /* Check for specific HTTP header fields. */      
      if(casecmp(s.httpheaderline, http_content_type,
		     sizeof(http_content_type) - 1) == 0) {
	/* Found Content-type field. */
	cptr = strchr(s.httpheaderline, ';');
	if(cptr != NULL) {
	  *cptr = 0;
	}
	strncpy(s.mimetype, s.httpheaderline +
		sizeof(http_content_type) - 1, sizeof(s.mimetype));
      } else if(casecmp(s.httpheaderline, http_location,
			    sizeof(http_location) - 1) == 0) {
	/* (ALCI) http://host[:port]/file, /file or file (next to the
	   current one); https:, and any address when the request went
	   to a proxy (a whole address in s.file), handed to the browser,
	   which opens it through its reader or proxy */
	cptr = s.httpheaderline + sizeof(http_location) - 1;
	if(strncmp(cptr, "https:", 6) == 0 ||
	   (strncmp(s.file, http_http, 4) == 0 &&
	    strncmp(cptr, http_http, 7) == 0)) {
	  s.https = 1;
	  strncpy(s.file, cptr, sizeof(s.file) - 1);
	} else if(strncmp(cptr, http_http, 7) == 0) {
	  cptr += 7;
	  for(i = 0; i < sizeof(s.host) - 1 && *cptr != 0 && *cptr != '/' &&
		*cptr != ':'; ++i, ++cptr) {
	    s.host[i] = *cptr;
	  }
	  s.host[i] = 0;
	  s.port = 80;
	  if(*cptr == ':') {
	    for(s.port = 0, ++cptr; *cptr >= '0' && *cptr <= '9'; ++cptr) {
	      s.port = s.port * 10 + (*cptr - '0');
	    }
	  }
	  while(*cptr != 0 && *cptr != '/') {
	    ++cptr;
	  }
	  strncpy(s.file, *cptr ? cptr : "/", sizeof(s.file) - 1);
	} else if(*cptr == '/') {
	  strncpy(s.file, cptr, sizeof(s.file) - 1);
	} else {
	  char *slash = strrchr(s.file, '/');
	  i = slash != NULL ? slash - s.file + 1 : 0;
	  if(i + strlen(cptr) < sizeof(s.file)) {
	    strcpy(s.file + i, cptr);
	  }
	}
      }


      /* We're done parsing, so we reset the pointer and start the
	 next line. */
      s.httpheaderlineptr = 0;      
    } else {
      ++s.httpheaderlineptr;
    }
  }
  return len;
}

/*-----------------------------------------------------------------------------------*/
static void
newdata(u16_t len)
{
  uip_appdata = buf;
  if(s.state == WEBCLIENT_STATE_STATUSLINE) {
    len = parse_statusline(len);
  }
  if(s.state == WEBCLIENT_STATE_HEADERS && len > 0) {
    len = parse_headers(len);
  }
  if(len > 0 && s.state == WEBCLIENT_STATE_DATA &&
     s.httpflag != HTTPFLAG_MOVED) {
    webclient_datahandler(uip_appdata, len);
  }
}
/*-----------------------------------------------------------------------------------*/
/* tcpip_event: the socket has data, or the server closed it */
void
webclient_appcall(void *state)
{
  int n;

  if(fd < 0) {
    return;
  }
  n = read(fd, buf, sizeof(buf));
  if(n > 0) {
    newdata(n);
    if(fd >= 0) {
      watch_fd(fd, owner, tcpip_event);
    }
    return;
  }
  drop();
  if(n < 0) {
    webclient_aborted();
    return;
  }
  if(s.httpflag != HTTPFLAG_MOVED) {
    s.redirects = 0;
    webclient_datahandler(NULL, 0);     /* the end of the page */
  } else if(++s.redirects > 5) {        /* a loop */
    s.redirects = 0;
    webclient_notfollowed(0);
  } else if(s.https) {                  /* counted: the browser may loop */
    webclient_notfollowed(1);
  } else if(webclient_get(s.host, s.port, s.file) == 0) {
    webclient_aborted();
  }
}
