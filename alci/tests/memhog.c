/* memhog: takes main memory 1 KB at a time with fmemalloc until none is
   left, prints how much it got, and exits (giving it all back). Used to
   check that the desktop's closed programs give their memory to others
   (fmemkeep, RESULTS.md). Build: ia16-elf-gcc -melks-libc -Os -o memhog memhog.c */
#include <stdio.h>
#include <malloc.h>

int main(void)
{
    unsigned short s;
    unsigned long k = 0;

    while (_fmemalloc(64, &s) == 0)
        k++;
    printf("memhog: %lu KB\n", k);
    return 0;
}
