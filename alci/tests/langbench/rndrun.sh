#!/bin/bash
# langbench: the a88 kernels against the C kernels on random inputs
# (rnd.c), built four ways, on MartyPC's 8088 (not the 186 build) and V20.
#   rndrun.sh [ROUNDS]
set -e
ROOT=${ALCI_ROOT:-/home/claude}
TREE=${ELKS_TREE:-$ROOT/elks}
OUT=${OUT:-$ROOT/work/langbench}
D=$(cd "$(dirname "$0")" && pwd)
R=${1:-20}
export PATH=$TREE/cross/bin:$TREE/elks/tools/bin:$PATH
AS=$(command -v ia16-elf-as)
mkdir -p $OUT
# builds: the a88 kernels for the 8088, for the 186, with the choice at run
# time (auto), and auto in the medium model; the C kernels and rnd.c built
# in the same model
RS=""
for p in k1_cell:c_k1_cell k2_glyph:c_k2_glyph z80_run:c_z80_run bm:bm_c zm:zm_c z:z_c; do
  for s in "" "!" "&"; do RS="$RS --redefine-sym ${p%%:*}$s=${p##*:}$s"; done   # gcc-ia16's segment twins
done
for b in 8088 186 auto automed; do
  model=small; cpu=$b; def=
  [ $b = automed ] && { model=medium; cpu=auto; }
  [ $cpu = auto ] && def=-DA88_AUTO
  F="-mcmodel=$model -melks-libc -mtune=i8086 -Wall -Os $def -I$TREE/include -I$TREE/libc/include -I$TREE/elks/include"
  ia16-elf-gcc $F -c -o $OUT/kern-ref-$model.o $D/kern.c
  ia16-elf-objcopy $RS $OUT/kern-ref-$model.o $OUT/kern-refc-$model.o
  ia16-elf-gcc $F -c -o $OUT/rnd-$b.o $D/rnd.c
  python3 $D/../../tools/a88/a88.py -m$cpu -m$model --as $AS $D/kern.a88 -o $OUT/kern-r$b.s
  ia16-elf-as --32-segelf -o $OUT/kern-r$b.o $OUT/kern-r$b.s
  objs="$OUT/rnd-$b.o $OUT/kern-refc-$model.o $OUT/kern-r$b.o"
  if [ $cpu = auto ]; then
    python3 $D/../../tools/a88/a88.py --runtime -m$model -o $OUT/rt-$b.s
    ia16-elf-as --32-segelf -o $OUT/rt-$b.o $OUT/rt-$b.s
    objs="$objs $OUT/rt-$b.o"
  fi
  ia16-elf-gcc $F -o $OUT/lbr$b $objs
done
IMG=$OUT/lbr.img
BASE=${FZBASE:-$ROOT/work/scr-fd720.img}
[ -f $BASE ] || bash $D/../../tools/a88/screenimg.sh $BASE
cp $BASE $IMG
for b in 8088 186 auto automed; do mfs $IMG cp $OUT/lbr$b /bin/lbr$b > /dev/null; done
cd ${MPC_DIR:-$ROOT/mpc}
run() {
  ELKS_FD=$IMG ELKS_MAXSEC=2400 ELKS_CMDS="$2" ELKS_SCREEN=1 \
    timeout 5000 ${MARTYPC:-$ROOT/martypc/target/release/martypc_headless} --config_file $1 --base_dir . --benchmark-mode 2>&1 \
    | grep -E 'SCR\|lbr' | sed "s/^SCR|/$3: /"
}
out=$(for b in 8088 auto automed; do run martypc.toml "lbr$b $R" "8088, $b build"; done
      for b in 8088 186 auto automed; do run martypc-v20.toml "lbr$b $R" "V20, $b build"; done)
echo "$out"
# the verdict: seven lines, no difference, the right choice for auto
got=$(echo "$out" | grep -c "lbr:" || true)
bad=$(echo "$out" | grep "lbr:" | grep -v -E "cells [0-9]+/0, letters [0-9]+/0, z80 [0-9]+/0" | wc -l)
wrongcpu=$(echo "$out" | grep -c -E "^8088, auto.*cpu 186|^V20, auto.*cpu 8088" || true)
if [ "$got" = 7 ] && [ "$bad" = 0 ] && [ "$wrongcpu" = 0 ]; then
  echo "rndrun: clean (7 of 7 runs)"
else
  echo "rndrun: PROBLEM ($got of 7 runs, $bad with differences, $wrongcpu wrong choices)"
  exit 1
fi
