/*
 * loader-elks.c: Contiki's program loader on ELKS, the counterpart of the
 * C64 loader (contiki-cc65/loader). A program on disk (tools/mkmod.py)
 * has its code loaded into a memory segment of its own (its far code, if
 * it has any, into a second one) and its data into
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
/* where the desktop's programs and icons are: /lib/ctk/, or next to the
   desktop that runs (ldr_set_dir) */
static char ldr_dir[40] = "/lib/ctk/";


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
  unsigned short fseg;                  /* far code (.fartext), 0 if none */
  char *data;                           /* data and bss */
  unsigned char dying;                  /* unloaded, freed after its call */
  unsigned char closed;                 /* quit, kept to be opened again */
  unsigned entry;                       /* slot of loader_appinit */
  unsigned text, datalen, bss;          /* sizes */
  char *initdata;                       /* the data as loaded, fixes made */
  unsigned used;                        /* when last opened */
  char name[24];                        /* as asked for, "edit.prg" */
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
  if(mods[m].fseg && (!mods[m].closed || _fmemkeep(mods[m].fseg, 0) == 0)) {
    _fmemfree(mods[m].fseg);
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


/* n bytes of the file read to segment seg, offset off, through a small
   buffer (read() takes near addresses only) */
static unsigned char
read_far(int fd, unsigned seg, unsigned off, unsigned n)
{
  unsigned char b[512];
  unsigned k, c;
  void *src;
  while(n) {
    k = n < sizeof(b) ? n : sizeof(b);
    if(read(fd, b, k) != (int)k) {
      return 0;
    }
    src = b;
    c = k;
    __asm__ volatile ("pushw %%es\n\tmovw %3, %%es\n\tcld\n\trep movsb\n\tpopw %%es"
                      : "+S" (src), "+D" (off), "+c" (c) : "r" (seg) : "memory");
    n -= k;
  }
  return 1;
}

/* A closed program whose code the kernel freed may have had segment seg,
   just given to program m: that program is dropped. */
static void
ldr_reused(unsigned char m, unsigned short seg)
{
  unsigned char o;

  for(o = 0; o < NMODS; ++o) {
    if(o != m && mods[o].closed && (mods[o].seg == seg || mods[o].fseg == seg)) {
      if(mods[o].seg == seg) {
        mods[o].seg = 0;
      } else {
        mods[o].fseg = 0;
      }
      free_mod(o);
    }
  }
}

/* The code is read and fixed in a buffer, then copied to its segment
   (packed: read to the top of its segment and decoded in place there);
   the data is read and fixed in place. */
static unsigned char
load(unsigned char m, int fd)
{
  struct hdr h;
  unsigned off, v, *w, n, total, start, clen, ctext, ds, size, cstart = 0;
  unsigned char *code, *buf = NULL, err, o, infar, far;
  unsigned char __far *fixes;
  unsigned char __far *f;
  unsigned __far *fw;
  unsigned short bseg = 0;              /* packed: the data and fixes decoded here (far) */

  if(read(fd, &h, sizeof(h)) != sizeof(h) || h.magic[0] != 'C') {
    return LOADER_ERR_HDR;
  }
  far = h.magic[1] == 'm' || h.magic[1] == 'z';   /* far code after the rest */
  if(far) {
    h.magic[1] -= 'a' - 'A';
  }
  if(h.magic[1] != 'M' && h.magic[1] != 'Z') {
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
    /* (far: the desktop's near heap holds the program's data; the data
       and its fixes together, 17 KB for the largest, would not fit with
       it) */
    if(_fmemalloc((start + clen + 15) >> 4, &bseg) != 0) {
      return LOADER_ERR_MEM;
    }
    /* the packed code at the top of the code's segment, its end past the
       end of the code by a margin, so that decoding in place never
       overtakes it */
    if((unsigned long)h.text + (ctext >> 8) + 48 > 0xfff0) {
      /* a code too near 64 KB for the margin: the packed code read into
         a segment of its own and decoded from there (cstart 1) */
      if(h.text > 0xffff - 47) {
        return LOADER_ERR_MEM;
      }
      size = (h.text + 32 + 15) & ~15;
      cstart = 1;
    } else {
      size = h.text + (ctext >> 8) + 48;
      if(size < ctext + 16) {
        size = ctext + 16;
      }
      size = (size + 15) & ~15;
      cstart = (size - ctext) & ~15;
    }
  } else {
    buf = malloc(n + 15);               /* the fixes only: the code is read far */
    size = h.text + 32;                 /* 32 bytes more: the decoder may write a little past the end */
  }
  mods[m].data = malloc(h.data + h.bss);
  if(mods[m].data == NULL || (buf == NULL && bseg == 0) ||
     _fmemalloc((size + 15) >> 4, &mods[m].seg) != 0) {
    free(buf);
    if(bseg) {
      _fmemfree(bseg);
    }
    return LOADER_ERR_MEM;
  }
  code = (unsigned char *)(((unsigned)buf + 15) & ~15);   /* a paragraph */
  /* a closed program whose code the kernel freed may have had this segment */
  ldr_reused(m, mods[m].seg);
  err = LOADER_ERR_READ;
  if(clen) {
    __asm__ volatile ("movw %%ds, %0" : "=r" (ds));
    ds += (unsigned)code >> 4;
    if(cstart == 1) {
      unsigned short tseg;
      unsigned char ok;
      if(_fmemalloc((ctext + 15) >> 4, &tseg) != 0) {
        err = LOADER_ERR_MEM;
        goto out;
      }
      ok = read_far(fd, tseg, 0, ctext) && lzsa1_decompress(tseg, mods[m].seg, ctext, h.text) == h.text;
      _fmemfree(tseg);
      if(!ok) {
        goto out;
      }
    } else if(!read_far(fd, mods[m].seg, cstart, ctext) ||
              lzsa1_decompress(mods[m].seg + (cstart >> 4), mods[m].seg, ctext, h.text) != h.text) {
      goto out;
    }
    if(!read_far(fd, bseg, start, clen) ||
       lzsa1_decompress(bseg + (start >> 4), bseg, clen, total) != total) {
      goto out;
    }
    fixes = (unsigned char __far *)((unsigned long)bseg << 16);
    for(o = 0, off = 0; off < h.data; ++off) {
      mods[m].data[off] = fixes[off];
    }
    fixes += h.data;
    infar = 1;
  } else {
    if(!read_far(fd, mods[m].seg, 0, h.text) ||
       read(fd, mods[m].data, h.data) != (int)h.data ||
       read(fd, code, n) != (int)n) {
      goto out;
    }
    fixes = (unsigned char __far *)code;
    infar = 1;
  }
  memset(mods[m].data + h.data, 0, h.bss);
  if(far) {
    /* the far code: "FT", its size, its packed size (0: as it is), its
       bytes, read into a segment of its own (packed: decoded from a
       segment for the time) */
    struct { char m[2]; unsigned n, p; } t;
    unsigned short tseg = 0;
    unsigned char ok;
    err = LOADER_ERR_READ;
    if(read(fd, &t, sizeof(t)) != sizeof(t) || t.m[0] != 'F' || t.m[1] != 'T') {
      goto out;
    }
    err = LOADER_ERR_MEM;
    if(_fmemalloc((t.n + 32 + 15) >> 4, &mods[m].fseg) != 0 ||
       (t.p && _fmemalloc((t.p + 15) >> 4, &tseg) != 0)) {
      goto out;
    }
    ldr_reused(m, mods[m].fseg);
    if(t.p) {
      ok = read_far(fd, tseg, 0, t.p) && lzsa1_decompress(tseg, mods[m].fseg, t.p, t.n) == t.n;
      _fmemfree(tseg);
    } else {
      ok = read_far(fd, mods[m].fseg, 0, t.n);
    }
    err = LOADER_ERR_READ;
    if(!ok) {
      goto out;
    }
  }
  /* the fixes: data addresses, program functions, desktop symbols */
  err = LOADER_ERR_MEM;
  {
  unsigned char *dat = mods[m].data;
  unsigned char __far *cbase = (unsigned char __far *)((unsigned long)mods[m].seg << 16);
  if(infar) {
    /* most fixes add the data's address to a word of the code: done
       first in a loop of the processor's own (in C they cost the XT
       half a second for a large program, 2500 fixes) */
    unsigned short sf = (unsigned short)(unsigned long)fixes, ef = sf + n;
    unsigned short fseg = (unsigned short)((unsigned long)fixes >> 16);
    __asm__ volatile ("push %%es\n\tpush %%ds\n\tmov %%dx,%%es\n\tpush %%bx\n\tpop %%ds\n"
                      "1:\tcmp %%cx,%%si\n\tjae 2f\n\t"
                      "mov (%%si),%%bx\n\tmov 2(%%si),%%ax\n\tadd $4,%%si\n\t"
                      "or %%ax,%%ax\n\tjnz 1b\n\t"
                      "add %%di,%%es:(%%bx)\n\tjmp 1b\n"
                      "2:\tpop %%ds\n\tpop %%es"
                      : "+S" (sf), "+b" (fseg)
                      : "c" (ef), "d" (mods[m].seg), "D" ((unsigned)dat)
                      : "ax", "memory", "cc");
  }
  for(f = fixes; f < fixes + n; f += 4) {
    if(infar && f[2] == 0 && f[3] == 0) {
      continue;                         /* (done above) */
    }
    off = f[0] | f[1] << 8;
    if(f[2] == 1) {
      w = (unsigned *)(dat + off);
      v = *w;
    } else if(f[2] == 2) {              /* the far code */
      fw = (unsigned __far *)(((unsigned long)mods[m].fseg << 16) + off);
      v = *fw;
    } else if(infar) {                  /* the code, already in its segment */
      fw = (unsigned __far *)(cbase + off);
      v = *fw;
    } else {
      w = (unsigned *)(code + off);
      v = *w;
    }
    if(f[3] == 0) {
      v += (unsigned)dat;
    } else if(f[3] == 1) {
      v = slot_for(m, v);
      if(v == 0) {
        goto out;
      }
    } else if(f[3] == 2) {
      v = (unsigned)ldr_exports[(v - 0xC000) >> 1];
    } else {                            /* an lcall's segment: far code, code */
      v = f[3] == 3 ? mods[m].fseg : mods[m].seg;
    }
    if(f[2] == 2 || (!f[2] && infar)) {
      *fw = v;
    } else {
      *w = v;
    }
  }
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
  if(bseg) {
    _fmemfree(bseg);
  }
  return err;
}

/* The directory of the programs: /mnt/lib/ctk/ when a second floppy with
   them is there; else from the desktop's own name: /bin/ctk-vga
   uses /lib/ctk/, /mnt/bin/ctk-vga (a second floppy) /mnt/lib/ctk/; a
   name without a directory is looked up on the PATH. Kept as it is if
   that directory has no any.lib. */
void
ldr_set_dir(const char *argv0)
{
  static char p[sizeof(ldr_dir) + 16];
  const char *path = getenv("PATH"), *e;
  char *s;
  unsigned n;

  /* the second floppy of the 720K set, set up in /mnt, has every program
     (Alci Write is only there): its any.lib first */
  if(access("/mnt/lib/ctk/any.lib", R_OK) == 0) {
    strcpy(ldr_dir, "/mnt/lib/ctk/");
    return;
  }
  if(strchr(argv0, '/') == NULL) {
    while(path != NULL && *path) {
      e = strchr(path, ':');
      n = e != NULL ? (unsigned)(e - path) : strlen(path);
      if(n && n + strlen(argv0) + 2 <= sizeof(p)) {
        memcpy(p, path, n);
        p[n] = '/';
        strcpy(p + n + 1, argv0);
        if(access(p, X_OK) == 0) {
          break;
        }
      }
      path = e != NULL ? e + 1 : NULL;
    }
    if(path == NULL || *path == 0) {
      return;
    }
  } else if(strlen(argv0) < sizeof(p)) {
    strcpy(p, argv0);
  } else {
    return;
  }
  /* "/mnt/bin/ctk-vga": drop the name, then "bin" */
  if((s = strrchr(p, '/')) == NULL) {
    return;
  }
  *s = 0;
  if((s = strrchr(p, '/')) == NULL) {
    return;
  }
  strcpy(s, "/lib/ctk/");
  if(strlen(p) + 8 > sizeof(ldr_dir)) {
    return;
  }
  strcpy(p + strlen(p), "any.lib");
  if(access(p, R_OK) == 0) {
    p[strlen(p) - 7] = 0;
    strcpy(ldr_dir, p);
  }
}

/* A file of the desktop, a program ("edit.prg") or the icons of a screen
   ("icons-vga.bin"): in the library any.lib, the file positioned at it,
   else on its own in the same directory. Library: "CB", the number of
   entries, then per entry its name (16 bytes, NUL padded) and its offset
   (32 bits), then the files (tools/mklib.py). */
/* the size of the file ldr_open found last */
unsigned ldr_size;

int
ldr_open(const char *name)
{
  static char path[sizeof(ldr_dir) + 16];
  struct { char m[2]; unsigned n; } h;
  struct { char name[16]; unsigned long off; } e[8];
  unsigned i, k, left;
  unsigned long off = 0;
  unsigned char found = 0;
  int fd;

  strcpy(path, ldr_dir);
  strcat(path, "any.lib");
  if((fd = open(path, O_RDONLY)) >= 0) {
    if(read(fd, &h, sizeof(h)) == sizeof(h) && h.m[0] == 'C' && h.m[1] == 'B') {
      for(left = h.n; left > 0; left -= k) {
        k = left < 8 ? left : 8;
        if(read(fd, e, k * sizeof(e[0])) != (int)(k * sizeof(e[0]))) {
          break;
        }
        for(i = 0; i < k; ++i) {
          if(found) {                   /* the next one: where it ends */
            ldr_size = e[i].off - off;
            lseek(fd, off, SEEK_SET);
            return fd;
          }
          if(strncmp(e[i].name, name, sizeof(e[i].name)) == 0) {
            found = 1;
            off = e[i].off;
          }
        }
      }
      if(found) {                       /* the last one: to the end */
        ldr_size = lseek(fd, 0, SEEK_END) - off;
        lseek(fd, off, SEEK_SET);
        return fd;
      }
    }
    close(fd);
  }
  strcpy(path, ldr_dir);
  strcat(path, name);
  if((fd = open(path, O_RDONLY)) >= 0) {
    ldr_size = lseek(fd, 0, SEEK_END);
    lseek(fd, 0, SEEK_SET);
  }
  return fd;
}

unsigned char
loader_arch_load(const char *name, char *arg)
{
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
      if(mods[m].closed && (_fmemkeep(mods[m].seg, 0) != 0 ||
                            (mods[m].fseg && _fmemkeep(mods[m].fseg, 0) != 0))) {
        if(_fmemkeep(mods[m].seg, 0) != 0) {
          mods[m].seg = 0;              /* the kernel took its code back: */
        }
        if(mods[m].fseg && _fmemkeep(mods[m].fseg, 0) != 0) {
          mods[m].fseg = 0;
        }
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
    fd = ldr_open(name);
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
         _fmemkeep(mods[m].seg, 1) == 0 &&
         (!mods[m].fseg || _fmemkeep(mods[m].fseg, 1) == 0)) {
        mods[m].closed = 1;
      } else {
        free_mod(m);
      }
    }
  }
}
