#ifndef AHCI_H
#define AHCI_H
/*
 * (ALCI) Native AHCI (SATA) disk access for 386 and later CPUs.
 *
 * The BIOS keeps finding and booting the disk; when a hard disk that the
 * BIOS reaches through INT 13h is found to sit on an AHCI port that the
 * firmware has left running, its reads and writes go straight to the
 * controller (DMA into the caller's buffer) instead of through the BIOS.
 * The code lives in .fartext.drv.ahci, given back at boot when no disk
 * is taken over.
 */
#ifdef CONFIG_BLK_DEV_AHCI
#include <linuxmt/init.h>
#include <linuxmt/biosparm.h>

#ifdef CONFIG_FARTEXT_KERNEL
#define AHCIPROC __far __attribute__ ((far_section, noinline, section (".fartext.drv.ahci")))
#else
#define AHCIPROC
#endif

extern unsigned char ahci_drive;        /* BIOS drive taken over, 0 = none */

int AHCIPROC ahci_chs_rw(int write, unsigned int count, unsigned int cylinder,
        unsigned int head, unsigned int sector, unsigned int seg, unsigned int offset,
        struct drive_infot *drivep);
int AHCIPROC ahci_readwrite(struct drive_infot *drivep, int write, unsigned int count,
        unsigned int cylinder, unsigned int head, unsigned int sector,
        char *buf, ramdesc_t seg);
int AHCIPROC ahci_rw_phys(int write, unsigned int count, unsigned long lba,
        unsigned long phys);
void INITPROC ahci_init(struct drive_infot *drivep, int ndrives);

#endif
#endif
