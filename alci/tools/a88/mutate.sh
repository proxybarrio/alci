#!/bin/bash
# mutate.sh: plant each mistake of mutants.py in a copy of a88 and check
# that test.py or a fuzz run on MartyPC finds it. Prints one line a mutant.
# QUICK=1: the fuzz runs on the 8088 build and the 8088 only. ONLY: names.
D=$(cd "$(dirname "$0")" && pwd)
ROOT=${ALCI_ROOT:-/home/claude}
M=${OUT:-$ROOT/work}/mutants
rm -rf $M
python3 $D/mutants.py $M > /dev/null || exit 1
K=$D/../../tests/langbench/kern.a88
AS=${AS:-$(command -v ia16-elf-as || echo ${ELKS_TREE:-$ROOT/elks}/cross/bin/ia16-elf-as)}
for m in ${ONLY:-$(ls $M | grep -v '\.')}; do
  if ! python3 $M/$m/test.py > $M/$m.test 2>&1; then
    echo "$m: found by test.py ($(grep -c FAIL $M/$m.test) failing)"
    continue
  fi
  # the langbench kernels, every mode, must still translate and assemble
  kok=1
  for mode in "-m8088" "-m186" "-mauto" "-mmedium -mauto"; do
    python3 $M/$m/a88.py $mode --as $AS $K -o $M/$m.k.s > /dev/null 2>&1 && \
      $AS --32-segelf -o $M/$m.k.o $M/$m.k.s > $M/$m.k.log 2>&1 && ! grep -q "long jump" $M/$m.k.log || kok=0
  done
  if [ $kok = 0 ]; then
    echo "$m: found building the langbench kernels"
    continue
  fi
  # interrupt procs and flat modules: the fuzz runs in that mode
  isr=; flat=; case $m in isr-*|stack-*) isr=1;; flat-*) flat=1;; esac
  r=$(FZISR=$isr FZFLAT=$flat ONLY8088=$QUICK OUT=$M/$m.fz bash $M/$m/fuzzrun.sh 1 100 24 2>&1; FZISR=$isr FZFLAT=$flat ONLY8088=$QUICK OUT=$M/$m.fz bash $M/$m/fuzzrun.sh 2 100 24 2>&1)
  if echo "$r" | QUICK=$QUICK FLAT=$flat python3 -c '
import os, re, sys
r = sys.stdin.read()
want = 2 if os.environ.get("QUICK") else 10 if os.environ.get("FLAT") else 14     # verdict lines: per seed 1 (quick), or 3 on the 8088 and 4 on the V20 (flat: 2 and 3)
got = len(re.findall(r"fuzz [a-z0-9-]+ seed", r))
bad = re.search(r"[1-9][0-9]* wrong|[1-9][0-9]* kept|rror", r) or \
    re.search(r"8088: fuzz auto.*chose 186", r) or re.search(r"V20: +fuzz auto.*chose 8088", r) or \
    got != want
sys.exit(0 if bad else 1)'; then
    echo "$m: found by the fuzz run"
  else
    echo "$m: NOT FOUND"
  fi
done
