/*
 * bioshd.c - ELKS floppy and hard disk driver - uses BIOS
 *
 * Driver Copyright (C) 1994 Yggdrasil Computing, Inc.
 * Extended and modified for Linux 8086 by Alan Cox.
 *
 * Originally from
 * doshd.c copyright (C) 1994 Yggdrasil Computing, Incorporated
 * 4880 Stevens Creek Blvd. Suite 205
 * San Jose, CA 95129-1034
 * USA
 *
 * Tel (408) 261-6630
 * Fax (408) 261-6631
 *
 * This file is part of the Linux Kernel
 *
 * Linux is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2, or (at your option)
 * any later version.
 *
 * Linux is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with Linux; see the file COPYING.  If not, write to
 * the Free Software Foundation, 675 Mass Ave, Cambridge, MA 02139, USA.
 *
 * Enhanced by Greg Haerr Oct 2020: add track cache, XT fixes, custom DDPT
 */

#include <linuxmt/config.h>
#include <linuxmt/kernel.h>
#include <linuxmt/sched.h>
#include <linuxmt/errno.h>
#include <linuxmt/genhd.h>
#include <linuxmt/biosparm.h>
#include <linuxmt/major.h>
#include <linuxmt/fs.h>
#include <linuxmt/string.h>
#include <linuxmt/mm.h>
#include <linuxmt/segment.h>
#include <linuxmt/timer.h>
#include <linuxmt/devnum.h>
#include <linuxmt/debug.h>

#include <arch/io.h>
#include <arch/segment.h>
#include <arch/system.h>
#include <arch/irq.h>
#include <arch/ports.h>
#include "bioshd.h"
#include "ahci.h"

#define PER_DRIVE_INFO  1       /* =1 for per-line display of drive info at init */
#define DEBUG_PROBE     0       /* =1 to display more floppy probing information */
#define FORCE_PROBE     0       /* =1 to force floppy probing */
#define TRACK_SPLIT_BLK 0       /* =1 to read extra sector on track split block */
#define SPLIT_BLK       0       /* =1 to read extra sector on single split block */
#define FULL_TRACK      0       /* =1 to read full tracks when track caching */
#define MAX_ERRS        5       /* maximum sector read/write error retries */

#define MAJOR_NR        BIOSHD_MAJOR
#include "blk.h"

struct elks_disk_parms {
    __u16 track_max;            /* number of tracks, little-endian */
    __u8 sect_max;              /* number of sectors per track */
    __u8 head_max;              /* number of disk sides/heads */
    __u8 size;                  /* size of parameter block (everything before
                                   this point) */
    __u8 marker[2];             /* should be "eL" */
} __attribute__((packed));

static char bioshd_initialized;
static char mbr_modified;
static int fd_count;                    /* number of floppy disks */
static int hd_count;                    /* number of hard disks */

static int access_count[NUM_DRIVES];    /* device open count */
static struct drive_infot drive_info[NUM_DRIVES];        /* operating drive info */
static struct hd_struct part[NUM_DRIVES << MINOR_SHIFT]; /* partitions start, size*/
static struct drive_infot *cache_drive;
#ifdef CONFIG_TRACK_CACHE
/* (ALCI) The track cache is cut in units of 9 sectors (a 720K track). Each
 * read takes the units it needs where the cached reads overlapped are the
 * least recently used, so a few tracks used in turn stay cached.
 * During boot it is a larger buffer taken from the top of main memory (boot
 * cache), given back when the first getty starts, or as soon as an allocation
 * would fail without it (machines with little memory):
 * boot alternates between the inode table, directories and files, and a
 * one-track cache read the same tracks again.
 */
#define TC_UNIT         9               /* sectors per unit */
#ifndef BOOT_CACHE_UNITS
#define BOOT_CACHE_UNITS 6              /* 27 KB */
#endif
#define TC_MAXU         (BOOT_CACHE_UNITS > 2? BOOT_CACHE_UNITS: 2)

static seg_t tc_seg = TRACKSEG;         /* track cache segment */
static unsigned tc_bytes = TRACKSEGSZ;  /* track cache size */
static sector_t slot_start[TC_MAXU], slot_end[TC_MAXU]; /* by first unit */
static char slot_ok[TC_MAXU];
static unsigned slot_use[TC_MAXU], slot_clock;
static int tc_last;                     /* units of the last read */
#endif
       struct drive_infot *last_drive;  /* set to last drivep-> used in read/write */
extern struct drive_infot fd_types[];   /* BIOS floppy formats */

static int bioshd_open(struct inode *, struct file *);
static void bioshd_release(struct inode *, struct file *);
static int bioshd_ioctl(struct inode *, struct file *, unsigned int, unsigned int);

struct gendisk bioshd_gendisk = {
    MAJOR_NR,                   /* Major number */
    "hd",                       /* Major name */
    MINOR_SHIFT,                /* Bits to shift to get real from partition */
    1 << MINOR_SHIFT,           /* maximum number of partitions per drive */
    NUM_DRIVES,                 /* maximum number of drives */
    part,                       /* partition table */
    0,                          /* hd drives found */
    drive_info                  /* fd/hd drive CHS and type */
};

static void BFPROC set_cache_invalid(void)
{
    if (cache_drive) debug_cache("INV%d ", bios_drive_map[cache_drive - drive_info]);
    cache_drive = NULL;
#ifdef CONFIG_TRACK_CACHE
    for (int u = 0; u < TC_MAXU; u++)
        slot_ok[u] = 0;
#endif
}

#ifdef CONFIG_BLK_DEV_BFD
static int BFPROC read_sector(int drive, int cylinder, int sector)
{
    int count = 2;              /* one retry on probe or boot sector read */

    struct drive_infot *drivep = &drive_info[DRIVE_FD0+drive];
#ifdef CONFIG_ARCH_PC98
    drive = bios_drive_map[DRIVE_FD0+drive];
#endif

    set_cache_invalid();
    do {
        set_irq();
        bios_set_ddpt(36);      /* set to large value to avoid BIOS issues*/
        if (!bios_disk_rw(BIOSHD_READ, 1, drive, cylinder, 0, sector, DMASEG, 0, drivep))
            return 0;           /* everything is OK */
        bios_disk_reset(drive);
    } while (--count > 0);
    return 1;                   /* error */
}

static void BFPROC probe_floppy(int target, struct hd_struct *hdp)
{
    /* Check for disk type */

    /* I guess it works now as it should. Tested under dosemu with 720Kb,
     * 1.2 MB and 1.44 MB floppy image and works fine - Blaz Antonic
     */
    if (target >= DRIVE_FD0) {          /* the floppy drives */
        register struct drive_infot *drivep = &drive_info[target];

        /* probing range can be easily extended by adding more values to these
         * two lists and adjusting for loop' parameters in line 433 and 446 (or
         * somewhere near)
         */
#ifdef CONFIG_ARCH_PC98
        static unsigned char sector_probe[4] = { 8, 9, 15, 18 };
        static unsigned char track_probe[2] = { 77, 80 };
#else
        static unsigned char sector_probe[5] = { 8, 9, 15, 18, 36 };
        static unsigned char track_probe[2] = { 40, 80 };
#endif
        int count, found_PB = 0;

        target &= FD_DRIVES - 1;

#if !FORCE_PROBE
        /* Try to look for an ELKS or DOS parameter block in the first sector.
         * If it exists, we can obtain the disk geometry from it.
         */
        if (!read_sector(target, 0, 1)) {
            struct elks_disk_parms __far *parms = _MK_FP(DMASEG, drivep->sector_size -
                2 - sizeof(struct elks_disk_parms));

            /* first check for ELKS parm block */
            if (parms->marker[0] == 'e' && parms->marker[1] == 'L'
                && parms->size >= offsetof(struct elks_disk_parms, size)) {
                drivep->cylinders = parms->track_max;
                drivep->sectors = parms->sect_max;
                drivep->heads = parms->head_max;

                if (drivep->cylinders != 0 && drivep->sectors != 0 &&
                    drivep->heads != 0) {
                    found_PB = 1;
#if DEBUG_PROBE
                    printk("fd: found valid ELKS CHS %d,%d,%d disk parameters on /dev/fd%d "
                        "boot sector\n", drivep->cylinders, drivep->heads, drivep->sectors,
                        target);
#endif
                    goto got_geom;
                }
            }

            /* Check for valid FAT v3.31+ BPB in boot sector */
            unsigned char __far *boot = _MK_FP(DMASEG, 0);
            if (((boot[3] == 'M' && boot[4] == 'S') ||      /* OEM 'MSDOS' */
                 (boot[3] == 'I' && boot[4] == 'B'))     && /* or 'IBM' */
                boot[0x10] && !boot[0x19] && !boot[0x1B] && /* nzfat, hi head/spt 0 */
                (boot[0x1A] == 1 || boot[0x1A] == 2)     && /* 1 or 2 heads */
                (boot[0x18] == 8 || boot[0x18] == 9 ||      /* valid # sectors */
                 boot[0x18] == 15 || boot[0x18] == 18 || boot[0x18] == 36)) {

                drivep->sectors = boot[0x18];           /* bpb_sec_per_trk */
                drivep->heads = boot[0x1A];             /* bpb_num_heads */
                unsigned char media = boot[0x15];       /* bpb_media_byte */
                drivep->cylinders =
                        (media == 0xFD)? 40:
#ifdef CONFIG_ARCH_PC98
                        (media == 0xFE)? 77:            /* FD1232 is 77 tracks */
#endif
                                         80;
                found_PB = 2;
#if DEBUG_PROBE
                printk("fd: found valid FAT CHS %d,%d,%d disk parameters on /dev/fd%d "
                   "boot sector\n", drivep->cylinders, drivep->heads, drivep->cylinders,
                    target);
#endif
                goto got_geom;
            }
        }
#if DEBUG_PROBE
        else {
            printk("fd: can't read boot sector\n");
        }
#endif
#endif /* FORCE_PROBE */

#if DEBUG_PROBE
        printk("fd: probing disc in /dev/fd%d\n", target);
#endif
        drivep->heads = 2;

        /* First probe for cylinder number. We probe on sector 1, which is
         * safe for all formats, and if we get a seek error, we assume that
         * the previous format is the correct one.
         */

        count = 0;
#ifdef CONFIG_ARCH_PC98
        int pc98_720KB = 0;
        do {
            if (count)
                bios_switch_device98(target, 0x30, drivep);  /* 1.44 MB */
            /* skip probing first entry */
            if (count && read_sector(target, track_probe[count] - 1, 1)) {
                bios_switch_device98(target, 0x10, drivep);  /* 720 KB */
                if (read_sector(target, track_probe[count] - 1, 1))
                    bios_switch_device98(target, 0x90, drivep);  /* 1.200 MB or 1.232 MB */
                else
                    pc98_720KB = 1;
            }
        } while (++count < sizeof(track_probe)/sizeof(track_probe[0]));
#else
        do {
            /* skip probing first entry */
            if (count) {
                int res = read_sector(target, track_probe[count] - 1, 1);
#if DEBUG_PROBE
                printk("CYL %d %s, ", track_probe[count]-1, res? "fail": "ok");
#endif
                if (res)
                    break;
            }
            drivep->cylinders = track_probe[count];
        } while (++count < sizeof(track_probe)/sizeof(track_probe[0]));
#endif

        /* Next, probe for sector number. We probe on track 0, which is
         * safe for all formats, and if we get a seek error, we assume that
         * the previous successfully probed format is the correct one, or if none,
         * use the BIOS disk parameters.
         */

        count = 0;
#ifdef CONFIG_ARCH_PC98
        do {
            if (count == 3)
                bios_switch_device98(target, 0x30, drivep);  /* 1.44 MB */
            /* skip reading first entry */
            if ((count == 3) && read_sector(target, 0, sector_probe[count])) {
                if (pc98_720KB) {
                    bios_switch_device98(target, 0x10, drivep);  /* 720 KB */
                    /* Read BPB to find 8 sectors, 640KB format. Currently, it is not supported */
                    unsigned char __far *boot = _MK_FP(DMASEG, 0);
                    if (!read_sector(target, 0, 1) && (boot[24] == 8))
                        bios_switch_device98(target, 0x90, drivep);
                }
                else
                    bios_switch_device98(target, 0x90, drivep);  /* 1.200 MB or 1.232 MB */
            }
        } while (++count < sizeof(sector_probe)/sizeof(sector_probe[0]));
#else
        do {
            int res = read_sector(target, 0, sector_probe[count]);
#if DEBUG_PROBE
            printk("SEC %d %s, ", sector_probe[count], res? "fail": "ok");
#endif
            if (res) {
                if (count == 0) {       /* failed on first sector read, use BIOS parms */
                    printk("fd: disc probe failed, using BIOS settings\n");
                    *drivep = fd_types[drivep->fdtype];
                    goto got_geom;
                }
                break;
            }
            drivep->sectors = sector_probe[count];
        } while (++count < sizeof(sector_probe)/sizeof(sector_probe[0]));
#endif

#if DEBUG_PROBE
        printk("\n");
#endif

    got_geom:
        printk("fd%d: %s has %d cylinders, %d heads, and %d sectors\n", target,
            (found_PB == 2)? "DOS format," :
            (found_PB == 1)? "ELKS bootable,": "probed, probably",
            drivep->cylinders, drivep->heads, drivep->sectors);
        hdp->start_sect = 0;
        hdp->nr_sects = ((sector_t)(drivep->sectors * drivep->heads)) *
                        ((sector_t)drivep->cylinders);
    }
}
#endif /* CONFIG_BLK_DEV_BFD*/

static int bioshd_open(struct inode *inode, struct file *filp)
{
    int minor = MINOR(inode->i_rdev);
    struct hd_struct *hdp = &part[minor];
    int target = minor >> MINOR_SHIFT;

    if (!bioshd_initialized || target >= NUM_DRIVES || hdp->start_sect == NOPART)
        return -ENXIO;
#if defined(CONFIG_BLK_DEV_FD) && !defined(CONFIG_EXEC_LOWMEM)
    /* (ALCI) the direct floppy driver owns the FDC interrupt while open:
     * BIOS floppy I/O would then fail or mix the track caches */
    if (target >= DRIVE_FD0 && df_in_use()) {
        printk("fd%d: busy, the df driver has the controller: use /dev/df%d\n",
            target - DRIVE_FD0, target - DRIVE_FD0);
        return -EBUSY;
    }
#endif

    if (++access_count[target] == 1) {
#ifdef CONFIG_BLK_DEV_BFD
        probe_floppy(target, hdp);      /* probe only on initial open */
#endif
    }
    if (mbr_modified && target < DRIVE_FD0) {
        init_partitions(&bioshd_gendisk);
        mbr_modified = 0;
    }

    inode->i_size = hdp->nr_sects * drive_info[target].sector_size;
    /* limit inode size to max filesize for CHS >= 4MB (2^22)*/
    if (hdp->nr_sects >= 0x00400000L)   /* 2^22*/
        inode->i_size = 0x7ffffffL;     /* 2^31 - 1*/
    return 0;
}

static void bioshd_release(struct inode *inode, struct file *filp)
{
    kdev_t dev = inode->i_rdev;
    int target = DEVICE_NR(dev);

    if (--access_count[target] == 0) {
        fsync_dev(dev);
        invalidate_inodes(dev);
        invalidate_buffers(dev);
    }
}

static struct file_operations bioshd_fops = {
    NULL,                       /* lseek - default */
    block_read,                 /* read - general block-dev read */
    block_write,                /* write - general block-dev write */
    NULL,                       /* readdir */
    NULL,                       /* select */
    bioshd_ioctl,               /* ioctl */
    bioshd_open,                /* open */
    bioshd_release              /* release */
};

struct gendisk * INITPROC bioshd_init(void)
{
#if defined(CONFIG_BLK_DEV_BFD) || defined(CONFIG_BLK_DEV_BFD_HARD)
    if (dev_disabled(DEV_FD0))
        printk("fd0: disabled\n");
    else
        fd_count = bios_getfdinfo(&drive_info[DRIVE_FD0]);
#endif
#ifdef CONFIG_BLK_DEV_BHD
    if (dev_disabled(DEV_HDA))
        printk("hda: disabled\n");
    else
        hd_count = bioshd_gendisk.nr_hd = bios_gethdinfo(&drive_info[DRIVE_HD0]);
#ifdef CONFIG_BLK_DEV_AHCI
    ahci_init(&drive_info[DRIVE_HD0], hd_count);
#endif
#endif

    if (!(fd_count + hd_count))
        return NULL;

    /* FIXME perhaps remove for speed on floppy boot*/
    outb_p(0x0C, FDC_DOR);      /* FD motors off, enable IRQ and DMA*/

#ifdef PER_DRIVE_INFO
    {
        show_drive_info(&drive_info[DRIVE_HD0], "hd", 0, hd_count, "\n");
        show_drive_info(&drive_info[DRIVE_FD0], "fd", 0, fd_count, "\n");
    }
#else /* one line version */
#ifdef CONFIG_BLK_DEV_BFD
#ifdef CONFIG_BLK_DEV_BHD
    printk("bioshd: %d floppy drive%s and %d hard drive%s\n",
           fd_count, fd_count == 1 ? "" : "s",
           hd_count, hd_count == 1 ? "" : "s");
#else
    printk("bioshd: %d floppy drive%s\n",
           fd_count, fd_count == 1 ? "" : "s");
#endif
#else
#ifdef CONFIG_BLK_DEV_BHD
    printk("bioshd: %d hard drive%s\n",
           hd_count, hd_count == 1 ? "" : "s");
#endif
#endif
#endif /* PER_DRIVE_INFO */

    if (register_blkdev(MAJOR_NR, DEVICE_NAME, &bioshd_fops))
        return NULL;
    blk_dev[MAJOR_NR].request_fn = DEVICE_REQUEST;

    bios_copy_ddpt();       /* make a RAM copy of the disk drive parameter table*/
    bioshd_initialized = 1;
    return &bioshd_gendisk;
}

static int bioshd_ioctl(struct inode *inode, struct file *file, unsigned int cmd,
    unsigned int arg)
{
    int dev;

    /* get sector size called with NULL inode and arg = superblock s_dev */
    if (cmd == IOCTL_BLK_GET_SECTOR_SIZE)
        return drive_info[DEVICE_NR(arg)].sector_size;

    if (!inode)
        return -EINVAL;

    dev = DEVICE_NR(inode->i_rdev);
    if (dev >= ((dev < DRIVE_FD0) ? hd_count : (DRIVE_FD0 + fd_count)))
        return -ENODEV;

    switch (cmd) {
    case HDIO_GETGEO:   /* need this one for the fdisk/sys/makeboot commands */
        return ioctl_hdio_geometry(&bioshd_gendisk, inode->i_rdev,
            (struct hd_geometry *)arg);
    }
    return -EINVAL;
}

/* calculate CHS and sectors remaining for track read */
static void BFPROC get_chst(struct drive_infot *drivep, sector_t *start_sec,
    unsigned int *c, unsigned int *h, unsigned int *s, unsigned int *t, int fulltrack)
{
    sector_t start = *start_sec;
    sector_t tmp;
    int extra = 0;

    *s = (unsigned int) (start % drivep->sectors) + 1;
    tmp = start / drivep->sectors;
    *h = (unsigned int) (tmp % drivep->heads);
    *c = (unsigned int) (tmp / drivep->heads);
    *t = drivep->sectors - *s + 1;

#if TRACK_SPLIT_BLK
    extra = (drivep->sectors & 1) && *h == 0;
    if (extra) (*t)++;
#elif SPLIT_BLK
    extra = (drivep->sectors & 1) && *h == 0 && *s == drivep->sectors;
    if (extra) (*t)++;
#endif
#if FULL_TRACK
    if (fulltrack) {
        int save = *s;
        int max_sectors = TRACKSEGSZ / drivep->sector_size;
        if (*s - 1 < max_sectors) { /* adjust start sector backwards for full track read*/
            *s = 1;
            *t = max_sectors;
        } else {                    /* likely 2880k: limit to size of TRACKSEG buffer */
            *s = max_sectors + 1;
            *t = drivep->sectors - *s + 1;
        }
        *start_sec -= save - *s;
    }
#endif
    if (extra) debug_cache2("bioshd: lba %ld is CHS %d/%d/%d remaining sectors %d\n",
        start, *c, *h, *s, *t);
}

static char wp_hit;          /* (ALCI) the last write failed: write-protected */
void write_protected(kdev_t dev);

/* do disk I/O, return # sectors read/written */
static int BFPROC do_readwrite(struct drive_infot *drivep, sector_t start, char *buf,
        ramdesc_t seg, int cmd, unsigned int count)
{
    int drive, error, errs;
    unsigned int cylinder, head, sector, this_pass;
    unsigned int segment, offset;
    unsigned int physaddr;
    size_t end;
    int usedmaseg, emsio = 0;

    drive = bios_drive_map[drivep - drive_info];
    get_chst(drivep, &start, &cylinder, &head, &sector, &this_pass, 0);

    /* limit I/O to requested sector count*/
    if (this_pass > count) this_pass = count;
    if (cmd == READ) debug_bios("bioshd(%x): read lba %ld count %d\n",
                        drive, start, this_pass);

#ifdef CONFIG_BLK_DEV_AHCI
    /* (ALCI) disk taken over by the AHCI driver: DMA straight to the buffer,
     * also one in extended memory; if it cannot, go on through the BIOS */
    if ((drive & 0x80) && drive == ahci_drive
     && !ahci_readwrite(drivep, cmd == WRITE, this_pass, cylinder, head, sector, buf, seg)) {
        error = usedmaseg = emsio = 0;
        goto done;
    }
#endif
#pragma GCC diagnostic ignored "-Wshift-count-overflow"
    usedmaseg = seg >> 16; /* will be nonzero only if XMS configured and XMS buffer */
#if defined(CONFIG_FS_XMS) && !defined(CONFIG_286_PMODE)
    if (usedmaseg && xms_enabled == XMS_EMS) {
        /* (ALCI, B3) EMS buffer: transfer straight to its page in the frame */
        unsigned int room;
        segment = ems_io_map(seg + (unsigned int)buf, &offset, &room);
        if (this_pass > room / drivep->sector_size)
            this_pass = room / drivep->sector_size;
        usedmaseg = 0;
        emsio = 1;
    } else
#endif
    if (!usedmaseg) {
        /* check for 64k I/O overlap */
        physaddr = (seg << 4) + (unsigned int)buf;
        end = this_pass * drivep->sector_size - 1;
        usedmaseg = (physaddr + end < physaddr);
        debug_blk("bioshd: %p:%p = %p count %d wrap %d\n",
            (unsigned int)seg, buf, physaddr, this_pass, usedmaseg);
    }
    if (emsio)
        ;
    else if (usedmaseg) {
        segment = DMASEG;           /* if xms buffer use DMASEG*/
        offset = 0;
        if (cmd == WRITE)           /* copy xms buffer down before write*/
            xms_fmemcpyw(0, DMASEG, buf, seg, this_pass*(drivep->sector_size >> 1));
        //set_cache_invalid();      /* don't invalidate cache - not shared */
    } else {
        segment = (seg_t)seg;
        offset = (unsigned) buf;
    }
    errs = 0;               /* BIOS disk reads should be retried at least five times */
    do {
        debug_cache("%s%s%d CHS %d/%d/%d count %d\n",
            cmd==WRITE? "WR": "RD", usedmaseg? "X": "", drive, cylinder, head, sector,
                this_pass);
        debug_bios("bioshd(%x): cmd %d CHS %d/%d/%d count %d\n",
            drive, cmd, cylinder, head, sector, this_pass);

        bios_set_ddpt(drivep->sectors);
        error = bios_disk_rw(cmd == WRITE? BIOSHD_WRITE: BIOSHD_READ, this_pass,
                                drive, cylinder, head, sector, segment, offset, drivep);
        if (error && cmd == WRITE && bios_disk_status() == BIOS_WRITE_PROTECTED) {
            wp_hit = 1;             /* (ALCI) retries cannot help */
            break;
        }
        if (error) {
            printk("bioshd(%x): cmd %d retry #%d CHS %d/%d/%d count %d\n",
                drive, cmd, errs + 1, cylinder, head, sector, this_pass);
            bios_disk_reset(drive);
            if (error == -1) errs = MAX_ERRS;   /* no retries on cylinder > 1023 error */
        }
    } while (error && ++errs < MAX_ERRS);       /* On error, retry up to MAX_ERRS times */
#ifdef CONFIG_BLK_DEV_AHCI
done:
#endif
    last_drive = drivep;
#if defined(CONFIG_FS_XMS) && !defined(CONFIG_286_PMODE)
    if (emsio)
        ems_io_done();
#endif

    if (cmd == WRITE && drivep == cache_drive) {
#ifdef CONFIG_TRACK_CACHE
        if (write_group) {          /* (ALCI, B2) drop only what was overwritten */
            for (int u = 0; u < TC_MAXU; u++)
                if (slot_ok[u] && slot_start[u] < start + this_pass && start <= slot_end[u])
                    slot_ok[u] = 0;
        } else
#endif
        set_cache_invalid();        /* cache not updated on write so invalidate */
    }

    if (error) return 0;            /* error message in blk.h */

    if (usedmaseg) {
        if (cmd == READ)            /* copy DMASEG up to xms*/
            xms_fmemcpyw(buf, seg, 0, DMASEG, this_pass*(drivep->sector_size >> 1));
        //set_cache_invalid();      /* don't invalidate cache - not shared */
    }
    return this_pass;
}

#ifdef CONFIG_TRACK_CACHE               /* use track-sized sector cache*/
static int no_multitrack;           /* BIOS failed a read across heads */
static sector_t cache_endsector;    /* last sector of the last track read */

char bioshd_boot_cache_on;              /* tested by exec */
#if !defined(CONFIG_286_PMODE) && BOOT_CACHE_UNITS > 2
#define BOOT_CACHE
static segment_s *boot_cache;
segment_s *seg_alloc_top(segext_t size, word_t type);
static char boot_cache_tried;
#endif

/* give the boot cache back, return 1 if there was one */
int bioshd_release_boot_cache(void)
{
#ifdef BOOT_CACHE
    if (boot_cache) {
        set_cache_invalid();
        seg_free(boot_cache);
        boot_cache = 0;
        bioshd_boot_cache_on = 0;
        tc_seg = TRACKSEG;
        tc_bytes = TRACKSEGSZ;
        return 1;
    }
#endif
    return 0;
}

#ifdef BOOT_CACHE

static void BFPROC boot_cache_get(void)
{
    boot_cache_tried = 1;
    boot_cache = seg_alloc_top(BOOT_CACHE_UNITS * TC_UNIT * (512 >> 4), SEG_FLAG_EXTBUF);
    if (boot_cache) {
        set_cache_invalid();
        tc_seg = boot_cache->base;
        tc_bytes = BOOT_CACHE_UNITS * TC_UNIT * 512U;
        bioshd_boot_cache_on = 1;
    }
}
#endif

/* units used by a cached read */
static int BFPROC slot_units(int u)
{
    return (int)(slot_end[u] - slot_start[u]) / TC_UNIT + 1;
}

/* (ALCI) units for n sectors of 512 bytes in the track cache: those whose
 * cached reads were used longest ago, not across a 64K boundary (DMA) */
static int BFPROC tc_choose(unsigned int n)
{
    int units = tc_bytes / (512 * TC_UNIT), need = (n + TC_UNIT - 1) / TC_UNIT;
    int u, v, best = -1;
    unsigned age, best_age = 0xffff;
    unsigned long phys;

    for (u = 0; u + need <= units; u++) {
        phys = ((unsigned long)tc_seg << 4) + (unsigned long)u * TC_UNIT * 512;
        if ((phys ^ (phys + (unsigned long)n * 512 - 1)) & 0xF0000L)
            continue;
        age = 0;
        for (v = 0; v < units; v++)
            if (slot_ok[v] && v < u + need && u < v + slot_units(v) && slot_use[v] + 1 > age)
                age = slot_use[v] + 1;
        if (age < best_age) {
            best_age = age;
            best = u;
        }
    }
    return best;
}

/* read from start sector to end of track into TRACKSEG track buffer, no retries*/
static void BFPROC do_readtrack(struct drive_infot *drivep, sector_t start)
{
    unsigned int cylinder, head, sector, num_sectors;
    int drive = drivep - drive_info;
    int error, errs = 0;
    int u, v, need, units;
    unsigned long phys;

    drive = bios_drive_map[drive];
    get_chst(drivep, &start, &cylinder, &head, &sector, &num_sectors, 1);

    /* When reading sequentially (this track follows the last one read) and on
     * head 0, also read the head 1 track in the same request when it fits: the
     * controller continues on head 1 (multi-track) without waiting for another
     * turn of the disk. Random reads keep single tracks, so they don't pay for
     * a turn of unneeded data. Disabled if the BIOS ever refuses it.
     */
    if (head == 0 && drivep->heads == 2 && !no_multitrack &&
        cache_drive == drivep && cache_endsector + 1 == start &&
        num_sectors + drivep->sectors <= TRACKSEGSZ / drivep->sector_size)
        num_sectors += drivep->sectors;

    if (num_sectors > (TRACKSEGSZ / drivep->sector_size))
        num_sectors = TRACKSEGSZ / drivep->sector_size;

#ifdef BOOT_CACHE
    if (!boot_cache_tried)
        boot_cache_get();
#endif
    if (cache_drive != drivep)
        set_cache_invalid();

    /* place the read: the units whose cached reads were used longest ago,
     * not across a 64K boundary (DMA) */
    units = tc_bytes / (drivep->sector_size * TC_UNIT);
    need = (num_sectors + TC_UNIT - 1) / TC_UNIT;
    u = tc_choose(num_sectors);
    if (u < 0) {                        /* can't happen with 2 units below 64K */
        set_cache_invalid();
        return;
    }
    /* a read that continues the last one (a file read in sequence) goes in
     * its place: the tracks used before it stay cached */
    if (cache_endsector + 1 == start && cache_drive == drivep && tc_last + need <= units) {
        phys = ((unsigned long)tc_seg << 4) + (unsigned long)tc_last * TC_UNIT * drivep->sector_size;
        if (!((phys ^ (phys + (unsigned long)num_sectors * drivep->sector_size - 1)) & 0xF0000L))
            u = tc_last;
    }
    for (v = 0; v < units; v++)         /* drop the reads overlapped */
        if (slot_ok[v] && v < u + need && u < v + slot_units(v))
            slot_ok[v] = 0;

    do {
        debug_cache("\nTR%d %lu(CHS %u,%u,%u-%u) ", drive, start>>1, cylinder, head,
            sector, sector+num_sectors-1);
        debug_bios("bioshd(%x): track read CHS %d/%d/%d count %d\n",
                drive, cylinder, head, sector, num_sectors);

        bios_set_ddpt(drivep->sectors);
        error = bios_disk_rw(BIOSHD_READ, num_sectors, drive,
                                cylinder, head, sector, tc_seg,
                                u * TC_UNIT * drivep->sector_size, drivep);
#ifndef CONFIG_EXEC_LOWMEM
        /* (ALCI) some BIOSes (Zenith Z-184) accept a read across heads and
         * report no error, but transfer fewer sectors than asked (AL) and the
         * data in the buffer is wrong: then one track at a time, as below */
        if (!error && num_sectors > drivep->sectors - sector + 1 &&
            bios_fd_sectors != num_sectors)
            error = 1;
#endif
        if (error) {
            printk("bioshd(%x): track read retry #%d CHS %d/%d/%d count %d\n",
                drive, errs + 1, cylinder, head, sector, num_sectors);
            bios_disk_reset(drive);
            if (num_sectors > drivep->sectors - sector + 1) {
                no_multitrack = 1;  /* BIOS can't cross heads: one track at a time */
                num_sectors = drivep->sectors - sector + 1;
                errs--;             /* this attempt doesn't count */
            }
        }
    } while (error && ++errs < 1); /* no track retries, for testing only*/
    last_drive = drivep;

    if (error) {
        set_cache_invalid();
        return;
    }

    cache_drive = drivep;
    cache_endsector = start + num_sectors - 1;
    slot_start[u] = start;
    slot_end[u] = cache_endsector;
    slot_ok[u] = 1;
    slot_use[u] = ++slot_clock;
    tc_last = u;
    debug_bios("bioshd(%x): track read lba %ld to %ld count %d unit %d\n",
        drive, start, cache_endsector, num_sectors, u);
}

/* check whether cache is valid for one sector*/
static int BFPROC cache_valid(struct drive_infot *drivep, sector_t start, char *buf,
        ramdesc_t seg)
{
    unsigned int offset;
    int u;

    if (drivep != cache_drive)
        return 0;
    for (u = 0; ; u++) {
        if (u == TC_MAXU)
            return 0;
        if (slot_ok[u] && start >= slot_start[u] && start <= slot_end[u])
            break;
    }
    slot_use[u] = ++slot_clock;
    offset = (u * TC_UNIT + (int)(start - slot_start[u])) * drivep->sector_size;
    debug_bios("bioshd(%x): cache hit lba %ld\n",
        bios_drive_map[drivep-drive_info], start);
    xms_fmemcpyw(buf, seg, (void *)offset, tc_seg, drivep->sector_size >> 1);
    return 1;
}

static int cache_tries;
static int cache_hits;

/* read from cache, return # sectors read*/
static int BFPROC do_cache_read(struct drive_infot *drivep, sector_t start, char *buf,
        ramdesc_t seg, int cmd)
{
    if (cmd == READ) {
        cache_tries++;
        if (cache_valid(drivep, start, buf, seg)) { /* try cache first*/
            debug_cache2("CH %lu ", start >> 1);
            cache_hits++;
            return 1;
        }
        do_readtrack(drivep, start);                /* read whole track*/
        if (cache_valid(drivep, start, buf, seg))   /* try cache again*/
            return 1;
        //set_cache_invalid();          /* old code invalidated cache on failure */
    }
    return 0;
}
#endif

#ifdef CONFIG_TRACK_CACHE
/* (ALCI, B2) sectors per track of a BIOS floppy device, 0 if not a floppy */
int BFPROC bioshd_floppy_spt(kdev_t dev)
{
    unsigned short minor = MINOR(dev);
    int drive = minor >> MINOR_SHIFT;
    struct drive_infot *drivep = &drive_info[drive];

    if (!bioshd_initialized || drive < DRIVE_FD0 || drive > DRIVE_FD0 + FD_DRIVES - 1 ||
        drivep->sector_size != 512 || part[minor].start_sect != 0)
        return 0;
    return drivep->sectors;
}

/* (ALCI, B2) write n 1 KB blocks, adjacent and on one floppy track, in one
 * command. They are gathered in the track cache, which then holds what was
 * written (the old code dropped the whole cache on every write). Returns 1
 * when written, 0 to let the caller use the normal path. */
int BFPROC bioshd_write_run(kdev_t dev, unsigned int block, int n, ramdesc_t *segs, unsigned *offs)
{
    struct drive_infot *drivep = &drive_info[MINOR(dev) >> MINOR_SHIFT];
    unsigned int first = block * 2, last = first + n * 2 - 1, spt = drivep->sectors;
    unsigned int trk = first / spt;
    int u, v, i, errs = 0, error, units, need = (n * 2 + TC_UNIT - 1) / TC_UNIT;

    if (last / spt != trk)
        return 0;
#ifdef BOOT_CACHE
    if (!boot_cache_tried)
        boot_cache_get();
#endif
    if (cache_drive != drivep) {
        set_cache_invalid();
        cache_drive = drivep;
    }
    if ((u = tc_choose(n * 2)) < 0)
        return 0;
    units = tc_bytes / (512 * TC_UNIT);
    for (v = 0; v < units; v++)         /* reads overlapped in memory or on disk */
        if (slot_ok[v] && ((v < u + need && u < v + slot_units(v)) ||
            ((unsigned)slot_start[v] <= last && first <= (unsigned)slot_end[v])))
            slot_ok[v] = 0;
    for (i = 0; i < n; i++)
        xms_fmemcpyw((void *)(u * TC_UNIT * 512 + i * 1024), tc_seg, (void *)offs[i], segs[i], 512);
    do {
        bios_set_ddpt(spt);
        error = bios_disk_rw(BIOSHD_WRITE, n * 2, bios_drive_map[drivep - drive_info],
            trk / drivep->heads, trk % drivep->heads, first % spt + 1,
            tc_seg, u * TC_UNIT * 512, drivep);
        if (error && bios_disk_status() == BIOS_WRITE_PROTECTED)
            break;                  /* (ALCI) the blocks go one by one, then fail */
        if (error)
            bios_disk_reset(bios_drive_map[drivep - drive_info]);
    } while (error && ++errs < MAX_ERRS);
    last_drive = drivep;
    if (error)
        return 0;
    slot_start[u] = first;
    slot_end[u] = last;
    slot_ok[u] = 1;
    slot_use[u] = ++slot_clock;
    return 1;
}
#endif

#ifdef CONFIG_BLK_DEV_BHD
/* (ALCI, B2) read n adjacent 1 KB blocks of a BIOS hard disk straight into
 * memory at seg:buf, in commands of up to a track, without the buffers.
 * Stops before a 64K boundary (DMA on XT controllers). Returns the number
 * of whole blocks read (0: use the normal path). */
int BFPROC bioshd_read_run(kdev_t dev, unsigned long block, int n, seg_t seg, char *buf)
{
    unsigned short minor = MINOR(dev);
    int drive = minor >> MINOR_SHIFT;
    struct drive_infot *drivep = &drive_info[drive];
    sector_t start;
    unsigned long phys = ((unsigned long)seg << 4) + (unsigned)buf;
    unsigned int room = (unsigned int)(0x10000L - (phys & 0xFFFFL)) >> BLOCK_SIZE_BITS;
    int done = 0, k;

    if (!bioshd_initialized || drive >= DRIVE_FD0 || !drivep->heads ||
        drivep->sector_size != 512 || part[minor].start_sect == NOPART)
        return 0;
    if (phys & 0xFFFFL && (unsigned)n > room)   /* up to the 64K boundary */
        n = room;
    start = (sector_t)block * 2 + part[minor].start_sect;
    while (done < n * 2) {
        k = do_readwrite(drivep, start + done, buf + done * 512, seg, READ, n * 2 - done);
        if (!k)
            break;
        done += k;
    }
    return done / 2;
}
#endif

static void BFPROC do_bioshd_request2(void)
{
    struct drive_infot *drivep;
    struct request *req;
    unsigned short minor;
    sector_t start;
    int drive, count;
    char *buf;

    spin_timer(1);
    for (;;) {
next_block:

        req = CURRENT;
        if (!req)
            break;
        CHECK_REQUEST(req);

        if (!bioshd_initialized) {
            end_request(0);
            continue;
        }
        minor = MINOR(req->rq_dev);
        drive = minor >> MINOR_SHIFT;
        drivep = &drive_info[drive];

        /* make sure it's a disk that we are dealing with. */
        if (drive > (DRIVE_FD0 + FD_DRIVES - 1) || drivep->heads == 0) {
            end_request(0);     /* will display I/O error */
            continue;
        }

        /* get request start sector and sector count */
        buf = req->rq_buffer;
        start = req->rq_sector;
        count = req->rq_nr_sectors;

        if (part[minor].start_sect == NOPART || start + count > part[minor].nr_sects) {
            printk("bioshd: sector %ld not in partition (%ld,%ld)\n",
                start, part[minor].start_sect, part[minor].nr_sects);
            end_request(0);
            continue;
        }
        start += part[minor].start_sect;

        while (count > 0) {
            int num_sectors = 0;
#ifdef CONFIG_TRACK_CACHE
            if (drivep - drive_info >= DRIVE_FD0) {
                /* first try reading track cache*/
                num_sectors = do_cache_read(drivep, start, buf, req->rq_seg, req->rq_cmd);
            }
            if (!num_sectors)
#endif
                /* then fallback with retries if required*/
                num_sectors = do_readwrite(drivep, start, buf, req->rq_seg,
                    req->rq_cmd, count);

            if (start == 0 && req->rq_cmd == WRITE && (drivep - drive_info < DRIVE_FD0))
                mbr_modified = 1;

            if (num_sectors == 0) {
                if (wp_hit) {           /* (ALCI) one message, the fs read-only */
                    wp_hit = 0;
                    req->rq_errors = -1;
                    write_protected(req->rq_dev);
                }
                end_request(0);
                goto next_block;
            }

            buf += num_sectors * drivep->sector_size;
            start += num_sectors;
            count -= num_sectors;
        }
        debug_bios("cache: hits %u total %u %lu%%\n", cache_hits, cache_tries,
            (long)cache_hits * 100L / cache_tries);

        /* satisfied that request */
        end_request(1);
    }
    spin_timer(0);
}

static void do_bioshd_request(void)
{
    do_bioshd_request2();
}
