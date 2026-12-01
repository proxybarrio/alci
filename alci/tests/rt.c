/* rt: cost of a round trip between two processes through pipes (what a
   filesystem served by a program pays per request), against a read() of
   1 KB from a file in the block cache (what the kernel filesystem pays).
   rt p N : N round trips of 1 byte;  rt b N : same, with 1 KB of data back
   rt r N : N reads of 1 KB from /etc/termcap (cached) */
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <fcntl.h>
static char buf[1024];
int main(int argc, char **argv)
{
    int n = atoi(argv[2]), i, a[2], b[2], fd;
    int sz = argv[1][0] == 'b' ? 1024 : 1;
    if (argv[1][0] == 'r') {
        fd = open("/etc/termcap", O_RDONLY);
        for (i = 0; i < n; i++) { lseek(fd, 0L, 0); read(fd, buf, 1024); }
        return 0;
    }
    pipe(a); pipe(b);
    if (fork() == 0) {
        for (i = 0; i < n; i++) { read(a[0], buf, 1); write(b[1], buf, sz); }
        _exit(0);
    }
    for (i = 0; i < n; i++) {
        int got = 0;
        write(a[1], buf, 1);
        while (got < sz) got += read(b[0], buf, sz - got);
    }
    return 0;
}
