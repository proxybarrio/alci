/*
 * dos: files of a DOS (FAT12 or FAT16) disk, without the kernel's FAT
 * support (Alci, for systems booted with "nofat", which gives that code
 * back): as the mtools of Linux, small, and only while it runs.
 *
 *   dos ls  a:[DIR]           the entries of the root or of a folder
 *   dos get a:PATH [FILE]     a file of the DOS disk copied here
 *   dos put FILE a:[DIR]      a file copied to the DOS disk (8.3 name)
 *   dos rm  a:PATH            a file of the DOS disk deleted
 *
 * a: is /dev/fd0, b: /dev/fd1; any device works as DEV:PATH. The disk must
 * not be mounted. Names are DOS 8.3 names, any case; folders are entered
 * with "/". The whole FAT is read into memory (up to 32 KB: floppies and
 * small FAT16 disks).
 */
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <time.h>
#include <sys/stat.h>

#define SECT 512
static int fd;
static unsigned char bs[SECT], sect[SECT];
/* from sbrk(), not malloc(): the allocator would add 760 bytes */
static unsigned char *fat;
static char *buf;                       /* one cluster */
static unsigned spc, nfats, rootents, spf, fat16;
static unsigned long fatstart, rootstart, datastart;
static unsigned clsize, nclusters;

static void out(const char *s) { write(1, s, strlen(s)); }
static void die(const char *s)
{
    write(2, "dos: ", 5);
    write(2, s, strlen(s));
    write(2, "\n", 1);
    exit(1);
}
static void outnum(unsigned long n)
{
    char b[12], *p = b + sizeof(b);
    *--p = 0;
    do *--p = '0' + n % 10; while ((n /= 10) != 0);
    out(p);
}

static void rd(unsigned long sec, void *buf, unsigned n)
{
    if (lseek(fd, sec * SECT, SEEK_SET) < 0 || read(fd, buf, n) != (int)n)
        die("cannot read the disk");
}
static void wr(unsigned long sec, const void *buf, unsigned n)
{
    if (lseek(fd, sec * SECT, SEEK_SET) < 0 || write(fd, buf, n) != (int)n)
        die("cannot write the disk");
}

static unsigned getfat(unsigned n)
{
    unsigned v;
    if (fat16)
        return fat[2 * n] | fat[2 * n + 1] << 8;
    v = fat[n + n / 2] | fat[n + n / 2 + 1] << 8;
    return n & 1 ? v >> 4 : v & 0xfff;
}
static void setfat(unsigned n, unsigned v)
{
    unsigned char *p;
    if (fat16) {
        fat[2 * n] = v;
        fat[2 * n + 1] = v >> 8;
        return;
    }
    p = fat + n + n / 2;
    if (n & 1) {
        p[0] = (p[0] & 0x0f) | v << 4;
        p[1] = v >> 4;
    } else {
        p[0] = v;
        p[1] = (p[1] & 0xf0) | (v >> 8 & 0x0f);
    }
}
static int last(unsigned c) { return c >= (fat16 ? 0xfff8 : 0xff8); }
static unsigned long csec(unsigned c) { return datastart + (unsigned long)(c - 2) * spc; }

static void openfs(const char *dev, int mode)
{
    unsigned n;
    unsigned long total;
    if ((fd = open(dev, mode)) < 0)
        die("cannot open the device");
    rd(0, bs, SECT);
    if ((bs[11] | bs[12] << 8) != SECT || !(spc = bs[13]))
        die("not a DOS disk");
    nfats = bs[16];
    rootents = bs[17] | bs[18] << 8;
    spf = bs[22] | bs[23] << 8;
    total = bs[19] | bs[20] << 8;
    if (!total)
        total = bs[32] | bs[33] << 8 | (unsigned long)(bs[34] | bs[35] << 8) << 16;
    fatstart = bs[14] | bs[15] << 8;
    rootstart = fatstart + (unsigned long)nfats * spf;
    datastart = rootstart + (rootents * 32 + SECT - 1) / SECT;
    nclusters = (total - datastart) / spc + 2;
    fat16 = nclusters >= 4087;
    clsize = spc * SECT;
    if (!spf || spf > 64)
        die("FAT too large (FAT32 or a large disk)");
    n = spf * SECT;
    if ((fat = sbrk(n)) == (void *)-1 || (buf = sbrk(clsize)) == (void *)-1)
        die("not enough memory (large disk: chmem -h 0xffff /bin/dos)");
    rd(fatstart, fat, n);
}
static void savefat(void)
{
    unsigned i;
    for (i = 0; i < nfats; i++)
        wr(fatstart + (unsigned long)i * spf, fat, spf * SECT);
}

/* "readme.txt" as a directory entry name, "README  TXT" */
static int dosname(const char *s, char *n)
{
    int i = 0;
    memset(n, ' ', 11);
    while (*s && *s != '.' && *s != '/' && i < 8)
        n[i++] = *s++;
    if (*s == '.')
        for (s++, i = 8; *s && *s != '/' && i < 11; )
            n[i++] = *s++;
    for (i = 0; i < 11; i++)
        if (n[i] >= 'a' && n[i] <= 'z')
            n[i] -= 32;
    return *s == 0 || *s == '/';
}

/* the directory: root (dir 0) or a folder's clusters; its entries one
   sector at a time in sect[], the sector's number in cursec */
static unsigned long cursec;
static int dirsec(unsigned dir, unsigned i)
{
    /* the i-th sector of the directory, 0 past its end */
    unsigned c = dir;
    if (!dir) {
        if (i >= (rootents * 32 + SECT - 1) / SECT)
            return 0;
        cursec = rootstart + i;
    } else {
        while (i >= spc) {
            c = getfat(c);
            if (last(c) || c < 2)
                return 0;
            i -= spc;
        }
        cursec = csec(c) + i;
    }
    rd(cursec, sect, SECT);
    return 1;
}
/* the entry named n in dir: its offset in sect[] (sector read), or -1 */
static int find(unsigned dir, const char *n)
{
    unsigned i, k;
    for (i = 0; dirsec(dir, i); i++)
        for (k = 0; k < SECT; k += 32) {
            if (!sect[k])
                return -1;
            if (sect[k] != 0xe5 && !(sect[k + 11] & 8) && !memcmp(sect + k, n, 11))
                return k;
        }
    return -1;
}
/* the folder of a path, "A/B/FILE.TXT": its cluster (0: root); the last
   name in last11 */
static unsigned walk(const char *p, char *last11, int wantlast)
{
    unsigned dir = 0;
    int k;
    char n[11];
    while (*p == '/')
        p++;
    for (;;) {
        const char *e = strchr(p, '/');
        if (!dosname(p, n))
            die("not a DOS name");
        if (!e || !e[1]) {
            if (!wantlast && !*p)
                return dir;
            memcpy(last11, n, 11);
            return dir;
        }
        if ((k = find(dir, n)) < 0 || !(sect[k + 11] & 0x10))
            die("no such folder");
        dir = sect[k + 26] | sect[k + 27] << 8;
        p = e + 1;
    }
}

static void ls(unsigned dir)
{
    unsigned i, k, j;
    char line[13];
    for (i = 0; dirsec(dir, i); i++)
        for (k = 0; k < SECT; k += 32) {
            unsigned char *e = sect + k;
            if (!e[0])
                return;
            if (e[0] == 0xe5 || e[11] & 8)
                continue;
            for (j = 0; j < 8 && e[j] != ' '; j++)
                line[j] = e[j];
            if (e[8] != ' ') {
                line[j++] = '.';
                for (int m = 8; m < 11 && e[m] != ' '; m++)
                    line[j++] = e[m];
            }
            line[j] = 0;
            out(line);
            if (e[11] & 0x10)
                out("/");
            else {
                out("  ");
                outnum(e[28] | e[29] << 8 | (unsigned long)(e[30] | e[31] << 8) << 16);
            }
            out("\n");
        }
}

static void get(unsigned dir, const char *n, const char *to)
{
    int k = find(dir, n), o;
    unsigned c;
    unsigned long size;
    if (k < 0 || sect[k + 11] & 0x10)
        die("no such file");
    c = sect[k + 26] | sect[k + 27] << 8;
    size = sect[k + 28] | sect[k + 29] << 8 | (unsigned long)(sect[k + 30] | sect[k + 31] << 8) << 16;
    if ((o = open(to, O_WRONLY | O_CREAT | O_TRUNC, 0644)) < 0)
        die("cannot create the file here");
    while (size) {
        unsigned n2 = size < clsize ? size : clsize;
        if (c < 2 || last(c))
            die("the file is shorter than its size");
        rd(csec(c), buf, clsize);
        if (write(o, buf, n2) != (int)n2)
            die("cannot write the file here");
        size -= n2;
        c = getfat(c);
    }
    close(o);
}

/* free the clusters of a chain */
static void freechain(unsigned c)
{
    while (c >= 2 && !last(c) && c < nclusters) {
        unsigned nx = getfat(c);
        setfat(c, 0);
        c = nx;
    }
}

static void put(const char *from, unsigned dir, const char *n)
{
    int in, k;
    unsigned i, first = 0, prev = 0, c = 2, got;
    unsigned long size = 0, at;
    struct stat st;
    unsigned long t, dd;
    unsigned y, m;
    static const unsigned char mdays[] = {31,28,31,30,31,30,31,31,30,31,30,31};

    if ((in = open(from, O_RDONLY)) < 0 || fstat(in, &st) < 0 || !S_ISREG(st.st_mode))
        die("cannot read the file");
    if (find(dir, n) >= 0)
        die("that name is already there");
    /* the data, a cluster at a time, into free clusters */
    while ((got = read(in, buf, clsize)) > 0) {
        while (c < nclusters && getfat(c))
            c++;
        if (c >= nclusters) {
            if (first)
                freechain(first);       /* nothing kept of it */
            die("the DOS disk is full");
        }
        if (got < clsize)
            memset(buf + got, 0, clsize - got);
        wr(csec(c), buf, clsize);
        setfat(c, 0xffff);
        if (prev)
            setfat(prev, c);
        else
            first = c;
        prev = c;
        size += got;
    }
    close(in);
    /* a free entry in the directory */
    for (i = 0; ; i++) {
        if (!dirsec(dir, i)) {
            if (first)
                freechain(first);
            die("the folder is full");
        }
        for (k = 0; k < SECT; k += 32)
            if (!sect[k] || sect[k] == 0xe5)
                goto found;
    }
found:
    memset(sect + k, 0, 32);
    memcpy(sect + k, n, 11);
    sect[k + 11] = 0x20;                /* archive */
    /* the date and time, in UTC: the date from the days since 1970 */
    t = time(NULL);
    dd = t / 86400;
    t %= 86400;
    at = (unsigned)(t / 3600) << 11 | (unsigned)(t / 60 % 60) << 5 | (unsigned)(t % 60) / 2;
    sect[k + 22] = at;
    sect[k + 23] = at >> 8;
    for (y = 1970; dd >= 365u + !(y & 3); y++)
        dd -= 365 + !(y & 3);
    for (m = 0; dd >= mdays[m] + (m == 1 && !(y & 3)); m++)
        dd -= mdays[m] + (m == 1 && !(y & 3));
    at = (y < 1980 ? 0 : (y - 1980) << 9) | (m + 1) << 5 | (unsigned)(dd + 1);
    sect[k + 24] = at;
    sect[k + 25] = at >> 8;
    sect[k + 26] = first;
    sect[k + 27] = first >> 8;
    sect[k + 28] = size;
    sect[k + 29] = size >> 8;
    sect[k + 30] = size >> 16;
    sect[k + 31] = size >> 24;
    savefat();                          /* the FAT first, then the entry */
    wr(cursec, sect, SECT);
}

static void rm(unsigned dir, const char *n)
{
    int k = find(dir, n);
    if (k < 0 || sect[k + 11] & 0x10)
        die("no such file");
    sect[k] = 0xe5;
    wr(cursec, sect, SECT);
    freechain(sect[k + 26] | sect[k + 27] << 8);
    savefat();
}

/* "a:PATH" -> the device; PATH after the colon */
static const char *dev(const char *s, const char **path)
{
    static char d[32];
    const char *c = strchr(s, ':');
    if (!c)
        die("give the disk as a: or b: (dos ls a:)");
    *path = c + 1;
    if (c - s == 1 && (*s == 'a' || *s == 'A'))
        return "/dev/fd0";
    if (c - s == 1 && (*s == 'b' || *s == 'B'))
        return "/dev/fd1";
    if (c - s >= (int)sizeof(d))
        die("device name too long");
    memcpy(d, s, c - s);
    d[c - s] = 0;
    return d;
}

int main(int argc, char **argv)
{
    const char *p, *d;
    char n[11];
    unsigned dir;

    if (argc < 3)
        goto usage;
    if (!strcmp(argv[1], "ls")) {
        d = dev(argv[2], &p);
        openfs(d, O_RDONLY);
        dir = 0;
        if (*p) {
            int k;
            dir = walk(p, n, 1);
            if ((k = find(dir, n)) < 0 || !(sect[k + 11] & 0x10))
                die("no such folder");
            dir = sect[k + 26] | sect[k + 27] << 8;
        }
        ls(dir);
    } else if (!strcmp(argv[1], "get")) {
        const char *to;
        d = dev(argv[2], &p);
        openfs(d, O_RDONLY);
        dir = walk(p, n, 1);
        to = argc > 3 ? argv[3] : (strrchr(p, '/') ? strrchr(p, '/') + 1 : p);
        get(dir, n, to);
    } else if (!strcmp(argv[1], "put") && argc > 3) {
        const char *b = strrchr(argv[2], '/');
        d = dev(argv[3], &p);
        openfs(d, O_RDWR);
        dir = 0;
        if (*p) {
            int k;
            dir = walk(p, n, 1);
            if (n[0] != ' ') {
                if ((k = find(dir, n)) < 0 || !(sect[k + 11] & 0x10))
                    die("no such folder");
                dir = sect[k + 26] | sect[k + 27] << 8;
            }
        }
        if (!dosname(b ? b + 1 : argv[2], n))
            die("not a DOS name");
        put(argv[2], dir, n);
    } else if (!strcmp(argv[1], "rm")) {
        d = dev(argv[2], &p);
        openfs(d, O_RDWR);
        dir = walk(p, n, 1);
        rm(dir, n);
    } else {
usage:
        out("usage: dos ls a:[DIR] | get a:PATH [FILE] | put FILE a:[DIR] | rm a:PATH\n");
        return 1;
    }
    return 0;
}
