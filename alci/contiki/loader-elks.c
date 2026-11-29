/*
 * loader-elks.c: Contiki's program loader on ELKS, the counterpart of the
 * C64 loader (contiki-cc65/loader). A program on disk (tools/mkmod.py)
 * has its code loaded into a memory segment of its own and its data into
 * the desktop's data segment, so the desktop holds only the programs that
 * are open. Calls between the two go through ldr.S; the programs built
 * into the desktop are started directly.
 */
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <malloc.h>
#include "ek.h"
#include "loader.h"

#define NSLOTS  48              /* as in ldr.S */
#define NMODS   8
#define MODDIR  "/lib/ctk/"


struct ldr_builtin {
  const char *name;
  void (*init)(char *arg);
};
extern const struct ldr_builtin ldr_builtin[];          /* main.c */
extern void * const ldr_exports[];                      /* exports.c */
extern const unsigned ldr_exports_hash;
extern void ldr_slots(void), ldr_back(void), ldr_out(void);    /* ldr.S */

/* used by ldr.S and by the programs */
unsigned ldr_slottab[2 * NSLOTS];       /* offset, segment of each slot */
static unsigned tstack[2 * 32];         /* return addresses across the calls */
unsigned *ldr_tsp = tstack;
unsigned ldr_core_back[2], ldr_core_out[2];

static unsigned char slotmod[NSLOTS];   /* program number + 1, 0 free */
static struct mod {
  unsigned short seg;                   /* code, 0 when free */
  char *data;                           /* data and bss */
  unsigned char dying;                  /* unloaded, freed after its call */
  unsigned entry;                       /* slot of loader_appinit */
  char name[24];                        /* as asked for, "80x25/edit.prg" */
} mods[NMODS];

static unsigned entry;                  /* slot of the program just loaded */

struct hdr {
  char magic[2];
  unsigned hash, text, data, bss, entry, nfix;
};

/* A near address in the desktop that calls offset off of program m. */
static unsigned
slot_for(unsigned char m, unsigned off)
{
  unsigned char i;

  for(i = 0; i < NSLOTS; ++i) {
    if(slotmod[i] == m + 1 && ldr_slottab[2 * i] == off) {
      return (unsigned)ldr_slots + 6 * i;
    }
  }
  for(i = 0; i < NSLOTS; ++i) {
    if(slotmod[i] == 0) {
      slotmod[i] = m + 1;
      ldr_slottab[2 * i] = off;
      ldr_slottab[2 * i + 1] = mods[m].seg;
      return (unsigned)ldr_slots + 6 * i;
    }
  }
  return 0;
}

static void
free_mod(unsigned char m)
{
  unsigned char i;

  for(i = 0; i < NSLOTS; ++i) {
    if(slotmod[i] == m + 1) {
      slotmod[i] = 0;
    }
  }
  if(mods[m].seg) {
    _fmemfree(mods[m].seg);
  }
  free(mods[m].data);
  memset(&mods[m], 0, sizeof(mods[m]));
}

/* n bytes from src to the start of segment seg */
static void
copy_far(unsigned seg, void *src, unsigned n)
{
  unsigned dst = 0;

  __asm__ volatile ("pushw %%es\n\tmovw %3, %%es\n\tcld\n\trep movsb\n\tpopw %%es"
                    : "+S" (src), "+D" (dst), "+c" (n) : "r" (seg) : "memory");
}

/* The code is read and fixed in a buffer, then copied to its segment;
   the data is read and fixed in place. */
static unsigned char
load(unsigned char m, int fd)
{
  struct hdr h;
  unsigned off, v, *w, n;
  unsigned char *code, *f, err;

  if(read(fd, &h, sizeof(h)) != sizeof(h) || h.magic[0] != 'C' || h.magic[1] != 'M') {
    return LOADER_ERR_HDR;
  }
  if(h.hash != ldr_exports_hash) {
    return LOADER_ERR_VERSION;
  }
  n = h.nfix * 4;
  mods[m].data = malloc(h.data + h.bss);
  code = malloc(h.text + n);
  if(mods[m].data == NULL || code == NULL ||
     _fmemalloc((h.text + 15) >> 4, &mods[m].seg) != 0) {
    free(code);
    return LOADER_ERR_MEM;
  }
  err = LOADER_ERR_READ;
  if(read(fd, code, h.text) != (int)h.text ||
     read(fd, mods[m].data, h.data) != (int)h.data ||
     read(fd, code + h.text, n) != (int)n) {
    goto out;
  }
  memset(mods[m].data + h.data, 0, h.bss);
  /* the fixes: data addresses, program functions, desktop symbols */
  err = LOADER_ERR_MEM;
  for(f = code + h.text; f < code + h.text + n; f += 4) {
    off = f[0] | f[1] << 8;
    w = (unsigned *)((f[2] ? (unsigned char *)mods[m].data : code) + off);
    v = *w;
    if(f[3] == 0) {
      v += (unsigned)mods[m].data;
    } else if(f[3] == 1) {
      v = slot_for(m, v);
      if(v == 0) {
        goto out;
      }
    } else {
      v = (unsigned)ldr_exports[(v - 0xC000) >> 1];
    }
    *w = v;
  }
  copy_far(mods[m].seg, code, h.text);
  /* the entry, loader_appinit, through a slot */
  entry = slot_for(m, h.entry);
  err = entry ? LOADER_OK : LOADER_ERR_MEM;
out:
  free(code);
  return err;
}

unsigned char
loader_arch_load(const char *name, char *arg)
{
  static char path[sizeof(MODDIR) + 24];
  const struct ldr_builtin *b;
  unsigned char m, err;
  unsigned cs;
  int fd;

  for(b = ldr_builtin; b->name != NULL; ++b) {
    if(strcmp(b->name, name) == 0) {
      b->init(arg);
      return LOADER_OK;
    }
  }
  /* already loaded: started again, as a program built in would be */
  for(m = 0; m < NMODS; ++m) {
    if(mods[m].seg && !mods[m].dying && strcmp(mods[m].name, name) == 0) {
      ((void (*)(char *))mods[m].entry)(arg);
      return LOADER_OK;
    }
  }
  for(m = 0; m < NMODS && (mods[m].seg || mods[m].data); ++m) ;
  if(m == NMODS) {
    return LOADER_ERR_MEM;
  }
  if(strlen(name) >= sizeof(mods[m].name)) {
    return LOADER_ERR_OPEN;
  }
  strcpy(path, MODDIR);
  strcat(path, name);
  fd = open(path, O_RDONLY);
  if(fd < 0) {
    return LOADER_ERR_OPEN;
  }
  __asm__ volatile ("movw %%cs, %0" : "=r" (cs));
  ldr_core_back[0] = (unsigned)ldr_back;
  ldr_core_back[1] = cs;
  ldr_core_out[0] = (unsigned)ldr_out;
  ldr_core_out[1] = cs;
  err = load(m, fd);
  close(fd);
  if(err != LOADER_OK) {
    free_mod(m);
    return err;
  }
  strcpy(mods[m].name, name);
  mods[m].entry = entry;
  ((void (*)(char *))entry)(arg);
  return LOADER_OK;
}

/* A program loaded and not quitting. */
unsigned char
loader_arch_running(const char *name)
{
  unsigned char m;

  for(m = 0; m < NMODS; ++m) {
    if(mods[m].seg && !mods[m].dying && strcmp(mods[m].name, name) == 0) {
      return 1;
    }
  }
  return 0;
}

/* Called by a program that quits: freed once its call has returned. */
void
loader_arch_unload(void)
{
  unsigned seg = ldr_tsp[-1];           /* the code segment of the caller */
  unsigned char m;

  for(m = 0; m < NMODS; ++m) {
    if(mods[m].seg == seg) {
      mods[m].dying = 1;
    }
  }
}

/* From the desktop's main loop. */
void
loader_arch_free(void)
{
  unsigned char m;

  for(m = 0; m < NMODS; ++m) {
    if(mods[m].dying) {
      free_mod(m);
    }
  }
}
