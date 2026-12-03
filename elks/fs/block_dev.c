/*
 *  linux/fs/block_dev.c
 *
 *  Copyright (C) 1991, 1992  Linus Torvalds
 */

#include <linuxmt/config.h>
#include <linuxmt/errno.h>
#include <linuxmt/sched.h>
#include <linuxmt/kernel.h>
#include <linuxmt/fcntl.h>
#include <linuxmt/debug.h>

#if defined(CONFIG_MINIX_FS) && defined(CONFIG_BLK_DEV_BHD) && !defined(CONFIG_286_PMODE)
#include <linuxmt/minix_fs.h>
#include <linuxmt/major.h>
#include <linuxmt/biosparm.h>
int BFPROC bioshd_read_run(kdev_t dev, unsigned long block, int n, seg_t seg, char *buf);
int buffer_cached(kdev_t dev, block32_t block);
#define HD_MINORS 32    /* the hard disks: DRIVE_FD0 << MINOR_SHIFT in bioshd.h */
char hd_runs = 32;                      /* (ALCI, B2) longest run, hdrun= in /bootopts */
unsigned short _minix_bmap(struct inode *inode, block_t block, int create);
#endif

size_t block_read(struct inode *inode, struct file *filp, char *buf, size_t count)
{
#if defined(CONFIG_MINIX_FS) || defined(CONFIG_BLK_DEV_CHAR)
    loff_t pos;
    size_t chars;
    size_t read = 0;

    /* Amount we can do I/O over */
    pos = ((loff_t)inode->i_size) - filp->f_pos;
    if (pos <= 0)
	return 0;       /* EOF */

    if (check_disk_change(inode->i_rdev))
        return -ENXIO;

    if ((loff_t)count > pos) count = (size_t)pos;

    while (count > 0) {
	register struct buffer_head *bh;

#if defined(CONFIG_MINIX_FS) && defined(CONFIG_BLK_DEV_BHD) && !defined(CONFIG_286_PMODE)
	/* (ALCI, B2) from a block boundary of a MINIX file on a BIOS hard disk,
	 * blocks adjacent on the disk are read straight into the caller's
	 * memory in a few commands (program loading). Blocks already in the
	 * cache, holes and the last partial block take the normal path.
	 * Not on floppies, where bioshd_read_run reads nothing: the scan
	 * for a run would be redone at every block. */
	if (hd_runs && (unsigned)(inode->i_dev - MKDEV(BIOSHD_MAJOR, 0)) < HD_MINORS &&
		count >= 2 * BLOCK_SIZE && !(filp->f_pos & (BLOCK_SIZE - 1)) &&
		inode->i_op->getblk == minix_getblk) {
	    block_t fb = (block_t)(filp->f_pos >> BLOCK_SIZE_BITS);
	    unsigned short b0 = _minix_bmap(inode, fb, 0), b;
	    int n = 1, got = 0;

	    if (b0 && !buffer_cached(inode->i_dev, b0)) {
		while ((size_t)(n + 1) * BLOCK_SIZE <= count && n < hd_runs &&
		       (b = _minix_bmap(inode, fb + n, 0)) == b0 + n &&
		       !buffer_cached(inode->i_dev, b))
		    n++;
		if (n >= 2)
		    got = bioshd_read_run(inode->i_dev, b0, n, current->t_regs.ds, buf);
	    }
	    if (got) {
		chars = (size_t)got << BLOCK_SIZE_BITS;   /* 32 blocks: 32768 */
		buf += chars;
		filp->f_pos += chars;
		read += chars;
		count -= chars;
		continue;
	    }
	}
#endif
	/*
	 *      Read the block in
	 */
	chars = (filp->f_pos >> BLOCK_SIZE_BITS);
	if (inode->i_op->getblk) {
	    bh = inode->i_op->getblk(inode, (block_t)chars, 0);
	} else {
	    bh = getblk(inode->i_rdev, (block_t)chars);
	}
	/* Offset to block/offset */
	chars = BLOCK_SIZE - (((size_t)(filp->f_pos)) & (BLOCK_SIZE - 1));
	if (chars > count) chars = count;
	if (bh) {
	    if (!readbuf(bh)) {
		if (!read) read = -EIO;
		break;
	    }
	    xms_fmemcpyb(buf, current->t_regs.ds,
		buffer_data(bh) + (((size_t)(filp->f_pos)) & (BLOCK_SIZE - 1)),
		buffer_seg(bh), chars);
	    brelse(bh);
	} else fmemsetb(buf, current->t_regs.ds, 0, chars);
	buf += chars;
	filp->f_pos += chars;
	read += chars;
	count -= chars;
    }
#ifdef FIXME
    if (!IS_RDONLY(inode)) inode->i_atime = current_time();
#endif
    return read;
#else
    return -EINVAL;
#endif
}

size_t block_write(struct inode *inode, struct file *filp, char *buf, size_t count)
{
#if defined(CONFIG_MINIX_FS) || defined(CONFIG_BLK_DEV_CHAR)
    size_t chars, offset;
    size_t written = 0;

    if (check_disk_change(inode->i_rdev))
        return -ENXIO;

    if (filp->f_flags & O_APPEND) filp->f_pos = (loff_t)inode->i_size;

    while (count > 0) {
	register struct buffer_head *bh;

	chars = (filp->f_pos >> BLOCK_SIZE_BITS);
	if (inode->i_op->getblk) {
	    bh = inode->i_op->getblk(inode, (block_t)chars, 1);
	} else {
	    bh = getblk(inode->i_rdev, (block_t)chars);
	}
	if (!bh) {
	    if (!written) written = -ENOSPC;
	    break;
	}
	/* Offset to block/offset */
	offset = ((size_t)filp->f_pos) & (BLOCK_SIZE - 1);
	chars = BLOCK_SIZE - offset;
	if (chars > count) chars = count;
	/*
	 *      Read the block in, unless we
	 *      are writing a whole block.
	 */
	if (chars != BLOCK_SIZE) {
	    if (!readbuf(bh)) {
		if (!written) written = -EIO;
		break;
	    }
	}
	/*
	 *      Alter buffer, mark dirty
	 */
	xms_fmemcpyb(buffer_data(bh) + offset, buffer_seg(bh), buf,
		current->t_regs.ds, chars);
	mark_buffer_uptodate(bh, 1);
	mark_buffer_dirty(bh);
	brelse(bh);
	buf += chars;
	filp->f_pos += chars;
	written += chars;
	count -= chars;
    }
    if ((loff_t)inode->i_size < filp->f_pos)
        inode->i_size = (__u32) filp->f_pos;
    inode->i_mtime = inode->i_ctime = current_time();
    inode->i_dirt = 1;
    return written;
#else
    return -EINVAL;
#endif
}

#if UNUSED
#define BLOCK_READ	0
#define BLOCK_WRITE	1

/* could be used for raw char devices, instead block_read/block_write is used */
static int blk_rw(struct inode *inode, register struct file *filp,
		  char *buf, size_t count, int wr)
{
    register struct buffer_head *bh;
    size_t chars, offset;
    int written = 0;

    while (count > 0) {
    /*
     *      Offset to block/offset
     */
	offset = ((size_t)filp->f_pos) & (BLOCK_SIZE - 1);
	chars = BLOCK_SIZE - offset;
	if (chars > count)
	    chars = count;
	/*
	 *      Read the block in - use getblk on a write
	 *      of a whole block to avoid a read of the data.
	 */
	bh = getblk(inode->i_rdev, (block_t)(filp->f_pos >> BLOCK_SIZE_BITS));
	if ((wr == BLOCK_READ) || (chars != BLOCK_SIZE)) {
	    if (!readbuf(bh)) {
		if (!written) written = -EIO;
		break;
	    }
	}

	if (wr == BLOCK_WRITE) {
	    /*
	     *      Alter buffer, mark dirty
	     */
	    xms_fmemcpyb(buffer_data(bh) + offset, buffer_seg(bh), buf,
		current->t_regs.ds, chars);
	    mark_buffer_dirty(bh);
	    mark_buffer_uptodate(bh, 1);
	    /*
	     *      Writing: queue physical I/O
	     */
	    ll_rw_blk(WRITE, bh);
	    wait_on_buffer(bh);
	    if (!buffer_uptodate(bh)) { /* Write error. */
		brelse(bh);
		if (!written) written = -EIO;
		break;
	    }
	} else {
	    /*
	     *      Empty buffer data. Buffer unchanged
	     */
	    xms_fmemcpyb(buf, current->t_regs.ds, buffer_data(bh) + offset,
		buffer_seg(bh), chars);
	}
	/*
	 *      Move on and release buffer
	 */

	brelse(bh);

	buf += chars;
	filp->f_pos += chars;
	written += chars;
	count -= chars;
    }
    return written;
}

size_t blk_read(struct inode *inode, struct file *filp, char *buf, size_t count)
{
    return blk_rw(inode, filp, buf, count, BLOCK_READ);
}

size_t blk_write(struct inode *inode, struct file *filp, char *buf, size_t count)
{
    return blk_rw(inode, filp, buf, count, BLOCK_WRITE);
}
#endif
