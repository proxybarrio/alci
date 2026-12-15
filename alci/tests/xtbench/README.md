Small programs timed on the 86Box XT (8088 at 4.77 MHz, CGA) to decide
what the desktop and Alci Write do; each writes its results to the file
named on its command line (default /mnt/...).

- `cgab.c`: moves to and from RAM and the CGA's memory, in microseconds
  a byte (docs/wp.md 3ze).
- `gb.c`: a line of 72 proportional letters drawn into a RAM canvas by
  the column loop, by a row loop over the run, and from letters' rows
  copied once into a table through an unrolled list (docs/wp.md 3zf).

Built as ELKS programs: ia16-elf-gcc -mcmodel=small -melks-libc
-mtune=i8086 -Os -mno-segment-relocation-stuff -fno-inline -I include
-I libc/include -I elks/include, from the top of the tree; they read the
kernel's ticks through /dev/kmem.
