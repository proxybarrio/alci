#!/bin/bash
# langbench: build the versions of lb (see main.c) into $OUT.
# VARIANTS: a list of name:flags:peep[:source], flags with commas for spaces,
# peep 1 to run peep.py on the kernels' assembly, source kern.c by default
# (kern88.c: the same kernels written with the 8088 in mind). The name asm is special: the
# kernels in hand-written assembly; a name starting with a88: the kernels
# in kern.a88, flags for a88.py (-m186 for the V20, 80186, 80286). Default:
#   O2   kernels in C, -O2
#   Os   kernels in C, -Os (what elkscmd uses)
#   Osp  kernels in C, -Os, then peep.py on the compiler's assembly
#   asm  kernels in hand-written assembly
# The driver gets the same code-generation flags as the kernels (a calling
# convention must match on both sides), always at -Os.
set -e
ROOT=${ALCI_ROOT:-/home/claude}
TREE=${ELKS_TREE:-$ROOT/elks}
OUT=${OUT:-$ROOT/work/langbench}
D=$(cd "$(dirname "$0")" && pwd)
VARIANTS=${VARIANTS:-"O2:-O2:0 Os:-Os:0 Osp:-Os:1 asm::0"}
export PATH=$TREE/cross/bin:$TREE/elks/tools/bin:$PATH
F="-mcmodel=small -melks-libc -mtune=i8086 -Wall -I$TREE/include -I$TREE/libc/include -I$TREE/elks/include"
mkdir -p $OUT
for spec in $VARIANTS; do
  IFS=: read -r v fl pp src <<< "$spec"
  fl=${fl//,/ }
  cg=$(echo " $fl" | sed 's/ -O[0-9s]//g')       # flags without the -O level
  case $v in a88*) cg= ;; esac                  # a88's flags are its own
  case " $fl " in *" -mauto "*) cg=-DA88_AUTO ;; esac
  ia16-elf-gcc $F $cg -Os -c -o $OUT/main-$v.o $D/main.c
  if [ "${v#a88}" != "$v" ]; then
    python3 $D/../../tools/a88/a88.py $fl --as $(command -v ia16-elf-as) $D/kern.a88 -o $OUT/kern-$v.s
    ia16-elf-as --32-segelf -o $OUT/kern-$v.o $OUT/kern-$v.s
    if [ "$cg" = -DA88_AUTO ]; then              # the run-time choice: a88_init
      python3 $D/../../tools/a88/a88.py --runtime -o $OUT/rt-$v.s
      ia16-elf-as --32-segelf -o $OUT/rt-$v.o $OUT/rt-$v.s
      ia16-elf-ld -r -o $OUT/kern-$v.o.2 $OUT/kern-$v.o $OUT/rt-$v.o && mv $OUT/kern-$v.o.2 $OUT/kern-$v.o
    fi
  elif [ $v = asm ]; then
    ia16-elf-gcc $F -c -o $OUT/kern-asm.o $D/kern_asm.S
  else
    ia16-elf-gcc $F $fl -S -o $OUT/kern-$v.s $D/${src:-kern.c}
    if [ "$pp" = 1 ]; then
      python3 $D/peep.py $OUT/kern-$v.s $OUT/kern-$v.p.s 2> $OUT/peep-$v.log
      mv $OUT/kern-$v.p.s $OUT/kern-$v.s
    fi
    ia16-elf-as -mtune=i8086 --32-segelf -o $OUT/kern-$v.o $OUT/kern-$v.s
  fi
  ia16-elf-gcc $F $cg -o $OUT/lb-$v $OUT/main-$v.o $OUT/kern-$v.o
  printf '%-10s kernels: %5d bytes of code, %4d of data; program %6d bytes\n' $v \
    $(ia16-elf-size $OUT/kern-$v.o | awk 'NR==2 {print $1, $2 + $3}') $(stat -c %s $OUT/lb-$v)
done 2>&1 | grep -v -e 'Assembler messages' -e 'long jump required'
