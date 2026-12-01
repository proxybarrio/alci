#include <linuxmt/config.h>
#include <linuxmt/types.h>
#include <linuxmt/kernel.h>
#include <linuxmt/wait.h>
#include <linuxmt/sched.h>
#include <linuxmt/fs.h> /* for ROOT_DEV */
#include <linuxmt/heap.h>
#include <linuxmt/memory.h>
#include <linuxmt/debug.h>

#include <arch/segment.h>
#include <arch/system.h>
#include <arch/io.h>

seg_t membase, memend;  /* start and end segment of available main memory */
unsigned int heapsize;  /* max size of kernel near heap */
byte_t sys_caps;        /* system capabilities bits */
unsigned char arch_cpu; /* CPU type from cputype.S */
unsigned char arch_fpu; /* (ALCI, F1) maths coprocessor from cputype.S */
unsigned char cpu_wide; /* (ALCI, F1) 32-bit copies in fmemory.S (386 and later) */

unsigned int INITPROC setup_arch(void)
{
    unsigned int endbss, heapsegs;

#ifdef CONFIG_HW_COMPAQFAST
    outb_p(1,0xcf); /* Switch COMPAQ Deskpro to high speed */
#endif

    /*
     * Extend kernel data segment to maximum of 64K to make room for local heap.
     *
     * Set membase to beginning of available main memory, which
     * is directly after end of the kernel data segment.
     *
     * Set memend to end of available main memory.
     * If ramdisk configured, subtract space for it from end of memory.
     *
     * Calculate heapsize for near heap allocator.
     * Return start address for near heap allocator.
     */

#define SMALL_MEM_KB    288             /* (ALCI) 256K machines */
#define SMALL_MEM_HEAP  (32 * 1024U)    /* their kernel heap */
    /* Start heap allocations at even addresses */
    endbss = (unsigned int)(_endbss + 1) & ~1;

    /* Calculate size of heap, which extends end of kernel data segment */
#ifdef SETUP_HEAPSIZE
    heapsize = SETUP_HEAPSIZE;          /* may also be set via heap= in /bootopts */
#endif
#if !defined(SETUP_HEAPSIZE) && defined(CONFIG_ARCH_IBMPC)
    /* (ALCI) machines with up to 288K and no heap= option: a smaller kernel
     * heap (32K, with a 4K L1 cache, buffer_init) leaves room for sh and the
     * commands it starts */
    if (!heapsize && SETUP_MEM_KBYTES <= SMALL_MEM_KB)
        heapsize = SMALL_MEM_HEAP;
#endif
    if (heapsize) {
        heapsegs = (1 + ~endbss) >> 4;  /* max possible heap in segments*/
        if ((heapsize >> 4) < heapsegs) /* allow if less than max*/
            heapsegs = heapsize >> 4;
        membase = kernel_ds + heapsegs + (((unsigned int) (_endbss+15)) >> 4);
        heapsize = heapsegs << 4;
    } else {
        membase = kernel_ds + 0x1000;
        heapsize = 1 + ~endbss;
    }
    debug("endbss %x heap %x kdata size %x\n", endbss, heapsize, (membase-kernel_ds)<<4);

    memend = SETUP_MEM_KBYTES << 6;

#if defined(CONFIG_RAMDISK_SEGMENT) && (CONFIG_RAMDISK_SEGMENT > 0)
    if (CONFIG_RAMDISK_SEGMENT <= memend) {
        /* reduce top of memory by size of ram disk*/
        memend -= CONFIG_RAMDISK_SECTORS << 5;
    }
#endif

    arch_cpu = SETUP_CPU_TYPE;
#ifdef CONFIG_ARCH_IBMPC
    arch_fpu = setupb(0x21);
    cpu_wide = arch_cpu >= CPU_80386 && arch_cpu <= CPU_P6;
#endif
#ifdef SYS_CAPS
    sys_caps = SYS_CAPS;                /* custom system capabilities */
#else
    if (arch_cpu >= CPU_80286)          /* 80286+ IBM PC/AT capabilities or Unknown CPU */
        sys_caps = CAP_ALL;
#ifdef CONFIG_ARCH_IBMPC
    else {
        unsigned char __far *machine_type = _MK_FP(0xF000, 0xFFFE);
        if (*machine_type == 0xFC)      /* model AT */
            sys_caps |= CAP_KBD_LEDS;
    }
#endif
    debug("arch %d sys_caps %02x\n", arch_cpu, sys_caps);
#endif

    return endbss;                      /* used as start address in near heap init */
}

void INITPROC kernel_banner_arch(void) {
#ifdef CONFIG_ARCH_IBMPC
    static const char cpus[] = "8088\0\0\0\0" "8086\0\0\0\0" "V20\0\0\0\0\0" "V30\0\0\0\0\0"
        "80188\0\0\0" "80186\0\0\0" "80286\0\0\0" "80386\0\0\0" "80486\0\0\0" "Pentium\0" "P6\0\0\0\0\0\0";
    static const char fpus[] = "\0\0\0\0\0\0" "8087\0\0" "80287\0" "80387\0" "inside";
    /* (ALCI, F1) CPU and maths coprocessor by name */
    printk("PC/%cT class cpu %s", (sys_caps & CAP_PC_AT) ? 'A' : 'X',
        arch_cpu <= CPU_P6? cpus + arch_cpu * 8: "x86");
    if (arch_fpu)
        printk(" fpu %s", arch_fpu <= FPU_INTERNAL? fpus + arch_fpu * 6: "?");
    printk(", ");
#endif

#ifdef CONFIG_ARCH_PC98
    printk("PC-9801 cpu %d, ", arch_cpu);
#endif

#ifdef CONFIG_ARCH_8018X
    printk("8018X machine, ");
#endif

#ifdef CONFIG_ARCH_NECV25
    printk("NECV25 machine, cpu %d, ", arch_cpu);
#endif

#ifdef CONFIG_ARCH_SOLO86
    printk("Solo/86 machine, ");
#endif
}
