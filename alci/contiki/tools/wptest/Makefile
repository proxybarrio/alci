# The word processor engine tested on the PC (wptest.c): random keys,
# each one checked against a layout and a drawing made from scratch.
wptest: wptest.c stub.h ../../wp.c
	cc -O1 -g -w -I inc -I . -o $@ wptest.c
	for s in 1 2 3 4 5 6 7 8; do ./wptest $$s 20000 || exit 1; done
clean:
	rm -f wptest
.PHONY: clean
