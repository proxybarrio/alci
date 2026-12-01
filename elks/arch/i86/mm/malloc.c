/*
 *  Memory management support.
 */

#include <linuxmt/config.h>
#include <linuxmt/sched.h>
#include <linuxmt/mm.h>
#include <linuxmt/mem.h>
#include <linuxmt/memory.h>
#include <linuxmt/errno.h>
#include <linuxmt/debug.h>
#include <linuxmt/heap.h>

#include <arch/segment.h>
#include <arch/seg286.h>

#ifdef CONFIG_286_PMODE
/* In protected mode the allocator manages the physical paragraph using the
 * additional 'para' member via the BASE() macro, and a GDT selector is allocated
 * whose selector is stored in the 'base' member. This is used externally instead
 * of the segment register value stored there in real mode.
 * Real mode just uses single 'base' member as segment address.
 */
#define BASE(seg)   ((seg)->addr)   /* use base paragraph address in protected mode */

static byte_t seg_pm_access(word_t type)
{
    /* User mode code and data use ring 0 (DPL 0) selectors.  Running user code at DPL3
     * (DESC_UCODE/UDATA) would give real protection but need a TSS for the ring3->ring0
     * interrupt stack switch.
     */
    return ((type & SEG_FLAG_TYPE) == SEG_FLAG_CSEG) ? DESC_KCODE : DESC_KDATA;
}

/* allocate selector for passed segment_s structure, 0 = GDT full or limit exceeded */
static int seg_pm_attach(segment_s *seg, word_t type)
{
    selext_t limit = seg->size << 4;

    /* Allow non-XMS selector limit of max 64K for now for automatic 80286 compatibility.
     * User mode fmemalloc allocations are also limited to 64K max segments
     * unless 32-bit instructions are used within the application.
     */
    if (!(type & SEG_FLAG_XMS) && (limit >> 16) != 0) {
        printk("seg_alloc: %08lx limit > 64K\n", limit);
        return 0;
    }

    seg->base = desc_alloc(seg->addr << 4, limit, seg_pm_access(type));
    return seg->base;
}

static void seg_pm_detach(segment_s *seg)
{
    if (seg->base) {
        desc_free(seg->base);
        seg->base = 0;
    }
}
#else

#define BASE(seg)   ((seg)->base)   /* use segment address in real mode */
/* for non-protected mode configurations, any generated code is optimized out */
#define seg_pm_attach(seg, type)    1
#define seg_pm_detach(seg)
#endif

// Minimal segment size to be useful
// (= size of the smallest allocation)

#define SEG_MIN_SIZE 1

// Segment descriptor

// Allocated in local memory for speed
// and to ease the 286 protected mode
// whenever that mode comes back one day

list_s _seg_all;
static list_s _seg_free;


// Split segment if enough large

static segment_s * seg_split (segment_s * s1, SELEXT_T size0)
{
    SELEXT_T size2 = s1->size - size0;

    if (size2 >= SEG_MIN_SIZE) {

        // TODO: use pool_alloc
        segment_s * s2 = (segment_s *) heap_alloc (sizeof (segment_s),
            HEAP_TAG_SEG | HEAP_TAG_CLEAR);
        if (!s2)
            return 0;   // heap_alloc gives heap full message

        BASE(s2) = BASE(s1) + size0;
        s2->size = size2;
        s2->flags = SEG_FLAG_FREE;
        s2->ref_count = 0;
        s2->pid = 0;

        list_insert_after (&s1->all, &s2->all);
        list_insert_after (&s1->free, &s2->free);

        s1->size = size0;

        return s2;  // return upper segment if split
    }

    return s1;      // no split
}


#ifdef CONFIG_EXEC_LOWMEM
/* (ALCI, M10) A program's code goes low and its data high (seg_free_get1).
 * Kept program texts (text cache, fmemkeep) count as free when choosing
 * where: those in the way are given back first, so that a kept text does
 * not push code up or data down and leave holes when it goes later. */

static int seg_givable (segment_s * s)
{
    return s->flags == SEG_FLAG_FREE
        || ((s->flags & SEG_FLAG_TYPE) == SEG_FLAG_KEPT && s->ref_count == 1);
}

static segment_s * seg_next_to (segment_s * s)    /* the segment just above */
{
    list_s * n = s->all.next;
    segment_s * t;

    if (n == &_seg_all)
        return 0;
    t = structof (n, segment_s, all);
    return (BASE(t) == BASE(s) + s->size)? t: 0;
}

static void seg_make_room (SELEXT_T size0, int high)
{
    list_s * n;
    segment_s * s, * t, * start = 0;
    seg_t lo = 0, hi = 0, from, to;
    unsigned long total;

    for (n = _seg_all.next; n != &_seg_all; n = n->next) {
        s = structof (n, segment_s, all);
        if (!seg_givable(s))
            continue;
        /* a run of free or givable segments from s, as far as it goes */
        total = 0;
        for (t = s; t && seg_givable(t); t = seg_next_to(t))
            total += t->size;
        if (total < size0)
            continue;
        from = BASE(s);
        to = BASE(s) + (seg_t)total;
        if (!start || (high? to > hi: from < lo)) {
            start = s;
            lo = from;
            hi = to;
        }
    }
    if (!start)
        return;
    /* give back the kept texts that are in the part to be used */
    from = high? hi - (seg_t)size0: lo;
    to = from + (seg_t)size0;
    for (s = start; s && BASE(s) < to; ) {
        t = seg_next_to(s);
        if (s->flags != SEG_FLAG_FREE && BASE(s) + s->size > from) {
#ifdef CONFIG_EXEC_TEXT_CACHE
            if (!s->pid && text_cache_evict_seg(s))
                return seg_make_room(size0, high);  /* the list has changed */
#endif
            if (s->pid) {
                seg_free(s);
                return seg_make_room(size0, high);
            }
        }
        s = t;
    }
}
#endif

// Get free segment

static segment_s * seg_free_get1 (SELEXT_T size0, word_t type)
{
    // First get the smallest suitable free segment

    segment_s * best_seg  = 0;
    SELEXT_T best_size = (SELEXT_T)-1;
    list_s * n = _seg_free.next;
    SELEXT_T size00 = size0, incr = 0;

#ifdef CONFIG_EXEC_LOWMEM
    /* (ALCI, M10) a program's data segment at the top of the highest free
     * block that holds it, its code low (smallest block): the shell's data
     * then does not sit between the holes left by login and getty, and a
     * program started from it finds one free block for its code and data.
     * Not init's: it is there for good, best low. Code in the lowest block
     * that holds it: code low, data high, the free memory between. */
    if ((type & SEG_FLAG_TYPE) == SEG_FLAG_CSEG && !(type & SEG_FLAG_ALIGN1K)) {
        seg_make_room(size0, 0);
        n = _seg_free.next;               /* the list may have changed */
        while (n != &_seg_free) {
            segment_s * seg = structof (n, segment_s, free);
            if (seg->flags == SEG_FLAG_FREE && seg->size >= size0
                    && (!best_seg || BASE(seg) < BASE(best_seg)))
                best_seg = seg;
            n = seg->free.next;
        }
        if (best_seg) {
            seg_split (best_seg, size0);
            best_seg->flags = SEG_FLAG_USED | type;
            best_seg->ref_count = 1;
            list_remove (&(best_seg->free));
        }
        return best_seg;
    }
    if ((type & SEG_FLAG_TYPE) == SEG_FLAG_DSEG && current->pid != 1) {
        seg_make_room(size0, 1);
        n = _seg_free.next;               /* the list may have changed */
        while (n != &_seg_free) {
            segment_s * seg = structof (n, segment_s, free);
            if (seg->flags == SEG_FLAG_FREE && seg->size >= size0
                    && (!best_seg || BASE(seg) > BASE(best_seg)))
                best_seg = seg;
            n = seg->free.next;
        }
        if (best_seg) {
            if (best_seg->size - size0 >= SEG_MIN_SIZE) {
                segment_s * up = seg_split (best_seg, best_seg->size - size0);
                if (up && up != best_seg) {
                    list_remove (&(up->free));
                    best_seg = up;
                } else
                    list_remove (&(best_seg->free));
            } else
                list_remove (&(best_seg->free));
            best_seg->flags = SEG_FLAG_USED | type;
            best_seg->ref_count = 1;
        }
        return best_seg;
    }
#endif

    while (n != &_seg_free) {
        segment_s * seg = structof (n, segment_s, free);
        SELEXT_T size1 = seg->size;

        if (type & SEG_FLAG_ALIGN1K)
            size00 = size0 + ((~BASE(seg) + 1) & ((1024 >> 4) - 1));
        if ((seg->flags == SEG_FLAG_FREE) && (size1 >= size00) && (size1 < best_size)
#ifdef CONFIG_286_PMODE
            && (!(type & SEG_FLAG_XMS) || (seg->addr & 0x000F0000))
#endif
                                                                    ) {
            best_seg  = seg;
            best_size = size1;
            incr = size00 - size0;
            if (size1 == size00) break;
        }

        n = seg->free.next;
    }

    // Then allocate that free segment

    if (best_seg) {
        // size00 belongs to the last candidate; incr belongs to best_seg.
        seg_split (best_seg, size0 + incr);         // split off upper segment
        if (incr)
            best_seg = seg_split (best_seg, incr);  // split off lower segment

        best_seg->flags = SEG_FLAG_USED | type;
        best_seg->ref_count = 1;
        list_remove (&(best_seg->free));
    }

    return best_seg;
}


#if defined(CONFIG_BLK_DEV_BFD) && defined(CONFIG_TRACK_CACHE)
int bioshd_release_boot_cache(void);
#endif

static int fmem_kept_evict(void);

// Get free segment, freeing cached program texts while it fails (ALCI)

int buffer_release_chunk(void);

static segment_s * seg_free_get (SELEXT_T size0, word_t type)
{
    segment_s * seg;

    while ((!(seg = seg_free_get1 (size0, type))
#ifdef CONFIG_EXEC_TEXT_CACHE
           && (text_cache_evict() || fmem_kept_evict())
#else
           && fmem_kept_evict()
#endif
           )
#if defined(CONFIG_BLK_DEV_BFD) && defined(CONFIG_TRACK_CACHE)
           || (!seg && bioshd_release_boot_cache())  /* (ALCI) floppy boot cache */
           || (!seg && buffer_release_chunk())       /* (ALCI, B2) buffer chunks */
#endif
          )
        continue;
    return seg;
}


#if defined(CONFIG_BLK_DEV_BFD) && defined(CONFIG_TRACK_CACHE) && !defined(CONFIG_286_PMODE)
// Allocate at the top of the largest free segment (ALCI): a buffer kept for
// a while (the floppy boot cache), so that the programs started meanwhile
// stay low and the memory it gives back joins the free memory above them.

segment_s * seg_alloc_top (segext_t size, word_t type)
{
    segment_s * best = 0;
    segment_s * seg;
    list_s * n;

    for (n = _seg_free.next; n != &_seg_free; n = seg->free.next) {
        seg = structof (n, segment_s, free);
        if (seg->flags == SEG_FLAG_FREE && seg->size >= size
            && (!best || seg->size > best->size))
            best = seg;
    }
    if (!best)
        return 0;
    if (best->size > size) {
        if (best->size - size < SEG_MIN_SIZE)
            return 0;
        seg = seg_split (best, best->size - size);
        if (!seg || seg == best)
            return 0;
        best = seg;
    }
    best->flags = SEG_FLAG_USED | type;
    best->ref_count = 1;
    list_remove (&(best->free));
    return best;
}
#endif

// Merge two contiguous segments

static void seg_merge (segment_s * s1, segment_s * s2)
{
    list_remove (&s2->all);
    s1->size += s2->size;
    s1->pid = 0;
    heap_free (s2);
}

#ifdef CONFIG_ROMFS_FS

// Allocate fixed segment for romfs (outside of memory allocator)

segment_s * seg_alloc_fixed (seg_t base, segext_t size, word_t type)
{
    segment_s * seg = heap_alloc(sizeof(segment_s), HEAP_TAG_SEG | HEAP_TAG_CLEAR);
    if (!seg)
        return seg;

    BASE(seg) = base;
    seg->size = size;
    seg->flags = SEG_FLAG_USED | type;
    seg->ref_count = 1;
    if (!seg_pm_attach(seg, type)) {    /* allocate descriptor (no-op in real mode) */
        heap_free(seg);
        return 0;
    }
    return seg;
}

#endif

// Allocate segment (size < 1M)
// NOTE: May allocate from main memory or XMS in PM

segment_s * seg_alloc (segext_t size, word_t type)
{
    segment_s * seg = 0;

    seg = seg_free_get (size, type);
    if (seg && (type & SEG_FLAG_ALIGN1K))
        BASE(seg) += ((~BASE(seg) + 1) & ((1024 >> 4) - 1));
    if (seg && !seg_pm_attach(seg, type)) {
        seg_free(seg);
        seg = 0;
    }
    return seg;
}

#ifdef CONFIG_286_PMODE
// Allocate any size segment (>= 1M ok) from XMS only
// Primarily used for ramdisk support, not for general use
// NOTE: Can't use desc_limit, no support for accessing data outside xms_fmemcpy

segment_s * seg_alloc_xms (selext_t size, word_t type)
{
    segment_s * seg = 0;

    type |= SEG_FLAG_XMS;
    seg = seg_free_get (size, type);
    if (seg && !seg_pm_attach(seg, type)) {
        seg_free(seg);
        seg = 0;
    }
    return seg;
}
#endif


// Free segment

void seg_free (segment_s * seg)
{
    seg_pm_detach(seg);     /* release GDT descriptor (no-op in real mode) */
#ifdef CONFIG_ROMFS_FS
    // Handle segments created outside of the memory allocator (via seg_alloc_fixed).
    if (seg->all.prev == NULL && seg->all.next == NULL) {
        heap_free(seg);
        return;
    }
#endif

    // Free segment will be inserted to free list:
    //   - tail if merged to previous or next free segment
    //   - head if still alone to increase 'exact hit'
    //     chance on next allocation of same size

    list_s * i = &_seg_free;
    seg->flags = SEG_FLAG_FREE;
    seg->pid = 0;

    // Try to merge with previous segment if free
    list_s * p = seg->all.prev;
    if (&_seg_all != p) {
        segment_s * prev = structof (p, segment_s, all);
        if ((prev->flags == SEG_FLAG_FREE) && (BASE(prev) + prev->size == BASE(seg))) {
            list_remove (&(prev->free));
            seg_merge (prev, seg);
            i = _seg_free.prev;
            seg = prev;
        }
    }

    // Try to merge with next segment if free

    list_s * n = seg->all.next;
    if (n != &_seg_all) {
        segment_s * next = structof (n, segment_s, all);
        if ((next->flags == SEG_FLAG_FREE) && (BASE(seg) + seg->size == BASE(next))) {
            list_remove (&(next->free));
            seg_merge (seg, next);
            i = _seg_free.prev;
        }
    }

    // Insert to free list head or tail

    list_insert_after (i, &(seg->free));
}


// Give back the top of a used segment, keeping its first size paragraphs
// (ALCI: the in-place decompression margin of a loaded text segment).
// Not in protected mode, where the descriptor limit would need changing.

#ifdef CONFIG_EXEC_LZSA
void seg_shrink (segment_s * seg, segext_t size)
{
#ifndef CONFIG_286_PMODE
    segment_s * s2;

    if (size >= seg->size)
        return;
    s2 = (segment_s *) heap_alloc (sizeof (segment_s), HEAP_TAG_SEG | HEAP_TAG_CLEAR);
    if (!s2)
        return;                 // keep the margin rather than fail
    BASE(s2) = BASE(seg) + size;
    s2->size = seg->size - size;
    s2->flags = SEG_FLAG_USED;
    list_insert_after (&seg->all, &s2->all);
    seg->size = size;
    seg_free (s2);              // marks it free and merges with a free neighbour
#endif
}
#endif


// Increase segment reference count

segment_s * seg_get (segment_s * seg)
{
    seg->ref_count++;
    return seg;
}


// Decrease segment reference count
// Free segment on no more reference

void seg_put (segment_s * seg)
{
    if (!--seg->ref_count)
        seg_free (seg);
}


// Allocate segment and copy from another
// Typically used by process fork

segment_s * seg_dup (segment_s * src)
{
    segment_s * dst = seg_free_get (src->size, src->flags);
    if (dst) {
        if (!seg_pm_attach(dst, src->flags)) {
            seg_free(dst);
            return 0;
        }
        fmemcpyw(0, dst->base, 0, src->base, src->size << 3);
    }
    return dst;
}


// Allocate segment and copy only the live parts of a data segment:
// [0, lo_end) holds data, bss and heap up to the break, [hi_beg, end)
// holds the stack. The gap between them is unused, so it is not copied.
// Falls back to a full copy when the layout is not the expected one.

segment_s * seg_dup_data (segment_s * src, segoff_t lo_end, segoff_t hi_beg)
{
    segment_s * dst;
    unsigned int words = src->size << 3;    /* segment size in words */
    unsigned int lo_w = (lo_end + 1) >> 1;
    unsigned int hi_w = hi_beg >> 1;

    if (lo_w > hi_w || hi_w > words || src->size > 0x1000)
        return seg_dup(src);
    dst = seg_free_get (src->size, src->flags);
    if (dst) {
        if (!seg_pm_attach(dst, src->flags)) {
            seg_free(dst);
            return 0;
        }
        fmemcpyw(0, dst->base, 0, src->base, lo_w);
        fmemcpyw((void *)(hi_w << 1), dst->base, (void *)(hi_w << 1), src->base,
            words - hi_w);
    }
    return dst;
}


// Get memory information (free and used) in KB

void mm_get_usage (struct mem_usage *mu)
{
    unsigned int free = 0;
    unsigned int used = 0;
    unsigned long xmsused = 0;

    list_s * n = _seg_all.next;

    while (n != &_seg_all) {
        segment_s * seg = structof (n, segment_s, all);

        /*if (used) printk ("seg %X: size %u used %u count %u\n",
            BASE(seg), seg->size, seg->flags, seg->ref_count);*/

        if (seg->addr & 0xFFFF0000) {
            if (seg->flags != SEG_FLAG_FREE)
                xmsused += seg->size;
        } else {
            if (seg->flags == SEG_FLAG_FREE
                || (seg->flags & SEG_FLAG_TYPE) == SEG_FLAG_KEPT)  /* given back on demand */
                free += seg->size;
            else
                used += seg->size;
        }
        n = seg->all.next;
    }

    // Convert paragraphs to kilobytes
    // Floor, not ceiling, so average return

    mu->main_free = ((free + 31) >> 6);
    mu->main_used = ((used + 31) >> 6);
#ifdef CONFIG_FS_XMS
    mu->xms_used = xms_alloc_ptr - KBYTES(XMS_START_ADDR) + (xmsused >> 6);
    mu->xms_free = xms_size_kb - mu->xms_used;
#else
    mu->xms_free = 0;
    mu->xms_used = 0;
#endif
}


// User data segment functions

static int set_brk(segoff_t brk, int increment)
{
    segoff_t newbrk = brk + increment;
    segoff_t stacklow;

    /***static struct mem_usage m;
    mm_get_usage(&m);
    printk("brk(%P): new %x, edat %x, ebrk %x, free %x sp %x, eseg %x, %d/%dK\n",
        newbrk, current->t_enddata, current->t_endbrk,
        current->t_regs.sp - current->t_endbrk,
        current->t_regs.sp, current->t_endseg, m.main_free, m.main_used);***/

    if ((increment > 0 && newbrk < brk) || (increment < 0 && newbrk > brk)) {
        printk("(%P)SBRK %d FAIL, OUT OF HEAP (address wrap)\n", increment);
        return -ENOMEM;
    }
    if (newbrk < current->t_enddata) {
        printk("(%P)SBRK %d FAIL, BELOW HEAP\n", increment);
        return -ENOMEM;
    }

    stacklow = current->t_begstack - current->t_minstack;
    if (newbrk > stacklow) {
        printk("(%P)SBRK %d FAIL, OUT OF HEAP SPACE\n", increment);
        /*printk("BEGSTK %x MINSTK %x LOWSTK %x NEWBRK %x CURBRK %x\n",
            current->t_begstack, current->t_minstack, stacklow, newbrk,
            current->t_endbrk);*/
        return -ENOMEM;
    }
    if (newbrk > current->t_regs.sp) {
        printk("(%P)SBRK %d FAIL, WOULD OVERWRITE STACK\n", increment);
        return -ENOMEM;
    }

    current->t_endbrk = newbrk;
    return 0;
}

int sys_brk(segoff_t newbrk)
{
    debug_brk("(%P)BRK %u\n", newbrk);
    return set_brk(newbrk, 0);
}

int sys_sbrk(int increment, segoff_t *pbrk)
{
    segoff_t brk = current->t_endbrk;   /* always return start of old break*/
    int err;

    if (increment) {
        debug_brk("(%P)SBRK %d\n", increment);
        /*debug_brk("(%P)SBRK %d, curbreak %u, SP %u\n",
            increment, current->t_endbrk, current->t_regs.sp);*/
    }
    err = verify_area(VERIFY_WRITE, pbrk, sizeof(*pbrk));
    if (err)
        return err;
    err = set_brk(brk, increment);
    if (err)
        return err;
    put_user (brk, pbrk);
    return 0;
}

// allocate memory for process, return segment
// size > 64K require PM-incompatible segment arithmetic or 32-bit instruction prefix
int sys_fmemalloc(unsigned int paras, unsigned short *pseg)
{
    segment_s *seg;
    int err;

    err = verify_area(VERIFY_WRITE, pseg, sizeof(*pseg));
    if (err)
        return err;
    if (paras == 0)
        return -EINVAL;
#ifdef CONFIG_286_PMODE
    if (paras > 0x1000)
        printk("fmemalloc: warning size %uK > 64K\n", paras >> 6);
#endif
    seg = seg_alloc(paras, SEG_FLAG_FDAT);
    if (!seg) {
        debug_brk("(%P)FMEMALLOC %ld FAIL\n", (unsigned long)paras << 4);
        return -ENOMEM;
    }
    debug_brk("(%P)FMEMALLOC %ld\n", (unsigned long)paras << 4);
    seg->pid = current->pid;
    put_user(seg->base, pseg);
    return 0;
}

// free process allocated memory
int sys_fmemfree(unsigned short segment)
{
    list_s *n;

    for (n = _seg_all.next; n != &_seg_all; ) {
        segment_s * seg = structof (n, segment_s, all);

        if (seg->base == segment) {
            if (seg->pid == current->pid) {
                seg_free(seg);
                return 0;
            }
            printk("sys_fmemfree: not owner %04x\n", segment);
            return -EACCES;
        }
        n = seg->all.next;
    }
    printk("sys_fmemfree: segment not found %04x\n", segment);
    return -EINVAL;
}

/*
 * (ALCI) A process may keep memory it can do without: fmemkeep(seg, 1)
 * marks one of its fmemalloc segments as kept, and the kernel frees it
 * when an allocation fails, after the text cache. fmemkeep(seg, 0) takes
 * it back: 0 if it is still there, -ENOENT if it was freed. The desktop
 * keeps the code of the programs it has closed this way.
 */
int sys_fmemkeep(unsigned short segment, int keep)
{
    list_s *n;

    for (n = _seg_all.next; n != &_seg_all; n = n->next) {
        segment_s * seg = structof (n, segment_s, all);

        if (seg->base == segment && seg->pid == current->pid
                && seg->flags != SEG_FLAG_FREE) {
            if (keep) {
                if ((seg->flags & SEG_FLAG_TYPE) != SEG_FLAG_FDAT)
                    return -EINVAL;
                seg->flags = (seg->flags & ~SEG_FLAG_TYPE) | SEG_FLAG_KEPT;
                return 0;
            }
            if ((seg->flags & SEG_FLAG_TYPE) != SEG_FLAG_KEPT)
                return -ENOENT;     /* freed, and the base given out again */
            seg->flags = (seg->flags & ~SEG_FLAG_TYPE) | SEG_FLAG_FDAT;
            return 0;
        }
    }
    return -ENOENT;
}

/* memory is short: free one kept process segment; 0 if there is none */
static int fmem_kept_evict(void)
{
    list_s *n;

    for (n = _seg_all.next; n != &_seg_all; n = n->next) {
        segment_s * seg = structof (n, segment_s, all);

        if (seg->pid && seg->flags != SEG_FLAG_FREE
                && (seg->flags & SEG_FLAG_TYPE) == SEG_FLAG_KEPT) {
            seg_free(seg);
            return 1;
        }
    }
    return 0;
}

// free all program allocated segments for PID pid
void seg_free_pid(pid_t pid)
{
    list_s *n;

again:
    for (n = _seg_all.next; n != &_seg_all; ) {
        segment_s * seg = structof (n, segment_s, all);

        if (seg->pid == pid) {
            seg_free(seg);
            goto again;     /* free may have changed linked list */
        }
        n = seg->all.next;
    }
}

// verify passed address range within process-owned memory
int seg_verify_area(pid_t pid, seg_t base, segoff_t offset)
{
    list_s *n;

    for (n = _seg_all.next; n != &_seg_all; ) {
        segment_s * seg = structof (n, segment_s, all);

        if (seg->pid == pid && seg->base == base)
            return offset <= ((unsigned long)seg->size << 4);
        n = seg->all.next;
    }
    return 0;
}

void INITPROC seg_add(SELEXT_T start, SELEXT_T end)
{
    segment_s * seg = (segment_s *) heap_alloc (sizeof (segment_s),
        HEAP_TAG_SEG | HEAP_TAG_CLEAR);
    if(seg) {
        BASE(seg) = start;
        seg->size = end - start;
        seg->flags = SEG_FLAG_FREE;
        seg->ref_count = 0;
        seg->pid = 0;

        list_insert_before (&_seg_all, &(seg->all));    // add tail
        list_insert_before (&_seg_free, &(seg->free));  // add tail
    }
}

// Initialize the memory manager.

void INITPROC mm_init(seg_t start, seg_t end)
{
    list_init (&_seg_all);
    list_init (&_seg_free);

    seg_add(start, end);
}
