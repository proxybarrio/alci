#!/bin/bash
# langbench: build the four versions of lb (see main.c) into $OUT.
#   lb-O2   kernels in C, -O2
#   lb-Os   kernels in C, -Os (what elkscmd uses)
#   lb-Osp  kernels in C, -Os, then peep.py on the compiler's assembly
#   lb-asm  kernels in hand-written assembly
set -e
ROOT=${ALCI_ROOT:-/home/claude}
TREE=${ELKS_TREE:-$ROOT/elks}
OUT=${OUT:-$ROOT/work/langbench}
D=$(cd "$(dirname "$0")" && pwd)
export PATH=$TREE/cross/bin:$TREE/elks/tools/bin:$PATH
F="-mcmodel=small -melks-libc -mtune=i8086 -Wall -I$TREE/include -I$TREE/libc/include -I$TREE/elks/include"
mkdir -p $OUT
ia16-elf-gcc $F -Os -c -o $OUT/main.o $D/main.c
ia16-elf-gcc $F -O2 -S -o $OUT/kern-O2.s $D/kern.c
ia16-elf-gcc $F -Os -S -o $OUT/kern-Os.s $D/kern.c
python3 $D/peep.py $OUT/kern-Os.s $OUT/kern-Osp.s 2> $OUT/peep.log
for v in O2 Os Osp; do
  ia16-elf-as -mtune=i8086 --32-segelf -o $OUT/kern-$v.o $OUT/kern-$v.s
  ia16-elf-gcc $F -o $OUT/lb-$v $OUT/main.o $OUT/kern-$v.o
done
ia16-elf-gcc $F -c -o $OUT/kern-asm.o $D/kern_asm.S
ia16-elf-gcc $F -o $OUT/lb-asm $OUT/main.o $OUT/kern-asm.o
for v in O2 Os Osp asm; do
  printf '%-4s kernels: %5d bytes of code, %4d of data; program %6d bytes\n' $v \
    $(ia16-elf-size $OUT/kern-$v.o | awk 'NR==2 {print $1, $2 + $3}') $(stat -c %s $OUT/lb-$v)
done
