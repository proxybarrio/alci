#!/bin/bash
# fuzzrun.sh SEED [NPROCS CASES]: one fuzz.py batch built four ways (8088,
# 186, auto: both with the choice at run time, and auto in the medium
# model), run on MartyPC's 8088 (all but the 186 build) and its V20 (all);
# prints the programs' verdict lines. ONLY8088=1: the 8088 build on the
# 8088 only. BUILDONLY=1: build the four programs and stop (volrun.sh).
# FZDEPTH, FZBLOCK, FZBUDGET, FZSTMTS: sizes for fuzz.py (see there).
# FZISR=1: the routines are interrupt procs, raised with int 0xf0.
# FZFLAT=1: the routines in a flat module (a88 -mflat), built three ways
# (8088, 186, auto) and called far by a C program that loads it.
set -e
# the places it needs, each from the environment when set (see README):
# ALCI_ROOT the folder holding all of them; ELKS_TREE the Alci tree (with
# cross/bin and elks/tools/bin); MPC_DIR MartyPC's folder with
# martypc.toml and martypc-v20.toml; MARTYPC the martypc_headless binary;
# OUT where the programs are built
ROOT=${ALCI_ROOT:-/home/claude}
TREE=${ELKS_TREE:-$ROOT/elks}
MPC=${MPC_DIR:-$ROOT/mpc}
MARTYPC=${MARTYPC:-$ROOT/martypc/target/release/martypc_headless}
D=$(cd "$(dirname "$0")" && pwd)
SEED=$1; N=${2:-100}; CASES=${3:-24}
W=${OUT:-$ROOT/work/fuzz}/$SEED
mkdir -p $W
export PATH=$TREE/cross/bin:$TREE/elks/tools/bin:$PATH
AS=$(command -v ia16-elf-as)
B="8088 186 auto automed"
[ -n "$FZFLAT" ] && B="8088 186 auto"
# a flat module is one C array, which gcc-ia16 keeps under 32 KB: at
# most 40 routines, so that the -mauto module (both builds) fits
[ -n "$FZFLAT" ] && [ "$N" -gt 40 ] && N=40
[ -n "$ONLY8088" ] && B=8088
for b in $B; do
  # each build on a vector of its own (interrupt procs, and the handler
  # int reaches), so that three programs running at once (volrun.sh) do
  # not take each other's
  vec=$(case $b in 8088) echo 0xf0;; 186) echo 0xf1;; auto) echo 0xf2;; *) echo 0xf3;; esac)
  export FZVEC=$vec
  if [ -n "$FZFLAT" ]; then
    cpu=$b; def="-DVEC=$vec"; [ $cpu = auto ] && def="$def -DA88_AUTO"
    F="-mcmodel=small -melks-libc -mtune=i8086 -Os $def -I$TREE/include -I$TREE/libc/include -I$TREE/elks/include"
    python3 $D/fuzz.py $SEED $N $CASES $W -m$cpu
    python3 $D/a88.py -m$cpu -mflat --as $AS $W/fz.a88 -o $W/fz-$b.s
    ia16-elf-as -o $W/fz-$b.mo $W/fz-$b.s           # no --32-segelf for a flat module
    ia16-elf-ld -T $D/flat.ld -o $W/fz-$b.elf $W/fz-$b.mo
    ia16-elf-objcopy -O binary $W/fz-$b.elf $W/fz-$b.bin
    python3 $D/flatmod.py $W/fz-$b.elf $W/fz-$b.bin buf buf2 res fp fz_h > $W/fzmod-$b.h
    ia16-elf-gcc $F -include $W/fzmod-$b.h -o $W/fz$b $W/fzmain.c
    continue
  fi
  model=small; cpu=$b; def=
  [ $b = automed ] && { model=medium; cpu=auto; }
  [ $cpu = auto ] && def=-DA88_AUTO
  F="-mcmodel=$model -melks-libc -mtune=i8086 -Os $def -I$TREE/include -I$TREE/libc/include -I$TREE/elks/include"
  python3 $D/fuzz.py $SEED $N $CASES $W -m$cpu
  python3 $D/a88.py -m$cpu -m$model --as $AS $W/fz.a88 -o $W/fz-$b.s
  ia16-elf-as --32-segelf -o $W/fz-$b.o $W/fz-$b.s
  ia16-elf-gcc $F -DVEC=$vec -c -o $W/fzmain-$b.o $W/fzmain.c
  objs="$W/fzmain-$b.o $W/fz-$b.o"
  if [ -n "$FZISR" ]; then          # interrupt procs: raised through isrcall.S
    far=; [ $model = medium ] && far=-DFAR
    ia16-elf-gcc $F $far -DVEC=$vec -c -o $W/isrcall-$b.o $D/isrcall.S
    objs="$objs $W/isrcall-$b.o"
  fi
  if [ $cpu = auto ]; then
    python3 $D/a88.py --runtime -m$model -o $W/rt-$b.s
    ia16-elf-as --32-segelf -o $W/rt-$b.o $W/rt-$b.s
    objs="$objs $W/rt-$b.o"
  fi
  ia16-elf-gcc $F -o $W/fz$b $objs
done
[ -n "$BUILDONLY" ] && exit 0
# one boot floppy a program (they no longer fit together on a 720K disk)
BASE=${FZBASE:-$ROOT/work/scr-fd720.img}
[ -f $BASE ] || bash $D/screenimg.sh $BASE
for b in $B; do
  cp $BASE $W/fz-$b.img
  mfs $W/fz-$b.img cp $W/fz$b /bin/fz$b > /dev/null
done
cd $MPC
run() {
  ELKS_FD=$W/fz-$2.img ELKS_MAXSEC=1500 ELKS_CMDS="fz$2" ELKS_SCREEN=1 \
    timeout 3000 $MARTYPC --config_file $1 --base_dir . --benchmark-mode 2>&1 \
    | grep -E 'SCR\|(fuzz|FAIL)' | sed "s/^SCR|/$3 /"
}
if [ -n "$ONLY8088" ]; then
  out=$(run martypc.toml 8088 "8088:")
  want=1
elif [ -n "$FZFLAT" ]; then
  out=$(for b in 8088 auto; do run martypc.toml $b "8088:"; done
        for b in 8088 186 auto; do run martypc-v20.toml $b "V20: "; done)
  want=5
else
  out=$(for b in 8088 auto automed; do run martypc.toml $b "8088:"; done
        for b in 8088 186 auto automed; do run martypc-v20.toml $b "V20: "; done)
  want=7
fi
echo "$out"
# the verdict: every program printed its line, nothing wrong, the right choice
got=$(echo "$out" | grep -c "fuzz [a-z0-9-]* seed" || true)
if [ "$got" = "$want" ] && ! echo "$out" | grep -q -E "[1-9][0-9]* wrong|[1-9][0-9]* kept|8088: fuzz auto.*chose 186|V20: +fuzz auto.*chose 8088"; then
  echo "fuzzrun $SEED: clean ($got of $want runs)"
else
  echo "fuzzrun $SEED: PROBLEM ($got of $want runs reported)"
  exit 1
fi
