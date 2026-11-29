/*
 * desk.h: what the programs tell the desktop (main.c). A program loaded
 * from disk is not known to the desktop until it adds a hook: the quit
 * question asks it whether it has work to lose, the idle loop gives it
 * time, and leaving the desktop stops it.
 */
#ifndef DESK_H
#define DESK_H

struct desk_hook {
  struct desk_hook *next;
  const char *warning;            /* a line in the quit question while busy() */
  unsigned char (*busy)(void);    /* NULL: never */
  void (*idle)(void);             /* when the desktop has nothing to do */
  void (*stop)(void);             /* before the desktop quits */
  unsigned short *activity;       /* grows with output (the -B benchmark) */
};

void desk_hook_add(struct desk_hook *h);
void desk_hook_remove(struct desk_hook *h);

#endif
