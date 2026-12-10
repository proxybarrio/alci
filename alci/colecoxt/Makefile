# ColecoXT for Alci and ELKS: the loader (an ELKS program), the PC drivers
# (CXIO.BIN) and the video engine (VIDEO.BIN), with the toolchain of this
# tree (run ". ./env.sh" at the top first). The translator (pipeline.sh)
# runs on the build machine and is not part of this build; games/ holds a
# free game already translated.
#
#   make            colecoxt, CXIO.BIN, VIDEO.BIN
#   make install DESTDIR=<root>    /bin/colecoxt, /lib/colecoxt/*

TOP  ?= $(abspath ../..)
A88  ?= $(TOP)/alci/tools/a88/a88.py
CC    = ia16-elf-gcc
CFLAGS = -mcmodel=small -melks-libc -mtune=i8086 -Os -Wall

all: colecoxt pc/CXIO.BIN video/VIDEO.BIN

colecoxt: loader/colecoxt.c
	$(CC) $(CFLAGS) -o $@ $<

pc/CXIO.BIN: pc/cxio.a88 pc/flat.ld
	A88=$(A88) sh pc/build.sh

video/VIDEO.BIN: video/video.a88 video/vhead.S video/gen_tables.py video/vflat.ld
	A88=$(A88) sh video/build.sh

install: all
	mkdir -p $(DESTDIR)/bin $(DESTDIR)/lib/colecoxt
	cp colecoxt $(DESTDIR)/bin/colecoxt
	cp pc/CXIO.BIN video/VIDEO.BIN games/SPACE.CXT games/SPACE.COL $(DESTDIR)/lib/colecoxt/

clean:
	rm -f colecoxt pc/CXIO.BIN pc/cxio.s pc/cxio.o pc/cxio.elf pc/cxio.lst \
	  video/VIDEO.BIN video/video.s video/video.o video/vhead.o video/video.elf \
	  video/video.lst video/vtables.a88 video/vall.a88

.PHONY: all install clean
