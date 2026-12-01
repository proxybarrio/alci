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
2. Hard disks, writes by deadline: open. Measured 2026-12-01 on the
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
