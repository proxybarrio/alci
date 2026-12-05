#!/bin/bash
# emurun.sh IMG SEED1 SEED2: the a88 test programs on QEMU (486, Pentium)
# and 86Box (IBM XT, Toshiba T1200, Amstrad PC1512, XT with a NEC V20,
# IBM AT, 386), through alci/tests/qtest.py and t86.py. Needs a serial-console
# hard-disk image from alci/tests/mkimg.sh (IMG: its -hd32.img), the fuzz
# programs of two fuzzrun.sh seeds and the lbr programs of rndrun.sh.
# The 186 builds are not run on the 8088 and 8086 machines.
set -e
ROOT=${ALCI_ROOT:-/home/claude}
W=${EMUDIR:-$ROOT/work}
T=$(cd "$(dirname "$0")/../../tests" && pwd)
export PATH=${ELKS_TREE:-$ROOT/elks}/elks/tools/bin:$PATH
export B86=${B86:-$ROOT/86box/86box/build/src/86Box} R86=${R86:-$ROOT/86box/roms}
I=$W/a88emu-hd32.img
cp $1 $I
for s in $2:f $3:g; do
  for b in 8088:8 186:1 auto:a automed:m; do
    mfs $I cp $W/fuzz/${s%%:*}/fz${b%%:*} /bin/${s##*:}${b##*:} > /dev/null
  done
done
for b in 8088:8 186:1 auto:a automed:m; do mfs $I cp $W/langbench/lbr${b%%:*} /bin/l${b##*:} > /dev/null; done
printf 'f8\nf1\nfa\nfm\ng8\ng1\nga\ngm\nl8 10\nl1 10\nla 10\nlm 10\n' > $W/emu186.txt
printf 'f8\nfa\nfm\ng8\nga\ngm\nl8 10\nla 10\nlm 10\n' > $W/emu86.txt
out=$(for c in 486 pentium; do python3 $T/qtest.py $I hd $c 640 $W/emu186.txt | grep -E "fuzz|lbr|TIMEOUT|BOOT" | sed "s/^/QEMU $c: /"; done
      for m in xt t1200 pc1512 xtv20 at 386; do
        case $m in xt|t1200|pc1512) c=$W/emu86.txt; n=9;; *) c=$W/emu186.txt; n=12;; esac
        python3 $T/t86.py $m $I $c | grep -E "fuzz|lbr|TIMEOUT|BOOT" | sed "s/^/86Box $m: /"
      done)
echo "$out"
got=$(echo "$out" | grep -c -E "fuzz|lbr:" || true)
bad=$(echo "$out" | grep -E "fuzz|lbr:" | grep -v -E " 0 wrong, 0 kept|/0, letters [0-9]+/0, z80 [0-9]+/0" | wc -l)
wrong=$(echo "$out" | grep -c -E "(xt|t1200|pc1512): .*(chose|cpu) 186|(QEMU|xtv20|at|386).*(auto.*chose 8088|cpu 8088)|TIMEOUT|BOOT" || true)
if [ "$got" = 87 ] && [ "$bad" = 0 ] && [ "$wrong" = 0 ]; then
  echo "emurun: clean (87 of 87 runs)"
else
  echo "emurun: PROBLEM ($got of 87 runs, $bad with differences, $wrong wrong choices or stops)"
  exit 1
fi
