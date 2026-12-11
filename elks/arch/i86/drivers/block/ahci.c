/*
 * (ALCI) Native AHCI (SATA) disk access for 386 and later CPUs.
 *
 * On today's PCs the BIOS (or the CSM of UEFI firmware) reaches SATA disks
 * through AHCI. Each INT 13h call then costs a trip through the firmware;
 * here the kernel builds the command itself and lets the controller move
 * the data by DMA straight into the buffer.
 *
 * Nothing is set up from scratch: the port must be running with the
 * command list the firmware gave it. The driver writes its own command
 * into slot 0 of that list, as the firmware does for every call, so the
 * BIOS can still be used on the same port. A disk is taken over only when
 * the first sector read through the BIOS and through exactly one AHCI port
 * is the same; on any error the disk goes back to the BIOS for good.
 *
 * Registers are memory mapped (normally just under 4 GB): they are reached
 * in unreal mode with ahci_rd/ahci_wr (ahci-asm.S).
 */
#include <linuxmt/config.h>
#include <linuxmt/kernel.h>
#include <linuxmt/init.h>
#include <linuxmt/heap.h>
#include <linuxmt/sched.h>
#include <linuxmt/memory.h>
#include <linuxmt/string.h>
#include <linuxmt/genhd.h>
#include <linuxmt/timer.h>
#include <linuxmt/biosparm.h>
#include <arch/segment.h>
#include "ahci.h"

#ifdef CONFIG_BLK_DEV_AHCI

unsigned long __far ahci_pci_rd(unsigned long cfgaddr);
void __far ahci_pci_wr(unsigned long cfgaddr, unsigned long val);
unsigned long __far ahci_rd(unsigned long addr);
void __far ahci_wr(unsigned long addr, unsigned long val);

/* port registers */
#define PxCLB   0x00
#define PxCLBU  0x04
#define PxIS    0x10
#define PxIE    0x14
#define PxCMD   0x18
#define PxTFD   0x20
#define PxSIG   0x24
#define PxSSTS  0x28
#define PxSERR  0x30
#define PxCI    0x38

#define CMD_TABLE   0x90        /* command FIS area 0x80 + one PRD entry */

unsigned char ahci_drive;       /* BIOS drive taken over, 0 = none */
static unsigned long port;      /* registers of its port */
static unsigned long slot0;     /* command header 0 of the port's list */
static unsigned char *ctab;     /* command table, 128-byte aligned */
static unsigned long ctab_phys;

static unsigned long AHCIPROC chs_lba(struct drive_infot *drivep, unsigned int cylinder,
        unsigned int head, unsigned int sector)
{
    return ((unsigned long)cylinder * drivep->heads + head) * drivep->sectors + sector - 1;
}

/* bios_disk_rw for the disk taken over: to or from seg:offset; 0 = done */
int AHCIPROC ahci_chs_rw(int write, unsigned int count, unsigned int cylinder,
        unsigned int head, unsigned int sector, unsigned int seg, unsigned int offset,
        struct drive_infot *drivep)
{
    return ahci_rw_phys(write, count, chs_lba(drivep, cylinder, head, sector),
        ((unsigned long)seg << 4) + offset);
}

/* do_readwrite for the disk taken over: to or from buf in seg, which may be
 * a buffer in extended memory (seg is then its linear address); 0 = done,
 * 1 = not done (the caller goes through the BIOS) */
int AHCIPROC ahci_readwrite(struct drive_infot *drivep, int write, unsigned int count,
        unsigned int cylinder, unsigned int head, unsigned int sector,
        char *buf, ramdesc_t seg)
{
    unsigned long phys;

    if (seg >> 16) {
        if (xms_enabled != XMS_UNREAL)
            return 1;
        phys = seg + (unsigned int)buf;
    } else
        phys = ((unsigned long)(seg_t)seg << 4) + (unsigned int)buf;
    return ahci_rw_phys(write, count, chs_lba(drivep, cylinder, head, sector), phys);
}

/* read or write count sectors at lba, to or from a physical address
 * (also in extended memory); 0 = done */
int AHCIPROC ahci_rw_phys(int write, unsigned int count, unsigned long lba,
        unsigned long phys)
{
    unsigned char *f = ctab;
    unsigned long *prd = (unsigned long *)(ctab + 0x80);
    jiff_t timeout;

    enable_unreal_mode();       /* a BIOS call may have reset the limits */
    memset(f, 0, CMD_TABLE);
    f[0] = 0x27;                /* host to device register FIS */
    f[1] = 0x80;                /* command */
    f[2] = write? 0x35: 0x25;   /* WRITE/READ DMA EXT */
    f[4] = (unsigned char)lba;
    f[5] = (unsigned char)(lba >> 8);
    f[6] = (unsigned char)(lba >> 16);
    f[7] = 0x40;                /* LBA */
    f[8] = (unsigned char)(lba >> 24);
    f[12] = (unsigned char)count;
    f[13] = count >> 8;
    prd[0] = phys;
    prd[3] = ((unsigned long)count << 9) - 1;

    ahci_wr(slot0, 5 | (write? 0x40: 0) | (1UL << 16));  /* 5 dwords, 1 PRD */
    ahci_wr(slot0 + 4, 0);
    ahci_wr(slot0 + 8, ctab_phys);
    ahci_wr(slot0 + 12, 0);
    ahci_wr(port + PxIS, 0xFFFFFFFFUL);
    ahci_wr(port + PxCI, 1);

    timeout = jiffies + 5 * HZ;
    while (ahci_rd(port + PxCI) & 1) {
        if ((ahci_rd(port + PxIS) & (1UL << 30)) || time_after(jiffies, timeout))
            goto fail;
    }
    if (!(ahci_rd(port + PxTFD) & 0x01))
        return 0;
fail:
    printk("ahci: %s error at %lu, disk back to BIOS\n", write? "write": "read", lba);
    ahci_drive = 0;
    return 1;
}

/* the AHCI controller on PCI buses 0-7, 0 if none */
static unsigned long INITPROC find_abar(void)
{
    unsigned long a, id;
    int bus, dev, fn;

    for (bus = 0; bus < 8; bus++) {
        for (dev = 0; dev < 32; dev++) {
            for (fn = 0; fn < 8; fn++) {
                a = 0x80000000UL | ((unsigned long)bus << 16) | ((unsigned long)dev << 11) | ((unsigned)fn << 8);
                id = ahci_pci_rd(a);
                if ((unsigned int)id == 0xFFFF) {
                    if (!fn) break;
                    continue;
                }
                if ((ahci_pci_rd(a + 8) >> 8) == 0x010601UL) {  /* SATA, AHCI */
                    unsigned long abar = ahci_pci_rd(a + 0x24) & 0xFFFFFFF0UL;
                    if (abar) {
                        /* memory space and bus master on */
                        ahci_pci_wr(a + 4, ahci_pci_rd(a + 4) | 6);
                        return abar;
                    }
                }
                if (!fn && !(ahci_pci_rd(a + 0x0C) & 0x00800000UL))
                    break;                              /* single function */
            }
        }
    }
    return 0;
}

void INITPROC ahci_init(struct drive_infot *drivep, int ndrives)
{
    unsigned long abar, pi, p, found_port = 0, found_slot0 = 0;
    unsigned char __far *bios = _MK_FP(DMASEG, 0);
    unsigned char __far *mine = _MK_FP(DMASEG, 512);
    unsigned char *mem;
    int d, n, i, matches;

    if (arch_cpu < CPU_80386 || !ndrives)
        return;
    enable_unreal_mode();
    abar = find_abar();
    if (!abar || !(ahci_rd(abar + 0x04) & 0x80000000UL))   /* GHC.AE */
        return;
    pi = ahci_rd(abar + 0x0C);

    mem = heap_alloc(CMD_TABLE + 127, HEAP_TAG_DRVR);
    if (!mem)
        return;
    ctab_phys = (((unsigned long)kernel_ds << 4) + (unsigned int)mem + 127) & ~127UL;
    ctab = mem + (unsigned int)(ctab_phys - (((unsigned long)kernel_ds << 4) + (unsigned int)mem));

    for (d = 0; d < ndrives; d++, drivep++) {
        if (!(bios_edd_drives & (1 << d)))
            continue;
        if (bios_disk_rw(BIOSHD_READ, 1, 0x80 + d, 0, 0, 1, DMASEG, 0, drivep))
            continue;
        matches = 0;
        for (n = 0; n < 32; n++) {
            if (!(pi & (1UL << n)))
                continue;
            p = abar + 0x100 + (n << 7);
            if ((ahci_rd(p + PxSSTS) & 0x0F) != 3       /* device present */
             || ahci_rd(p + PxSIG) != 0x00000101UL      /* ATA disk */
             || !(ahci_rd(p + PxCMD) & 1)               /* running */
             || ahci_rd(p + PxCLBU))                    /* list under 4 GB */
                continue;
            port = p;
            slot0 = ahci_rd(p + PxCLB);
            ahci_wr(p + PxIE, 0);                       /* polled */
            ahci_drive = 0x80 + d;                      /* for the error path */
            if (ahci_rw_phys(0, 1, 0, ((unsigned long)DMASEG << 4) + 512))
                continue;
            for (i = 0; i < 512 && bios[i] == mine[i]; i++)
                ;
            if (i == 512) {
                matches++;
                found_port = p;
                found_slot0 = slot0;
            }
        }
        ahci_drive = 0;
        if (matches == 1) {
            port = found_port;
            slot0 = found_slot0;
            ahci_drive = 0x80 + d;
            printk("ahci: hd%c on port %d, native\n", 'a' + d,
                (int)((found_port - abar - 0x100) >> 7));
            return;
        }
    }
    heap_free(mem);
}

#endif
