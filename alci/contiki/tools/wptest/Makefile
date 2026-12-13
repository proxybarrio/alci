# The word processor engine tested on the PC (wptest.c): random keys,
# formatting among them, each one checked against a layout and a drawing
# made from scratch, on a 40-column screen with 8-pixel cells and on
# 80-column ones with 8 (CGA's 640x200: the wide view, Ctrl-]), 14 and 16;
# what the screen shows (a model of it: the cells sent, the scrolls) against the canvas;
# then with no font files (the built-in font); then long texts (WPBIG bytes) in a small
# window (WPWIN bytes) that moves often, its RTF and PDF compared with those made with
# all the text in it; then with far memory short (WPMEM bytes of text areas), blocks going
# to the work file, and the document after every key compared with that of a run with
# all of it in memory. Each run ends with the text saved as RTF and read back.
wptest: wptest.c stub.h ../../wp.c ../../wpin.c ../../wpcore.h ../../wpin.h
	cc -O1 -g -w -fcommon -I inc -I . -I ../.. -c -o wpin.o -include stub.h ../../wpin.c
	cc -O1 -g -w -fcommon -I inc -I . -o $@ wptest.c wpin.o
	for s in 1 2 3 4 5 6 7 8; do ./wptest $$s 20000 || exit 1; done
	# what the screen shows checked against the canvas after every key (stub.h's model)
	for s in 41 42 43; do WPSCR=1 ./wptest $$s 10000 || exit 1; done
	for s in 44 45 46; do WPSCR=1 WPW=80 WPH=25 WPC=8 ./wptest $$s 10000 || exit 1; done
	# plain typing (no formatting): the lines an edit changed made by moving their
	# pixels along (shift_line), each one checked against the line drawn whole
	for s in 1 2 3; do WPSHCHK=1 WPPLAIN=1 ./wptest $$s 12000 || exit 1; done
	for s in 50 51; do WPSHCHK=1 WPPLAIN=1 WPSCR=1 WPW=80 WPH=25 WPC=8 ./wptest $$s 6000 || exit 1; done
	for s in 7 8; do WPSHCHK=1 WPPLAIN=1 WPBIG=30000 WPWIN=8000 ./wptest $$s 8000 || exit 1; done
	# letters that came while the screen was being drawn, taken together with
	# a Backspace among them (geoWrite's way), the others after them one by one
	for s in 1 2 3; do WPBATCH=1 ./wptest $$s 12000 || exit 1; done
	for s in 4 5; do WPSHCHK=1 WPBATCH=1 WPPLAIN=1 ./wptest $$s 12000 || exit 1; done
	# the wide view without .wp2 files (the floppies): the narrow letters doubled
	for s in 47 48; do WPNOWIDE=1 WPSCR=1 WPW=80 WPH=25 WPC=8 ./wptest $$s 10000 || exit 1; done
	for s in 1 2 3; do WPW=80 WPH=25 WPC=8 ./wptest $$s 15000 || exit 1; done
	for s in 1 2 3; do WPW=80 WPH=25 WPC=14 ./wptest $$s 15000 || exit 1; done
	for s in 1 2 3; do WPW=80 WPH=30 WPC=16 ./wptest $$s 15000 || exit 1; done
	for s in 1 2; do WPNOFONT=1 ./wptest $$s 15000 || exit 1; done
	for s in 1 2 3 4; do WPRUL=1 WPPG=1 WPBIG=40000 WPWIN=4096 ./wptest $$s 4000 || exit 1; done
	for s in 5 6 7; do WPBIG=100000 WPWIN=12000 WPW=80 WPH=25 WPC=8 ./wptest $$s 6000 || exit 1; done
	for s in 8 9; do WPNOFONT=1 WPBIG=60000 WPWIN=6000 WPW=80 WPH=30 WPC=16 ./wptest $$s 6000 || exit 1; done
	for s in 10 11 12; do WPBIG=150000 WPWIN=12000 WPMEM=200000 ./wptest $$s 4000 || exit 1; done
	for s in 13 14; do WPPG=1 WPBIG=250000 WPMEM=120000 WPW=80 WPH=25 WPC=8 ./wptest $$s 4000 || exit 1; done
	for s in 30 31; do WPBIG=200000 WPWIN=20000 WPMEM=49152 ./wptest $$s 3000 || exit 1; done
	# the same keys with all the text in memory and with 48 KB of it: the same document after every key
	h=/tmp/wph$$$$; WPHASH=1 WPBIG=200000 WPWIN=20000 ./wptest 32 3000 | grep '^hash' | cut -d' ' -f1-4 > $$h.1 && \
	  WPHASH=1 WPBIG=200000 WPWIN=20000 WPMEM=49152 ./wptest 32 3000 | grep '^hash' | cut -d' ' -f1-4 > $$h.2 && \
	  cmp $$h.1 $$h.2 && wc -l < $$h.1 && rm -f $$h.1 $$h.2
clean:
	rm -f wptest wpin.o
.PHONY: clean
