#!/bin/bash
# mkextra.sh <fd720 disk 1> <fd1440 image> <disk 2> <disk 3>
# Builds disks 2 and 3 of the 720K set. Disk 2 Desktop: README, setup and
# install-hd only here (alci/disk2/); the release script adds the
# desktops for the other screens, Alci Write and its fonts. Disk 3 Tools:
# every file of the 1.44M image that is not on disk 1 (programs already
# compressed as on the 1.44M image, with their data files in /lib), plus
# README, setup and install-hd. Symbolic links are skipped (setup and
# install-hd recreate them). Fails when the programs do not fit on disk 3:
# moving some of them to another disk is a change of layout, to decide
# and to write down in alci/docs/disks.md, never made here on its own.
set -e
D1=$1; D2=$2; OUT2=$3; OUT3=$4
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
MFS=$ROOT/elks/tools/bin/mfs
TMP=$(mktemp -d)
trap 'rm -rf $TMP' EXIT
python3 - "$MFS" "$D1" "$D2" > $TMP/list <<'PY'
import subprocess, sys
mfs, a_img, b_img = sys.argv[1:4]
def walk(img, d='/', acc=None):
    acc = {} if acc is None else acc
    out = subprocess.run([mfs, img, 'ls', '-l', d], capture_output=True, text=True).stdout
    for l in out.splitlines():
        p = l.split()
        if len(p) < 6 or p[-1] in ('.', '..') or l.endswith(':'):
            continue
        if p[0].startswith('l'):
            continue
        name = p[-1]; path = d.rstrip('/') + '/' + name
        if p[0].startswith('d'):
            if path != '/dev':
                walk(img, path, acc)
        elif p[0].startswith('-'):
            acc[path] = 1
    return acc
a = walk(a_img); b = walk(b_img)
for k in sorted(b):
    if k not in a:
        print(k)
PY
while read f; do
  mkdir -p "$TMP/all$(dirname $f)"
  $MFS "$D2" extract "$f" "$TMP/all$f"
done < $TMP/list
# disk 3 Tools: all of them
( cd $TMP/all && find . -type f | sed 's|^\.|3 |' | sort ) > $TMP/split
for n in 2 3; do
  mkdir -p $TMP/d$n
  grep "^$n " $TMP/split | while read d f; do
    mkdir -p "$TMP/d$n$(dirname $f)"
    cp "$TMP/all$f" "$TMP/d$n$f"
  done
  chmod 755 $TMP/d$n/bin/* 2>/dev/null || true
  for f in README setup install-hd; do
    sed "s/@DISK@/$n/g" $ROOT/alci/disk2/$f > $TMP/d$n/$f
  done
done
rm -f "$OUT2" "$OUT3"
$MFS "$OUT2" genfs -1 -n14 -i128 -s720 $TMP/d2 > /dev/null
$MFS "$OUT3" genfs -1 -n14 -i128 -s720 $TMP/d3 > /dev/null 2>&1 &&
  free=$($MFS $OUT3 stat | sed -n 's/.*blocks inuse [0-9]*, free \([0-9]*\).*/\1/p') &&
  [ "$free" -ge 8 ] || {
  echo "disk 3 Tools: the programs do not fit with 8 KB kept free:"
  echo "change the layout in alci/docs/disks.md"; exit 1; }
echo "disk 2: $($MFS $OUT2 stat | tail -1)"
echo "disk 3: $(grep -c '^3 ' $TMP/split) files, $($MFS $OUT3 stat | tail -1)"
