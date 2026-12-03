#include <linuxmt/config.h>
#include <linuxmt/mm.h>
#include <linuxmt/sched.h>
#include <linuxmt/timer.h>
#include <linuxmt/fs.h>
#include <linuxmt/ntty.h>
#include <linuxmt/fixedpt.h>
#include <linuxmt/trace.h>
#include <linuxmt/init.h>
#include <arch/io.h>
#include <arch/irq.h>
#include <arch/param.h>
#include <arch/ports.h>
#include "../drivers/block/ssd.h"   /* for CONFIG_BLK_DEV_SSD_TEST */

/*
 *  Timer tick routine
 *
 * 9/1999 The 100 Hz system timer 0 can configure for variable input
 *        frequency. Christian Mardm"oller (chm@kdt.de)
 */

volatile jiff_t jiffies;
static int spin_on;
int spin_graph;         /* console held for graphics, don't draw wheel */
static int delaytick;

#ifdef CONFIG_CPU_USAGE
#ifndef CONFIG_EXEC_LOWMEM
static int cpu_count = SAMP_FREQ;
#endif

static void FARPROC calc_cpu_usage(void)
{
#ifdef CONFIG_EXEC_LOWMEM
    static int count = SAMP_FREQ;
#else
#define count cpu_count
#endif
    struct task_struct *p;

#ifdef CONFIG_EXEC_LOWMEM
    current->ticks++;
#endif
    if (--count <= 0) {
        count = SAMP_FREQ;
        //unsigned int total = 0;
        for_each_task(p) {
            if (p->state != TASK_UNUSED) {
                CALC_USAGE(p->average, EXP_E, (unsigned long)p->ticks << FSHIFT);
#if DEBUG_CPU_USAGE
                if (p->ticks || p->average) {
                    unsigned long u;
                    printk("pid %d state %d ticks %d ", p->pid, p->state, p->ticks);
                    /* Round up, then divide by 2 for %. Change if SAMP_FREQ not 2 */
                    u = (p->average + FIXED_HALF) >> 1;
                    printk("CPU %d\n", FIXED_INT(u));
                    total += p->ticks;
                }
#endif
                p->ticks = 0;
            }
        }
        //printk("total %d ticks\n", total);
        return;
    }
#undef count
}
#endif

void timer_tick(int irq, struct pt_regs *regs)
{
    jiffies++;

#ifdef CHECK_ISTACK
    delaytick++;
#endif

    mark_bh(TIMER_BH);

#if defined(CONFIG_BLK_DEV_BFD) && !defined(CONFIG_ARCH_PC98) && !defined(CONFIG_286_PMODE) \
    && !defined(CONFIG_TIMER_INT0F) && !defined(CONFIG_TIMER_INT1C)
    /* Original BIOS IRQ 0 handler every 5th tick, for the floppy motor
     * timeout, run as a bottom half after the EOI so that IRQ 0 is not
     * kept in service while it runs (ALCI) */
    {
        static unsigned char bios_cnt;
        if (++bios_cnt >= 5) {
            bios_cnt = 0;
            mark_bh(BIOS_BH);
        }
    }
#endif

    /***if (!((int) jiffies & 7))
        need_resched = 1;***/       /* how primitive can you get? */

#ifdef CONFIG_ARCH_SWAN
    ack_irq(7);
#endif
}

/* timer tick bottom half, always runs at intr_count == 1 */
void timer_bh(void)
{
#ifndef CONFIG_EXEC_LOWMEM
    /* (ALCI) at every tick, call only what has work to do: on an 8088 each
     * call and its tests cost about as much as the work itself */
    extern struct timer_list *next_timer;
    extern char wpending;

    if (next_timer && next_timer->tl_expires <= jiffies)
        run_timer_list();
    if (wpending)
        write_deadline();       /* (ALCI, B2) dirty blocks past their deadline */
#else
    run_timer_list();
    write_deadline();           /* (ALCI, B2) dirty blocks past their deadline */
#endif

#ifdef CHECK_ISTACK
    if (tracing & TRACE_ISTACK) {
        if (delaytick > 1)
            printk("TIMER_BH DELAY %d\n", delaytick);
        delaytick = 0;
    }
#endif

    /*  Test timer_bh delay message and BH reentrancy when running loop program */
    //for (volatile long i=0; i<30000L; i++);

#if (defined(CONFIG_CHAR_DEV_RS) && defined(CONFIG_ARCH_IBMPC)) \
    || defined(CONFIG_FAST_IRQ1_NECV25)
    /* call serial bottom half every 10ms instead of after every byte received */
#ifndef CONFIG_EXEC_LOWMEM
    {
        extern unsigned char serial_rx;
        if (serial_rx)
            serial_bh();        /* process serial input and call wake_up */
    }
#else
    serial_bh();        /* process serial input and call wake_up */
#endif
#endif

#if defined(CONFIG_BLK_DEV_SSD_TEST) && defined(CONFIG_ASYNCIO)
    if (ssd_timeout && time_after(jiffies(), ssd_timeout))
        ssd_io_complete();
#endif

#ifdef CONFIG_CPU_USAGE
#ifndef CONFIG_EXEC_LOWMEM
    current->ticks++;
    if (cpu_count <= 1)
        calc_cpu_usage();
    else cpu_count--;
#else
    calc_cpu_usage();
#endif
#endif

#if defined(CONFIG_CONSOLE_DIRECT) && !defined(CONFIG_ARCH_SWAN)
    /* spin timer wheel in upper right of screen*/
    if (spin_on && !spin_graph && !(jiffies & 7)) {
        static unsigned char wheel[4] = {'-', '\\', '|', '/'};
        static int c;

        pokeb((79 + 0*80) * 2, VideoSeg, wheel[++c & 0x03]);
    }
#endif
}

void spin_timer(int onflag)
{
#if defined(CONFIG_CONSOLE_DIRECT) && !defined(CONFIG_ARCH_SWAN)
    if ((spin_on = onflag) == 0 && !spin_graph)
        pokeb((79 + 0*80) * 2, VideoSeg, ' ');
#endif
}
