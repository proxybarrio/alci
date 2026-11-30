**Alci 0.2 preview**: Alci, an experimental branch of [ELKS](https://github.com/ghaerr/elks) (the Linux-like system for 8088 to 386 PCs by Alan Cox, Greg Haerr and the ELKS team) tuned for speed and memory on the slowest machines, now with a graphical desktop.

**This is a preview, tested on emulators only** (QEMU, 86Box with real BIOSes: IBM XT, Toshiba T1200, Amstrad PC1512, IBM AT; MartyPC, cycle-accurate 8088). It has not yet run on real hardware. If you try it, please tell us how it went, even if it just worked, with the **Alci hardware or emulator report** form under [Issues](https://github.com/proxybarrio/alci/issues/new/choose).

`alci-demo-xt-cga.mp4` shows a session on an IBM XT (8088 at 4.77 MHz, colour CGA, 86Box) at real speed from the 720K floppy: boot, shell, then the desktop with the mouse and the keyboard.

## New in 0.2

- **Graphical desktop.** The [Contiki 1.x](https://github.com/adamdunkels/contiki-1.x) CTK desktop, ported to Alci and redrawn: windows with title bars and close boxes, menus, dialogs and icons; a file manager, a text editor, up to three shell windows, a calculator, a web browser and an About box. As in Contiki on the Commodore 64, the programs are read from disk when opened (`/lib/ctk/any.lib`, one file for every screen, with the icons) and their memory is given back when closed; a closed program stays in memory, ready to open again at once, until another program needs that memory. Type `desk` at the shell prompt: it asks the video BIOS which screen there is and starts the matching program (`ctk` for CGA, `ctk-cga4`, `ctk-ega`, `ctk-vga`, `ctk-mcga`, `ctk-herc`, `ctk-tandy`, `ctk-tandy4`, `ctk-att`, `ctk-t1200`, `ctk-ega2` and `ctk-vga2` for monochrome monitors). `DESK=cga4 desk` chooses one by hand. Alt+F4 on the empty desktop, then Quit, goes back to the shell.
- **Mouse and keyboard as on Windows and Xfce.** Microsoft serial mouse on COM1 (`MOUSE_PORT=/dev/ttyS1` for COM2), or the pointer from the keyboard. Alt+Tab (hold Alt to see the open windows), Alt+Esc, Alt+F4, Alt+Space for the window menu (move with the arrow keys), the Windows key or F1 for the main menu. A click on a title bar picks the window up, the next click puts it down.
- **Fast on the 8088.** On the XT a quick Alt+Tab to the full-screen editor takes 0.16 s on CGA and 0.32 s on EGA (1.48 s and 3.42 s with the original CTK drawing); the desktop starts in 5.0 s from the 720K floppy. Boot from the 720K floppy to `login:` takes 37 s on the XT (59 s with ELKS), BIOS memory test included. Measurements against Nano-X and GEM in [`alci/RESULTS.md`](https://github.com/proxybarrio/alci/blob/alci/alci/RESULTS.md#gui-benchmark-task-d2-martypc-2026-11-27).
- **Web browsers.** Contiki's own browser on the desktop, through the ELKS network (`ktcp`): HTTP pages, links, forms, plain text, one screen of page at a time; the page is kept in memory, so Down and Up show the next or the previous screen without loading it again. Accented letters and typographic quotes show as the nearest plain letter. Its home page is [FrogFind](http://frogfind.com/), the web simplified for old computers. `https:` pages open through FrogFind's reader, which fetches them and sends them back simplified over plain HTTP; the address bar still shows the page's own address. The home page and the reader are set in `/etc/www.cfg`, and so is a proxy: `alciproxy.py`, attached to this release, runs on a Windows, Linux or macOS computer (or a server) and sends every page, `https:` included, simplified for an 8088, with pictures: in the desktop's browser each one is a link that opens it, drawn for the screen, in a window of its own (see its README in `alci/proxy/`). On the hard disk image also [ELKSWeb](https://github.com/l00nix/elksweb), a graphical browser with pictures (GIF), colours and proportional fonts, slower on an 8088: `elksweb -video vga` (or `cga`, `ega`). ELKSWeb speaks HTTP only. A comparison on the XT in [`alci/RESULTS.md`](https://github.com/proxybarrio/alci/blob/alci/alci/RESULTS.md).
- **Kernel.** The disk activity wheel no longer draws into a graphics screen (stray pixels on CGA). A process can keep memory it can do without (`fmemkeep`), given to other programs when they need it: the desktop keeps its closed programs this way. ELKS master of 2026-11-25 merged.

## Images

| File | For | Desktop programs on it |
| --- | --- | --- |
| `alci-0.2-preview-fd360.img` | 5.25" 360K drives (PC, XT) | none (no room) |
| `alci-0.2-preview-fd720-disk1.img` | 3.5" 720K drives (XT, Toshiba T1200, laptops) | `desk`, CGA |
| `alci-0.2-preview-fd720-disk2.img` | Second 720K disk, not bootable, see below | every other screen type (T1200, CGA four colours, EGA, VGA, MCGA, Hercules, Tandy, AT&T, monochrome EGA and VGA); the smaller programs of the 1.44M image that are not on disk 1 |
| `alci-0.2-preview-fd720-disk3.img` | Third 720K disk, not bootable | the other programs of the 1.44M image |
| `alci-0.2-preview-fd720-256k.img` | 720K for machines with 256-320 KB of memory: a kernel without networking and FAT; the editor is `kilo` (runs in place of the shell: after Ctrl-Q, log in again); `dos` for DOS disks | none |
| `alci-0.2-preview-fd360-256k.img` | The same for 360K drives (the first PCs and XTs), with `tetris` but without `matrix` | none |
| `alci-0.2-preview-fd1200.img` | 5.25" 1.2M drives (AT) | `desk`, CGA |
| `alci-0.2-preview-fd1440.img` | 3.5" 1.44M drives | `desk`, CGA, VGA |
| `alci-0.2-preview-hd32.img` | Hard disk, CF card, XT-IDE, emulators | `desk` and every screen type; also the ELKSWeb web browser |

When the program for the screen is not found, `desk` starts one the card can also show (EGA on VGA, CGA on the other colour screens). Every bootable floppy keeps free room for `/tmp` and your files (at least 32 KB and 16 files on 720K disk 1, 16 KB on the 1.2M, 12 KB on the 1.44M so that the VGA desktop fits). The desktop programs are packed like the other programs on the disks (LZSA1, decoded as they load): the desktop starts in 5.0 s from the 720K floppy on the XT. The icons are read at start from `/lib/ctk/any.lib` too, as Contiki on the C64 read its programs' descriptions from disk. All images boot the same system on 8088, 8086, V20, 286 and 386 machines. Log in as `root` (no password).

**720K disks 2 and 3.** With two drives: boot disk 1 in A, put disk 2 (or 3) in B, then `mount -o ro /dev/fd1 /mnt` and `. /mnt/setup`; after that `desk` finds the desktop for the screen on disk 2 (and the desktop its programs and icons in `/mnt/lib/ctk`). A 1.44M drive reads these disks too. On a system installed on a hard disk: `sh /mnt/install-hd` copies a disk's programs there. With a single drive, do not swap disks while the system runs: safe disk swapping comes in a later release.

**ELKSWeb** (graphical web browser by l00nix and contributors, GPL), hard disk image only, built from its source at a fixed revision (attached as `elksweb-source-*.tar.gz`). With the network up it needs about 190 KB of free memory in large pieces: start it from a login shell with nothing else running.

## Writing the images

- Linux: `dd if=alci-0.2-preview-fd720-disk1.img of=/dev/sdX bs=512 conv=fsync` (USB floppy drive; for 720K disks use DD media and a drive that supports 720K, `ufiformat -f 720` to format).
- DOS: `rawrite` or similar; Greaseweazle and other flux tools work too.
- Check the files against `SHA256SUMS` first.

## What is different from ELKS

Measured on the same configuration (details in [`alci/RESULTS.md`](https://github.com/proxybarrio/alci/blob/alci/alci/RESULTS.md)): writing to the screen up to about 10 times faster, `ls -l` about 3 times faster, pipes about 3 times faster, program start-up faster on every CPU; programs on floppies are compressed and decoded by the kernel, which leaves about 120 KB free on the 720K disk instead of about 40; unused disk and network driver code is given back to programs at boot; fixes for lost serial characters on the XT, the RTC year after 1999, memory fragmentation on 512 KB ATs, impossible dates in `clock -c`, and the Kilo editor losing the file on a failed save; the graphical desktop above. Everything else, programs included, comes from ELKS.

## Known limits

- Tested on emulators only, at 640 KB. Machines with less memory, unusual video cards or floppy controllers are exactly what we want reports about.
- The desktop itself is about 90 KB of code and data, with 32 KB of it for the open programs' data; on a 640 KB XT with CGA about 220 KB stay free with it running. On CGA the windows behind keep a copy of up to 32 KB each in that free memory.
- `nofat` in `/bootopts` gives back the FAT code at boot (7 KB more memory); DOS disks then cannot be mounted ("No such device"), but the small `dos` program (4 KB, on 720K disk 1) still reads and writes them: `dos ls a:`, `dos get a:FILE.TXT`, `dos put file a:`, `dos rm a:FILE.TXT` (`b:` for the second drive).
- No safe floppy swapping yet (see disks 2 and 3 above).

## Source and licence

GPL version 2, as ELKS. Source: tag `v0.2-preview` of this repository (`alci/scripts/mkrelease.sh` builds these images). The desktop: Contiki 1.x, BSD 3-clause, Copyright (c) 2002-2004 Adam Dunkels, downloaded at a fixed revision by `make -C alci/contiki fetch` and changed as described in [`alci/contiki/README.md`](https://github.com/proxybarrio/alci/blob/alci/alci/contiki/README.md), which also lists the licences of its fonts and mouse code. ELKSWeb: GPL version 2 or later, source attached as `elksweb-source-*.tar.gz` and at [l00nix/elksweb](https://github.com/l00nix/elksweb). The plan behind each change: [`alci/STRATEGY.md`](https://github.com/proxybarrio/alci/blob/alci/alci/STRATEGY.md), [`alci/TASKS.md`](https://github.com/proxybarrio/alci/blob/alci/alci/TASKS.md).
