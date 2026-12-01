# Elastic disk cache (task B2): design

Status: draft for the maintainer, 2026-12-01. No code yet.

The block cache decides how fast Alci reads and writes disks and how much
memory it takes from programs. B1 (`docs/memory.md`) measured it. The
filesystem study (`docs/fs.md`) and the disk manager (`docs/disks.md`)
asked it for three things:
- writes grouped by track;
- writes done within one second, so a floppy can be taken out safely;
- a way to read a program from disk in a few large commands.

This document puts them together with the elastic memory use that gives
B2 its name.

## 1. How the cache works today

Read in the code on 2026-12-01; the same as ELKS except where marked.

**Two levels of buffers.**
- 1 KB blocks live in "L2" buffers outside the kernel: 64 of them on
  machines with 576 KB or more, 32 below that (Alci, B1), and fewer on
  256 KB.
- They are allocated once at boot as one block of memory and never given
  back.
- The kernel works on a block through 8 "L1" buffers in its own data
  segment (4 on small machines), copying it in and out.
- On 286 machines and later, ELKS can keep the L2 buffers in extended
  memory (XMS); this is off in Alci's configuration.

**Reads.**
- One request per 1 KB block (`ll_rw_blk.c`); requests are never merged.
- The BIOS floppy driver reads from the asked sector to the end of the
  track into its 9 KB track cache, so the next blocks of the same track
  cost nothing.
- During boot, a further 27 KB boot cache keeps more tracks. Alci gives it
  back when a program needs the memory: the one elastic part today.
- Programs are loaded through the cache like any file, block by block.

**Writes.**
- A changed block stays in memory until `sync()` runs, or until its
  buffer is needed for another block.
- `init` calls `sync()` every `sync=` seconds; the default 0 means never.
- `sync()` writes the dirty buffers in the order of the LRU list, not in
  disk order, one command per block.

  On a floppy each command waits most of a rotation for its sector:
  1.8 sectors per command, 170 to 180 ms each, about 5 KB/s (B1). A 45 KB
  copy and sync takes 16 seconds on the XT.
- Every write to a floppy throws away the whole track cache of the
  driver (`bioshd.c`: "cache not updated on write so invalidate"), so the
  next reads of the same track go to the disk again.

## 2. What B2 changes

**1. Writes grouped by track** (from B1 and `fs.md`).
- `sync()` for a floppy sorts that disk's dirty blocks by block number.
- It copies each run of adjacent blocks within one track into the
  driver's track buffer and writes the run with one multi-sector command.
- The driver can already do multi-sector transfers from one buffer
  (`do_readwrite`, used today for track reads); writes only need their
  data gathered into that buffer.
- The track buffer then holds what was written, so the track cache stays
  valid instead of being thrown away.

Expected:
- the 45 KB copy goes from 16 s to about 5 s (model in `fs.md`);
- a small file saved goes from about 4.4 s to about 1 s;
- reads right after a write cost nothing.

On a hard disk the same sorting gives runs of adjacent sectors; the
grouping limit there is the track, 17 or 63 sectors.

**2. Writes within one second** (decided in F5, option A).
- When a block of a removable disk becomes dirty, the kernel notes a
  deadline one second later for that disk.
- When a process goes back to user mode (after a system call or an
  interrupt) and a deadline has passed, the kernel runs the grouped
  `sync()` for that disk, in that process.
- Writing therefore happens before the BIOS stops the motor (about
  2 seconds), and a disk with the light off has nothing waiting (F5,
  `disks.md` section 4).
- Hard disks keep today's behaviour, with an optional deadline in
  `/bootopts` (`hdsync=`).

This replaces the first line of the B2 task ("writes go to disk at
once"). Writing at once would give up the grouping: one command per block
again. The one-second delay keeps the grouping and gives the same safety.

**3. Elastic buffers.** Today the 64 KB of buffers are taken at boot and
kept. The new scheme:
- **Allocation in chunks of 8 KB** (8 buffers). At boot the cache gets a
  floor, 8 KB on every machine.
- **Growth.** The cache grows by one chunk when it misses blocks often
  and main memory has more than the reserve free (`BUF_KEEP_KB` today,
  128 KB). It stops at 64 KB, or at the `buf=` limit.
- **Shrinking.** When a program cannot get memory, the allocator asks the
  cache before failing, as it already asks the boot cache and the program
  text cache (`malloc.c`). The cache writes and frees its least used
  chunk, one whose buffers are all clean and not in use.
- **Order of giving back.** Kept program texts first, then the boot cache,
  then cache chunks, down to the floor.

So a 640 KB machine runs with a full cache, and a 256 KB machine gets
the cache when the memory is free and gives it back when a program needs
it. The 256 KB problems of B1 (`ls`, `sort` and `cp` refused for lack of
memory) are eased by the buffers, though not solved: the shell alone takes
67 KB.

**4. Program loading in large reads** (from `fs.md`, hard disk). When
`exec` reads a program whose blocks are adjacent on the disk, it asks the
driver for the whole run in one command, straight into the program's
memory, without going through the buffers.
- Floppy: little change, since the driver already reads whole tracks.
- Hard disk: the model gives about three times faster program starts
  (`fs.md` section 5).
- Compressed programs (F4b) are read into a buffer and then decoded, so
  they take the same path into that buffer.

**5. Extended and expanded memory** (with B3). On machines with XMS
(286 and later), ELKS's XMS buffers are turned on, and the cache can grow
beyond 64 KB without taking conventional memory. EMS boards (8088
machines included) are studied in B3: a page frame of 64 KB can hold
cache chunks the same way.

## 3. What it costs

Estimates, to be measured on each step:
- **kernel code:**
  - sort and grouping: about 400 bytes;
  - deadlines and the check on return to user mode: about 150 bytes;
  - chunks and shrinking: about 300 bytes;
  - the exec run path: about 300 bytes.

  Most of it can go in far code, the CPU cost of a sort of at most 64
  entries is negligible next to one rotation (200 ms), and the user-mode
  return check is one comparison when no deadline is pending.
- **kernel data:** a deadline per drive; per chunk, a segment and a count.
- **risk:** writes happen in whatever process returns to user mode; an
  error is reported in the kernel log as today, not to that process.

## 4. Steps

Each step is measured with `alci/tests/b1-cache.txt` and the cold
commands of `docs/fs.md` section 10 on the 86Box XT (floppy and hard
disk), at 256, 512 and 640 KB, before the next step. The floppy suite
must pass on every machine.

1. **Grouped writes and the track cache kept valid.** The largest gain;
   floppy only.
2. **Writes within one second** (needed by F5 step 2). Acceptance: the F5
   swap tests.
3. **Elastic buffers.**
4. **Large reads for exec** (hard disk).
5. **XMS buffers on** when present, with B3 for EMS.

## 5. Decisions and open points

1. Chunks of 8 KB, floor 8 KB: decided 2026-12-01.
2. Hard disks, writes by deadline: see section 6 (same rule as
   floppies recommended). First measured 2026-12-01 on the
   86Box XT with the 32 MB hard disk (XT-IDE), a shell loop running
   `sleep N; sync` beside the work (the kernel version would act only
   when blocks are dirty and start no process):

   | `sync` every | 3 copies of 8 programs, s | read all of `/bin`, s (no writes) |
   |---|---|---|
   | never | 32.31 | 49.73 |
   | 1 s | 36.80 (+13.9%) | 58.20 (+17.0%) |
   | 5 s | 34.82 (+7.8%) | 52.92 (+6.4%) |
   | 30 s | 33.55 (+3.8%) | 51.16 (+2.9%) |

   The cost is the same with and without writes: it is the loop's two
   programs started every period, not the extra writes. The writes
   themselves cost nothing measurable on the hard disk, so a one-second
   deadline done in the kernel should cost about nothing there too.
3. XMS buffers on by default when XMS is present, after tests on 286 and
   386: decided 2026-12-01.

## 6. Measured choice of write rules (2026-12-01)

Prototype in the kernel, off unless `/bootopts` turns it on:
- `wgroup=1`: grouped floppy writes (section 2, point 1);
- `wdelay=<ms>`: write deadline;
- `wmax=<ms>`: with it, the deadline slides to `wdelay` after the last
  write, but never later than `wmax` after the first; without it, the
  deadline is fixed from the first write.

When the deadline passes, the timer asks `init` to sync (`init` calls
`sync()` on SIGALRM). This works even when every process is asleep, which
a check on the return to user mode could not do. It costs nothing when
there is nothing to write, and starts no process. Only a `pid 1` with a
SIGALRM handler is signalled, so a shell started as init is left alone.

Workload: the 0.2-preview release with this kernel, booted and logged in
on the 86Box IBM XT, screen console. Two disks: the 720K disk 1 floppy,
and the 32 MB hard disk (XT-IDE). Each run checked afterwards with
`mfsck` and by comparing the copied files on the host: all intact.

Floppy, seconds:

| Rule | copy `sh` (45 KB) | copy 5 small files | read `sh` | `ls -l /bin` | read all of `/bin` | when the last small files reached the disk |
|---|---|---|---|---|---|---|
| today: no grouping, no deadline | 15.07 | 4.35 | 4.13 | 7.42 | 63.78 | at the final `sync`, 80 s later |
| grouping, no deadline | 9.45 | 3.26 | 4.09 | 7.42 | 63.96 | at the final `sync`, 80 s later |
| grouping, fixed 0.5 s | 19.16 | 5.74 | 4.32 | 7.41 | 63.77 | about 1 s after |
| grouping, fixed 1 s | 13.36 | 4.23 | 4.33 | 7.42 | 63.77 | about 1 s after |
| grouping, fixed 2 s | 10.85 | 3.26 | 4.09 | 7.62 | 63.77 | about 2 s after |
| grouping, `init` `sync=1` (old way) | 15.16 | 5.25 | 4.52 | 7.43 | 65.01 | within 1 s |
| grouping, sliding 0.5 s, cap 2 s or 5 s | 12.05 | 4.34 | 4.12 | 7.41 | 63.75 | about 0.5 s after |
| **grouping, sliding 1 s, cap 5 s** | **9.45** | **3.26** | 4.10 | 7.49 | 63.76 | **about 1 s after** |

Hard disk, seconds:

| Rule | copy `sh` | copy 5 small files | `ls -l /bin` | read all of `/bin` |
|---|---|---|---|---|
| no deadline | 3.38 | 0.88 | 10.79 | 58.25 |
| fixed 1 s | 3.45 | 0.88 | 10.79 | 57.91 |
| sliding 0.5 s, cap 5 s | 3.48 | 0.90 | 10.78 | 57.91 |
| sliding 1 s, cap 5 s | 3.48 | 0.90 | 10.79 | 57.91 |

What the numbers say:

1. **Grouping is the largest gain on floppies:** a 45 KB copy goes from 15.1 s to 9.5 s (-37%), small files from 4.35 s to 3.26 s (-25%). Reads are unchanged.
2. **A fixed deadline hurts floppies:** it cuts a long copy into pieces while the copy is still reading. At 0.5 s the copy is twice as slow as with grouping alone, at 1 s 41% slower. `init` with `sync=1` is as slow, and costs 2% even when nothing is written.
3. **A sliding deadline costs nothing at 1 s:** the copy writes in full groups, as with no deadline, and the data reach the disk about 1 s after the last write instead of at the next `sync`. At 0.5 s it is 27% slower: the copy pauses longer than 0.5 s while reading, so the deadline falls in the middle of it.
4. **On the hard disk every rule costs the same within 3%** (one run each, within the spread between runs). Writes there are cheap, so the rule only decides how much data a power cut can lose.

**Recommendation:**
- **Floppy:** grouped writes; deadline sliding 1 s after the last write, capped at 5 s after the first. It is as fast as no deadline at all, and data wait at most 1 s once writing stops, well before the BIOS stops the motor (about 2 s), as F5 needs. It is never more than 5 s during a long copy.
- **Hard disk:** the same rule. Shorter or fixed rules give no measurable speed difference and no real gain in safety, and one rule for every disk is simpler to explain and to test.
- Both values stay settable in `/bootopts` (`wdelay=`, `wmax=`). `wdelay=0` gives today's behaviour back.

**Kernel cost of the prototype:** 2.3 KB resident (1.3 KB near code, 0.9 KB far code, 90 bytes of data). That is more than the estimate in section 3, because the prototype keeps the floppy write path in near code and turns `mark_buffer_dirty` into a function. In the final version the write path moves to the floppy driver's far code; target under 1 KB, measured before it is turned on by default.

## 7. Steps 1 and 2 done (2026-12-01)

The rule recommended in section 6 is on by default: grouped floppy
writes, deadline sliding 1 s after the last write, at most 5 s after the
first (`wgroup=1 wdelay=1000 wmax=5000`; `wdelay=0` gives the old
behaviour back).

**Final version against the prototype.**
- The floppy write path is in the driver's far code.
- One routine now chooses the track cache units for both reads and writes.
- Floppy sector arithmetic is done in 16 bits.
- The deadline is computed once at boot, in timer ticks.

**Kernel cost:** +1.6 KB resident against the kernel without B2 (near
code +247 bytes, far code +1313, data and bss +42). It is above the 1 KB
target; the largest parts are the run writer (556 bytes) and the sort of
dirty blocks (484). Floppy images: 2 KB less free space, every image
still above its threshold.

**Tests on the 86Box XT:**
- `functional-fd.txt` on the 720K floppy with disk 2: 34/34.
- `functional.txt` on the hard disk: 34/34.
- Release disk 1 with the defaults:
  - copy of `sh` 9.85 s (15.07 before B2);
  - five small files 2.90 s (4.35);
  - the small files reach the disk about 1 s after they are written, not
    at the next `sync`;
  - `mfsck` clean and the copies identical.
- Hard disk with the defaults: the same times as without a deadline.

**Limit.** The deadline needs `init` (it asks `init` to sync). The test
images that start a shell as process 1 have no deadline, only the
grouping. Release systems always run `init`.

## 8. Step 3 done: elastic buffers (2026-12-01)

The block buffers now come in chunks of 8 KB:
- the first chunk always stays;
- the others are given back when a program cannot get memory (after the
  kept program texts and the floppy boot cache), if all 8 buffers of the
  chunk are free, clean and not mapped;
- they are taken again at the top of memory after 32 missed blocks, when
  main memory has more than 128 KB plus a chunk free.

Ceiling: 64 buffers from 576 KB, 32 below, 16 up to 320 KB (or `buf=`).
With XMS buffers the old fixed scheme stays.

Measured on the 86Box XT, 640 KB, test image:
- `memhog` (takes all the memory it can) got 372 KB; 323 KB were free
  before. The boot cache and 4 of the 8 chunks were given back; the other
  4 held buffers in use.
- The following `ls -l` and `cat` took the chunks back at the top of memory.

On 256 KB the cache stays at its 8 KB floor, as before (memory never
above the reserve). Suites: `functional-fd.txt` 34/34 (720K with disk 2),
`functional.txt` 34/34 (hard disk).

Kernel cost: about 0.5 KB more resident; 2.1 KB in all for steps 1 to 3.

## 9. Step 4 done: large reads from the hard disk (2026-12-01)

`read` on a MINIX file of a BIOS hard disk, from a block boundary and for
at least 2 KB, now reads runs of blocks that are adjacent on the disk
straight into the caller's memory, up to 32 blocks (32 KB) per run, in
commands of up to a track. Program loading (`exec`) is the main user.
The normal path, through the buffers, still takes:
- blocks already in the cache (up to date, dirty or being written), so a
  read never returns older data than the cache holds;
- holes, the last partial block and reads under 2 KB;
- floppies (their track cache already reads whole tracks), XMS buffer
  configurations and 286 protected-mode kernels (there a segment is a
  selector, not a physical address).

A run stops before a 64 KB physical boundary (DMA on XT controllers).
`hdrun=<n>` in `/bootopts` sets the longest run in blocks; `hdrun=0`
turns it off.

Blocks read this way do not enter the cache, so loading a large program
no longer pushes out the blocks of the directories and small files in
use. The cost: a second start of the same program reads it from the disk
again instead of the cache.

Measured on the 86Box XT, release hard disk, cold commands (seconds):

| Command | Before | After |
|---|---|---|
| `echo 2+3 \| bc` (first) | 1.26 | 0.88 |
| `grep root /etc/passwd` | 0.59 | 0.46 |
| `sort /etc/passwd` | 0.49 | 0.46 |
| `ls -l /bin` | 10.73 | 10.64 |
| `echo 2+3 \| bc` (again) | 0.39 | 0.42 |
| `df` | 1.75 | 1.73 |
| `ps` | 0.61 | 0.57 |

Tests: `functional.txt` 34/34 on the XT, the AT and the 386 (hard disk,
`test_libc` included), `functional-fd.txt` 34/34 on the XT 720K floppy.

Found on the way: a run of 32 blocks is 32768 bytes, which does not fit a
16-bit `int`; the byte counts are computed as `size_t`.

Kernel cost: 0.7 KB.

## 10. Step 5 done: XMS buffers (2026-12-01)

The kernel is built with ELKS's XMS buffers, and they are on by default
(`xms=off` in `/bootopts` turns them off). At boot:
- on an 8086 or 8088 nothing changes: no XMS, the elastic buffers in main
  memory as before (an 8086 uses XMS only with `xms=int15`);
- on a 286 with extended memory: LOADALL copies; on a 386 and later:
  unreal mode;
- with XMS the cache takes 256 buffers (256 KB) in extended memory, at most
  half of it (`xmsbuf=` sets another number), and main memory keeps no
  buffers at all: 43 KB more for programs on 640 KB.

Changes to ELKS's XMS code:
- the buffer heads stay in the kernel data segment on the IBM PC. ELKS
  moves them to far memory when XMS is configured; on the 8088 that cost a
  function call per head in every lookup, and the cold commands below ran
  up to 77% slower (`cat` of two programs 3.21 to 5.67 s);
- the grouped floppy writes of step 1 also work from XMS buffers (they are
  copied into the track cache before the write);
- a fix in `buffer_init`: with the elastic chunks compiled in, XMS
  buffers also allocated 64 KB segments of main memory.

The 256 KB floppy kernel is built without XMS (those machines are 8088s).
Kernel cost on the 8088: 3 KB.

Measured on 86Box. 286 (NEAT, 12 MHz, 2 MB), 720K floppy, write suite of
section 7 (seconds):

| Command | XMS off | XMS on |
|---|---|---|
| `cp /bin/sh /tmp/a` | 7.53 | 5.92 |
| `cp /etc/termcap /tmp/t` | 2.80 | 1.20 |
| five small files | 2.22 | 2.22 |
| `cat /tmp/a` | 3.74 | 0.39 |
| `ls -l /bin` | 4.15 | 2.55 |
| `cat /bin/*` | 44.25 | 43.66 |

Hard disk, cold commands (`bc`, `grep`, `ls -l /bin`, `bc` again,
`cat /bin/sh /bin/vi`, `test_libc`):

| Machine | Kernel without XMS | Kernel with XMS |
|---|---|---|
| XT 8088 | 1.03 0.76 10.15 0.55 3.21 11.83 | 1.10 0.76 10.17 0.55 3.24 11.84 |
| 286 2 MB | 0.16 0.13 1.41 0.09 0.41 1.43 | 0.19 0.14 1.46 0.10 0.60 1.54 |
| 386 4 MB | 0.10 0.09 0.74 0.06 0.28 0.84 | 0.13 0.11 0.76 0.06 0.36 0.87 |

On the hard disk of a 286 or 386 a first read is slower: the block goes
through the DMA bounce buffer and is then copied to extended memory, and
again to the program. The gain is the memory and a cache four times
larger; on floppies the cache wins clearly.

Tests: `functional.txt` 34/34 on the XT, the 286 with 2 MB and the 386
with 4 MB (hard disk); `functional-fd.txt` 34/34 on the XT and on the 286
with XMS (720K floppy); files written on the 286 floppy with XMS identical
on the host, `mfsck` clean. `t86.py` and `st86.py` have a new machine,
`at2` (286 with extended memory).
