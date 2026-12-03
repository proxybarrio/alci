/*
 * lzsa1-unit.c: elks/fs/lzsa1dec.S on known blocks and on damaged copies.
 * Build: ia16-elf-gcc -melks-libc -mcmodel=small -Os -o lzt lzsa1-unit.c \
 *            ../../elks/fs/lzsa1dec.S
 * Vectors: lzsa1-vectors.py <dir> (pairs <name>.lz, <name>.raw).
 * Run on Alci: lzt <mutations> a.lz a.raw [b.lz b.raw]... (V=1 prints each
 * damaged block). Every block must decode to its .raw, and no damaged one
 * may write more than 32 bytes past the output length (FAST_MARGIN in
 * exec.c). Prints LZT OK or LZT FAIL <n>.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>

unsigned int lzsa1_decompress(unsigned src_seg, unsigned dst_seg,
                              unsigned src_len, unsigned dst_len);

#define OUTMAX 16384
#define GUARD 512
static unsigned char inb[17000] __attribute__((aligned(16)));
static unsigned char outb[OUTMAX + GUARD] __attribute__((aligned(16)));
static unsigned char mut[17000] __attribute__((aligned(16)));
static unsigned char chunk[512];
static unsigned long rng = 12345;
static unsigned rnd(void) { rng = rng * 1103515245UL + 12345; return (unsigned)(rng >> 16); }

static unsigned dseg(void) { unsigned s; __asm__("mov %%ds,%0" : "=r"(s)); return s; }
#define SEG(p) (dseg() + ((unsigned)(p) >> 4))

int main(int argc, char **argv)
{
    int i, bad = 0, mutn = argc > 1 ? atoi(argv[1]) : 0;
    for (i = 2; i < argc; i += 2) {
        int fd = open(argv[i], O_RDONLY), n, clen, rlen = 0, k;
        unsigned r;
        if (fd < 0) { printf("no %s\n", argv[i]); bad++; continue; }
        clen = read(fd, inb, sizeof inb); close(fd);
        fd = open(argv[i + 1], O_RDONLY);
        /* reference length */
        while ((n = read(fd, chunk, sizeof chunk)) > 0) rlen += n;
        memset(outb, 0xa5, sizeof outb);
        r = lzsa1_decompress(SEG(inb), SEG(outb), clen, rlen);
        if (r != rlen) { printf("%s: len %u want %d\n", argv[i], r, rlen); bad++; }
        lseek(fd, 0, 0); k = 0;
        while ((n = read(fd, chunk, sizeof chunk)) > 0) {
            if (memcmp(outb + k, chunk, n)) { printf("%s: data differs near %d\n", argv[i], k); bad++; break; }
            k += n;
        }
        close(fd);
        for (k = rlen; k < rlen + GUARD && k < OUTMAX + GUARD; k++)
            if (outb[k] != 0xa5) { printf("%s: wrote past end at %d\n", argv[i], k); bad++; break; }
        /* damaged copies */
        for (n = 0; n < mutn; n++) {
            int pos, j, cnt = 1 + rnd() % 3;
            memcpy(mut, inb, clen);
            for (j = 0; j < cnt; j++) { pos = rnd() % clen; mut[pos] ^= 1 << (rnd() & 7); if (rnd() & 1) mut[pos] = rnd(); }
            if (getenv("V")) { int q; printf("m%d:", n); for (q = 0; q < clen; q++) printf(" %02x", mut[q]); printf("\n"); }
            memset(outb, 0xa5, sizeof outb);
            r = lzsa1_decompress(SEG(mut), SEG(outb), clen, rlen);

            for (k = rlen + 32; k < OUTMAX + GUARD; k++)
                if (outb[k] != 0xa5) { printf("%s mut %d: wrote at %d (len %d)\n", argv[i], n, k, rlen); bad++; break; }
        }
    }
    printf(bad ? "LZT FAIL %d\n" : "LZT OK\n", bad);
    return bad != 0;
}
