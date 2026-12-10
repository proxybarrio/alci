#!/bin/bash
# modern-pc.sh <hard disk image> [outdir]
# Boots an Alci hard disk image (e.g. from mkrelease.sh) on QEMU machines
# that stand for today's PCs, logs in, starts the desktop and saves a
# screenshot of each: the classic i440FX PC with IDE (reference), the q35
# chipset (ICH9) with a SATA AHCI disk, q35 booting from a USB stick on
# xHCI, and q35 with UEFI firmware (OVMF) booting through CSMWrap.
# SMM is off on every machine: SeaBIOS's SMM path (QEMU only) breaks
# its AHCI and USB disk calls after a planar graphics mode (EGA, VGA
# 640x480) or mode 13h is set; see alci/docs/modern-pc.md.
# Needs qemu-system-x86_64, OVMF (/usr/share/OVMF) and, for the UEFI case,
# CSMWrap's csmwrapx64.efi in $CSMWRAP (case skipped when absent).
set -e
IMG=$(realpath "$1"); OUT=${2:-/tmp/modern-pc}
T=$(dirname "$(realpath "$0")")
mkdir -p $OUT
STEPS_DESK='wait:login:|type:root\n|sleep:1|type:desk\n|sleep:15|shot:'
run() {       # run <name> <qemu args...>
  local n=$1; shift
  echo -n "$n: "
  STEPS="$STEPS_DESK$OUT/$n.ppm" timeout 150 python3 $T/qmodern.py $n 120 -- \
    qemu-system-x86_64 -m 512 "$@" 2>&1 | grep -E "saw 'login|TIMEOUT" || echo "no result"
}
D="file=$IMG,format=raw,snapshot=on"
run pc-ide    -M pc,smm=off  -drive $D,if=ide
run q35-ahci  -M q35,smm=off -drive $D,if=ide
run q35-usb   -M q35,smm=off -device qemu-xhci -drive if=none,id=s,$D -device usb-storage,drive=s,bootindex=0
if [ -f "$CSMWRAP" ] && [ -f /usr/share/OVMF/OVMF_CODE_4M.fd ]; then
  E=$OUT/esp.img; P=$OUT/esp-part.img
  rm -f $E; truncate -s 64M $E
  printf 'label: gpt\nstart=2048, type=C12A7328-F81F-11D2-BA4B-00A0C93EC93B\n' | sfdisk -q $E
  dd if=/dev/zero of=$P bs=1M count=62 2>/dev/null; mkfs.vfat -F 32 $P > /dev/null
  mmd -i $P ::/EFI ::/EFI/BOOT; mcopy -i $P "$CSMWRAP" ::/EFI/BOOT/BOOTX64.EFI
  dd if=$P of=$E bs=512 seek=2048 conv=notrunc 2>/dev/null; rm $P
  cp /usr/share/OVMF/OVMF_VARS_4M.fd $OUT/vars.fd
  # CSMWrap keeps one CPU for itself (-smp 2); the Alci disk comes first,
  # so that SeaBIOS boots it and not the EFI disk
  run q35-uefi-csmwrap -M q35,smm=off -smp 2 \
    -drive if=pflash,format=raw,readonly=on,file=/usr/share/OVMF/OVMF_CODE_4M.fd \
    -drive if=pflash,format=raw,file=$OUT/vars.fd \
    -drive $D,if=ide,index=0 -drive file=$E,format=raw,if=ide,index=1
fi
echo "screenshots in $OUT"
