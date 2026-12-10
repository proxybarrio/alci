#!/bin/sh
# usage: pipeline.sh GAME.rom NAME   (runs bench, analysis, translation, assembly)
set -e
ROM=$1; G=$2; HERE=$(cd "$(dirname "$0")" && pwd)
SOUFFLE=${SOUFFLE:-souffle}
R=$HERE/runs/$G
python3 -I $HERE/tools/coleco_ref.py $ROM --out $R --frames ${FRAMES:-3600} --reg-frames 30 --mirror-log
python3 -I $HERE/analysis/export_facts.py $ROM $R/trace.pc --out $R/facts
rm -rf $R/out; mkdir -p $R/out
$SOUFFLE -F $R/facts -D $R/out $HERE/analysis/flags.dl
python3 -I $HERE/analysis/report.py $R
mkdir -p $R/build
# translation, twice: conditional jumps whose target turned out close
# become short jumps. A build too big for one 8086 segment is redone with
# fewer instructions: code the reference run never executed is left to the
# interpreter (tools/budget.py)
build() {
  python3 -I $HERE/translator/export_pl.py $ROM $R --out $R/build/game.pl $1
  rm -f $R/build/near.pl
  swipl $HERE/translator/translate.pl -- $R/build/game.pl > $R/build/game.asm 2> $R/build/translate.log
  python3 -I $HERE/translator/peephole.py $R/build > /dev/null
  cp $HERE/translator/rt_test.asm $HERE/translator/interp.asm $R/build/
  (cd $R/build && nasm -f bin -O9 rt_test.asm -o game.bin && python3 -I $HERE/tools/nearjumps.py .)
  swipl $HERE/translator/translate.pl -- $R/build/game.pl > $R/build/game.asm 2> $R/build/translate.log
  python3 -I $HERE/translator/peephole.py $R/build > /dev/null
  (cd $R/build && nasm -f bin -O9 rt_test.asm -o game.bin -l game.lst)
}
build ""
K=0; N=""
while [ $(wc -c < $R/build/game.bin) -gt 62448 ] && [ $K -lt 5 ]; do
  N=$(python3 -I $HERE/tools/budget.py $R/build $N); build "--max-insns $N"; K=$((K + 1))
done
grep -v '^Warning' $R/build/translate.log | grep -v 'never executed' | head -20 || true
(cd $R/build && python3 -I $HERE/tools/mktable.py . && ls -l game.bin)
# the PC package: per-game CGA palette from the reference snapshots, then GAME.CXT
python3 -I $HERE/tools/cga_palette.py $R $R/build/palette.json
python3 -I $HERE/tools/mkcxt.py $R/build $R/$G.cxt --palette $R/build/palette.json $([ -z "$BIOS" ] && echo --no-bios)
