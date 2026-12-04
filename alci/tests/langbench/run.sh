#!/bin/bash
# langbench: time the four builds on MartyPC (8088 4.77 MHz, CGA) and check
# that they compute the same thing. Run build.sh first.
#   run.sh            -> $OUT/results.txt
# MPC_CONFIG: another emulator configuration (martypc-v20.toml: a NEC V20).
# Each kernel's time is its run minus the baseline run of the same program
# (lb 0, or lb m for the CGA kernel), both after a first run that brings the
# program into the buffer cache.
set -e
ROOT=${ALCI_ROOT:-/home/claude}
TREE=${ELKS_TREE:-$ROOT/elks}
OUT=${OUT:-$ROOT/work/langbench}
MPC=$ROOT/mpc
V=${V:-"O2 Os Osp asm"}
cd $TREE && source ./env.sh > /dev/null
sed -i 's/^#init=\/bin\/sh/init=\/bin\/sh/' elkscmd/rootfs_template/bootopts
make -C image fd720-minix > $OUT/img.log 2>&1 || { git checkout -- elkscmd/rootfs_template/bootopts; echo IMAGE FAILED; exit 1; }
git checkout -- elkscmd/rootfs_template/bootopts
IMG=$MPC/langbench.img
cp image/fd720-minix.img $IMG
for v in $V; do
  elks/tools/bin/mfs $IMG cp $OUT/lb-$v /bin/lb-$v > /dev/null
done
cd $MPC
run() {
  ELKS_FD=$IMG ELKS_MAXSEC=900 ELKS_CMDS="$1" ELKS_SCREEN=1 \
    timeout 3600 $ROOT/martypc/target/release/martypc_headless --config_file ${MPC_CONFIG:-martypc.toml} --base_dir . --benchmark-mode 2>&1
}
: > $OUT/raw.txt
for k in 1 2 3; do
  b=0; [ $k = 1 ] && b=m
  c=""
  for v in $V; do c="$c|||lb-$v 0"; done
  for v in $V; do c="$c|||lb-$v $b"; done
  for v in $V; do c="$c|||lb-$v $k"; done
  run "${c#|||}" | grep "^ELKS: cmd" >> $OUT/raw.txt
done
# the checksums, written to a file so that the CGA kernel's mode changes
# do not clear them
c=""
for k in 1 2 3; do for v in $V; do c="$c|||lb-$v $k >> /r"; done; done
run "${c#|||}|||cat /r" | grep "^SCR|lb" > $OUT/sums.txt
python3 - $OUT "$V" <<'EOF'
import re, sys
out = sys.argv[1]
t = {}
for l in open(out + '/raw.txt'):
    m = re.match(r'ELKS: cmd \[lb-(\w+) (\w)\] (\d+) cycles', l)
    if m:
        t[(m.group(1), m.group(2))] = int(m.group(3))     # the later run wins
sums = {}
for l in open(out + '/sums.txt'):
    m = re.match(r'SCR\|lb (\w) (\w+)', l)
    if m:
        sums.setdefault(m.group(1), []).append(m.group(2))
names = {'1': 'K1 desktop text cells (CGA)', '2': 'K2 proportional letters', '3': 'K3 Z80 interpreter'}
vs = sys.argv[2].split()
lines = ['kernel                         ' + ''.join('%11s' % v for v in vs) + '   checksums']
for k in '123':
    b = 'm' if k == '1' else '0'
    row = []
    for v in vs:
        row.append(t[(v, k)] - t[(v, b)] if (v, k) in t and (v, b) in t else None)
    s = sums.get(k, [])
    ok = 'same' if len(s) == len(vs) and len(set(s)) == 1 else 'DIFFER ' + ' '.join(s)
    lines.append('%-31s' % names[k] + ''.join('%11s' % ('%d' % x if x is not None else '-') for x in row) + '   ' + ok)
    base = row[vs.index('Os')] if 'Os' in vs else row[0]
    if base:
        lines.append('%-31s' % ('  vs ' + ('Os' if 'Os' in vs else vs[0])) + ''.join('%11s' % ('%.2fx' % (base / x) if x else '-') for x in row))
open(out + '/results.txt', 'w').write('\n'.join(lines) + '\n')
print('\n'.join(lines))
EOF
