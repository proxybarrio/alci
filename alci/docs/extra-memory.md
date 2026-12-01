# Memory beyond 640 KB (task B3)

Study and first implementation, 2026-12-01. Measurements on 86Box with
the release hard disk and 720K floppy images.

## 1. The two kinds

**Extended memory (XMS).** Memory above 1 MB, on a 286 or later. A real
mode kernel reaches it through a copy: unreal mode on a 386 or later,
LOADALL on a 286, the BIOS (INT 15h) as a fallback. ELKS already had this
code (`CONFIG_FS_XMS`), off in Alci until B2 step 5.

**Expanded memory (EMS).** A memory board that shows 16 KB pages of its
memory through a 64 KB window (the frame) above 640 KB, usually at E000 or
D000. A page is chosen by writing its number to a port of the board. It
works on any CPU, the 8088 included: on an XT it is the only way to have
more than 640 KB.

Under DOS every EMS board came with its own driver (EMM.SYS and similar),
which offered the LIM standard (INT 67h) to programs. Alci boots from its
own boot sector, so those drivers are never loaded: the kernel needs a
small driver of its own for each family of boards. Only the port writes
differ; everything above (cache, kept programs, RAM disk) is shared.

| Boards | Status |
|---|---|
| Lo-tech EMS (sold today), PicoMEM (emulates it) | done (section 3) |
| Intel Above Board, AST RAMpage, Everex RAM 3000 (EV-159) | done (section 3d), only with `ems=above,<port>` |
| Other 1980s boards (Quadram, Tecmar, ...) | to do, if their port layout differs |
| EMS in 286 chipsets (NEAT, Headland, C&T) | to do; on those machines XMS is also there and already used |
| 386 and later | not needed: EMS there was made by EMM386 from extended memory, which Alci uses directly |

## 2. What extra memory can give, by gain

1. **Disk cache** (done, B2 step 5 for XMS, section 3 for EMS). Up to
   256 KB of buffers instead of 64 KB, and the 43 KB of main memory the
   buffers used go back to programs.
2. **Kept program texts.** Alci keeps the code of exited programs in free
   main memory and reuses it at the next start. In extra memory many more
   could be kept: `ls`, `vi`, `sh` started again without touching the
   floppy. Largest remaining gain on floppy machines.
3. **RAM disk for `/tmp`.** Temporary files and pipes of builds without
   floppy writes. ELKS has an XMS RAM disk (`CONFIG_FS_XMS_RAMDISK`); with
   the EMS layer of section 3 it would work on EMS too.
4. **Program code run from the frame.** Possible on EMS (the code is mapped
   into the frame), complex: last.

## 3. Done: EMS on Lo-tech boards, seen as XMS

The EMS board is presented to the rest of the kernel as XMS: the same
linear addresses from 1 MB up. The XMS copy functions turn an address into
a page number and an offset in the frame, map the page and copy. So the
XMS buffer code, the floppy track cache and the hard disk driver work on
EMS unchanged.

- Detection at boot when there is no extended memory: port 260h, frame
  E000 then D000. Every page gets a signature written from the last page
  down, then the pages are read back from the first: the board size is the
  number of pages that keep their own signature (aliases and missing pages
  fail). Fewer than 4 pages is not EMS.
- `/bootopts`: `ems=off`, `ems=<port>`, `ems=<port>,<frame segment>` (hex).
- Slots: a copy uses frame slots 0 and 1; a copy at interrupt time uses 2
  and 3, so it never moves a page under one in progress.
- A disk transfer to or from an EMS buffer goes straight to its page in the
  frame, not through the DMA bounce buffer and a copy.
- Kernel: about 1 KB more than XMS alone (1.5 KB of resident copy code in
  `xms.c` for both).

**Buffer lookup.** With 256 buffers the cache got slower on the 8088: a
missed block was searched through the whole list, about 2 ms each. The
buffers are now found through a hash of device and block (64 chains). It
also speeds up the machines without extra memory.

Measured on the 86Box XT (8088, 640 KB) with a Lo-tech board of 2 MB,
hard disk, cold commands (`bc`, `grep`, `ls -l /bin`, `bc` again,
`cat /bin/sh /bin/vi`, `test_libc`), seconds:

| Kernel | Times |
|---|---|
| before (list lookup, no EMS) | 1.11 0.76 10.17 0.55 3.24 11.89 |
| EMS, list lookup | 1.24 0.85 10.39 0.59 4.18 12.60 |
| hash, no EMS | 0.96 0.73 10.09 0.54 2.97 11.64 |
| hash, EMS | 0.97 0.75 10.19 0.54 3.04 11.73 |

720K floppy, write suite of `cache.md` section 7:

| Command | before | hash, no EMS | hash, EMS |
|---|---|---|---|
| `cp /bin/sh /tmp/a` | 9.71 | 9.32 | 7.72 |
| `cp /etc/termcap /tmp/t` | 3.42 | 3.02 | 1.63 |
| five small files | 3.42 | 3.22 | 3.42 |
| `cat /tmp/a` | 4.52 | 4.11 | 1.18 |
| `ls -l /bin` | 8.31 | 8.11 | 6.31 |
| `cat /bin/*` | 57.53 | 55.72 | 54.60 |

Main memory free at the prompt: 330 KB without EMS, 394 KB with it.
Kernel heap: 9 KB free with 256 buffer heads (13 KB with 64).

Tests: `functional.txt` 34/34 on the XT without EMS, with 2 MB at E000,
on the 286 with 2 MB of XMS and on the 386 with 4 MB; `functional-fd.txt`
34/34 on the XT with EMS; files written on the floppy with EMS identical
on the host, `mfsck` clean. 512 KB at E000 and 1 MB at D000 are detected.
On the hard disk test machine D000 holds the XT-IDE ROM, so the board must
be at E000 there, as on a real machine.

## 3b. Measured and set aside: kept program texts in extra memory

Before writing it, the gain was measured on the 86Box XT, 720K floppy,
2 MB EMS (seconds to start the program):

| `ls /bin` | time |
|---|---|
| first start, read from the floppy | 3.57 |
| started again at once (text kept in main memory) | 1.54 |
| started after five other programs (text no longer kept, blocks in the cache) | 1.71 |

The disk cache, 256 KB in EMS, already gives almost all of it. Keeping the
texts in extra memory would save only the reread from the cache and the
decompression, 0.1 to 0.2 s per start, for about 200 lines of kernel. Set
aside.

## 3c. Done: /tmp in extra memory for write-protected disks

ELKS's XMS RAM disk (`/dev/ssd`, `CONFIG_FS_XMS_RAMDISK`) is now built in;
through the EMS layer of section 3 it works on the 8088 too. When the boot
disk is write-protected (`docs/disks.md` section 11), `rc.sys` puts `/tmp`
on `/dev/ssd` (256 KB) when there is extended or expanded memory, and on
the main-memory RAM disk (64 or 24 KB) otherwise. On the XT with 2 MB EMS:
380 KB of main memory free with `/tmp` mounted, 252 KB without EMS.
Kernel cost: 1.2 KB.

## 3d. Done: boards of the Above Board kind

Intel Above Board, AST RAMpage! and Everex RAM 3000 share one register
layout: four mapping registers, one per 16 KB slot of the frame, at the
board's port + n * 4000h (for 258h: 258h, 4258h, 8258h, C258h), with the
page number in bits 0-6 and bit 7 set to enable the slot (128 pages,
2 MB per board). Sources: the Everex EV-159 manual (appendix A3.3, mapping
registers 02X8, 42X8, 82X8, C2X8), the Compaq CEMM patent (US 4,926,322:
four mapping registers per board, bit 7 enables, Above Board and RAMpage
named), the I/O base choices of Intel's EMM.SYS and of NEAT chipsets (208h
to 2E8h), and 86Box, which emulates the three boards with this layout. No
original register sheet of Intel or AST was found.

They are never probed: their ports include 2E8h, COM4 on many machines,
and an XT card that decodes 10 address bits would also answer to C258h.
`ems=above,<port>` in `/bootopts` (for example `ems=above,258`) selects
them; the frame is then found as for the Lo-tech board (E000, D000), or
given: `ems=above,258,d000`. The rest (cache, `/dev/ssd`, direct disk
transfers) is the code of section 3.

Tested on the 86Box XT with each of the three boards, 2 MB: 2048 KB
detected, `functional-fd.txt` 34/34, files written on the floppy identical
on the host, write suite as with the Lo-tech board (`cp /bin/sh` 7.51 s
against 7.72). Without a board, `ems=above,258` finds nothing and the
system starts as usual. Kernel: about 160 bytes more, in the area freed
when there is no extra memory. Real boards still to be tried.

## 4. Cost where the memory is absent

Resident on every machine with the release kernel: the XMS/EMS copy code
(1.5 KB), the 32-bit buffer addresses and the hash (about 4 KB in all
against the kernel before B2 step 5); detection runs once and is freed
with the init code. The 256 KB floppy kernel is built without XMS and EMS.

The two ways out, as decided in `STRATEGY.md`:
- free the copy code at boot when neither kind is found (needs the copy
  functions moved to far code that can be released, as A0 and A5 do);
- kernels per machine class, where a class gains.

Recommendation: the first, after F1 (CPU detection), when the boot code
knows the machine class in one place.

**Done (2026-12-01).** The XMS and EMS copy work (EMS page mapping, the
INT 15h/LOADALL moves, the dispatch by kind) is now in its own far area,
`.fartext.drv.xms`, given back at boot like the drivers of absent network
cards when neither kind of memory is found. Small near entry points stay
(`xms_fmemcpyw`, `xms_fmemcpyb`, `xms_fmemset`): for ordinary memory they
call the plain copy at once. Freed: 1456 bytes; net, against the kernel
before the change, about 0.9 KB more main memory on a machine without
extra memory. What stays resident: the 32-bit buffer addresses, the hash
and the `/dev/ssd` driver (its file operations are near pointers, so it
cannot move to a far area without a larger change).

## 5. Next

1. A test on a real Above Board or RAMpage.

Test tools: `EMSKB=<kb>` (and `EMSFRAME=E0000|D0000`) adds a Lo-tech EMS
board at port 260h to the 86Box machine of `t86.py` and `st86.py`.
