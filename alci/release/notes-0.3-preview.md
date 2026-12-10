**Alci 0.3 preview**: Alci, an experimental branch of [ELKS](https://github.com/ghaerr/elks) (the Linux-like system for 8088 to 386 PCs by Alan Cox, Greg Haerr and the ELKS team) tuned for speed and memory on the slowest machines, with a graphical desktop and now a word processor.

**This is a preview, tested on emulators only** (QEMU; 86Box with real BIOSes: IBM XT, Toshiba T1200, Amstrad PC1512, IBM AT; MartyPC, cycle-accurate 8088). It has not yet run on real hardware. If you try it, please tell us how it went, even if it just worked, with the **Alci hardware or emulator report** form under [Issues](https://github.com/proxybarrio/alci/issues/new/choose).

## New in 0.3

- **Alci Write, a word processor.** Modelled on geoWrite for the Commodore 64 and GeoWrite for PC/GEOS: proportional fonts in several sizes (bold, italic, underline, outline, superscript, subscript), rulers with margins, alignment (left, centred, right, justified), line spacing and tab stops (decimal tabs too); selection with the keyboard and the mouse, cut, copy and paste (one clipboard for the whole desktop); pages with page breaks, a header and a footer with page number, date and time, a title page and a first page number; search and replace; undo and redo (Ctrl-Z, Ctrl-Y); pictures in the text (PNG, BMP, PBM/PGM/PPM, reduced to fit and dithered to black and white); a page preview and print to PDF. Files: its own RTF (read and written, opened by Word and LibreOffice with their headers and pictures), Word's `.docx` read, plain text. Fonts: from FreeGEOS (Apache 2.0) and Alci Sans, Serif and Mono, drawn from the Liberation fonts (SIL OFL 1.1); without the font files it writes with the desktop's own font. It runs on every screen type; on the IBM XT (8088 at 4.77 MHz, CGA) a letter takes about 60 ms to reach the screen.
- **One bar at the bottom.** As on Windows 95 and Xfce: the raised "Alci" button opens the programs' menu, a button for each open window brings it to the front, then the clock and the Desktop menu. Menus open upwards over the bar, and windows take the row of the old status line. `ctk -T` (or `CTK_TOPBAR` in the environment) keeps the old layout, with Contiki's menu bar at the top.
- **Programs open faster.** The desktop skips the empty parts of a window when it draws it and loads programs straight into the memory they run in: Alci Write opens in 3.6 s from the hard disk on the XT (5.1 s before).
- **Icons.** Alci Write has its own icon (a typewriter, a sheet and a fountain pen) in every screen set.

## Images

| File | For | Desktop programs on it |
| --- | --- | --- |
| `alci-0.3-preview-fd360.img` | 5.25" 360K drives (PC, XT) | none (no room) |
| `alci-0.3-preview-fd720-disk1.img` | 3.5" 720K drives (XT, Toshiba T1200, laptops) | `desk`, CGA; Alci Write comes with disk 2 |
| `alci-0.3-preview-fd720-disk2.img` | Second 720K disk, Desktop, not bootable, see below | every other screen type (T1200, CGA four colours, EGA, VGA, MCGA, Hercules, Tandy, AT&T, monochrome EGA and VGA), Alci Write with Alci Sans and Alci Serif |
| `alci-0.3-preview-fd720-disk3.img` | Third 720K disk, Tools, not bootable | none: the programs of the 1.44M image that are not on disk 1 |
| `alci-0.3-preview-fd720-256k.img` | 720K for machines with 256-320 KB of memory: a kernel without networking and FAT; the editor is `kilo` (runs in place of the shell: after Ctrl-Q, log in again); `dos` for DOS disks | none |
| `alci-0.3-preview-fd360-256k.img` | The same for 360K drives (the first PCs and XTs), with `tetris` but without `matrix` | none |
| `alci-0.3-preview-fd1200.img` | 5.25" 1.2M drives (AT) | `desk`, CGA |
| `alci-0.3-preview-fd1440.img` | 3.5" 1.44M drives | `desk`, CGA, VGA |
| `alci-0.3-preview-hd32.img` | Hard disk, CF card, XT-IDE, emulators | `desk` and every screen type, Alci Write with all its fonts; also the ELKSWeb web browser |

When the program for the screen is not found, `desk` starts one the card can also show (EGA on VGA, CGA on the other colour screens). Every bootable floppy keeps free room for `/tmp` and your files (at least 20 KB and 16 files on 720K disk 1, 16 KB on the 1.2M, 12 KB on the 1.44M so that the VGA desktop fits). The desktop programs are packed like the other programs on the disks (LZSA1, decoded as they load): the desktop starts in 5.0 s from the 720K floppy on the XT. The icons are read at start from `/lib/ctk/any.lib` too, as Contiki on the C64 read its programs' descriptions from disk. All images boot the same system on 8088, 8086, V20, 286 and 386 machines. Log in as `root` (no password).

**720K disks 2 and 3.** With two drives: boot disk 1 in A, put disk 2 (or 3) in B, then `mount -o ro /dev/fd1 /mnt` and `. /mnt/setup`; after that `desk` finds the desktop for the screen on disk 2, and every desktop takes its programs and icons from `/mnt/lib/ctk`, Alci Write included. A 1.44M drive reads these disks too. On a system installed on a hard disk: `sh /mnt/install-hd` copies a disk's programs there (disk 2 also brings Alci Write and the other desktops). With a single drive, do not swap disks while the system runs: safe disk swapping comes in a later release.

**ELKSWeb** (graphical web browser by l00nix and contributors, GPL), hard disk image only, built from its source at a fixed revision (attached as `elksweb-source-*.tar.gz`). With the network up it needs about 190 KB of free memory in large pieces: start it from a login shell with nothing else running.

## Writing the images

- Linux: `dd if=alci-0.3-preview-fd720-disk1.img of=/dev/sdX bs=512 conv=fsync` (USB floppy drive; for 720K disks use DD media and a drive that supports 720K, `ufiformat -f 720` to format).
- DOS: `rawrite` or similar; Greaseweazle and other flux tools work too.
- Check the files against `SHA256SUMS` first.

## What is different from ELKS

Measured on the same configuration (details in [`alci/RESULTS.md`](https://github.com/proxybarrio/alci/blob/alci/alci/RESULTS.md)): writing to the screen up to about 10 times faster, `ls -l` about 3 times faster, pipes about 3 times faster, program start-up faster on every CPU; programs on floppies are compressed and decoded by the kernel, which leaves about 120 KB free on the 720K disk instead of about 40; unused disk and network driver code is given back to programs at boot; fixes for lost serial characters on the XT, the RTC year after 1999, memory fragmentation on 512 KB ATs, impossible dates in `clock -c`, and the Kilo editor losing the file on a failed save; the graphical desktop above. Everything else, programs included, comes from ELKS.

## Known limits

- Tested on emulators only, at 640 KB. Machines with less memory, unusual video cards or floppy controllers are exactly what we want reports about.
- The desktop itself is about 90 KB of code and data, with 32 KB of it for the open programs' data; on a 640 KB XT with CGA about 220 KB stay free with it running. On CGA the windows behind keep a copy of up to 32 KB each in that free memory.
- `nofat` in `/bootopts` gives back the FAT code at boot (7 KB more memory); DOS disks then cannot be mounted ("No such device"), but the small `dos` program (4 KB, on 720K disk 1) still reads and writes them: `dos ls a:`, `dos get a:FILE.TXT`, `dos put file a:`, `dos rm a:FILE.TXT` (`b:` for the second drive).
- No safe floppy swapping yet (see disks 2 and 3 above).
- On the 720K set Alci Write comes with disk 2 (set up in drive B as above), with Alci Sans and Alci Serif; all its fonts are on the hard disk image. On the 1.2M and 1.44M floppies it writes with the desktop's own font.
- To make room for the desktop and Alci Write, the 1.2M and 1.44M images leave out four games (`ttyclock`, `invaders`, `sl`, `ttypong`); they are on 720K disk 3 and the hard disk image.

## Source and licence

GPL version 2, as ELKS. Source: tag `v0.3-preview` of this repository (`alci/scripts/mkrelease.sh` builds these images). The desktop: Contiki 1.x, BSD 3-clause, Copyright (c) 2002-2004 Adam Dunkels, downloaded at a fixed revision by `make -C alci/contiki fetch` and changed as described in [`alci/contiki/README.md`](https://github.com/proxybarrio/alci/blob/alci/alci/contiki/README.md), which also lists the licences of its fonts and mouse code. ELKSWeb: GPL version 2 or later, source attached as `elksweb-source-*.tar.gz` and at [l00nix/elksweb](https://github.com/l00nix/elksweb). The plan behind each change: [`alci/STRATEGY.md`](https://github.com/proxybarrio/alci/blob/alci/alci/STRATEGY.md), [`alci/TASKS.md`](https://github.com/proxybarrio/alci/blob/alci/alci/TASKS.md).
