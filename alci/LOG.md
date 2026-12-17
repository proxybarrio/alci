# Alci: work log

## 2026-11-16

- Project documents translated to English.
- Boot banner: "ALCI 0.1: Asymmetric Linux Compact Initiative", crediting
  ELKS, Alan Cox, Greg Haerr and the ELKS team.

## 2026-11-15

- Patches: EDD support for large disks, fsck inode seek fix, fast console
  and hardware scrolling, directory name lookup, _wake_up, iget, 512-byte
  pipes, fputs and time conversion in libc, block reads in the boot loader,
  two-head floppy reads (experimental).
- MartyPC (branch `elks-bench`): keyboard queue fixed (it used to drop
  keys), 8086 option, floppy rotation model, ELKS runner with profiler.
- Strategy agreed: GUI modeled on PC/GEOS, discardable code
  segments as the basis of memory management, Claude terminal through a
  Wi-Fi modem and later an ESP32 with microSD.
- Issue #2851 (fsck) filed on ghaerr/elks.
- Results confirmed independently on 86Box (see `RESULTS.md`).

## 2026-11-16

- Merged 3 upstream commits (80C188EB support, cleanup); timings unchanged.
- A1 done: `fork` skips the unused gap in the data segment. 10 runs of
  `pwd` 21% faster, pipes 9% faster, no memory cost. MartyPC harness can
  now type `( ) $ " ' <` and print the final screen (`ELKS_SCREEN`).

## 2026-11-17

- Upstream ghaerr/elks master (`9b3c134`) already contained in `alci`:
  nothing to merge.
- A1b set to `HUMAN` (it needs the maintainer's go-ahead).
- A2 dropped: the timer tick costs 3.2% of the CPU (1523 cycles per tick).
  A trial patch cut the idle tick by 21% but gained only 0.46% on the
  benchmarks (value 0.28), so it was not kept. Figures in `RESULTS.md`.
- `setup.sh`: refresh the package lists when `xxd` is missing, install
  `libzstd-dev` for 86Box, and switch an existing MartyPC clone to
  `elks-bench`.
- A2 trial also measured on 86Box (XT, hard disk): mean gain 1.1%, value
  0.67, still rejected. New tasks: A1c (study for `vfork` in ash, no code)
  and A2c (idle loop without the wake-up race, measured on latency).
- A2b done: `memchr` in assembly, `fgets` and `grep` read whole runs from
  the stdio buffer. `grep` 33% faster, no benchmark slower, kernel
  unchanged, `grep` +96 bytes. Five `grep` lines added to the functional
  suite.
- New task S1: on 86Box XT with the 720K image the suite hangs once the
  floppy is full; it depends on the image layout, not on the A2b code.
  New task A2d for `sed` and `uniq`.
- S1 rewritten: the "hang on a full floppy" was a character lost on the
  serial input (the harness's end marker), not a hang. The same loss shows
  up on upstream ELKS master on the IBM XT. S1 is now about that serial
  loss.
- Emulators are now watched like ELKS: upstream MartyPC and 86Box commits
  are counted each run and merged at most weekly, with timings before and
  after (`AGENT.md`, `RESULTS.md` "Emulator updates"). Task A6: fork
  86Box into `proxybarrio/86box`, waiting for the maintainer.

## 2026-11-19

- Merged upstream ELKS `df2a61c5` (3 commits: `net.cfg` trimmed and
  network time option); only `/etc/net.cfg` changes. Functional suites
  pass after the merge.
- Upstream MartyPC: no new commits. 86Box: `proxybarrio/86box` has no
  `alci` branch yet, so `setup.sh` built upstream `d4f9a04` plus the
  PicoMEM patch; it now also installs `libarchive-dev`.
- F4 done: compressed programs measured and not adopted (`vi` starts 8
  times slower on the XT); 720K image gets the core text tools and loses
  four network programs (41 -> 82 free blocks); new floppy suite
  `functional-fd.txt` with a second disk; `tar-ok` made strict. 34/34 on
  all six machines. New task F4b (faster decompressor).
- S3 done: `exec` rounds data segments to 256 bytes, which removes the
  fragmentation behind `sh: not enough memory` on the 512K AT.
- S1 done: serial bytes were lost behind the timer interrupt (IRQ 0 kept in
  service through the BIOS IRQ 0 handler). EOI now comes before the
  timer handler and the BIOS handler runs as a bottom half. Longest wait
  of a byte 643 -> 384 us, no lost bytes; +29 bytes of code. Patch for
  ELKS prepared in `alci/upstream/`, not sent. MartyPC `elks-bench` got an
  interrupt latency meter (`ELKS_IRQOFF`), 86Box a probe kept as a patch
  in `alci/tests/`.
- The 720K layout change (`59478e75`) is reverted: programs leave disk 1
  only together with disk 2 and a disk swap that works on the XT. It had
  also made some reads slower (grep +5%) and left `ftpd` in `net.cfg`.
  New rules for the floppy set in `TASKS.md` (phase 6), new task E8 (SSH
  client, study first). The floppy suite gets its missing programs from
  the test disk: 34/34 on all six machines.
- Decided: `telnet telnetd ftp ftpd miniterm` stay on disk 1; every
  distribution carries on disk 1 an installer for the whole set on a hard
  disk (built on ELKS's `sys`, `fdisk`, `mkfs`, `makeboot`). Recorded in
  `TASKS.md` (phase 6) and `STRATEGY.md`.
- 720K set redefined: disk 1 unchanged, disks 2 and 3 only with what is
  not on it. `wc head cmp sleep xargs yes` stay on disk 2 (disk 1 keeps
  its 41 KB of working room). Long-term aim in `STRATEGY.md`: disk 1
  boots into the graphical interface.
- Study of os8088's distribution (`docs/os8088-study.md`). Personal
  Storage disks will be FAT. F4b started: LZ4 executables work (34/34,
  73 KB freed on 720K) but are kept off by default: faster from floppy,
  slower from the cache. Next: a faster decoder and other formats (LZSA).
- F4b round 2: LZ4 decoder sped up, LZSA1 added (zlib decoder by the LZSA
  authors). Both faster from floppy, both slower from the cache by the
  same amount; LZSA1 packs best (124 KB free on 720K). Still off by
  default. Proposed next: a text cache for repeated starts.
- F4b round 3: text cache (exited programs kept in free memory, freed on
  demand). With LZSA1 it makes repeated starts faster than today's plain
  system; 34/34 on all machines. Off by default until the maintainer
  decides.
- LZSA1 and the text cache are on in `alci/elks.config` (LZ4 removed).
  720K: 123 KB free. Suites 34/34 on every machine, serial and clock
  checks unchanged. Next idea from the maintainer: fewer disks in the
  720K set, now that there is room.
- A3 started: the floppy boot traced command by command on MartyPC
  (new `ELKS_FDTRACE` and `ELKS_BOOT_TEXT` in `elks-bench`). Upstream's
  file order is already good; the time goes to the boot loader re-reading
  the inode block and to waits for sector 1. Plan in `TASKS.md`.
- `meminfo`: texts kept by the text cache are listed as KEPT and counted as
  free memory, since they are given back on demand.
- S2 done: `clock -w` wrote an invalid year to the AT's CMOS after 1999;
  fixed (two-digit BCD year, century byte where present). Patch for ELKS
  prepared, not sent.
- A3 point 1: the floppy boot loader keeps the inode block; boot 0.6 s
  faster on the XT. Needs a test on the real T1200.
- A5 done: the NE2000, WD8003 and 3C509 drivers give their code back at
  boot when no card is found (about 1.9 KB each). With no card 4.9 KB
  more free memory, with one card 3 KB; network speed unchanged.
- E7 point 4: when the date is older than the system, `rc.sys` asks for
  it after the network start (`clock -c`); no answer in 60 s, boot goes
  on. The network time client is still to do.
- Review of F4b: corrupted LZSA1 programs can hang the system (7 of 12 on
  QEMU); a host model shows the decoder writing past its segment. Tasks
  F4c (bounds checks in the decoder) and F4d (text cache and `mv`).
- Decisions on date and time (recorded in `STRATEGY.md` and E7): UTC in
  the clock, the user's zone as a POSIX `TZ` rule, summer time computed in
  one place, time from NTP servers of time institutes, the question at
  boot as the last resort; floppy rules for saving the zone. Order agreed:
  F4c, E7, F4d. Documents brought up to date.

## 2026-11-20

- F4c done: the LZSA1 decoder stops on a damaged block and exec rejects
  it. Of the twelve damaged `grep` copies that hung the system in 7
  cases, none does now. Decoder 74 bytes smaller, program starts up to
  1.1% slower.
- Boot logo task D5 written; the Alci logo is on the README.
- E7 point 2: SNTP client in `ktcp` (`-t` list, DHCP option 42 first),
  answers checked, times before the build refused; default servers of
  INRIM, PTB and NIST in `/etc/net.cfg`. `ktcp` +1.2 KB, kernel and libc
  unchanged; tested on QEMU and the 86Box XT with a test server. Two
  floppy benchmarks move by a two-block layout shift (control run with
  padded files shows the same). Next: E7b, the boot waits for network
  time before asking.
- E7 decisions: institute servers first, the local network's server only
  as a fallback; first real boot reports which servers answer; large
  jumps applied and printed; the layout effect on two floppy benchmarks
  accepted. E7b adds a key to skip the wait for network time at boot.

## 2026-11-21

- S4 done: `exec` rejects programs whose header points the entry outside
  the text, whose segment sizes do not fit 64K, or whose relocations write
  outside their segment. Before, such a program could leave the whole
  system dead on the IBM XT, T1200, PC1512 and AT (86Box) and on MartyPC.
  +84 bytes of far kernel code, timings unchanged. New test
  `alci/tests/exec-corrupt.py`; `st86.py` gains `CMD_MS` and `INTR`.
- S4 parked: the exec checks are reverted until the first medium-model
  program enters Alci (no program with relocations today, so 80 resident
  bytes for nothing). Test tool, results and the ELKS patch stay.

## 2026-11-22

- S5 done: kilo no longer destroys the file when a save fails (full disk
  reproduced on Alci), and its buffer overruns and null pointer reads are
  fixed. +416 bytes on disk, no kernel change. Test `alci/tests/kilo-save.py`.
- S6 done: `clock -c` refuses impossible dates. F5 records what the kernel
  does today when a floppy is swapped and what the design must guarantee.
  F4e also compares ZX0.
- `setup.sh` copied the old `elks.config` of the toolchain branch, which
  lacks program compression, when no `.config` existed; it now always
  starts from `alci/elks.config` and warns when `.config` differs. The
  strict suites were run again on images built with `alci/elks.config`
  after the kilo and clock changes: 34/34 (QEMU hd32 and fd720).
- Kilo on the 720K disk, measured (MartyPC 8088, `bench.sh` image):
  27264 bytes plain, 19968 compressed with LZSA1; first start 6.19 ->
  6.10 s without rotation delay, 7.56 -> 7.36 s with it. Disk 1 has
  103 KB free, 83 KB with compressed kilo on it. Not added yet.

## 2026-11-24

- D7: one drawing layer for every screen type (`alci/contiki/ctk-gfx.c`,
  programs `ctk`, `ctk-cga4`, `ctk-ega`, `ctk-vga`, `ctk-mcga`, launcher
  `desk`), replacing the CGA-only layer. Both CGA builds: lined active
  title bar with the title on a plate, the 8x8 font throughout, no line
  through letters. Checked on QEMU; MartyPC 8088 timings in
  `alci/contiki/README.md`.
- D7: faster two-colour window drawing and four-colour CGA on bit planes
  (8088: full redraw with the calculator 0.72 s and 0.88 s). New programs
  `ctk-herc`, `ctk-att`, `ctk-ega2`, `ctk-vga2` (two colours, cells of 14
  and 16 rows), checked on QEMU and 86Box; `desk` detects them.
- Upstream ELKS merged up to `a3d4940` (`mem=` override in `setup`,
  external builds of Cmdr and scrcap, version 0.9.3-dev); timings, the
  strict suites (34/34, QEMU and 86Box XT) and resident memory unchanged.
  `e47e635` (FAT `/bootopts` fix in the boot sector) does not fit in
  Alci's MINIX boot sector, which has no free byte left: not merged,
  listed in "Merges to review" with the three commits after it.
- F4e split into four pieces. F4e1 done: upstream ELKS with its default
  configuration refuses all 36 LZSA1 programs of the 720K disk and stays
  intact, but only because its exomizer decoder fails on LZSA1 data; the
  shell then prints the file as a garbled script. Header marker options
  in `RESULTS.md`, for decision. New test `alci/tests/foreign-exec.sh`.
  No change to the kernel or the programs.
- Rest of upstream ELKS merged (`a450d52`): the `/bootopts` boot fix
  for FAT boot sectors only (MINIX disks already clear the old copy in
  the loader), and ept, the ELKS package tool, which reaches disk 2 of
  the 720K set (13 KB left there). Timings, suites and resident memory
  unchanged.

## 2026-11-25

- D7: icons of 32x24 in a column of five cells on the 320x200 screens
  (CGA four colours, Tandy, MCGA), with titles of five letters at most;
  the face icon is the Commodore 64 one of Contiki.
- D7: the EGA, VGA and MCGA colour builds composed in bit planes and by
  runs instead of pixel by pixel, the same pixels as before (8088, desktop
  settled: EGA 36.6 s to 0.44 s, VGA 52.9 s to 0.68 s, MCGA 4.5 s to
  0.67 s). Timings in `alci/contiki/README.md`.
- D7: opening a window redraws that window and the one it covers, closing
  one the rows it took (CTK patch applied by `make fetch`); the same
  screens as before, the calculator step 4x faster on CGA and Hercules,
  about 2x on EGA, VGA and MCGA. The calculator shows 0 when empty.
- D7: the desktop of every build filled a pixel row at a time; desktop
  settled on the 8088 between 0.19 s (CGA) and 0.69 s (VGA 16 colours),
  same screens (QEMU and 86Box). Byte operands of inline assembly passed
  as words: ia16-gcc could put them in AH.
- D7: mouse on the desktop of every build: Microsoft, PC or PS/2 mouse
  through the ELKS user-mode driver, pointer drawn by the drawing layer
  with the screen under it kept, opened after the desktop is drawn. Clicks
  open icons, press buttons, open menus, close and move windows. Checked
  on QEMU and 86Box (automation socket): the screen comes back pixel for
  pixel. The pointer masks use 16-bit arithmetic: ia16-gcc got the 32-bit
  shifts wrong there.
- D7: the pointer from the keyboard (F6 or Alt-M; arrows, Space or Enter,
  Esc) for machines with no mouse.
- D7: a text editor on the desktop, written for Alci (`edit.c`): window as
  large as the screen, gap buffer in far memory (files up to 60 KB), open
  and save through a new file dialog (`filedlg.c`), scrolling both ways,
  a click puts the cursor. Home, End, PgUp, PgDn and Delete read from the
  console.
- D7: the editor asks before closing an unsaved text (Save, Discard,
  Cancel).
- D7: a shell window: /bin/sh on a pseudo-terminal, a separate ELKS
  process scheduled by the kernel; the event loop waits on its pty only
  while the window is open. Four icons fit in one column on every screen.
- D7: up to three shell windows at once, text in far memory and drawn
  lines in the heap while open (desktop heap 12 KB). `ls` and `ps` follow
  `COLUMNS`, so their output stays in columns in the 38-column windows of
  the 320x200 screens.
- D7: Ctrl-Q asks first when the editor has a text not saved or a shell a
  program. Editor and shell timed on the 8088 (`ctk -B`): a key drawn in
  66-104 ms (was 380-630), the changed cells only; the shell draws a busy
  window five times a second and scrolls in video memory, `cat` of an
  80-line file as fast as on the text console.
## 2026-11-26

- D7: file manager (`files.c`, Files icon, `ctk -f [dir]`): sorted list in
  far memory, open (directories entered, files to the editor), copy,
  rename, delete with Cancel as default, new directory; keys, buttons and
  mouse. About moves to the menu, so four icons stay in the column. The
  editor moves its rows in video memory when the view scrolls by less
  than half a window (a line past the bottom: 365 ms on CGA, 467 ms on
  EGA on the 8088); `ctk_gfx_scroll` works both ways. The file dialog
  returns full paths.
- D7: two fixes found by the timings. CTK drew, with every queue of
  widgets, the old entries a redraw of the whole window had left behind
  (`patches/ctk-redraw-queue.patch`): two editor lines more for every key.
  The queue holds 16 widgets (was 4): on VGA the short last page of a
  file overflowed it after a scroll, and the window was drawn twice.
  A letter now takes 57-86 ms on the 8088, a page on VGA 1.37 s (was
  1.85 s). `ctk -B` times a real scroll (lines up past the top).
- D7: `ctk-t1200` for the Toshiba T1200 LCD: CGA mode 6 with the bytes
  not inverted (dark pixels on the panel), the 56x32 T1200 icon set,
  pointer and shadow for its pixel shape; `desk` recognises the T1200
  BIOS. Checked on 86Box (desktop, file manager with the mouse, editor,
  shell, calculator): a letter 23 ms, a page 0.30 s on its 8086.
- D2: GUI benchmark (`alci/tests/guibench`): clients for Nano-X
  (`nxbench`) and GEM (`gembench`), `ctk -G` for CTK, helpers for start
  time (`stamp`, `vwatch`) and free memory (`memlater`); Nano-X and
  Gem-elks built outside their trees. Measured on MartyPC with CGA and
  EGA: CTK starts in 4.2 s, opens a window in 0.77 s and draws a line in
  40 ms on CGA; Nano-X 6.6 s, 2.2 s, 0.45 s; Gem-elks 17.6 s, 4.7 s,
  3.1 s, and leaves 21K free. Gem-elks needs a font fix for CGA, at the
  128 KB code limit. Results in `RESULTS.md`, `alci/docs/gui-study.md`.
- D7: a window in front is moved by copying it in video memory, as
  Nano-X does (`patches/ctk-window-move.patch`, `ctk_gfx_move`): only the
  desktop it uncovers and its frame are drawn, and the frame too is copied
  when the desktop round it is the same at both places. The D2 move takes
  177 ms on CGA and 465 ms on EGA on the 8088 (was 1077 and 2515; Nano-X
  842 and 1000). The desktop is filled a row at a time (EGA: a block per
  shading band, 245 ms down to 9 ms for 48 cells). Escape now closes a
  menu: the benchmark pressed it and left the menu open in two rounds of
  four, so the first CTK row of D2 is replaced (`RESULTS.md`).
- D7: the whole title bar moves a window and the close box answers where
  it is drawn (left on the two-colour screens, right on the colour ones;
  CTK put both buttons at fixed places, so most clicks on a mono title
  missed). A dragged window keeps the point where it was taken. Alt-F4
  closes the window in front: the kernel's keyboard driver passes Alt and
  a function key on as `ESC ESC a`..`j` when it does not switch console
  (`Console_set_vc` now says whether it did); before, Alt-F1 to F8 were
  always swallowed.
- D7: desktop keys as on Windows and Xfce. Alt-Tab shows the windows in a
  box while Alt is held and brings the chosen one to front when Alt is let
  go (Shift-Alt-Tab goes back); Alt-Esc sends the front window to the
  back; Alt-F4 on an empty desktop asks to leave; the Windows key opens
  the menu. The kernel's keyboard driver sends them as `ESC ESC` and a
  letter, and `ESC ESC r` when Alt is let go after Alt-Tab. The desktop
  holds the console while on the screen (`DCGET_GRAPH`), so Alt-F1 to F8
  no longer switch to a text console under it. Bringing a window to front
  no longer draws the old front window whole (frame and focused widget
  only): 2.2 s down to 0.9 s on CGA, 5.1 to 2.7 s on EGA with the Editor.
- D7: Alt-Space opens the menu of the window in front, as on Windows and
  Xfce: Move (then the arrows, any other key puts it down), Send to back,
  Close. The kernel sends it as `ESC ESC s`.
- D7: less drawn again. A window brought to front that nothing covered
  and that missed no change gets only its frame and focused widget; CTK
  notes the windows whose widgets changed while they could not be drawn
  and draws those whole. The Alt-Tab box and the window menu keep what is
  under them and put it back. Blank ends of text rows are filled as rows.
  On the XT: a window opened 530 -> 205 ms on CGA (1380 -> 930 on EGA),
  Alt-Tab to a window behind the Editor 910 -> 240 ms (2670 -> 1280).
- D7: text written straight to video memory: a run of letters on a plain
  background is drawn by one loop (assembly on CGA, EGA and VGA) instead
  of cell by cell. Same pixels, checked by comparing screenshots before
  and after in every mode. The window of 58x14 letters is drawn in 209 ms
  on CGA (was 639) and 425 ms on EGA (was 1227); a quick Alt-Tab to the
  Editor 570 ms on CGA (was 1140).
- D7: frames and windows drawn again for less: composed frame cells kept
  and reused (Alt-Tab draws the same frames again), side cells reused on
  EGA/VGA/MCGA too, repeated frame cells and blanks filled as rows or
  blocks, full-width label rows not cleared first. Same pixels in every
  mode. Alt-Tab to the Editor: 572 -> 335 ms on CGA, 1832 -> 600 ms on
  EGA; to the calculator behind it 1227 -> 477 ms on EGA.
- D7: hidden copy of the windows: a window covered by another is copied
  away as it is on the screen and copied back when it comes to front
  unchanged (video memory past the screen on EGA/VGA, far memory on the
  CGA-like screens, none on Hercules and MCGA). Same pixels as drawing it
  again. Alt-Tab to the Editor: 335 -> 155 ms on CGA, 600 -> 315 ms on
  EGA; to the calculator behind it 190 -> 125 and 477 -> 227 ms.
- D7: Hercules keeps the window copies in its second page (B800, mapped
  and never shown), when the card has one: Alt-Tab to the Editor 820 ->
  280 ms, to the calculator 650 -> 280 ms. Same pixels (86Box).
- Kernel: the disk wheel (the character the BIOS disk driver turns in the
  top right corner while it reads) is no longer drawn while a program
  holds the console for graphics (`DCGET_GRAPH`). On CGA it wrote a
  character and then a space into the picture, a few wrong pixels at the
  right end of the desktop's menu bar when the desktop started while the
  disk was still being read.
- Merged upstream ELKS `3332410` (6 commits: protected mode selectors for
  video memory, `kernel_ds` written as `KERNEL_DS`). The real mode kernel
  Alci builds is the same byte for byte apart from the version string, so
  behaviour and timings are unchanged.
- The disk wheel fix is offered to ELKS (`alci/upstream/graphics-disk-wheel.patch`).

- D7: the desktop shows About again as a fifth icon: one column on the
  320x200 screens, two columns elsewhere (the icon line moves left of
  both); About first in the menu. VGA shows its title only. Checked on
  QEMU in CGA, CGA four colours, EGA, VGA and MCGA.
- Release 0.2 preview prepared: `mkrelease.sh` builds the Contiki desktop
  and puts `desk` and the screen builds on every image but the 360K, as
  many as fit (all on the hard disk image); `desk` falls back to a build
  the card can also show when its own is not on the disk.

## 2026-11-27

- Upstream ELKS merged up to `8563663` (6 commits: VGA hardware
  initialisation for graphics programs on the protected mode kernel, and
  the disk wheel fix offered from Alci). The real mode kernel and the
  720K target files are the same as before apart from the version string,
  the build time in `ktcp` and a commented line in `/bootopts`.
- F4e2 split in three. F4e2a done: ELKSWeb 0.6 built with `buildext.sh`,
  measured plain and compressed: 98 -> 73 KB on disk, first start from a
  720K floppy on the 8088 3% to 8% faster compressed, starts from the
  text cache 0.12 s slower. No change to the kernel or the programs.
  Next: F4e2b.
- Upstream merges: `upstream-merge.py` resolves only the conflicted blocks
  that differ in comments, never whole files, and refuses a merge that
  loses an Alci line (checked on the merges since `5209a99`: all clean;
  a resolution that took upstream's whole `console.c` and `timer.c` is
  caught). `build-compare.sh` compares the built kernel and programs with
  the previous commit. Rule in `ACCEPTANCE.md`.
- D7: the other Contiki applications planned after the web browser.
- E6b added: ELKSWeb against the Contiki web browser.
- Release script: the desktop programs are packed with elks-pack.py
  (LZSA1, as the image build packs the other programs). The first 0.2
  preview build used elks-compress, the ELKS packer, whose format the
  kernel decodes slowly: 42 s instead of 6.6 s to start the desktop from
  the 720K floppy on the XT (86Box). LZSA1-packed: 6.6 s, as unpacked.

## 2026-11-28

- F4f: LZSA1 programs start faster when started again: the decoded data
  is kept as a copy in spare memory (-46% for ten starts of a test program
  with 15 KB of data on the XT), and the decoder has a one-segment variant
  for layouts within 64 KB (8% less decoding time). Suite 34/34 on QEMU,
  86Box XT, T1200 and AT; damaged programs still rejected. Reverted the
  same day: about 0.1 s per restart of a large program, not perceptible,
  for 1 KB of resident kernel. Measurements kept in `RESULTS.md`.
- A3 point 3 tried and not kept: track reads from the sector under the
  head gave 0 to 8% on program starts and a 0.8 s slower boot on the
  86Box XT. MartyPC's floppy rotation model turned out too coarse for
  this (no gaps, sectors transferred faster than they turn).
- A3 point 2: the boot loader reads head 1 with no head settle time (the
  head stays on its cylinder): on the 86Box IBM XT the kernel loads in
  8.8 s instead of 11.4 s, `login:` at 38.6 s instead of 41.4 s. To make
  room in the 1 KB boot block: `zone_load` moved to the second sector, a
  shorter `strcmp`, the file position kept as a segment and a block count.
  Suites unchanged on QEMU (fd720, 1.44M, hd32) and the 86Box XT; boots on
  the XT with V20, T1200, PC1512, AT and 386, XT and T1200 hard disks,
  QEMU 360K and 1.2M. `mbrguess.py` added: the first layout made QEMU read
  the boot code as a partition table (wrong geometry, no boot from hd32).
- A3 point 2b: the kernel's floppy reads also skip the head settle time
  on the same cylinder: on the 86Box XT `login:` 0.4 s sooner, `cat` of
  a file not in the cache 1.00 -> 0.81 s, program starts unchanged (their
  reads are whole cylinders already). Suites unchanged.
- Floppy file placement at boot checked with the controller trace: the
  files are already in boot order; 2.3 s of second reads come from the
  one-read track buffer. Two slots in it gave nothing; a larger buffer
  would cost 9 KB of memory. Not changed.
- A3 point 2c: floppy boot cache. The track cache works in 9-sector units
  (least recently used); during boot it is 27 KB taken from the top of
  memory, given back when the first getty starts or when an allocation
  needs it. `login:` sooner by 1.4 s (86Box `pcxt`), 1.8 s (IBM XT), 0.8 s
  (AT), 1.0 s (T1200), 1.2 s (386), 0.85 s on a 384 KB XT. Kernel +1.1 KB.
  Found meanwhile: the 720K image does not get to the login on 256-320 KB
  (task M9).
- M9: the external buffers now leave 128 KB of main memory free (unless
  `buf=` is given): a 320 KB XT completes `rc.sys` (before: cannot fork);
  on 256 KB `sh` starts for `rc.sys` but its forks fail, and the login
  gets no shell (also before, and on ELKS).
  640 KB and 384 KB keep 64 buffers.
- M9 continued: `sh` uses vfork for plain foreground commands (no copy of
  its 22.8 KB of data; ten cached commands 1.20 -> 0.86 s on the XT).
  Machines up to 288 KB get a 32 KB kernel heap and a 4 KB L1 cache. The
  release gets `fd720-256k.img` (kernel without sockets, network drivers
  and FAT, 29.7 KB smaller): on 256 KB rc.sys, login and simple commands
  work; pipes not yet.
- `sh` starts plain commands of a foreground pipeline with vfork too
  (arguments expanded by the parent when that has no side effect). On a
  256 KB XT two-program pipes now work; three programs do not fit.
- 256 KB editor: new `CONFIG_EXEC_LOWMEM` (exec gives back the old code
  segment first when the new program does not fit), on in the 256 KB
  image only, with `kilo` (12 KB heap) started in place of the shell.
  Edit, save and read back checked on the 256 KB XT.
- E6b: Contiki's web browser on the desktop, over ELKS sockets and `ktcp`
  (no uIP). On the 86Box XT with CGA a small page shows in 4.0 s from
  Enter, a link in 2.9 s, the first screen of a 12 KB page in 3.5 s.
- Contiki's program loader on the desktop, as on the C64: programs read
  from `/lib/ctk` when opened, code in a segment of their own, memory given
  back when closed. The calculator is the first: opened in 0.12 s from the
  cache (0.05 s built in), keys as fast as before.
- Every desktop program is loaded from disk now: calculator and About for
  all screens, editor, files, shell and browser per text grid. Desktop
  code 59.4 -> 40.5 KB (`ctk-cga4`), start from the floppy 7.2 -> 5.0 s;
  the browser runs on EGA and VGA. Programs open 0.06-0.2 s later from
  the cache and run as fast as before.
- Desktop programs that quit stay in memory (24 KB of code at most, freed
  when needed): opened again in 0.28 s with drawing, 0.31 s when built in
  before, 0.39 s from the file in the cache.
- Kernel: `fmemkeep`, kept memory a process can do without, freed by the
  kernel when another allocation needs it (after the text cache). The
  desktop keeps its closed programs' code this way: no limit, and commands
  started from the shell get that memory when they need it.
- Desktop programs sized at run time: one file each for every screen,
  packed with LZSA1, together in `/lib/ctk/any.lib`. Release images
  checked locally: the same desktops fit as before; desktop start from the
  720K floppy 4.6 s (6.6 s in the released 0.2-preview).
- Desktop icons read at start from `/lib/ctk/icons-<screen>.bin` into far
  memory: VGA data 39.5 -> 19.3 KB, About's drawing back on VGA, the
  browser opens there with other programs open; heap 32 KB everywhere.
- Web browser: an icon on the desktop, URLs with a port (kept for the
  page's links), "No network: is ktcp running?" without ktcp.

## 2026-12-01

- Upstream ELKS merged up to `b87112de0` (15 commits). The conflict in
  `elks/fs/exec.c` (upstream `107f1e6b8`: far text of medium model programs
  in its own segment) resolved by taking the upstream design everywhere:
  LZSA1 path, text cache (both segments in one entry) and the low-memory
  exec; see `RESULTS.md`.
- Upstream ELKS merge stopped: 15 new commits up to `b87112de0`;
  `upstream-merge.py` found code conflicts in `elks/fs/exec.c` (upstream
  `107f1e6b8`, far text of medium model programs in its own segment,
  against Alci's LZSA1, text cache and low-memory exec changes on the same
  lines). Aborted, nothing merged; in "Merges to review" of `RESULTS.md`.
- E7b: the boot waits for the network time. `ktcp -b` with a clock older
  than its build keeps its parent until the time is set or every server
  failed (Enter skips, 30 s at most); servers in the order of the `-t`
  list, then DHCP's NTP server or the gateway; each silent server is
  printed. `clock -c` writes a network time to the RTC. QEMU: a silent
  and an answering server, 4.2 s, no date question, RTC written; 86Box XT
  and AT the same. `ktcp` +384 bytes, `clock` +80, kernel unchanged,
  suites 34/34 and benchmarks identical. Test server `tests/ntpsrv.py`.

## 2026-12-04

- `tests/langbench`: C at -O2 and -Os, a peephole pass (`peep.py`), C
  written for the 8088 and assembly, timed on three hot routines with
  matching checksums; results in its README.
- Desktop: `pack` and `icon_bytes` in assembly after a profile of
  `ctk -G` and a three-way trial (C, C for the 8088, assembly): menu
  660 to 495 ms, whole screen 430 to 400 ms, run -6.2%, +6 bytes, the
  screen identical. In "Desktop hot spots" of `RESULTS.md`.
- Opening Alci Write measured: reading `wp.prg` through the BIOS floppy
  driver is most of it (about 24 ms a KB), packing saves in proportion
  (greedy packer here: 5550 to 4980 ms); a closed Alci Write is never kept
  (53 KB of code, over the 24 KB limit). In `RESULTS.md`.
- `tools/a88`: a small language for the 8088 (registers as named
  variables, structured control flow, unrolling, jump tables, checks
  against overwritten registers, an 8088 and a 186 build from one
  source), translated to assembly that links with gcc-ia16 programs. On
  the three `tests/langbench` kernels it matches hand-written assembly
  (1.85x, 3.28x, 3.55x against C -Os; assembly 1.83x, 3.27x, 3.52x) with
  half the source lines; 30 translator tests.
- a88 hardened: flow checks along every jump (registers read before set,
  flags, push/pop, ds and es, bp, direction flag, labels); `loop` with
  cx 0 makes no turn; `x += 1` is a real addition; constants in a chain
  are single values (`(A * B)` in brackets); flag tests refused where the
  flags would mislead; `-mauto` (8088 and 186 builds, chosen at run time
  by `a88_init`, as the kernel tells CPUs apart) and `-mmedium`. Tested
  by `test.py` (56), random routines run on MartyPC's 8088 and V20
  against a separate model (`fuzzrun.sh`), the langbench kernels against
  C on random inputs (`rndrun.sh`), and 16 planted mistakes, all found.
- a88 test programs on QEMU (486, Pentium) and 86Box (IBM XT, Toshiba
  T1200, Amstrad PC1512, XT with NEC V20, IBM AT, 386), `tools/a88/emurun.sh`:
  87 runs clean, `-mauto` choosing right on every machine.
- a88 stress tests (`tools/a88`): broken sources (`tfuzz.py`, 10,000
  clean after fixes), routines up to 4700 lines and ten levels deep,
  50 fuzz seeds on 86Box's XT and XT with V20 one at a time and three at
  once beside a disk copy (650 of 650 runs clean), the XT with 320 KB,
  20 planted mistakes. Translator fixes: clean messages for broken
  sources (sources ending early, shifts counted by memory, constant
  tables indexed outside, negative shift counts, macros using
  themselves, wrong operands to `les`, `push`, `swap` and the rest, deep
  nesting); far jumps keep looking for stepping stones after one has
  none nearby. Found in ELKS's ash: every background job keeps some
  heap, so a shell runs out after about 140 of them.
- a88: ports (`in`, `out`) and interrupt procs (every register they may
  change saved, `IRET`, `ds = data` from a word in the code segment).
  Flow checks treat registers, `ds`, `es` and the direction flag as
  unknown on entry. Tested by `test.py` (111), 6 more planted mistakes,
  and random routines raised through `INT` with every register and flag
  random on MartyPC, 86Box (XT, XT with V20, T1200, PC1512, AT, 386) and
  QEMU: all clean.
- a88, from the ColecoVision emulator's requests (1 to 8): subs with
  contracts (in, out, clobbers, ds, es) and `call`, by name, through a
  register or memory (with a contract or `like`), far, and far as an
  interrupt; entry routines leaving by `goto far` or an indirect `goto`;
  `goto far` from an interrupt proc to the old handler; `extern cs`
  (`ss`, `es`) and `data` with values, in `ds` or `cs`; `mul`, `imul`,
  `div`, `idiv`; `adc` and `sbb`; `cmps` and `scas` with `repe` and
  `repne`; no frame on `bp` in procs without arguments. Code made for
  sources without these is unchanged. Tested: `test.py` (219), 19 more
  planted mistakes (45, all found), random routines with all of these on
  MartyPC and 86Box (XT, XT with V20), 6,000 more broken sources.
- a88, the emulator's requests 9 to 12 and 17: `int n` with a contract;
  `pushf`, `popf`, `hlt`, `iret` (in entry routines); `asm` with
  `reads(...)` and `writes(...)`, checked around it and saved by
  interrupt procs only as declared; `stack(seg, top)` for an interrupt
  proc's own stack (ss and sp kept in the code segment, loaded and given
  back one right after the other); `-mflat`, one segment, a table of
  entries at offsets 3k, far procs setting ds, assembled without
  --32-segelf (flat.ld, flatmod.py). Tested with test.py (260), 12 more
  planted mistakes (57, all found), fuzz.py with all of them (FZFLAT=1
  for flat modules), on MartyPC, 86Box (XT to 386) and QEMU. t86.py no
  longer fails when 86Box closes before answering its last quit.
- a88, the emulator's requests 13 to 16, 18 and 19: a constant odd
  index on a table of words is refused (t.w[k] for the k-th word, byte
  or word in front for a meant offset); rep with a segment prefix in asm
  is refused; a write of ss must be followed by a write of sp; the
  interrupt flag is followed (no return with interrupts disabled;
  pushf/popf restore it); -l writes a listing with bytes, estimated 8088
  cycles and the a88 line of each instruction; the test scripts take
  their places from the environment (ALCI_ROOT, ELKS_TREE, MARTYPC,
  MPC_DIR, B86, R86, AS). Request 20 (a bench on Unicorn) is not done:
  the Unicorn library cannot be installed here. Tested: test.py (288),
  7 more planted mistakes (64, all found), fuzz.py with cli and t.w[k]
  on MartyPC and 86Box.


## 2026-12-08

- Alci Write, the text in pieces (`alci/docs/wp.md` 3t), P1 to P4: the
  engine works in a window on the document, its places 16-bit; places
  that outlive the window (pages, undo, search, printing) are the
  document's; the window moves before a key, when the cursor goes far,
  and along walks through the document; blocks away from it go to a work
  file in `/tmp` when far memory runs short (a block read back and not
  changed is not written again), so a document larger than the memory
  opens (up to 384 KB from a file). `wp.prg` code 56,508 bytes before,
  61,433 after (32-bit places with the window would have cost 5 KB
  more); near data as before. On the 86Box XT a letter 82 -> 81 ms,
  Enter 198 -> 195, opening 4.18 -> 4.43 s; a 100 KB text opened, typed
  in and saved as before or faster (saving 37.9 -> 34.7 s), a 300 KB one
  in 136 s and saved in 131 s at 640 KB, the files saved equal byte for
  byte to those of `tools/wptest` doing the same keys on the PC.
- `tools/wptest`: long texts in small windows, text memory short, the
  RTF and PDF through the window compared byte for byte, the document
  after every key compared with all of it in memory; `WPBWIN`/`WPBWOUT`
  do `ctk -Bw`'s keys on a file. Older faults found and fixed: a font set
  given away while a decimal tab measured its word; replace all leaving
  an old selection drawn; undo after a change of more than 4096 bytes
  going round its log for ever (the desktop hung); a ruler change out of
  memory leaving the view stale. Three more found, not yet fixed (wp.md
  3t, still open).
- `ctk -Bw <file>` in a test build of the desktop (`-DWPBENCH_FILE`; the
  release build is unchanged); `t86.py` leaves the screen in
  `/tmp/t86-timeout.png` on a timeout.
- Release images rebuilt: the 256 KB kernel unchanged (76,541 bytes, at
  its ceiling); disk 1 of the 720K set unchanged (52 KB free); disk 2
  21 -> 18 KB free, disk 3 34 -> 30 KB, 1.2M 23 -> 17 KB, 1.44M 19 -> 14 KB.
- Alci Write compared with os8088's three word processors (WORD, SCRIBE,
  CWORD) on the 86Box XT: functions, screen controls, file exchange and
  times taken on the screen (`docs/wp-os8088.md`, scripts in
  `tests/wpcmp/`). Found in Alci Write, there before the text in pieces:
  the second page down moves a line a second and leaves the last line
  drawn many times; End, letters in the first paragraph, Enter and
  Backspace at the start take 0.7 to 7 s (`ctk -Bw` does not reach these
  cases). WORD and SCRIBE show the names of Alci Write's RTF font table as
  text; os8088's `.DOC` is not read. Next steps in that order in `wp.md`
  3u and `TASKS.md` D8.

## 2026-12-09

- Alci Write: copies of lines left on the screen after a scroll fixed
  (cells waiting to be drawn when the screen's pixels moved;
  `ctk_gfx_scroll_px` draws them first); page down and up drawn once from
  the new top; Enter and joined lines move the pixels of the lines below
  instead of drawing them again. On the 86Box XT: Enter 4.6 -> 0.5 s, at
  the start 6.3 -> 1.7 s, End 4.7 s -> 64 ms, page down 11 -> 6.7 s (a
  whole view drawn: the next step). `tools/wptest` checks a model of the
  screen against the canvas after every key (`WPSCR`) and takes keys on a
  file (`WPKEYS`). (`docs/wp.md` 3v.)
- RTF written with `{\*\generator Alci Write;}` and the font table
  without `\falt` groups, which os8088's WORD and SCRIBE took for the
  table's end; Alci Write's own files read back by font number.
- Alci Write in the wide view without `.wp2` files (the floppies): the
  narrow letters doubled once into a strip, so letters go through the
  assembly path; page up lays out each paragraph above once. On the
  86Box XT: page down 6.7 -> 2.8 s, page up 7.7 -> 3.9 s, a letter at a
  paragraph's start 1.2 -> 0.4 s, Enter there 1.7 -> 1.2 s. A profiler
  from outside: 86Box `regs` sampled, `MKMOD_SYMS=1` writes a module's
  symbols (`lib/<name>.prg.sym`). (`docs/wp.md` 3w.)
- Alci Write makes the next page while the desktop waits (0.7 s after
  the last key, a line every idle call, stopped by a key): page down on
  the 86Box XT 2.8 s -> 0.25 s, as os8088's WORD (0.7 s). The desktop
  exports `ctk_arch_keyavail` and does not wait in `select` when a key
  was read. The loader decodes a program's packed code near 64 KB from a
  segment of its own and its data and fixes in far memory. `wp.prg` is
  at the code limit of one segment (65,372 bytes): the page above made
  ahead and further features need it split. (`docs/wp.md` 3x.)

## 2026-12-10

- Programs of the desktop can have a second code segment: functions
  declared far (gcc-ia16's `far_section`) go to `.fartext`, linked and
  fixed by `tools/mkmod.py` (fixes of the two segments) and loaded by
  the loader into a segment of their own. Alci Write's seldom used parts
  (files, preview, PDF, search, dialogs) moved there: near code 65,372
  -> 50,274 bytes. With the room the page above is made ahead too: page
  up on the 86Box XT 3.3 s -> 0.12 s. (`docs/wp.md` 3y.)
- Alci Write: scroll bars on the right of the text and below it (arrows,
  track, thumb dragged), through keys no keyboard sends so that the usual
  path after a key runs. A click in the text no longer types an Enter
  (CTK's activation of the canvas on the button's release was taken for
  Enter). (`docs/wp.md` 3z.)
- Alci Write: a page key takes a page half made (keys 2 s apart: 3.7 s
  -> 2.2 s); lines that only moved after an edit are taken from what
  measuring found before instead of measured again (Enter 544 -> 304 ms,
  Backspace 1.4 -> 0.9 s in the middle of the 25 KB text on the XT).
  (`docs/wp.md` 3za.)
- Alci Write: letters drawn with less work per pixel row (the row's
  address moved on instead of multiplied; doubled letters from a byte's
  start): Enter 304 -> 224 ms, Backspace 924 -> 844 ms on the XT.
- Alci Write: a letter's rows drawn in one assembly block; the button
  bar's words a byte at a time (page down with keys close 2.0 -> 1.5 s,
  first letter typed 364 -> 204 ms on the XT).
- Alci Write: lines that only moved are moved in video memory and each run
  of lines drawn is shown at once (desktop: `ctk_gfx_bitmap_now`); first
  change on the screen after a Backspace 744 -> 344 ms on the XT.
- 720K set: disk 2 Desktop (the desktops for the other screens, Alci
  Write and its fonts), disk 3 Tools (every program of the 1.44M image
  not on disk 1). The build had moved the last two small programs off
  disk 2 as Alci Write grew; the layout is now fixed by the build, which
  stops when the programs do not fit on disk 3 instead of moving them by
  size. Disk names and every reference updated (`docs/disks.md` section
  10, README of the extra disks, release notes, tasks). Disk 1 unchanged.
- Alci Write: the lines an edit changes made from their rows' pixels,
  moved along, instead of drawn again (normal and wide view, plain
  formatting); letters drawn without their blank rows, narrow letters by
  a shorter assembly loop; widths from a table; pages made ahead give
  way to a key at once. On the XT: letters at the start of the text 364
  -> 224 ms, page down with keys close 1.5 -> 1.0 s, page up 2.8 -> 1.9 s.
  (`docs/wp.md` 3zb.)
- Alci Write, two old faults found by longer random runs: the view's top
  line left at the text's end after the last new line was taken out (a
  line too many after the next move up); and where a justified line's
  widened spaces end was not moved with the text after a letter or an
  Enter above it, so a line taken from before put its last letters a
  few pixels off.
- Alci Write: the button bar draws only the name and page when its
  buttons stay as they were (first letter in the middle 204 -> 144 ms on
  the XT); the widths walk of a moved line in assembly.
- Alci Write: pages show line by line as they are drawn (a page half
  made, or drawn whole): page down with keys close, first change on the
  XT 1,004 -> 84 ms; page up 1,944 -> 1,004 ms. Letters up to two bytes
  wide by the short assembly loop.
- Alci Write, speed (2026-12-12): lines measured over runs of plain
  letters in assembly; a page drawn whole shows each line as soon as it
  is measured; plain letters drawn straight from the line loop with a
  near table of the font in use; the CGA canvas copied two bytes at a
  time; paragraph starts found backwards with the string instruction;
  lines after a new line typed or taken out moved by bits too. On the
  XT, 25 KB text: page up again 1,500 -> 800 ms, page up with nothing
  made 2,284 -> 1,584 ms (first change 1,004 -> 444), page down again
  1,284 -> 1,048 ms, Backspace in the middle 800 -> 664 ms.
- Alci Write: letters typed while the screen was being drawn are taken
  together and drawn once (geoWrite's way, a Backspace among them takes
  one back; the desktop gets `ctk_arch_peekkey`). On the XT, 16 letters
  typed at the start of the 25 KB text: 7 a second, the screen done 1.06
  -> 0.36 s after the last key; 12 a second, 2.16 -> 1.06 s.
- Alci Write: the cursor's line first after an edit, and the lines left
  for later when a key comes (The Craft of Text Editing, ch. 7), tried on
  the XT and not kept: no gain typing fast, single keys 20 to 70 ms
  slower (asking the keyboard is a system call; lines left for later
  lose the shift by pixels). `alci/docs/wp.md` 3zd.
- Alci Write: the plain letters of a line drawn by one loop of assembly
  after the first (as the text routines of GEOS and Windows do), the
  rows' places of a font worked out once. XT, 25 KB text: page down
  1,060 -> 776 ms, page up 1,584 -> 1,332 ms (again: 780 -> 560 ms).
  `alci/docs/wp.md` 3zd.
- Alci Write: the lines left for a key tried again with the keyboard asked
  every 40 ms by the kernel's ticks read in memory: no gain typing fast,
  Enter at the start 40-56 ms slower; not kept. `alci/docs/wp.md` 3zd.
- Alci Write: the line sum without multiplications (1 ms a line on the
  8088) and lines moved down a word at a time. XT: Enter at the start
  696 -> 664 ms, Backspace at the start 820 -> 784 ms. `alci/docs/wp.md`
  3zd.
- Alci Write: lines that only moved are moved in the canvas and copied to
  the screen at once (no move in CGA video memory). XT: Backspace in the
  middle 684 -> 584 ms. Words carried to the next line taken as pixels
  from the old lines: tried, slower on the XT, not kept. `alci/docs/wp.md`
  3zd.
- Alci Write: letters up to 32 pixels wide drawn by the fast paths (in the
  wide view many were past 16 and fell back to the slow way), and a page
  made ahead swaps only the lines in use of the line tables. XT: page up
  1,332 -> 1,248 ms, Enter at the start 668 -> 632 ms, Backspace at the
  start 780 -> 748 ms. `alci/docs/wp.md` 3zd.
- Alci Write: a line's drawing stops at the view's right edge (in the wide
  view the letters past it went the slow way one by one), cut letters and
  lines cut by the view's top or bottom drawn by the fast path. XT: page
  down again 728 -> 384 ms, page up 1,252 -> 984 ms, Backspace at the
  start 748 -> 548 ms. `alci/docs/wp.md` 3zd.
- Alci Write: lines rewrapped by a typed letter drawn again, no longer
  shifted (quicker now). XT: third letter at the start 316 -> 264 ms.
  `alci/docs/wp.md` 3zd.
- Alci Write: the canvas sent by exact pixel rows and only as far as the
  ink goes, tried and not kept (a page sent three quarters of its bytes,
  little gained). `alci/docs/wp.md` 3zd.
- Alci Write: a page up starts from the top the page down left, checked
  by counting its lines (tests compare every one with the long walk).
  XT: page up again 300-368 -> 232 ms. `alci/docs/wp.md` 3zd.
- Desktop (CGA): the canvas copied to the screen eight words a turn of the
  loop (a LOOP is a third of a word's cost on the 8088). XT: page up
  936-948 -> 916-920 ms, Backspace at the start 552 -> 532 ms.
- Alci Write: where the four keys still slower than os8088 WORD spend their
  time, what os8088, Microsoft's text output and BitBlt and GEM did on the
  same class of machine, and six steps in order (row-major run composer
  first). `alci/docs/wp.md` 3ze.
- Alci Write: the steps of 3ze tried on the XT. Letters' rows copied once
  into a table and drawn by an unrolled list (a row loop over the run, as
  os8088's, was slower with proportional letters); a page drawn whole
  without wiping the canvas first; a page up back to a kept top takes its
  page from it; lines found kept for page keys; a paragraph's start found
  a block at a time after an edit; each line of a page sent by its own
  pixel rows (desktop: `ctk_gfx_bitmap_px`); the pages made ahead copy
  only the view's lines; `memcpy` and `memcmp` of the program's own
  (`mkmod.py`: a module may define a name the desktop exports). XT, 25 KB
  text: page down again 364 -> 216 ms, page up with nothing made 916 ->
  700 (first change 284 -> 104-124), Enter at the start 596 -> 532-552,
  Backspace there 532 -> 496-500. Moving lines CGA to CGA measured: no
  gain. `alci/docs/wp.md` 3zf, 3zg.
- Alci Write: a view moved sideways passes over the letters left of it
  (each went the slow way to draw nothing), and the ruler is drawn by its
  pixels' span, not a point at a time with a division each. XT: End to a
  line's end past the view 1,692 -> 1,152 ms, a letter after it 1,800 ->
  1,248, the narrow view 4,468 -> 4,168. `alci/docs/wp.md` 3zg.
- Alci Write: the page made ahead giving way sooner to a key (its canvas
  wiped by parts, a table copy saved) measured on the XT: no change, not
  kept. `alci/docs/wp.md` 3zg.
- Alci Write: the view moved sideways by its pixels, only the strip that
  comes in drawn: End past the edge 1,152 -> 952 ms on the XT, the first
  change later, and drawing a strip differs from drawing the view (outlined
  letters, pictures, slanted letters at an edge): not kept. Kept: a picture
  cut by the left edge keeps the part of the byte the edge falls in.
  `alci/docs/wp.md` 3zg.
