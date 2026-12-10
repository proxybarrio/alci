#!/bin/sh
# CXIO.BIN: the PC drivers (cxio.a88) as one flat module (a88 -mflat).
# Needs gcc-ia16 (ia16-elf-as, ld, objcopy, nm) and a88 (A88=path of a88.py);
# flat.ld comes from a88's folder.
set -e
cd "$(dirname "$0")"
A88=${A88:-a88.py}
python3 $A88 -mflat -m8088 --as ia16-elf-as -l cxio.lst cxio.a88 -o cxio.s
ia16-elf-as -o cxio.o cxio.s
ia16-elf-ld -T flat.ld -o cxio.elf cxio.o
ia16-elf-objcopy -O binary cxio.elf CXIO.BIN
ls -l CXIO.BIN
