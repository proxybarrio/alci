#ifndef __LINUXMT_MEMORY_H
#define __LINUXMT_MEMORY_H

/* memory copy primitives */

#include <linuxmt/config.h>
#include <linuxmt/types.h>
#include <linuxmt/segment.h>    /* only for backwards compatibility for _MK_FP */

byte_t peekb (word_t off, seg_t seg);
word_t peekw (word_t off, seg_t seg);
long_t peekl (word_t off, seg_t seg);

byte_t setupb (word_t);		/* Get data from setup segment */
word_t setupw (word_t);

void pokeb (word_t off, seg_t seg, byte_t val);
void pokew (word_t off, seg_t seg, word_t val);
void pokel (word_t off, seg_t seg, long_t val);

void fmemsetb (void * off, seg_t seg, byte_t val, size_t count);
void fmemsetw (void * off, seg_t seg, word_t val, size_t count);

void fmemcpyb (void * dst_off, seg_t dst_seg, void * src_off, seg_t src_seg, size_t count);
size_t fmemcpy_text (void * dst_off, seg_t dst_seg, const char * src, word_t attr, size_t count);
void fmemcpyw (void * dst_off, seg_t dst_seg, void * src_off, seg_t src_seg, size_t count);

word_t fmemcmpb (void * dst_off, seg_t dst_seg, void * src_off, seg_t src_seg, size_t count);
char *fs_pathend(const char *p, seg_t seg);    /* (ALCI) first '/' or NUL */
word_t fmemcmpw (void * dst_off, seg_t dst_seg, void * src_off, seg_t src_seg, size_t count);

/* unreal mode, A20 gate management */
void enable_unreal_mode(void);	/* requires 386+ CPU to call */
int enable_a20_gate(void);      /* returns 0 on fail */

/* XMS memory management */

/* possible values for xms_enabled and xms_bootopts */
#define XMS_DISABLED    0
#define XMS_UNREAL      1   /* using unreal mode and linear32_fmemcpy for block moves */
#define XMS_INT15       2   /* using BIOS INT 15 block move (or INT 1F on PC-98) */
#define XMS_LOADALL     3   /* using LOADALL 286 opcode and loadall_block_move */
#define XMS_PMODE       4   /* using protected mode selectors and fmemcpy */
#define XMS_EMS         5   /* (ALCI) expanded memory board seen as XMS, page by page */
extern int xms_bootopts;    /* xms=on or xms=int15 /bootopts setting, default off */

#ifdef CONFIG_FS_XMS
/* (ALCI, B3) XMS/EMS code in a far area given back when there is neither */
#if !defined(CONFIG_286_PMODE) && defined(CONFIG_ARCH_IBMPC)
#define XMSPROC __far __attribute__ ((far_section, noinline, section (".fartext.drv.xms")))
#define XMS_FREEABLE
#else
#define XMSPROC
#endif
extern int xms_enabled;

typedef __u32 ramdesc_t;	/* special physical ram descriptor */
extern ramdesc_t df_cache_seg;  /* track cache segment or linear address if XMS */

/* allocate from XMS memory */
ramdesc_t xms_alloc(unsigned int kbytes);
extern unsigned int xms_alloc_ptr;  /* in kbyte increments */
extern unsigned int xms_size_kb;     /* (ALCI) usable extended or expanded memory */
extern unsigned int ems_port;       /* (ALCI) ems= in /bootopts */
extern seg_t ems_frame;
extern char ems_above;             /* (ALCI) Above Board register layout */
seg_t XMSPROC ems_io_map(ramdesc_t addr, unsigned int *off, unsigned int *room);
void XMSPROC ems_io_done(void);
#define KBYTES(n)   ((n) >> 10)

/* copy to/from XMS or far memory - XMS requires unreal mode and A20 gate enabled */
void xms_fmemcpyw(void *dst_off, ramdesc_t dst_seg, void *src_off, ramdesc_t src_seg,
		size_t count);
void xms_fmemcpyb(void *dst_off, ramdesc_t dst_seg, void *src_off, ramdesc_t src_seg,
		size_t count);
void xms_fmemset(void *dst_off, ramdesc_t dst_seg, size_t count);

/* low level copy - must have 386 CPU and xms_enabled before calling! */
void linear32_fmemcpyw(void *dst_off, addr_t dst_seg, void *src_off, addr_t src_seg,
		size_t count);
void linear32_fmemcpyb(void *dst_off, addr_t dst_seg, void *src_off, addr_t src_seg,
		size_t count);
void linear32_fmemset(void *dst_off, addr_t dst_seg, byte_t val, size_t count);

#else

typedef seg_t ramdesc_t;	/* ramdesc_t is just a regular segment descriptor */
#define xms_fmemcpyw	            fmemcpyw
#define xms_fmemcpyb	            fmemcpyb
#define xms_fmemset(off,seg,cnt)    fmemsetb(off, seg, 0, cnt)

#endif /* CONFIG_FS_XMS */

#endif
