# Kernel memory (task B1)

Measured 2026-12-01 on the Alci tree at `f2e523ce` (configuration
`alci/elks.config`), on 86Box with the IBM XT BIOS (8088 4.77 MHz) at
256, 512 and 640 KB, from the 720K floppy and from the 32 MB hard disk
(XT-IDE). Tools: `alci/scripts/kmap.py` (static part, from the linker map
and the objects), `alci/tests/t86.py` with `MEMKB=` (memory size) and
`FDCTRACE=` (floppy controller log), suite `alci/tests/b1-cache.txt`.
Nothing in the kernel was changed for this survey.

## 1. Where the memory goes

Boot line of the kernel: 56560 near code, 35552 far code, 9568 data,
7856 bss. Of the far code, 15.2 KB is boot-only and is given back to
programs after boot (A0), so 19.5 KB stays.

Memory map of a 640 KB XT after boot (from the boot line `Kernel text
330 ftext 10ff init 15df data 19ad end 29ad` and `meminfo`):

| From | To | Size | What |
|---|---|---|---|
| 00000 | 00500 | 1.25 KB | interrupt table and BIOS data |
| 00500 | 00B00 | 1.5 KB | free, used by programs |
| 00B00 | 03300 | 10 KB | floppy DMA buffer and 9 KB track cache |
| 03300 | 10FF0 | 55.2 KB | kernel near code |
| 10FF0 | 15DF0 | 19.5 KB | kernel far code that stays |
| 15DF0 | 19AD0 | 15.2 KB | boot-only far code, freed after boot |
| 19AD0 | 29AD0 | 64 KB (49 KB on 256 KB) | kernel data segment: data, bss, heap |
| 29AD0 | top | rest | programs, block buffers (64 KB), boot cache |

Resident kernel, before any program: about 150 KB on 512 and 640 KB
machines (64 KB data segment) and 135 KB on 256 KB machines (49 KB
data segment), plus the block buffers outside the kernel.

### Kernel data segment

| Part | 640 / 512 KB | 256 KB | Notes |
|---|---|---|---|
| data | 9.3 KB | 9.3 KB | strings and tables included |
| bss | 7.7 KB | 7.7 KB | of which tcpdev buffers 2.5 KB, ttys 0.8 KB, super blocks 0.6 KB |
| heap: tasks | 14.2 KB | 14.2 KB | 16 tasks, about 900 bytes each (kernel stack included) |
| heap: inodes | 8.1 KB | 8.1 KB | 96 inodes, 86 bytes each |
| heap: files | 0.9 KB | 0.9 KB | 64 open files |
| heap: L1 buffers | 8 KB | 4 KB | `cache=`; 4 on machines up to 288 KB |
| heap: buffer heads | 1.25 KB | 0.16 KB | 20 bytes per block buffer |
| heap: tty queues | 1.1 KB | 1.1 KB | |
| heap: segment records | about 0.5 KB | about 0.5 KB | 20 bytes per memory block |
| heap free | 13.3 KB | 3.4 KB | |
| total | 64 KB | 49 KB | heap 48 KB or 32 KB (`heap=`) |

### Outside the kernel

| Part | 640 / 512 KB | 256 KB |
|---|---|---|
| block buffers (L2) | 64 KB | 8 KB (fewer when memory is short, see below) |
| floppy boot cache | 27 KB at the top until the first `getty`, or earlier when a program needs the memory | same |
| main memory for programs (`meminfo` Total) | 489 KB / 361 KB | 120 KB |
| free with only `/bin/sh` running | 325 KB / 197 KB | 31 to 39 KB |

The number of block buffers is already adaptive on Alci: unless `buf=` is
given, buffer_init leaves 128 KB of main memory free, so a 256 KB machine
gets 8 buffers instead of 64.

### Code by area

From `alci/scripts/kmap.py` (bytes; resident = everything except the
boot-only far code):

| Area | near code | far code | far, boot only | data | bss | resident |
|---|---|---|---|---|---|---|
| fs (common) | 13618 | 3781 | 604 | 874 | 919 | 19192 |
| block drivers | 4352 | 8638 | 1902 | 2348 | 1023 | 16361 |
| char drivers | 8876 | 0 | 1257 | 1061 | 3595 | 13532 |
| FAT (msdos) | 4449 | 7173 | 0 | 1374 | 171 | 13167 |
| Minix | 7359 | 0 | 0 | 912 | 2 | 8273 |
| network drivers | 54 | 5564 | 1510 | 1193 | 84 | 6895 |
| kernel | 5813 | 235 | 108 | 360 | 202 | 6610 |
| net (sockets, inet, unix) | 4850 | 0 | 28 | 233 | 38 | 5121 |
| arch kernel | 1998 | 182 | 408 | 304 | 703 | 3187 |
| init | 189 | 131 | 3830 | 1121 | 1101 | 2542 |
| memory manager | 2260 | 0 | 144 | 258 | 8 | 2526 |
| lib, arch lib | 2237 | 0 | 0 | 28 | 8 | 2273 |

Parts that a given machine never uses but keeps resident:

| Part | resident | used when |
|---|---|---|
| both floppy drivers: direct (`directfd`) and BIOS (`bioshd` floppy part) | 6.4 KB and 4.7 KB (BIOS part shared with the hard disk) | only one drives the floppies |
| network cards: WD8003 2.4 KB, 3C509 2.2 KB, NE2000 2.3 KB | 6.9 KB | at most one card |
| FAT filesystem | 13.2 KB | only when a DOS disk is mounted |

## 2. Block buffers: timings

Suite `alci/tests/b1-cache.txt` after a fresh boot, emulated seconds
(86Box XT, 640 KB). Floppy reads and writes counted from the floppy
controller log over the whole suite.

| Step | fd 16 | fd 32 | fd 64 | hd 16 | hd 64 |
|---|---|---|---|---|---|
| boot to prompt | 45.8 | 45.8 | 45.8 | 37.7 | 37.8 |
| `ls -l /bin`, first | 7.23 | 7.23 | 6.82 | 9.95 | 9.99 |
| `ls -l /bin`, second | 4.14 | 3.76 | 3.76 | 9.71 | 9.46 |
| `grep`, first start | 2.78 | 2.62 | 2.65 | 0.77 | 0.72 |
| `grep`, second start | 1.05 | 0.44 | 0.44 | 0.48 | 0.44 |
| `sort`, first / second | 1.36 / 0.44 | 1.32 / 0.44 | 1.30 / 0.44 | 0.65 / 0.44 | 0.63 / 0.44 |
| copy 45 KB file + sync | 19.77 | 17.57 | 16.38 | 3.65 | 3.72 |
| same again | 18.58 | 16.18 | 15.38 | 3.48 | 3.54 |
| read the 45 KB file | 3.84 | 3.84 | 3.85 | 1.58 | 1.67 |
| copy 0.5 KB file + sync (an editor save) | 3.32 | 3.32 | 2.83 | 0.79 | 0.82 |
| remove three files + sync | 3.59 | 2.79 | 2.48 | 1.19 | 1.35 |
| floppy read commands / sectors | 130 / 1019 | 111 / 912 | 100 / 843 | | |
| floppy write commands / sectors | 125 / 220 | 112 / 198 | 107 / 190 | | |

There is no hit counter in the kernel; the floppy reads stand for it:
64 buffers save 23% of the read commands of 16 buffers on this suite.
On the hard disk the buffer count makes no measurable difference: `ls -l
/bin` (150 entries) is bound by the CPU, not the disk.

On 256 KB the same suite cannot run with `/bin/sh` loaded: `ls`
(compressed), `sort` and `cp` stop with "not enough memory" (31 to 39 KB
free), and `grep` runs in the same time as on 640 KB.

## 3. Findings

1. The block buffer count matters little: from 16 to 64 buffers the
   floppy suite gains 0.4 s on a second `ls -l` and 3.4 s (17%) on a
   45 KB copy, nothing on program starts beyond the second `grep`; on the
   hard disk nothing. 48 KB of memory for that is cheap on 640 KB and
   dear on 256 KB, where Alci already keeps only 8.
2. Floppy writes are the slow part, much more than the cache size:
   writes go out about one block at a time (1.8 sectors per controller
   command on average), each waiting for most of a rotation (170 to
   180 ms at 300 rpm). 190 sectors written took 19.5 s, about 5 KB/s,
   against about 15 KB/s for reads (8.4 sectors per command). Writing the dirty
   blocks of a track in one command at sync would shorten the 45 KB copy
   from 16 s to an estimated 5 s. This belongs in the B2 design.
3. On 256 KB the kernel keeps about 135 KB resident, the floppy track
   cache and DMA buffer 10 KB, the buffers 8 KB, and programs get
   about 112 KB; the shell takes 67 KB of it. Candidates to give memory
   back on small machines, by size:
   - FAT code, 13.2 KB, only needed while a DOS disk is mounted (would
     need loading on demand: a large change);
   - tasks, 14.2 KB for 16 (8 tasks would free 7 KB on 256 KB);
   - the network card drivers not detected, up to 4.6 KB, and the floppy
     driver not in use, 4.7 to 6.4 KB, freed after boot as the boot-only
     code already is;
   - inodes, 8.1 KB for 96 (48 would free 4 KB).
4. `ktcp` (the network daemon, a program): 24 KB code, 2.9 KB data,
   20 KB bss, of which three static buffers of about 4.4 KB each
   (`ip.c`, `tcp_output.c`, `tcpdev.c`); the kernel side keeps 2.5 KB
   (`tcpdev` input and output buffers) even without the network running.
5. Not a bug after all (B1c): on 256 KB with `buf=16`, a command with a
   redirection such as `ls /bin > /dev/null` gets "Cannot fork" (ash
   copies itself, about 22 KB, and that memory is missing); the test
   driver took it for a hang. ash now says "Cannot fork: not enough
   memory". B1d proposes vfork for such commands.

## 4. Proposal and decision

Decided 2026-12-01: 32 buffers below 576 KB (in `fs/buffer.c`, only
when `buf=` is not given); on 512 KB the free memory with only the shell
running goes from 197 KB to 229 KB.

| Machine | buffers today | proposal |
|---|---|---|
| 640 KB | 64 | 64 (memory is plentiful) |
| 512 KB | 64 | 32: 32 KB more for programs, same speed except about 1 s on a 45 KB copy |
| 256 to 320 KB | 8 (adaptive) | keep |

Then, by value: track-sized floppy writes (into B2), freeing the unused
floppy and network drivers after boot, fewer tasks and inodes on
machines up to 288 KB, the 256 KB hang above, and `ktcp` buffers.

## 5. 256 KB after login (task M10)

Measured 2026-12-01 on the 86Box XT with 256 KB, `fd720-256k` image.

Before: the kernel had grown by about 3 KB since the 0.2 preview (138 KB
left for programs instead of 141 KB), and even `ls /etc` failed with
"not enough memory". After login init takes 13 KB, the shell 45.6 KB of
code and 22.8 KB of data, the first chunk of block buffers 8 KB; the
44 KB left were in pieces of 26, 16 and a few KB, because the shell's
data sat between the holes left by `getty` and `login`. `ls` needs 10 KB
of code and 29 KB of data (20 KB of it heap). Any command with a
redirection made ash copy itself (22.8 KB) and failed.

Changes, in the reduced kernel only (`CONFIG_EXEC_LOWMEM`, the 256 KB
images):

- Placement (`seg_free_get1` in `arch/i86/mm/malloc.c`): a program's code
  goes in the lowest free block that holds it, its data at the top of the
  highest one; init's data stays low. Code packs from the bottom, data
  from the top, and the free memory stays in one block between them.
- Kept program texts (text cache, `fmemkeep`) count as free when the
  place is chosen: the ones in the way are given back first. Without this
  a kept text pushed new code up, and the hole it left later split the
  free memory again.
- exec (`data_move_up` in `fs/exec.c`): once the old program's memory is
  given back, the new data segment moves to the top of the block it is
  in. The shell started by `login` then sits at the top of memory, not
  under the hole of `login`'s data. Not for programs with relocations.

In ash (all images):

- Commands with redirections start with vfork, alone or in a pipe: the
  child opens the files itself (`vfork_redirect` in `jobs.c`), and the
  shell reports a file that cannot be opened as before (`cannot create`,
  `cannot open`, status 2).
- Here documents: a short one (up to a pipe, 512 bytes) whose expansion
  has no side effect is written by the shell itself, without a fork; a
  command with a here document also starts with vfork.

On the 256 KB images only, smaller heaps (`mkrelease.sh`): sh 6 KB (it
uses under 2 KB at the prompt), ls 8 KB (directories of a few hundred
files), sort 22 KB (it keeps its 20 KB work area).

After: the shell's data is 16.6 KB, 50 KB are free in one block. Work:
`ls -l /bin > file`, `cat file | grep x | grep y > file`, `>>`, `<`,
`2>`, `2>&1`, `ls -l /bin | grep sh`, `sort file`, `ls -lR /`, here
documents in scripts, `sh script`. Still too big together: two large
programs in one pipe (`ls -l | sort` needs about 75 KB, `sort | grep`
57 KB). The text cache keeps its effect: a second `ls /etc` takes
0.4-0.6 s instead of 2 s.
