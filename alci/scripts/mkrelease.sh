#!/bin/bash
# mkrelease.sh <output dir> <version>    e.g. mkrelease.sh /tmp/rel 0.1-preview
# Builds the Alci release images from the current tree:
#   floppies (360K, 720K disk 1 and 2, 1.2M, 1.44M) with alci/elks.config;
#   the Contiki desktop (desk and one program per screen type, packed
#   with LZSA1) on every image but the 360K, as many as fit;
#   720K for 256 KB machines (alci/elks.config without sockets, network
#   drivers and FAT, with CONFIG_EXEC_LOWMEM; kilo started with exec);
#   32 MB hard disk (MBR) with alci/elks.config plus CONFIG_EXEC_OS2 and
#   Bobcat (decided 2026-11-22: OS/2 loader, +1696 resident bytes, on the
#   hard disk image only).
# Needs OpenWatcom for Bobcat: WATCOM=<dir> and its binl64 on PATH.
# Leaves .config and the kernel as alci/elks.config builds them.
set -e
OUT=$1; VER=$2
[ -n "$OUT" ] && [ -n "$VER" ] || { echo "usage: $0 <outdir> <version>"; exit 1; }
# NOBOBCAT=1: a local check without OpenWatcom, the hard disk without Bobcat
[ -n "$WATCOM" ] || [ -n "$NOBOBCAT" ] || { echo "WATCOM not set (OpenWatcom needed for Bobcat)"; exit 1; }
BOBCAT_REPO=https://github.com/rafael2k/bobcat
BOBCAT_REV=d642c3fba7668b223a673b71041c2f7c1418e822
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
cd $ROOT
. ./env.sh > /dev/null
MFS=$ROOT/elks/tools/bin/mfs
N=alci-$VER
mkdir -p $OUT
LOG=$OUT/build.log; : > $LOG

kernel() {   # kernel <config file>
  cp "$1" .config
  yes '' | make config >> $LOG 2>&1
  make -C elks clean >> $LOG 2>&1
  make all >> $LOG 2>&1
}
restore() { kernel alci/elks.config; }
trap 'echo "failed, see $LOG"; tail -30 $LOG; restore' ERR

echo "floppy images"
kernel alci/elks.config
make -C image fd360-minix fd720-minix fd1200-minix fd1440-minix >> $LOG 2>&1
cp image/fd360-minix.img  $OUT/$N-fd360.img
cp image/fd720-minix.img  $OUT/$N-fd720-disk1.img
cp image/fd1200-minix.img $OUT/$N-fd1200.img
cp image/fd1440-minix.img $OUT/$N-fd1440.img
alci/scripts/mkdisk2.sh $OUT/$N-fd720-disk1.img $OUT/$N-fd1440.img $OUT/$N-fd720-disk2.img >> $LOG

echo "Contiki desktop"
make -C alci/contiki fetch >> $LOG 2>&1
make -C alci/contiki >> $LOG 2>&1
CTK=$(mktemp -d); PWD_TOP=$(pwd)
for f in desk ctk ctk-cga4 ctk-ega ctk-vga ctk-mcga ctk-tandy ctk-tandy4 ctk-herc ctk-att ctk-ega2 ctk-vga2 ctk-t1200; do
  cp alci/contiki/$f $CTK/
done
# Alci's LZSA1 packer, as for the other programs on the images (decoded in
# place, fast); not elks-compress, whose format takes 42 s instead of 6.6 s
# to decode the desktop on the XT
( cd $CTK && LZSA=$PWD_TOP/elks/tools/bin/lzsa python3 $PWD_TOP/elks/tools/elks-compress/elks-pack.py * ) >> $LOG 2>&1
has() {       # has <image> <path>: the path is on the image (mfs ls says so)
  ! $MFS $1 ls $2 2>&1 | grep -q 'not found'
}
kbytes() {    # kbytes <file>...: 1 KB blocks they take
  local n=0 f
  for f in "$@"; do n=$(( n + ($(stat -c %s $f) + 1023) / 1024 )); done
  echo $n
}
desktop() {   # desktop <image> <program>...: copy while they fit, keep 8 KB free
  local img=$1; shift
  local f g free need
  # each desktop with the programs it loads when opened (alci/contiki/
  # loader-elks.c), all in /lib/ctk/any.lib, copied with the first
  for f in "$@"; do
    free=$($MFS $img stat | sed -n 's/.*blocks inuse [0-9]*, free \([0-9]*\).*/\1/p')
    need=$(( $(kbytes $CTK/$f) + 8 ))
    [ "$f" = desk ] || has $img /lib/ctk/any.lib || need=$(( need + $(kbytes alci/contiki/lib/any.lib) + 1 ))
    # its icons: /lib/ctk/icons-<screen>.bin, ctk being the CGA one
    t=${f#ctk-}; [ "$f" = ctk ] && t=cga
    [ "$f" = desk ] || need=$(( need + $(kbytes alci/contiki/lib/icons-$t.bin) ))
    if [ "$free" -lt "$need" ]; then
      echo "  $(basename $img): no room for $f"
      continue
    fi
    if [ "$f" != desk ] && ! has $img /lib/ctk/any.lib; then
      has $img /lib || $MFS $img mkdir /lib > /dev/null
      $MFS $img mkdir /lib/ctk > /dev/null
      $MFS $img cp alci/contiki/lib/any.lib /lib/ctk/any.lib > /dev/null
    fi
    [ "$f" = desk ] || $MFS $img cp alci/contiki/lib/icons-$t.bin /lib/ctk/icons-$t.bin > /dev/null
    $MFS $img cp $CTK/$f /bin/$f > /dev/null; echo "  $(basename $img): $f"
  done
}
ALL="desk ctk ctk-ega ctk-cga4 ctk-vga ctk-mcga ctk-herc ctk-t1200 ctk-tandy ctk-tandy4 ctk-att ctk-ega2 ctk-vga2"
desktop $OUT/$N-fd720-disk1.img desk ctk ctk-cga4
desktop $OUT/$N-fd720-disk2.img ctk-t1200 ctk-herc ctk-ega ctk-vga ctk-mcga ctk-tandy ctk-tandy4 ctk-att ctk-ega2 ctk-vga2
desktop $OUT/$N-fd1200.img $ALL
desktop $OUT/$N-fd1440.img $ALL

if [ -z "$NOBOBCAT" ]; then
echo "Bobcat"
mkdir -p extapps
[ -d extapps/bobcat ] || git clone -q $BOBCAT_REPO extapps/bobcat
git -C extapps/bobcat fetch -q origin
git -C extapps/bobcat checkout -q $BOBCAT_REV
./buildext.sh owc_libc >> $LOG 2>&1
( cd extapps/bobcat/src && make -f Makefile.elks clean && make -f Makefile.elks ) >> $LOG 2>&1
fi

echo "hard disk image"
sed -e 's/^# CONFIG_EXEC_OS2 is not set/CONFIG_EXEC_OS2=y/' alci/elks.config > /tmp/alci-hd.config
grep -q '^CONFIG_EXEC_OS2=y' /tmp/alci-hd.config
kernel /tmp/alci-hd.config
make -C image hd32-minix >> $LOG 2>&1
H=image/hd32-minix.img
[ -n "$NOBOBCAT" ] || $MFS $H cp extapps/bobcat/src/bobcat /bin/bobcat > /dev/null
desktop $H $ALL
[ -n "$NOBOBCAT" ] || $MFS $H cp extapps/bobcat/lynx.cfg /etc/lynx.cfg > /dev/null
$MFS $H cat /bootopts > /tmp/alci-bootopts
cat >> /tmp/alci-bootopts <<'EOF'
#buf=16 for bobcat with network: 48K less disk cache
EOF
$MFS $H rm /bootopts > /dev/null
$MFS $H cp /tmp/alci-bootopts /bootopts > /dev/null
dd if=/dev/zero bs=512 count=63 2>/dev/null | cat - $H > $OUT/$N-hd32.img
setboot $OUT/$N-hd32.img -P63,16,63 -Sm bootblocks/mbr.bin >> $LOG
[ -n "$NOBOBCAT" ] || ( cd extapps/bobcat && git archive --format=tar.gz --prefix=bobcat-$BOBCAT_REV/ $BOBCAT_REV ) > $OUT/bobcat-source-$BOBCAT_REV.tar.gz

echo "720K image for 256 KB machines"
# no sockets, no network drivers, no FAT: 30 KB less kernel, so that sh, its
# commands and rc.sys fit in 256 KB (the kernel heap is also smaller there)
sed -e 's/^CONFIG_SOCKET=y/# CONFIG_SOCKET is not set/' \
    -e 's/^CONFIG_INET=y/# CONFIG_INET is not set/' \
    -e 's/^CONFIG_UNIX=y/# CONFIG_UNIX is not set/' \
    -e 's/^CONFIG_FS_FAT=y/# CONFIG_FS_FAT is not set/' \
    -e 's/^CONFIG_ETH=y/# CONFIG_ETH is not set/' alci/elks.config > /tmp/alci-256k.config
# exec gives back the old program's code first when the new one does not fit
echo 'CONFIG_EXEC_LOWMEM=y' >> /tmp/alci-256k.config
! grep -q '^CONFIG_INET=y\|^CONFIG_FS_FAT=y\|^CONFIG_ETH=y' /tmp/alci-256k.config
kernel /tmp/alci-256k.config
make -C image fd720-minix >> $LOG 2>&1
I=$OUT/$N-fd720-256k.img
cp image/fd720-minix.img $I
# an editor that fits: kilo with 12 KB of working memory (files up to about
# 10 KB), started in place of the shell (`kilo file` runs `exec kilo file`;
# when it quits, login comes back)
python3 - elkscmd/misc_utils/kilo /tmp/alci-kilo <<'EOF'
import struct, sys
d = bytearray(open(sys.argv[1], 'rb').read())
total = struct.unpack('<I', d[24:28])[0]
d[24:28] = struct.pack('<I', (total & 0xffff0000) | 12288)    # heap 12 KB
open(sys.argv[2], 'wb').write(d)
EOF
chmod 755 /tmp/alci-kilo
$MFS $I cp /tmp/alci-kilo /bin/kilo > /dev/null
$MFS $I cat /etc/profile > /tmp/alci-profile
cat >> /tmp/alci-profile <<'EOF'
# 256K: kilo runs in place of the shell; when it quits, log in again
kilo() { exec /bin/kilo "$@"; }
EOF
$MFS $I rm /etc/profile > /dev/null
$MFS $I cp /tmp/alci-profile /etc/profile > /dev/null

trap - ERR
restore
rm -rf $CTK
( cd $OUT && sha256sum *.img $(ls *.tar.gz 2>/dev/null) > SHA256SUMS )
cat $OUT/SHA256SUMS
echo "release $N built from $(git rev-parse --short HEAD)"
