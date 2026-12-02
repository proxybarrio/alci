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

/* The clipboard of the desktop, one for all its programs (cut, copy,
   paste): plain text (letters, new lines, tabs). clip_put takes a copy
   (0: no memory); clip_get gives the bytes and their number, valid until
   the next clip_put; clip_version changes with every clip_put, so that a
   program can tell whether what is there is still what it put (the word
   processor keeps its formatting itself). */
unsigned char clip_put(const unsigned char __far *p, unsigned short n);
unsigned short clip_get(const unsigned char __far **p);
unsigned short clip_version(void);

#endif
