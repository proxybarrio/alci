# Alci Write against os8088's word processors, timed from outside

`alci/docs/wp-os8088.md` has the results. These scripts boot each system on
the same 86Box machine (IBM XT, 8088 at 4.77 MHz, CGA, 640 KB) through the
automation socket (`B86`, `R86` as for `t86.py`), press the same keys and
time the answer on the screen: every few emulated milliseconds a frame is
taken, and a key's time is that of the first frame that changed and of the
first frame equal to the one the screen settles on. The desktop clocks are
left out of the frames. This counts what `ctk -Bw` does not: the wait for a
key to reach the program and for the screen to be drawn.

os8088 (`github.com/jggonz/os8088`, MIT): `make worddisk` and
`build/os8088-720.img`. The documents go on a copy of `build/word720.img`
(`mcopy`); a `.DOC` from a text with `tools/os88doc.py` (one paragraph a
line; it refuses more than 30 KB). A copy of the system disk gets a link to
the document in `\AUTOSTRT` so Word starts with it:

    python3 tools/os88lnk.py W.LNK T25.DOC --vol B
    mcopy -i sys25.img W.LNK ::/AUTOSTRT/W.LNK
    OUT=/tmp python3 os8088.py sys25.img word.img word25 200000

Alci: a hard disk image (`mkimg.sh`) with `/bootopts` set to
`init=/bin/sh` and no `console=` line (`mfs <img> cp bootopts /bootopts`),
so the shell and the keys are on the screen; the texts on a 720 KB FAT
floppy (`mformat -f 720`, `mcopy`), mounted on `/mnt`:

    OUT=/tmp python3 alci.py hd32.img fat.img t25.txt alci25 60000

`PAUSE=<ms>` waits that long before each page key (reading the page:
Alci Write makes the next page meanwhile).

Each run takes a few minutes of the host's time; two at a time on two
cores.

`prof.py` and `profmap.py`: where Alci Write spends its time on the XT,
sampled from outside (86Box's `regs` every 2 ms), named with the
module's symbols (`MKMOD_SYMS=1 make lib/wp.prg` writes
`lib/wp.prg.sym`), a link map of the desktop and the kernel's
`system.map`.
