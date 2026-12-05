#!/bin/bash
# volrun.sh IMG FIRST LAST [N CASES]: many fuzz seeds on 86Box, in one boot
# per machine: every seed from FIRST to LAST is built four ways (fuzzrun.sh
# BUILDONLY=1), copied onto a copy of IMG (a serial-console hard-disk image
# from alci/tests/mkimg.sh, its -hd32.img) and run on the IBM XT (8088,
# auto, automed) and the XT with a NEC V20 (all four). Then the same
# programs three at a time in the background, with a disk copy going on
# beside them, so that the timer and disk interrupts and the task switches
# fall inside a88 code. MEMKB=320 runs the XT with 320 KB (with 256 KB
# this kernel does not boot; with 320 KB three of these programs at once
# do not fit, and ELKS says "Cannot fork: not enough memory").
set -e
# ALCI_ROOT, ELKS_TREE, B86 (the 86Box binary), R86 (its ROMs) and VOLDIR
# (where the programs are built) from the environment when set
ROOT=${ALCI_ROOT:-/home/claude}
D=$(cd "$(dirname "$0")" && pwd)
T=$(cd "$D/../../tests" && pwd)
W=${VOLDIR:-$ROOT/work/vol}
IMG=$1; A=$2; Z=$3; N=${4:-40}; CASES=${5:-12}
mkdir -p $W
export PATH=$ROOT/elks/elks/tools/bin:$PATH
export B86=${B86:-$ROOT/86box/86box/build/src/86Box} R86=${R86:-$ROOT/86box/roms}
I=$W/vol-hd32.img
cp $IMG $I
for s in $(seq $A $Z); do
  OUT=$W BUILDONLY=1 bash $D/fuzzrun.sh $s $N $CASES > $W/build$s.log 2>&1 || { echo "volrun: build of seed $s failed"; exit 1; }
  for b in 8088:8 186:1 auto:a automed:m; do
    mfs $I cp $W/$s/fz${b%%:*} /bin/v$s${b##*:} > /dev/null
  done
done
x=$W/xt.txt; v=$W/xtv20.txt; : > $x; : > $v
for s in $(seq $A $Z); do
  printf 'v%s8\nv%sa\nv%sm\n' $s $s $s >> $x
  printf 'v%s8\nv%s1\nv%sa\nv%sm\n' $s $s $s $s >> $v
done
# three at a time with a disk copy beside them, each line in a shell of
# its own: ELKS's ash keeps a little of its heap for every background
# job, so one shell running all the lines runs out of heap after about
# 45 of them ("SBRK FAIL, OUT OF HEAP SPACE"), a88 or not
for s in $(seq $A $Z); do
  printf 'sh -c "v%s8&v%sa&v%sm&cp /bin/v%sm /vc;wait;rm /vc"\n' $s $s $s $s >> $x
  printf 'sh -c "v%s1&v%sa&v%sm&cp /bin/v%sm /vc;wait;rm /vc"\n' $s $s $s $s >> $v
done
n=$((Z - A + 1))
out=$(python3 $T/t86.py xt $I $x | grep -E "fuzz|TIMEOUT|BOOT|LINE TOO" | sed "s/^/xt: /"
      MEMKB= python3 $T/t86.py xtv20 $I $v | grep -E "fuzz|TIMEOUT|BOOT|LINE TOO" | sed "s/^/xtv20: /")
echo "$out" > $W/volrun.log
want=$((n * 13))
got=$(echo "$out" | grep -c "fuzz [a-z0-9-]* seed" || true)
bad=$(echo "$out" | grep "fuzz [a-z0-9-]* seed" | grep -v " 0 wrong, 0 kept" | wc -l)
wrong=$(echo "$out" | grep -c -E "xt: .*chose 186|xtv20: .*auto.*chose 8088|TIMEOUT|BOOT|LINE TOO" || true)
echo "$out" | grep -v " 0 wrong, 0 kept" || true
if [ "$got" = $want ] && [ "$bad" = 0 ] && [ "$wrong" = 0 ]; then
  echo "volrun $A-$Z${MEMKB:+ (XT with ${MEMKB} KB)}: clean ($got of $want runs)"
else
  echo "volrun $A-$Z: PROBLEM ($got of $want runs, $bad with differences, $wrong wrong choices or stops)"
  exit 1
fi
