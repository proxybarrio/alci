#!/bin/sh
# VIDEO.BIN from video.a88 (a88, small model: one entry routine, subs and
# data in the code segment) with its head (vhead.S) and tables (gen_tables.py).
# Needs gcc-ia16 and a88 (A88=path of a88.py).
set -e
cd "$(dirname "$0")"
A88=${A88:-a88.py}
python3 gen_tables.py vtables.a88
cat vtables.a88 video.a88 > vall.a88
python3 $A88 -m8088 --as ia16-elf-as -l video.lst vall.a88 -o video.s
ia16-elf-as -o video.o video.s
ia16-elf-as -o vhead.o vhead.S
ia16-elf-ld -T vflat.ld -o video.elf vhead.o video.o
ia16-elf-objcopy -O binary video.elf VIDEO.BIN
ls -l VIDEO.BIN
