# Contiki 1.x CTK desktop for ELKS/Alci (task D7), one program per screen type,
# and "desk", which starts the one that fits the machine:
#   ctk       CGA 640x200, 2 colours       ctk-cga4  CGA 320x200, 4 colours
#   ctk-ega   EGA 640x350, 16 colours      ctk-vga   VGA 640x480, 16 colours
#   ctk-mcga  MCGA 320x200, 256 colours  ctk-t1200 Toshiba T1200 LCD (CGA 640x200)
# Needs the ELKS cross toolchain (. ./env.sh in the ELKS tree).
# "make fetch" gets Contiki 1.x at the commit this prototype was built with.
CONTIKI_REPO = https://github.com/adamdunkels/contiki-1.x
CONTIKI_REV = bfc34cec508399cb34b5da1944cd9d7af7548146
CONTIKI ?= contiki-1.x/contiki
TOPDIR ?= ../..
CC = ia16-elf-gcc
CFLAGS = -DWITH_ASCII -melks-libc -mtune=i8086 -mcmodel=small -mno-segment-relocation-stuff \
	-Os -fno-inline -Wall -Wno-unused-parameter \
	-I elks -I net -I . -I$(TOPDIR)/include -I$(TOPDIR)/libc/include -I$(TOPDIR)/elks/include \
	-I$(CONTIKI)/ek -I$(CONTIKI)/ctk -I$(CONTIKI)/lib -I$(CONTIKI)/apps
LDFLAGS = -melks-libc -mtune=i8086 -mcmodel=small -mno-segment-relocation-stuff -maout-heap=0x3000 -maout-stack=0x1000
VPATH = $(CONTIKI)/ctk $(CONTIKI)/ek $(CONTIKI)/lib $(CONTIKI)/apps $(TOPDIR)/elks/fs
COMMON = main.c ctk.c ek.c arg.c timer.c program-handler.c mouse.c net-elks.c \
	loader-elks.c ldr.S exports.c lzsa1dec.S
# The programs, loaded from /lib/ctk when opened (loader-elks.c,
# tools/mkmod.py): one file each for every screen, sized at run time.
MODS = calc about edit files term www wp wpin
SRC_calc = calc.c
SRC_about = about.c
SRC_edit = edit.c filedlg.c
SRC_files = files.c
SRC_term = term.c
SRC_wp = wp.c filedlg.c
SRC_wpin = wpin.c
SRC_www = www.c htmlparser.c html-strings.c http-strings.c \
	http-user-agent-string.c webclient-elks.c resolv-elks.c
# C library code a program keeps for itself (tools/mkmod.py, PRIVATE)
PRIVATE_www = in_gethostbyname.o in_resolv.o in_aton.o
MODCFLAGS = $(CFLAGS) -DWITH_LOADER_ARCH -fno-jump-tables -fno-reorder-functions
# the heap, where the open programs keep their data: 32 KB, or what the
# data segment has left (the data segment as large as before the loader)
HEAP = 0x8000
PRGS = $(MODS:%=lib/%.prg)
# on the disks: the programs and the icons of every screen in one file
# (the release images get one with the icons of their desktops only)
LIBS = lib/any.lib
IMPS = $(MODS:%=obj-mod/%.imp)
SRCS_col = $(COMMON) ctk-gfx.c
# the desktop icons, read at start from icons-<screen>.bin in any.lib
ICONS = directory editor shell calculator about www write
TARGETS = cga cga4 ega vga mcga
PROGS = desk ctk ctk-cga4 ctk-ega ctk-vga ctk-mcga ctk-tandy ctk-tandy4 ctk-herc ctk-att ctk-ega2 ctk-vga2 ctk-t1200

ICONFILES = $(patsubst %,lib/icons-%.bin,cga cga4 ega vga mcga tandy tandy4 herc att ega2 vga2 t1200)
all: $(PROGS) $(PRGS) $(LIBS) $(ICONFILES)

lib/any.lib: $(MODS:%=lib/%.prg) $(ICONFILES) programs tools/mklib.py
	python3 tools/mklib.py $@ $(MODS:%=lib/%.prg) $(ICONFILES) programs

HDRS = elks/ctk-conf.h elks/ctk-arch.h elks/www-conf.h gfx.h desk.h mouse.h filedlg.h watch.h
obj-mod/%.o: %.c $(HDRS)
	mkdir -p obj-mod
	$(CC) $(MODCFLAGS) -c -o $@ $<
# far functions (FARC, FARS in wp.c: a second code segment, tools/mkmod.py)
obj-mod/wp.o: MODCFLAGS += -msegment-relocation-stuff
# mod <name> <object directory> <file>
define mod
$(2)/$(1).imp: $(SRC_$(1):%.c=$(2)/%.o) tools/mkmod.py
	PRIVATE="$(PRIVATE_$(1))" python3 tools/mkmod.py imports $$@ $$(filter %.o,$$^)
$(3): $(SRC_$(1):%.c=$(2)/%.o) exports.list tools/mkmod.py tools/module.ld tools/ldrhead.S
	mkdir -p $$(dir $$@)
	ALCI_TOP=$(abspath $(TOPDIR)) PRIVATE="$(PRIVATE_$(1))" python3 tools/mkmod.py module $$@ exports.list $$(filter %.o,$$^)
endef
$(foreach m,$(MODS),$(eval $(call mod,$(m),obj-mod,lib/$(m).prg)))
exports.list: $(IMPS)
	sort -u $^ > $@
exports.c: exports.list tools/mkexports.py
	python3 tools/mkexports.py $< $@

define target
obj-$(1)/gfx-icons.h lib/icons-$(1).bin: icons/tools/mkgfx.py $(wildcard icons/png/*/*.png)
	mkdir -p obj-$(1) lib
	ALCI_TOP=$(abspath $(TOPDIR)) python3 icons/tools/mkgfx.py --bin lib/icons-$(1).bin $(1) obj-$(1)/gfx-icons.h $(ICONS)
obj-$(1)/%.o: %.c obj-$(1)/gfx-icons.h $(HDRS)
	$(CC) $(CFLAGS) -DGFX_$(shell echo $(1) | tr a-z A-Z) -DGFX_NAME='"$(1)"' -DHAVE_WWW -DWITH_LOADER_ARCH -I obj-$(1) -include gfx.h -c -o $$@ $$<
obj-$(1)/%.o: %.S
	mkdir -p obj-$(1)
	$(CC) $(CFLAGS) -c -o $$@ $$<
$(2): $(patsubst %.S,obj-$(1)/%.o,$(patsubst %.c,obj-$(1)/%.o,$(SRCS_$(3)))) tools/setheap.py
	$(CC) $(LDFLAGS) -o $$@ $$(filter %.o,$$^)
	python3 tools/setheap.py $$@ $(HEAP)
endef
$(eval $(call target,cga,ctk,col))
$(eval $(call target,cga4,ctk-cga4,col))
$(eval $(call target,ega,ctk-ega,col))
$(eval $(call target,vga,ctk-vga,col))
$(eval $(call target,mcga,ctk-mcga,col))
$(eval $(call target,tandy,ctk-tandy,col))
$(eval $(call target,tandy4,ctk-tandy4,col))
$(eval $(call target,herc,ctk-herc,col))
$(eval $(call target,att,ctk-att,col))
$(eval $(call target,ega2,ctk-ega2,col))
$(eval $(call target,vga2,ctk-vga2,col))
$(eval $(call target,t1200,ctk-t1200,col))

# desk: runs the build that fits the screen (asks the video BIOS)
desk: desk.c
	$(CC) $(CFLAGS) -o $@ $<

fetch:
	[ -d contiki-1.x ] || git clone $(CONTIKI_REPO) contiki-1.x
	git -C contiki-1.x checkout -q -f $(CONTIKI_REV)
	# the icons are declared extern in the headers and static in the .c files;
	# current compilers reject that, so drop "static" (no other change)
	sed -i 's/^static struct ctk_icon \([a-z_]*_icon\)/struct ctk_icon \1/' contiki-1.x/contiki/apps/*-dsc.c
	# the icon column follows the icon size of the screen type (gfx.h)
	sed -i -e 's/^#define ICONX_START  (width - 6)/#define ICONX_START  (width - CTK_ICONX_FROM_RIGHT)/' \
	       -e 's/^#define ICONY_START  (height - 7)/#define ICONY_START  (height - CTK_ICONY_FROM_BOTTOM)/' \
	       -e 's/^#define ICONX_DELTA  -16/#define ICONX_DELTA  (-CTK_ICONX_FROM_RIGHT - 4)/' \
	       -e 's/^#define ICONY_DELTA  -5/#define ICONY_DELTA  (-CTK_ICONY_STEP)/' contiki-1.x/contiki/ctk/ctk.c
	# the calculator shows 0 when its display is empty
	git -C contiki-1.x apply ../patches/calc-zero.patch
	# opening a window redraws that window and the one it covers, closing
	# one the rows it took, instead of the whole screen
	git -C contiki-1.x apply ../patches/ctk-partial-redraw.patch
	# a window's owner can ask whether it is in front with nothing over it
	git -C contiki-1.x apply ../patches/ctk-front-window.patch
	# the queued widgets drawn are the ones queued since the last redraw,
	# not old entries left by a redraw of the whole window
	git -C contiki-1.x apply ../patches/ctk-redraw-queue.patch
	# room for the rows an editor or shell window draws after a scroll; past
	# it CTK draws the whole window again
	sed -i 's/^#define MAX_REDRAWWIDGETS 4$$/#define MAX_REDRAWWIDGETS 16/' contiki-1.x/contiki/ctk/ctk.c
	# a window in front moved by copying it in video memory (as Nano-X
	# does) and drawing only the desktop it uncovers; Escape closes a menu;
	# title and close buttons where they are drawn; Alt-Tab, Alt-Esc,
	# Alt-Space and Alt-F4 as on Windows and Xfce
	git -C contiki-1.x apply ../patches/ctk-window-move.patch
	# the browser drops the last word of <head> (the end of the title) too
	git -C contiki-1.x apply ../patches/htmlparser-body.patch
	# a program still in memory (loader-elks.c) opens without the loading dialog
	git -C contiki-1.x apply ../patches/program-handler-kept.patch
	# the browser sized from the screen when it starts: one program for all
	git -C contiki-1.x apply ../patches/www-size.patch
	# the browser: the port in the URL; what it says without a network
	git -C contiki-1.x apply ../patches/www-url.patch
	# the parser: entities (&amp; &#233;) and UTF-8 shown as ASCII, as
	# the font has it, instead of dropped
	git -C contiki-1.x apply ../patches/htmlparser-chars.patch
	# the browser keeps the page in far memory (Up and Down without loading
	# it again), shows plain text, says why a page is not shown, ../ links
	git -C contiki-1.x apply ../patches/www-page.patch
	# PgDn and PgUp page the browser (CTK passes them on, not into the
	# address)
	git -C contiki-1.x apply ../patches/www-pagekeys.patch
	# a screen of a kept page drawn once (the empty window was drawn first)
	git -C contiki-1.x apply ../patches/www-onedraw.patch
	# screens of a kept page: from a checkpoint before them instead of the
	# top, and the one below laid out ahead while the desktop is idle
	git -C contiki-1.x apply ../patches/www-screens.patch
	# https: pages through a reader service (FrogFind's), set in
	# /etc/www.cfg with the first page; a link keeps the focus
	git -C contiki-1.x apply ../patches/www-reader.patch
	# every page through an HTTP proxy (alci/proxy/alciproxy.py, WebOne)
	# with proxy= in /etc/www.cfg
	git -C contiki-1.x apply ../patches/www-proxy.patch
	# pictures from alciproxy in a window of their own (CTK bitmap
	# widget in far memory, cells of the screen's height)
	git -C contiki-1.x apply ../patches/www-pictures.patch
	# a window may take the Tab key itself (the word processor's tabs)
	git -C contiki-1.x apply ../patches/ctk-tab-key.patch
	# the canvas of the window under a dialog is drawn, the dialog again over
	# it (the word processor's search shows what it finds)
	git -C contiki-1.x apply ../patches/ctk-dialog-canvas.patch
	# the bar at the bottom (ctk-gfx.c): menus open upwards over it, a
	# click on a window's button brings it to the front, the windows may
	# take the last row
	git -C contiki-1.x apply ../patches/ctk-bottom-bar.patch
	# the cells icons and windows take are not cleared before they are drawn
	# again over the desktop (ctk-gfx.c): no blank in between
	git -C contiki-1.x apply ../patches/ctk-hold-cells.patch

clean:
	rm -rf $(PROGS) obj-* lib exports.list exports.c
