/*
 * colecoxt: loader of ColecoXT games for PC XT (8088) and up, on DOS and
 * on ELKS-family systems.
 *
 *   colecoxt GAME.CXT CART.COL [-b BIOS.ROM] [-m 1-5] [-s 0-3] [-n] [-l] [-p] [-t] [-a] [-q] [-f]
 *            [-v VIDEO.BIN]
 *
 * GAME.CXT is the translated game (tools/mkcxt.py), CART.COL the user's own
 * cartridge image, BIOS.ROM the user's own console BIOS when the game needs
 * it. The display mode is asked at start unless -m gives it:
 *
 *   1  CGA 320x200, 4 colours (standard)
 *   2  CGA 640x200, monochrome
 *   3  CGA 160x100, 16 colours
 *   4  EGA 320x200, 16 colours
 *   5  VGA 320x200
 *
 * -s: frames skipped between two drawn, -n: no limit of 4 sprites a line
 * (no flicker), -l: the chip's limit (-s, -n, -l change the options the game
 * file brings, mkcxt --vopts), -t: sound on the Tandy 1000/PCjr
 * chip, -a: on an AdLib or Sound Blaster (OPL2 at 388h), -q: no sound, -f: at the end, the speed the game ran at. Keys: arrows, Ctrl/Space/Z left fire, Alt/X right
 * fire, 1-9 0 - = as the keypad (- is *, = is #), Esc quits.
 *
 * The loader only reads files and places them in memory. The hardware
 * (timer, keyboard, sound, display mode) is driven by CXIO.BIN, written in
 * a88 (pc/cxio.a88); the game runs in GAME.CXT until Esc.
 *
 * Builds: OpenWatcom (wcl -ms) or gcc-ia16 (-mcmodel=small) for DOS;
 * gcc-ia16 with the ELKS libc for ELKS.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#ifdef __ELKS__
#include <unistd.h>
#include <malloc.h>
#else
#include <io.h>
#include <dos.h>
#endif

#ifndef O_BINARY
#define O_BINARY 0
#endif

typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned long u32;

#define FARP(seg, off) ((u8 __far *)(((u32)(seg) << 16) | (u16)(off)))

/* header of GAME.CXT (see tools/mkcxt.py) */
#define H_FLAGS     6
#define H_CODE_OFF  8
#define H_CODE_LEN  12
#define H_TAB_OFF   16
#define H_STUB_OFF  20
#define H_PARAMS    24
#define H_START     26
#define H_SCRATCH   30
#define H_3D9       32
#define H_VOPTS     33
#define H_MAPS      48

/* CXIO.BIN (a88 -mflat): entries at 3 * k, far-called: par (AX = offset
   of the parameter block: rt_cs, rt_par, scratch (words), mode, flags,
   3D9h), install, restore, detect, video */
#define X_PAR       0
#define X_INSTALL   3
#define X_RESTORE   6
#define X_DETECT    9
#define X_VIDEO     12

static u8 hdr[256];
static u8 buf[2048];

static u16 get16(int o) { return hdr[o] | (u16)hdr[o + 1] << 8; }
static u32 get32(int o) { return get16(o) | (u32)get16(o + 2) << 16; }

static void die(const char *m, const char *f)
{
    fprintf(stderr, "colecoxt: %s%s%s\n", m, f ? ": " : "", f ? f : "");
    exit(1);
}

/* a segment of PARAS paragraphs (zero-filled if ZERO) */
static u16 seg_alloc(u16 paras, int zero)
{
    u16 seg;
    u32 i, n;
#ifdef __ELKS__
    /* ELKS: main memory outside the program, a whole segment (libc malloc.h) */
    unsigned short s;
    if (_fmemalloc(paras, &s) != 0)
        die("not enough memory", NULL);
    seg = s;
#else
    unsigned s;
    if (_dos_allocmem(paras, &s) != 0)
        die("not enough memory", NULL);
    seg = s;
#endif
    if (zero) {
        n = (u32)paras << 4;
        for (i = 0; i < n; i++)
            *FARP(seg + (u16)(i >> 4), (u16)(i & 15)) = 0;
    }
    return seg;
}

/* far call SEG:OFF; AX as it comes back */
static u16 far_call16(u16 seg, u16 off)
{
#if defined(__ia16__)
    u16 v[2], r;
    v[0] = off;
    v[1] = seg;
    __asm__ volatile ("lcall *%1" : "=a"(r) : "m"(v) : "bx", "cx", "dx", "memory");
    return r;
#elif defined(__WATCOMC__)
    typedef u16 (__far *fn)(void);
    return ((fn)FARP(seg, off))();
#else
    (void)seg; (void)off;
    return 0;                   /* (syntax checks on other compilers) */
#endif
}

static u8 far_call(u16 seg, u16 off) { return (u8)far_call16(seg, off); }

/* LEN bytes of file FD from offset OFF to SEG:DST */
static void load(int fd, const char *name, u32 off, u32 len, u16 seg, u16 dst)
{
    u32 done = 0;
    if (lseek(fd, (long)off, SEEK_SET) < 0)
        die("cannot seek in", name);
    while (done < len) {
        int want = len - done > sizeof buf ? (int)sizeof buf : (int)(len - done);
        int got = read(fd, buf, want), k;
        if (got <= 0)
            die("file too short", name);
        for (k = 0; k < got; k++) {
            u32 a = (u32)dst + done + k;
            *FARP(seg + (u16)(a >> 4), (u16)(a & 15)) = buf[k];
        }
        done += got;
    }
}

static u32 file_size(int fd)
{
    long n = lseek(fd, 0L, SEEK_END);
    lseek(fd, 0L, SEEK_SET);
    return n < 0 ? 0 : (u32)n;
}

/* a name without a directory is looked for in the current one, then (on
 * ELKS-family systems, where the program is installed) in /lib/colecoxt */
static int open_or_die(const char *name)
{
    int fd = open(name, O_RDONLY | O_BINARY);
#ifdef __ELKS__
    if (fd < 0 && !strchr(name, '/') && strlen(name) < 48) {
        char path[64];
        strcpy(path, "/lib/colecoxt/");
        strcat(path, name);
        fd = open(path, O_RDONLY | O_BINARY);
    }
#endif
    if (fd < 0)
        die("cannot open", name);
    return fd;
}

int main(int argc, char **argv)
{
    const char *cxt = NULL, *cart = NULL, *bios = NULL, *video = "VIDEO.BIN", *cxio = "CXIO.BIN";
    int mode = 0, skip = -1, nolim = 0, flags = 0, showf = 0, i, fd;
    u8 vopts;
    u16 zseg, cseg, tseg, vseg, xseg, xpar, params;
    u32 n;
    u8 card;
    static const char *names[5] = {
        "CGA 320x200, 4 colours (standard)", "CGA 640x200, monochrome",
        "CGA 160x100, 16 colours", "EGA 320x200, 16 colours", "VGA 320x200"
    };

    for (i = 1; i < argc; i++) {
        if (argv[i][0] == '-' && argv[i][1]) {
            char c = argv[i][1];
            if ((c == 'b' || c == 'm' || c == 's' || c == 'v') && i + 1 >= argc)
                die("missing value after", argv[i]);
            if (c == 'b') bios = argv[++i];
            else if (c == 'm') mode = atoi(argv[++i]);
            else if (c == 's') skip = atoi(argv[++i]) & 3;
            else if (c == 'v') video = argv[++i];
            else if (c == 't') flags |= 2;
            else if (c == 'a') flags |= 0x10;  /* AdLib / Sound Blaster (OPL2 at 388h) */
            else if (c == 'q') flags |= 4;
            else if (c == 'p') flags |= 8;   /* 50 Hz, as the PAL console */
            else if (c == 'f') showf = 1;
            else if (c == 'n') nolim = 1;
            else if (c == 'l') nolim = 2;
            else die("unknown option", argv[i]);
        } else if (!cxt) cxt = argv[i];
        else if (!cart) cart = argv[i];
        else die("too many arguments", argv[i]);
    }
    if (!cxt || !cart) {
        fprintf(stderr, "usage: colecoxt GAME.CXT CART.COL [-b BIOS.ROM] [-m 1-5] [-s 0-3] [-n] [-l] [-p] [-t] [-a] [-q] [-f] [-v VIDEO.BIN]\n");
        return 1;
    }
#ifndef __ELKS__
    flags |= 1;                 /* DOS: keep the BIOS clock running */
#endif

    fd = open_or_die(cxt);
    if (read(fd, hdr, sizeof hdr) != sizeof hdr || memcmp(hdr, "CXT1", 4) != 0)
        die("not a ColecoXT game", cxt);
    if ((get16(H_FLAGS) & 1) && !bios)
        die("this game needs the console BIOS (-b)", NULL);

    zseg = seg_alloc(0x1000, 1);   /* Z80 address space */
    tseg = seg_alloc(0x1000, 0);   /* address table */
    n = get32(H_CODE_LEN);
    cseg = seg_alloc((u16)((n + 15) >> 4), 0);
    load(fd, cxt, get32(H_CODE_OFF), n, cseg, 0);
    load(fd, cxt, get32(H_TAB_OFF), 0x10000UL, tseg, 0);
    if (!(get16(H_FLAGS) & 1))
        load(fd, cxt, get32(H_STUB_OFF), 0x2000, zseg, 0);
    close(fd);

    if (bios) {
        fd = open_or_die(bios);
        n = file_size(fd);
        load(fd, bios, 0, n > 0x2000 ? 0x2000 : n, zseg, 0);
        close(fd);
    }
    fd = open_or_die(cart);
    n = file_size(fd);
    if (n > 0x8000)
        die("cartridge larger than 32 KB", cart);
    load(fd, cart, 0, n, zseg, 0x8000);
    close(fd);
    if ((*FARP(zseg, 0x8000) != 0xAA || *FARP(zseg, 0x8001) != 0x55) &&
        (*FARP(zseg, 0x8000) != 0x55 || *FARP(zseg, 0x8001) != 0xAA))
        die("not a ColecoVision cartridge", cart);

    fd = open_or_die(video);
    n = file_size(fd);
    vseg = seg_alloc((u16)((n + 15) >> 4), 0);
    load(fd, video, 0, n, vseg, 0);
    close(fd);

    fd = open_or_die(cxio);
    n = file_size(fd);
    xseg = seg_alloc((u16)((n + 15) >> 4), 0);
    load(fd, cxio, 0, n, xseg, 0);
    close(fd);
    card = far_call(xseg, X_DETECT);         /* 2 VGA, 1 EGA, 0 other */

    if (mode < 1 || mode > 5) {
        printf("ColecoXT: display mode\n");
        for (i = 0; i < 5; i++) {
            int ok = i < 3 || (i == 3 && card >= 1) || (i == 4 && card >= 2);
            printf("  %d  %s%s\n", i + 1, names[i], ok ? "" : "  (adapter not found)");
        }
        printf("Choice [1]: ");
        fflush(stdout);
        if (!fgets((char *)buf, sizeof buf, stdin))
            return 1;
        mode = atoi((char *)buf);
        if (mode < 1 || mode > 5)
            mode = 1;
    }
    if ((mode == 4 && card < 1) || (mode == 5 && card < 2))
        printf("colecoxt: no %s adapter found, trying anyway\n", mode == 4 ? "EGA" : "VGA");

    /* colour map of the mode into the video engine, parameters into pc.asm */
    for (i = 0; i < 16; i++)
        *FARP(vseg, 8 + i) = hdr[H_MAPS + 16 * (mode - 1) + i];
    params = get16(H_PARAMS);
    *(u16 __far *)FARP(cseg, params + 0) = zseg;
    *(u16 __far *)FARP(cseg, params + 2) = tseg;
    *(u16 __far *)FARP(cseg, params + 4) = vseg;
    *FARP(cseg, params + 6) = (u8)(mode - 1);
    *FARP(cseg, params + 7) = (u8)flags;
    *FARP(cseg, params + 8) = hdr[H_3D9];
    vopts = hdr[H_VOPTS];      /* the game's own video options (mkcxt --vopts) */
    if (skip >= 0) vopts = (vopts & ~3) | skip;
    if (nolim == 1) vopts |= 4;
    if (nolim == 2) vopts &= ~4;
    *FARP(cseg, params + 9) = vopts;

    xpar = far_call16(xseg, X_PAR);
    *(u16 __far *)FARP(xseg, xpar + 0) = cseg;
    *(u16 __far *)FARP(xseg, xpar + 2) = params;
    *(u16 __far *)FARP(xseg, xpar + 4) = get16(H_SCRATCH);
    *FARP(xseg, xpar + 6) = (u8)(mode - 1);
    *FARP(xseg, xpar + 7) = (u8)flags;
    *FARP(xseg, xpar + 8) = hdr[H_3D9];

    far_call(xseg, X_INSTALL);               /* timer, keyboard */
    far_call(xseg, X_VIDEO);                 /* display mode */
    far_call(cseg, get16(H_START));          /* the game, until Esc */
    far_call(xseg, X_RESTORE);               /* everything back, text mode */
    if (showf) {
        /* frames of the game (frame interrupts, or frames the runtime saw
           when the game does not use them) against the 60 Hz ticks */
        u32 ticks = *(u32 __far *)FARP(cseg, params + 80);
        u32 frames = *(u32 __far *)FARP(cseg, params + 84);
        if (!frames)
            frames = *(u32 __far *)FARP(cseg, params + 88);
        if (ticks)
            printf("ColecoXT: speed %lu%% of the console (%lu frames in %lu ticks)\n",
                   frames * 100UL / ticks, frames, ticks);
    }
    return 0;
}
