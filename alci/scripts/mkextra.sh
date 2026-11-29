#!/bin/bash
# mkextra.sh <fd720 disk 1> <fd1440 image> <disk 2> <disk 3> <reserve KB>
# Builds disks 2 and 3 of the 720K set from every file of the 1.44M image
# that is not on disk 1 (programs already compressed as on the 1.44M
# image), plus alci/disk2/{README,setup,install-hd}. Disk 2 keeps
# <reserve KB> free for the desktops the release script adds after; its
# other room goes to the smallest programs first (with their data files
# in /lib), the rest goes to disk 3. Symbolic links are skipped (setup
# and install-hd recreate them). Fails if the files do not fit.
set -e
D1=$1; D2=$2; OUT2=$3; OUT3=$4; RESERVE=$5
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
# groups: a program with the data files named after it in /lib
# (/lib/advent.db with advent, /lib/paint/ with paint); sizes in KB
python3 - $TMP/all "$RESERVE" > $TMP/split <<'PY'
import os, sys
top, reserve = sys.argv[1], int(sys.argv[2])
groups = {}
for d, _, fs in os.walk(top):
    for f in fs:
        p = os.path.join(d, f)[len(top):]
        parts = p.split('/')
        key = parts[2] if parts[1] == 'bin' else parts[2].split('.')[0]
        groups.setdefault(key, []).append(p)
def kb(p):
    return (os.path.getsize(top + p) + 1023) // 1024 + 1   # + its inode, dir entry
# disk 2: 720 blocks, about 12 of overhead, the reserve, 8 KB kept free,
# 4 for README, setup and install-hd
room = 720 - 12 - reserve - 8 - 4
for key in sorted(groups, key=lambda k: (sum(kb(p) for p in groups[k]), k)):
    n = sum(kb(p) for p in groups[key])
    disk = 2 if n <= room else 3
    if disk == 2:
        room -= n
    for p in groups[key]:
        print(disk, p)
PY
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
$MFS "$OUT3" genfs -1 -n14 -i128 -s720 $TMP/d3 > /dev/null
echo "disk 2: $(grep -c '^2 ' $TMP/split) files, $($MFS $OUT2 stat | tail -1)"
echo "disk 3: $(grep -c '^3 ' $TMP/split) files, $($MFS $OUT3 stat | tail -1)"
