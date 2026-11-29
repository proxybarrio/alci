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
unsigned int lzsa1_decompress(unsigned src_seg, unsigned dst_seg,  /* elks/fs */
                              unsigned src_len, unsigned dst_len);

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
  unsigned char closed;                 /* quit, kept to be opened again */
  unsigned entry;                       /* slot of loader_appinit */
  unsigned text, datalen, bss;          /* sizes */
  char *initdata;                       /* the data as loaded, fixes made */
  unsigned used;                        /* when last opened */
  char name[24];                        /* as asked for, "80x25/edit.prg" */
} mods[NMODS];
static unsigned uses;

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
  /* the code of a closed program is the kernel's to free when memory is
     short (fmemkeep): freed here only if it is still there */
  if(mods[m].seg && (!mods[m].closed || _fmemkeep(mods[m].seg, 0) == 0)) {
    _fmemfree(mods[m].seg);
  }
  free(mods[m].data);
  free(mods[m].initdata);
  memset(&mods[m], 0, sizeof(mods[m]));
}

/* Frees the closed program opened least recently; 0 if there is none. */
static unsigned char
drop_closed(void)
{
  unsigned char m, old = NMODS;

  for(m = 0; m < NMODS; ++m) {
    if(mods[m].closed && (old == NMODS || mods[m].used < mods[old].used)) {
      old = m;
    }
  }
  if(old == NMODS) {
    return 0;
  }
  free_mod(old);
  return 1;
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
  unsigned off, v, *w, n, total, start, clen, ctext, ds;
  unsigned char *code, *buf, *fixes, *f, err, o, infar;
  unsigned __far *fw;

  if(read(fd, &h, sizeof(h)) != sizeof(h) || h.magic[0] != 'C' ||
     (h.magic[1] != 'M' && h.magic[1] != 'Z')) {
    return LOADER_ERR_HDR;
  }
  if(h.hash != ldr_exports_hash) {
    return LOADER_ERR_VERSION;
  }
  n = h.nfix * 4;
  total = h.data + n;
  clen = ctext = 0;
  start = 0;
  if(h.magic[1] == 'Z') {
    /* packed: the code in one LZSA1 block, decoded into its segment; the
       data and the fixes in another, read near the top of the buffer and
       decoded in place, as exec does (elks/fs/exec.c) */
    if(read(fd, &ctext, 2) != 2 || read(fd, &clen, 2) != 2) {
      return LOADER_ERR_HDR;
    }
    if(total + (clen >> 8) + 32 > clen) {
      start = (total + (clen >> 8) + 32 - clen + 15) & ~15;
    }
    v = start + clen > ctext ? start + clen : ctext;
    buf = malloc(v + 15);
  } else {
    buf = malloc(h.text + n + 15);
  }
  mods[m].data = malloc(h.data + h.bss);
  /* 32 bytes more: the decoder may write a little past the end */
  if(mods[m].data == NULL || buf == NULL ||
     _fmemalloc((h.text + 32 + 15) >> 4, &mods[m].seg) != 0) {
    free(buf);
    return LOADER_ERR_MEM;
  }
  code = (unsigned char *)(((unsigned)buf + 15) & ~15);   /* a paragraph */
  /* a closed program whose code the kernel freed may have had this segment */
  for(o = 0; o < NMODS; ++o) {
    if(o != m && mods[o].closed && mods[o].seg == mods[m].seg) {
      mods[o].seg = 0;
      free_mod(o);
    }
  }
  err = LOADER_ERR_READ;
  if(clen) {
    __asm__ volatile ("movw %%ds, %0" : "=r" (ds));
    ds += (unsigned)code >> 4;
    if(read(fd, code, ctext) != (int)ctext ||
       lzsa1_decompress(ds, mods[m].seg, ctext, h.text) != h.text ||
       read(fd, code + start, clen) != (int)clen ||
       lzsa1_decompress(ds + (start >> 4), ds, clen, total) != total) {
      goto out;
    }
    memcpy(mods[m].data, code, h.data);
    fixes = code + h.data;
    infar = 1;
  } else {
    if(read(fd, code, h.text) != (int)h.text ||
       read(fd, mods[m].data, h.data) != (int)h.data ||
       read(fd, code + h.text, n) != (int)n) {
      goto out;
    }
    fixes = code + h.text;
    infar = 0;
  }
  memset(mods[m].data + h.data, 0, h.bss);
  /* the fixes: data addresses, program functions, desktop symbols */
  err = LOADER_ERR_MEM;
  for(f = fixes; f < fixes + n; f += 4) {
    off = f[0] | f[1] << 8;
    if(f[2]) {
      w = (unsigned *)(mods[m].data + off);
      v = *w;
    } else if(infar) {                  /* the code, already in its segment */
      fw = (unsigned __far *)((unsigned char __far *)
                              ((unsigned long)mods[m].seg << 16) + off);
      v = *fw;
    } else {
      w = (unsigned *)(code + off);
      v = *w;
    }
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
    if(!f[2] && infar) {
      *fw = v;
    } else {
      *w = v;
    }
  }
  if(!infar) {
    copy_far(mods[m].seg, code, h.text);
  }
  mods[m].text = h.text;
  mods[m].datalen = h.data;
  mods[m].bss = h.bss;
  /* a copy of the data to start from when opened again; without one the
     program is freed when it quits */
  mods[m].initdata = malloc(h.data);
  if(mods[m].initdata != NULL) {
    memcpy(mods[m].initdata, mods[m].data, h.data);
  }
  /* the entry, loader_appinit, through a slot */
  entry = slot_for(m, h.entry);
  err = entry ? LOADER_OK : LOADER_ERR_MEM;
out:
  free(buf);
  return err;
}

/* A program, "80x25/edit.prg": in the file of its grid, /lib/ctk/80x25.lib
   (/lib/ctk/any.lib for "calc.prg"), positioned at its module, else on
   its own as /lib/ctk/80x25/edit.prg. */
static int
open_module(const char *name, char *path)
{
  static struct {
    char magic[2];
    unsigned n;
    struct { char name[14]; unsigned off; } e[8];
  } lib;
  const char *base = strchr(name, '/');
  unsigned char i;
  int fd;

  strcpy(path, MODDIR);
  if(base != NULL) {
    strncat(path, name, base - name);
    ++base;
  } else {
    strcat(path, "any");
    base = name;
  }
  strcat(path, ".lib");
  fd = open(path, O_RDONLY);
  if(fd >= 0) {
    if(read(fd, &lib, sizeof(lib)) >= 4 && lib.magic[0] == 'C' && lib.magic[1] == 'L') {
      for(i = 0; i < lib.n && i < 8; ++i) {
        if(strncmp(lib.e[i].name, base, sizeof(lib.e[i].name)) == 0) {
          lseek(fd, lib.e[i].off, SEEK_SET);
          return fd;
        }
      }
    }
    close(fd);
  }
  strcpy(path, MODDIR);
  strcat(path, name);
  return open(path, O_RDONLY);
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
  /* already loaded: started again, as a program built in would be; quit
     and kept: its data as loaded, then started */
  for(m = 0; m < NMODS; ++m) {
    if(mods[m].seg && !mods[m].dying && strcmp(mods[m].name, name) == 0) {
      if(mods[m].closed && _fmemkeep(mods[m].seg, 0) != 0) {
        mods[m].seg = 0;                /* the kernel took its code back: */
        free_mod(m);                    /* loaded again from the disk */
        break;
      }
      if(mods[m].closed) {
        memcpy(mods[m].data, mods[m].initdata, mods[m].datalen);
        memset(mods[m].data + mods[m].datalen, 0, mods[m].bss);
        mods[m].closed = 0;
      }
      mods[m].used = ++uses;
      ((void (*)(char *))mods[m].entry)(arg);
      return LOADER_OK;
    }
  }
  if(strlen(name) >= sizeof(mods[0].name)) {
    return LOADER_ERR_OPEN;
  }
  __asm__ volatile ("movw %%cs, %0" : "=r" (cs));
  ldr_core_back[0] = (unsigned)ldr_back;
  ldr_core_back[1] = cs;
  ldr_core_out[0] = (unsigned)ldr_out;
  ldr_core_out[1] = cs;
  /* short of memory or of slots: the closed programs make room */
  for(;;) {
    for(m = 0; m < NMODS && (mods[m].seg || mods[m].data); ++m) ;
    if(m == NMODS) {
      if(drop_closed()) {
        continue;
      }
      return LOADER_ERR_MEM;
    }
    fd = open_module(name, path);
    if(fd < 0) {
      return LOADER_ERR_OPEN;
    }
    err = load(m, fd);
    close(fd);
    if(err == LOADER_OK) {
      break;
    }
    free_mod(m);
    if(err != LOADER_ERR_MEM || !drop_closed()) {
      return err;
    }
  }
  strcpy(mods[m].name, name);
  mods[m].entry = entry;
  mods[m].used = ++uses;
  ((void (*)(char *))entry)(arg);
  return LOADER_OK;
}

/* A program loaded and not quitting. */
unsigned char
loader_arch_running(const char *name)
{
  unsigned char m;

  for(m = 0; m < NMODS; ++m) {
    if(mods[m].seg && !mods[m].dying && !mods[m].closed &&
       strcmp(mods[m].name, name) == 0) {
      return 1;
    }
  }
  return 0;
}

/* A program in memory, open or kept after it quit. */
unsigned char
loader_arch_kept(const char *name)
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

/* From the desktop's main loop: a program that quit is kept, its code
   given to the kernel to free when memory is short (fmemkeep). */
void
loader_arch_free(void)
{
  unsigned char m, o;

  for(m = 0; m < NMODS; ++m) {
    if(mods[m].dying) {
      mods[m].dying = 0;
      for(o = 0; o < NMODS; ++o) {      /* opened again meanwhile: one copy */
        if(o != m && mods[o].seg && !mods[o].closed &&
           strcmp(mods[o].name, mods[m].name) == 0) {
          break;
        }
      }
      if(mods[m].initdata != NULL && o == NMODS &&
         _fmemkeep(mods[m].seg, 1) == 0) {
        mods[m].closed = 1;
      } else {
        free_mod(m);
      }
    }
  }
}
