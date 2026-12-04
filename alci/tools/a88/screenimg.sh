#!/bin/bash
# screenimg.sh OUT: a 720K boot floppy with the screen console and init=/bin/sh,
# as the MartyPC runs need (run_elks reads the screen); the tree's own
# image/fd720-minix.img may have been made with the serial console.
set -e
ROOT=${ALCI_ROOT:-/home/claude}
TREE=${ELKS_TREE:-$ROOT/elks}
cd $TREE && source ./env.sh > /dev/null
B=elkscmd/rootfs_template/bootopts
git checkout -- $B
trap 'git checkout -- $B' EXIT
sed -i 's/^#init=\/bin\/sh/init=\/bin\/sh/; /^console=ttyS0/d' $B
make -C image fd720-minix > ${ROOT}/work/screenimg.log 2>&1
cp image/fd720-minix.img $1
