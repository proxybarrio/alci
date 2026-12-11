#!/bin/bash
# mkrelease.sh <output dir> <version>    e.g. mkrelease.sh /tmp/rel 0.1-preview
# Builds the Alci release images from the current tree:
#   floppies (360K, 720K disks 1 to 3, 1.2M, 1.44M) with alci/elks.config;
#   the Contiki desktop (desk and one program per screen type, packed
#   with LZSA1) on every image but the 360K: the CGA one on 720K disk 1,
#   the others on 720K disk 2 Desktop with Alci Write and its fonts (the
#   programs not on disk 1 on disk 3 Tools, alci/docs/disks.md), as many
#   as fit on the larger floppies;
#   720K for 256 KB machines (alci/elks.config without sockets, network
#   drivers, FAT and XMS, with CONFIG_EXEC_LOWMEM; kilo started with exec);
#   32 MB hard disk (MBR) with the same kernel and ELKSWeb (Bobcat and
#   the OS/2 program loader it needed were dropped 2026-11-30).
# Leaves .config and the kernel as alci/elks.config builds them.
set -e
OUT=$1; VER=$2
[ -n "$OUT" ] && [ -n "$VER" ] || { echo "usage: $0 <outdir> <version>"; exit 1; }
ELKSWEB_REPO=https://github.com/l00nix/elksweb
ELKSWEB_REV=ea49d560059b38beb05f118032874f7e442e594d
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
# and on the 1.2M, the desktop and Alci Write in place of four toys
# (on the 1.44M, the 720K disks and the hard disk image)
for f in ttyclock invaders sl ttypong; do
  $MFS $OUT/$N-fd1200.img rm /bin/$f > /dev/null 2>&1 || true
done
cp image/fd1440-minix.img $OUT/$N-fd1440.img
echo "Contiki desktop"
make -C alci/contiki fetch >> $LOG 2>&1
make -C alci/contiki >> $LOG 2>&1
CTK=$(mktemp -d); PWD_TOP=$(pwd)
for f in desk ctk ctk-cga4 ctk-ega ctk-vga ctk-mcga ctk-tandy ctk-tandy4 ctk-herc ctk-att ctk-ega2 ctk-vga2 ctk-t1200; do
  cp alci/contiki/$f $CTK/
done
# dos (reads DOS disks when /bootopts has nofat): 720K disk 1 only, the
# disk of the small machines that need nofat; packed with the desktop
cp elkscmd/disk_utils/dos $CTK/
# Alci's LZSA1 packer, as for the other programs on the images (decoded in
# place, fast); not elks-compress, whose format takes 42 s instead of 6.6 s
# to decode the desktop on the XT
( cd $CTK && LZSA=$PWD_TOP/elks/tools/bin/lzsa python3 $PWD_TOP/elks/tools/elks-compress/elks-pack.py * ) >> $LOG 2>&1
has() {       # has <image> <path>: the path is on the image (mfs ls says so)
  ! $MFS $1 ls $2 2>&1 | grep -q 'not found'
}
kbytes() {    # kbytes <file>...: 1 KB blocks they take (past 7 KB, MINIX
  # takes one more for the indirect block)
  local n=0 f b
  for f in "$@"; do
    b=$(( ($(stat -c %s $f) + 1023) / 1024 ))
    [ $b -le 7 ] || b=$(( b + 1 ))
    n=$(( n + b ))
  done
  echo $n
}
screen() {    # screen <desktop>: its screen, as in icons-<screen>.bin
  if [ "$1" = ctk ]; then echo cga; else echo ${1#ctk-}; fi
}
ALL="desk ctk ctk-ega ctk-cga4 ctk-vga ctk-mcga ctk-herc ctk-t1200 ctk-tandy ctk-tandy4 ctk-att ctk-ega2 ctk-vga2"
SCREENS=$(for f in $ALL; do [ $f = desk ] || screen $f; done)
mklib() {     # mklib <out> <screen>...: the desktop's programs and these icons
  # (with LITE set, without Alci Write: 720K disk 1 has no room for it, the
  # desktop takes it from disk 2 when that disk is set up in /mnt)
  local o=$1 t i="" p prg=alci/contiki/programs; shift
  for t in "$@"; do i="$i alci/contiki/lib/icons-$t.bin"; done
  p=$(ls alci/contiki/lib/*.prg)
  if [ -n "$LITE" ]; then
    p=$(echo "$p" | grep -v '/wp\.prg$' | grep -v '/wpin\.prg$')
    mkdir -p $CTK/lite; prg=$CTK/lite/programs
    grep -v '^Alci Write|' alci/contiki/programs > $prg
  fi
  python3 alci/contiki/tools/mklib.py $o $p $i $prg > /dev/null
}
mklib $CTK/full.lib $SCREENS
desktop() {   # desktop <image> <must|fit> <own|all> <KB kept free> <program>...
  # copies the programs while they fit, keeping that room free; with them
  # /lib/ctk/any.lib holding the icons of their screens (own) or of every
  # screen (all: disk 2, whose any.lib replaces disk 1's on a hard disk);
  # must: a program that does not fit stops the release
  local img=$1 must=$2 icons=$3 keep=$4 f free need put="" scr=""
  shift 4
  free=$($MFS $img stat | sed -n 's/.*blocks inuse [0-9]*, free \([0-9]*\).*/\1/p')
  # a second call: the desktops already there keep their icons, and the
  # any.lib there is replaced
  for f in $ALL; do
    [ $f = desk ] || ! has $img /bin/$f || scr="$scr $(screen $f)"
  done
  if has $img /lib/ctk/any.lib; then
    free=$(( free + ($($MFS $img ls -l /lib/ctk/any.lib | awk '{print $6}') + 1023) / 1024 ))
  fi
  local had="$scr"
  # any.lib: the programs, then the icons of each desktop that fits (all
  # of them on disk 2)
  if [ $icons = own ]; then mklib $CTK/any.lib $had; else mklib $CTK/any.lib $SCREENS; fi
  free=$(( free - $(kbytes $CTK/any.lib) - 1 - keep ))
  for f in "$@"; do
    need=$(kbytes $CTK/$f)
    [ $f = desk ] || [ $icons != own ] || need=$(( need + $(kbytes alci/contiki/lib/icons-$(screen $f).bin) ))
    if [ $need -gt $free ]; then
      echo "  $(basename $img): no room for $f"
      [ $must = fit ] || { echo "  $f must fit on $(basename $img)"; exit 1; }
      continue
    fi
    free=$(( free - need )); put="$put $f"
    [ $f = desk ] || scr="$scr $(screen $f)"
  done
  [ $icons = own ] || scr=$SCREENS
  if [ -n "$scr" ]; then
    mklib $CTK/any.lib $scr
    has $img /lib || $MFS $img mkdir /lib > /dev/null
    has $img /lib/ctk || $MFS $img mkdir /lib/ctk > /dev/null
    $MFS $img cp $CTK/any.lib /lib/ctk/any.lib > /dev/null
    # the notices of what the desktop is made of (Contiki's BSD licence
    # asks for them with the binaries; the About window points here)
    has $img /lib/ctk/CREDITS || $MFS $img cp alci/contiki/CREDITS /lib/ctk/CREDITS > /dev/null
  fi
  [ -z "$put" ] || has $img /bin || $MFS $img mkdir /bin > /dev/null   # (disk 2 has no /bin before its desktops)
  for f in $put; do
    $MFS $img cp $CTK/$f /bin/$f > /dev/null; echo "  $(basename $img): $f"
  done
}
fonts() {     # fonts <image> <KB kept free> <font>...: the word processor's
  # fonts (alci/contiki/fonts: from FreeGEOS, and drawn from the Liberation
  # fonts) next to any.lib while they fit with that room kept; without
  # them it draws with its built-in font
  local img=$1 keep=$2 f free lic to need seen=" "
  shift 2
  has $img /lib/ctk || return 0
  for f in "$@"; do
    # each font once (a list may name the ones wanted first again)
    case "$seen" in *" $f "*) continue ;; esac
    seen="$seen$f "
    has $img /lib/ctk/$f && continue
    # each font brings the licence it comes under, once
    case $f in
    alci*) lic=alci/contiki/fonts/LICENSE-OFL-1.1.txt; to=/lib/ctk/ofl.txt ;;
    *) lic=alci/contiki/fonts/LICENSE-Apache-2.0.txt; to=/lib/ctk/apache.txt ;;
    esac
    free=$($MFS $img stat | sed -n 's/.*blocks inuse [0-9]*, free \([0-9]*\).*/\1/p')
    need=$(kbytes alci/contiki/fonts/$f)
    has $img $to || need=$(( need + $(kbytes $lic) ))
    if [ $(( free - need )) -lt $keep ]; then
      echo "  $(basename $img): no room for $f"
      continue
    fi
    has $img $to || $MFS $img cp $lic $to > /dev/null
    $MFS $img cp alci/contiki/fonts/$f /lib/ctk/$f > /dev/null
    echo "  $(basename $img): $f"
  done
}
FONTS="universi.wpf berkeley.wpf esquire.wpf bison.wpf alcisans.wpf alciserf.wpf alcimono.wpf"
# the same twice as wide, for the word processor's wide view on CGA's
# 640x200, and a quarter wider for its narrow view there (tools/wpfwide.py;
# without them it makes its own from the narrow ones)
WIDE="alcisans.wp2 alciserf.wp2 alcimono.wp2 universi.wp2 berkeley.wp2 esquire.wp2 bison.wp2
  alcisans.wp5 alciserf.wp5 alcimono.wp5"
DISK2="ctk-t1200 ctk-cga4 ctk-ega ctk-vga ctk-herc ctk-mcga ctk-tandy ctk-tandy4 ctk-att ctk-ega2 ctk-vga2"
# the 720K set (alci/docs/disks.md): disk 2 Desktop, these desktops with
# Alci Write and its fonts; disk 3 Tools, the programs of the 1.44M image
# that are not on disk 1
alci/scripts/mkextra.sh $OUT/$N-fd720-disk1.img $OUT/$N-fd1440.img \
  $OUT/$N-fd720-disk2.img $OUT/$N-fd720-disk3.img
$MFS $OUT/$N-fd720-disk1.img cp $CTK/dos /bin/dos > /dev/null
LITE=1 desktop $OUT/$N-fd720-disk1.img must own 20 desk ctk
desktop $OUT/$N-fd720-disk2.img must all 8 $DISK2
# the larger floppies hold everything else: CGA and VGA only (a 720K
# disk 2 in the same drive has the others, as the hard disk image)
desktop $OUT/$N-fd1200.img must own 16 desk ctk
desktop $OUT/$N-fd1200.img fit own 16 ctk-vga
# test_libc, a developers' test, only on the 720K extra disks (mkextra
# took it from the 1.44M above): its 33 KB leave room for VGA there
! has $OUT/$N-fd1440.img /bin/test_libc || $MFS $OUT/$N-fd1440.img rm /bin/test_libc > /dev/null
# the same four toys make room for the VGA desktop on the 1.44M (they
# stay on the 720K disks, taken from it above, and on the hard disk)
for f in ttyclock invaders sl ttypong; do
  $MFS $OUT/$N-fd1440.img rm /bin/$f > /dev/null 2>&1 || true
done
# the 1.44M keeps 12 KB free instead of 16, so that VGA fits too
desktop $OUT/$N-fd1440.img must own 12 desk ctk
desktop $OUT/$N-fd1440.img must own 12 ctk-vga
# (no fonts on disk 1: Alci Write is on disk 2 Desktop, and its fonts with
# it, Alci Sans and Alci Serif first)
fonts $OUT/$N-fd720-disk2.img 4 alcisans.wpf alciserf.wpf alcimono.wpf $FONTS
fonts $OUT/$N-fd1200.img 16 $FONTS
fonts $OUT/$N-fd1440.img 12 $FONTS

echo "ELKSWeb"
# graphical web browser (GPL-2.0-or-later), hard disk image only: built
# with the flags of its toolchain/build-app.sh, its scripts not run
E=$CTK/elksweb
git clone -q $ELKSWEB_REPO $E
git -C $E checkout -q $ELKSWEB_REV
mkdir -p $E/obj
for f in $E/src/*.c $E/platform/*.c $E/image/*.c $E/font/*.c; do
  ia16-elf-gcc -march=i8086 -mtune=i8086 -mcmodel=medium -melks-libc -Os \
    -fno-builtin-printf -fno-builtin-fprintf -I$E/src -I$E/platform -I$E/font \
    -c $f -o $E/obj/$(basename $f .c).o >> $LOG 2>&1
done
ia16-elf-gcc -march=i8086 -mtune=i8086 -mcmodel=medium -melks-libc -Os \
  $E/obj/*.o -o $CTK/elksweb-bin >> $LOG 2>&1
( cd $E && git archive --format=tar.gz --prefix=elksweb-$ELKSWEB_REV/ $ELKSWEB_REV ) > $OUT/elksweb-source-$ELKSWEB_REV.tar.gz

echo "hard disk image"
# the kernel of the floppies (alci/elks.config), still built
make -C image hd32-minix >> $LOG 2>&1
H=image/hd32-minix.img
# ELKS installs Bobcat on hard disk images when an earlier build left it
# in extapps/: Alci ships without it (it needs the OS/2 loader)
for f in /bin/bobcat /etc/lynx.cfg; do ! has $H $f || $MFS $H rm $f > /dev/null; done
desktop $H must own 32 $ALL
fonts $H 32 $FONTS $WIDE
$MFS $H cp $CTK/elksweb-bin /bin/elksweb > /dev/null
has $H /lib/web || $MFS $H mkdir /lib/web > /dev/null
for f in welcome.htm keys.htm color.htm elksweb.gif elkswebc.gif chart.gif license.txt; do
  $MFS $H cp $E/share/$f /lib/web/$f > /dev/null
done
dd if=/dev/zero bs=512 count=63 2>/dev/null | cat - $H > $OUT/$N-hd32.img
setboot $OUT/$N-hd32.img -P63,16,63 -Sm bootblocks/mbr.bin >> $LOG

echo "720K and 360K images for 256 KB machines"
# no sockets, no network drivers, no FAT: 30 KB less kernel, so that sh, its
# commands and rc.sys fit in 256 KB (the kernel heap is also smaller there)
sed -e 's/^CONFIG_SOCKET=y/# CONFIG_SOCKET is not set/' \
    -e 's/^CONFIG_INET=y/# CONFIG_INET is not set/' \
    -e 's/^CONFIG_UNIX=y/# CONFIG_UNIX is not set/' \
    -e 's/^CONFIG_FS_FAT=y/# CONFIG_FS_FAT is not set/' \
    -e 's/^CONFIG_ETH=y/# CONFIG_ETH is not set/' \
    -e 's/^CONFIG_FS_XMS=y/# CONFIG_FS_XMS is not set/' \
    -e 's/^CONFIG_BLK_DEV_AHCI=y/# CONFIG_BLK_DEV_AHCI is not set/' alci/elks.config > /tmp/alci-256k.config
# exec gives back the old program's code first when the new one does not fit
echo 'CONFIG_EXEC_LOWMEM=y' >> /tmp/alci-256k.config
! grep -q '^CONFIG_INET=y\|^CONFIG_FS_FAT=y\|^CONFIG_ETH=y\|^CONFIG_FS_XMS=y' /tmp/alci-256k.config
kernel /tmp/alci-256k.config
# its size is frozen: over the ceiling the 256 KB machines may not boot
python3 alci/scripts/kbudget.py 256k
make -C image fd720-minix fd360-minix >> $LOG 2>&1
cp image/fd720-minix.img $OUT/$N-fd720-256k.img
# the same system for the 360K drives of the first PCs and XTs, where
# 256 KB machines are most often found; tetris but not matrix, to leave
# room for files
cp image/fd360-minix.img $OUT/$N-fd360-256k.img
$MFS $OUT/$N-fd360-256k.img rm /bin/matrix > /dev/null
# an editor that fits: kilo with 12 KB of working memory (files up to about
# 10 KB), started in place of the shell (`kilo file` runs `exec kilo file`;
# when it quits, login comes back)
heap() {    # heap <program> <copy> <bytes>: the same program with another heap
  python3 - "$@" <<'EOF'
import struct, sys
d = bytearray(open(sys.argv[1], 'rb').read())
total = struct.unpack('<I', d[24:28])[0]
d[24:28] = struct.pack('<I', (total & 0xffff0000) | int(sys.argv[3]))
open(sys.argv[2], 'wb').write(d)
EOF
  chmod 755 "$2"
}
K=$CTK/k256; mkdir -p $K
heap elkscmd/misc_utils/kilo $K/kilo 12288     # heap 12 KB
# smaller heaps, so that the shell's data, a program and a pipeline fit in
# the free memory after login (M10): sh uses under 2 KB of its heap at the
# prompt; ls 8 KB lists directories of a few hundred files; sort keeps its
# 20 KB work area (bigger inputs go through temporary files)
heap elkscmd/ash/ash $K/sh 6144
heap elkscmd/file_utils/ls $K/ls 8192
heap elkscmd/minix3/sort $K/sort 22528
# kilo, dos (their kernel has no FAT: the only way to DOS disks), sh and
# sort packed like the other programs
cp elkscmd/disk_utils/dos $K/dos
( cd $K && LZSA=$ROOT/elks/tools/bin/lzsa python3 $ROOT/elks/tools/elks-compress/elks-pack.py kilo dos sh sort ) >> $LOG 2>&1
for I in $OUT/$N-fd720-256k.img $OUT/$N-fd360-256k.img; do
  # ls uncompressed here: unpacking it needs memory 256 KB does not have
  for P in ls sh sort; do
    has $I /bin/$P || continue
    $MFS $I rm /bin/$P > /dev/null
    $MFS $I cp $K/$P /bin/$P > /dev/null
  done
  ! has $I /bin/kilo || $MFS $I rm /bin/kilo > /dev/null
  $MFS $I cp $K/kilo /bin/kilo > /dev/null
  $MFS $I cp $K/dos /bin/dos > /dev/null
  $MFS $I cat /etc/profile > /tmp/alci-profile
  cat >> /tmp/alci-profile <<'EOF'
# 256K: kilo runs in place of the shell; when it quits, log in again
kilo() { exec /bin/kilo "$@"; }
EOF
  $MFS $I rm /etc/profile > /dev/null
  $MFS $I cp /tmp/alci-profile /etc/profile > /dev/null
done

echo "free room"
# every image: a clean filesystem; the bootable ones keep inodes and
# blocks for /tmp and the user's files (the editor, sort and vi write
# there); the extra disks only need to be clean
dd if=$OUT/$N-hd32.img of=$CTK/hd.img bs=512 skip=63 2>/dev/null
for i in $OUT/$N-fd*.img $CTK/hd.img; do
  st=$($MFS $i stat)
  fi=$(echo "$st" | sed -n 's/^inodes inuse [0-9]*, free \([0-9]*\).*/\1/p')
  fb=$(echo "$st" | sed -n 's/^blocks inuse [0-9]*, free \([0-9]*\).*/\1/p')
  echo "  $(basename $i): $fi inodes, $fb KB free"
  $ROOT/elks/tools/bin/mfsck $i > $CTK/fsck.txt 2>&1 || { cat $CTK/fsck.txt; exit 1; }
  ! grep -qi 'marked\|error\|mode = 0\|counted' $CTK/fsck.txt || { cat $CTK/fsck.txt; exit 1; }
  case $i in
  *disk2.img|*disk3.img) ;;
  *fd360.img) [ $fi -ge 8 ] || { echo "  too few free inodes"; exit 1; } ;;
  *fd360-256k.img) [ $fi -ge 8 ] && [ $fb -ge 12 ] || { echo "  too little free room"; exit 1; } ;;
  *fd1200.img) [ $fi -ge 16 ] && [ $fb -ge 16 ] || { echo "  too little free room"; exit 1; } ;;
  *fd1440.img) [ $fi -ge 16 ] && [ $fb -ge 12 ] || { echo "  too little free room"; exit 1; } ;;
  # the first 720K disk: the kernel grew with B2, B3 and F1 (M11)
  *fd720-disk1.img) [ $fi -ge 16 ] && [ $fb -ge 20 ] || { echo "  too little free room"; exit 1; } ;;
  *) [ $fi -ge 16 ] && [ $fb -ge 32 ] || { echo "  too little free room"; exit 1; } ;;
  esac
done

trap - ERR
restore

# the 256 KB image must boot and pass its checks on an 86Box XT with 256 KB
# (about 2 minutes); needs 86Box with automation: B86 (binary) and R86 (roms)
if [ -x "$B86" ] && [ -d "$R86" ]; then
  echo "256 KB check (smoke-256.txt on the 86Box XT)"
  cp $OUT/$N-fd720-256k.img $CTK/smoke.img
  if ! MEMKB=256 LOGIN=1 SCREEN=1 CMD_MS=90000 timeout 1200 \
      python3 alci/tests/st86.py xt $CTK/smoke.img alci/tests/smoke-256.txt > $CTK/smoke.txt 2>&1 \
      || grep -q 'TIMEOUT' $CTK/smoke.txt; then
    cat $CTK/smoke.txt; echo "  the 256 KB image fails its checks"; rm -rf $CTK; exit 1
  fi
  echo "  passed"
else
  echo "256 KB check skipped: set B86 and R86 to run it (alci/tests/README.md)"
fi
rm -rf $CTK
cp alci/proxy/alciproxy.py $OUT/
( cd $OUT && sha256sum *.img alciproxy.py $(ls *.tar.gz 2>/dev/null) > SHA256SUMS )
cat $OUT/SHA256SUMS
echo "release $N built from $(git rev-parse --short HEAD)"
