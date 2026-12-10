# Disk manager (task F5): design

Status: approved by the maintainer 2026-12-01 (section 10). No code yet.

For machines without a hard disk, Alci comes on several floppies: disk 1
(boots, the core system), disk 2 Desktop (the desktops for the other
screens, Alci Write and its fonts), disk 3 Tools (the other programs), and the
user's own document disks. Today the system cannot tell one floppy from
another. It cannot ask for the disk a program lives on. If a disk is
swapped at the wrong moment it can write blocks of one disk onto
another. This document designs what makes swapping disks safe and
simple. It covers labels, a catalogue of programs, document disks,
one and two drives, and the protection of data.

On a hard disk the same names point to folders and nothing is swapped.

## 1. What the kernel does today

Checked 2026-11-22 and again 2026-12-01; the same as ELKS.

**Disk changes.**
- Only AT-class controllers signal a disk change (the change line).
- When they do, the kernel drops every request for the drive until
  `check_disk_change()` runs.
- That call unmounts the disk without checking the result and drops its
  cached blocks. Pending writes are lost: they are not written, either to
  the old disk or to the new one.
- If the changed disk is the root disk, the kernel panics ("Root media
  changed").
- An XT signals nothing. Cached blocks of the old disk are read as if
  they belonged to the new one, and pending writes can land on the wrong
  disk.

**Pending writes.**
- Changed blocks are written by `sync()`. Nothing else in the kernel
  writes them in the background.
- `init` calls `sync()` every `sync=` seconds from `/bootopts`. The
  default is 0, which means never, so a changed block can stay in memory
  indefinitely.

**Floppy drivers.**
- The BIOS floppy driver, used by Alci, lets the BIOS stop the motor
  about 2 seconds after the last access.
- The direct driver (`directfd.c`) stops it after 3 seconds.

**Tools.**
- `mkfat` writes a FAT filesystem on a floppy that is already formatted.
- Nothing in Alci formats a floppy at low level (writing the tracks).

## 2. What other systems did

**AmigaOS.**
- Every disk is a "volume" with a name. Paths begin with it (`Work:letters/x`).
- A volume is told apart from another of the same name by the creation
  date kept in its root block.
- When a program opens a path on a volume that is not in a drive, the
  system shows "Please insert volume Work in any drive" and waits. The
  program does not see an error.
- Open files stay attached to the volume, not to the drive, so a disk can
  come back in another drive.
- "Assigns" give logical names to folders (`LIBS:`, `C:`), so the same
  name works on a floppy system and on a hard disk.

**MS-DOS.**
- On a single-drive PC, drive B: is a phantom of drive A:. Using B: shows
  "Insert diskette for drive B: and press any key".
- From DOS 4, each disk has a volume serial number. On drives with a
  change line, DOS asks for the volume by label and serial when it still
  has data for it.
- On drives without a change line, DOS treats a disk as possibly changed
  after about 2 seconds of inactivity, and reads it again before trusting
  its cache. This is the principle approved for Alci on 2026-11-22.

**PC/GEOS.** Disks have a name and an identity. The system asks for a
disk by name with a dialog, and copies between disks on one drive with
swaps guided by the system. Ideas only (see the `RELATED.md` rules).

**ept** (package tool for ELKS, MIT). With a network, a program that is
not on disk 1 can be downloaded instead of asking for disk 3. It may
arrive through the upstream merge, so the catalogue below should use the
same program names and not duplicate it.

What Alci takes from these:
- disks identified by name and a unique number;
- a request by name ("insert disk 3 Tools") instead of an error;
- paths that name the disk;
- the same names working on a hard disk;
- the DOS rule that a disk idle for 2 seconds may have been changed.

## 3. Labels

Every Alci floppy carries a label:

| Field | Size | Contents |
|---|---|---|
| magic | 4 | `ALCI` |
| version | 1 | 1 |
| kind | 1 | system (disk 1), programs (disks 2, 3...: desktop and tools), documents (Personal Storage) |
| set | 1 | number in its set: 1, 2, 3 for the release, n for Personal Storage n |
| serial | 4 | unique number, chosen when the label is written (time plus a counter) |
| name | 24 | readable name: `Alci 0.3 disk 3 Tools`, `Personal Storage 3` |

Where the label goes depends on the format:

- **MINIX disks** (system and programs): in the second half of the
  superblock (block 1, bytes 512 to 1023).
  - Today that area is unused: ELKS and Linux read only the first 24
    bytes.
  - The kernel writes the whole block back, so the label survives.
  - To check before relying on it: that `mkfs`, `fsck` and `mfs` keep it.
  - The label is written by the image tools for release disks, and by the
    `disk label` command.
- **FAT disks** (Personal Storage): the volume label and volume serial of
  the FAT boot sector, which DOS and Windows show (`PS3`, serial). The
  rest goes in a small file `ALCI.LBL` in the root directory, so a PC
  sees an ordinary disk with one extra file.

The identity of a disk is its serial. The name is for people.

## 4. Protecting data when a disk is swapped

The approved principle (2026-11-22) holds on every machine and is the
only protection on an XT:

1. **No pending writes once the motor stops.** Every changed block of a
   floppy is written within 1 second after the last change, before the
   BIOS stops the motor. A disk with the light off has nothing waiting
   for it.
2. **Identity checked after every pause.** Before any cached block of a
   floppy is used after the motor has stopped, the kernel reads the
   label sector again and compares its serial with the one recorded at
   mount. If the serial differs, the kernel drops the drive's cache and
   asks for the right disk (section 6). The cost is one sector read, and
   only when the drive was idle: the motor already needs about half a
   second to start.

What it does not cover: a disk pulled out while the light is on. No
system can protect that case.

Point 1 needs a way to write in the background. The kernel has no
kernel threads, and a timer cannot write because writing may wait for
the disk. Options:

| Option | How | Cost |
|---|---|---|
| A. On the way back to a program | when a process returns from a system call or an interrupt to user mode and a floppy's write deadline has passed, the kernel writes that floppy's blocks there | some tens of bytes; the write happens in whatever process is running |
| B. `init` with `sync=1` | already exists | writes every disk every second, wakes up a process every second even when idle, writes the hard disk too |
| C. Write at once | changed floppy blocks are written immediately, no delay | slower: no grouping of writes |

Proposed: **A**, with the track grouping of B2 (all changed blocks of
one track in one command). B is the fallback for a first version.

## 5. Catalogue and missing commands

`/etc/catalog` on disk 1 (copied on each program disk) lists every
program of the set and the disk it is on:

```
tar 2
bc 2
advent 3
```

Built by `mkrelease.sh` and `mkextra.sh`, which already know where each
file goes.

When the shell cannot find a command, before printing "not found" it
looks the name up in the catalogue:

- with **two drives**, and the right disk in drive B: the program runs
  from there (disk 3 is on `PATH` via `/disks/3`, see below);
- with **one drive**: "tar is on disk 3 Tools: insert it and press
  Enter". The program is loaded into memory, then disk 1 is asked for
  again before it runs (section 7);
- **with a network and ept**: "tar is on disk 3, or can be downloaded:
  ept install tar".

This lives in `ash` (a few hundred bytes) and works for any program that
starts other programs through the shell.

## 6. Paths per disk

Each known disk has a path under `/disks`, short and without spaces
(MINIX names have at most 14 characters):

| Path | Disk |
|---|---|
| `/disks/2`, `/disks/3` | program disks of the set |
| `/disks/ps1`, `/disks/ps2`... | Personal Storage 1, 2... |
| `/disks/a`, `/disks/b` | whatever is in drive A or B (for foreign disks) |

`/etc/disks` on disk 1 keeps the list of known disks: serial, name,
kind, number. When a new floppy becomes a Personal Storage disk, it gets
the next free number.

**Asking for a disk.** When a program opens `/disks/ps2/letter.txt` and
that disk is not mounted, the kernel finds the request in a table and
sleeps the program. The question itself ("insert Personal Storage 2 in
drive B and press Enter") is asked by a small resident program, the
disk agent:
- the kernel passes it the request through a device (`/dev/disks`);
- the agent shows the question, waits for Enter, has the kernel read the
  label, and either mounts the disk or says it is the wrong disk and asks
  again;
- with the desktop running, the agent shows a window instead of a line of
  text.

This keeps the kernel part small (a table, a device, a wait) and the
wording and display out of the kernel, as AmigaOS does with its
requesters.

**Mounting.**
- MINIX disks are mounted by the kernel's MINIX code.
- FAT disks today by the kernel's FAT code, and later by the FAT module
  loaded on demand (task B4), so their 13 KB are used only while a DOS
  disk is in use.

**On a hard disk.** The same paths are folders (`/disks/2` holds the
programs of disk 3, `/disks/ps1` a folder of documents). Programs and
scripts work unchanged.

## 7. One drive and two drives

**Two drives.**
- Disk 1 stays in drive A for the whole session.
- Disk 2, disk 3 and Personal Storage disks are swapped in drive B.
- When a program has finished with a disk, the agent asks for disk 2
  again if it was there before.
- No kernel work beyond sections 4 and 6.

**One drive.** Disk 1 (the root) has to leave the drive. That is safe
only if, while it is out:
- nothing needs it: the running program is in memory, the shell is in
  memory, the files that are open on disk 1 are not touched;
- and the kernel asks for it instead of panicking when something does.

Design:
1. Before asking for another disk, the agent has the kernel write
   everything for drive A (section 4 already guarantees it) and mark disk
   1 "away".
2. While disk 1 is away, any access to it puts the process to sleep with
   a request "insert disk 1". It is not an error, and there is no panic.
3. Programs started from disk 2 or 3 are read completely into memory before
   disk 1 is asked for again (the text cache of F4b already keeps them).
4. The agent and the shell must be in memory and must not need disk 1 to
   ask. The agent keeps its messages in memory and opens the console at
   start.

This is kernel work (F3 step 3). It comes last.

**Hard disk.** Nothing to swap. The catalogue is not needed; `/disks`
holds folders.

## 8. Commands

| Command | What it does |
|---|---|
| `disk` | shows the disk in each drive (name, kind, serial) and the known disks |
| `disk label "name"` | writes a label on the disk in the drive (asks for confirmation if it already has one) |
| `disk new` | makes a Personal Storage disk: `format -t fat`, label, next number, entry in `/etc/disks` |
| `disk forget n` | removes a disk from the list |

### `format` (decided 2026-12-01)

Neither ELKS nor Alci can format a blank floppy today. ELKS has `mkfs`
(MINIX) and `mkfat` (FAT), which only write a filesystem on a floppy
that is already formatted. Its tree and history have no low-level
formatter (checked 2026-12-01). Alci adds one `format` command in two
layers:

1. **Low level**: writes every track of the floppy (360K, 720K, 1.2M,
   1.44M) and checks it by reading it back. A program cannot call the
   BIOS itself, so the kernel gets a small "format track" request in its
   floppy drivers:
   - the BIOS driver uses INT 13h function 05h, plus the media type
     functions on AT machines;
   - the direct driver uses the controller's format command.
2. **Filesystem**: one type per filesystem, using the makers that
   already exist and the one to come:

| Command | Filesystem | Maker |
|---|---|---|
| `format -t fat` (default for documents) | FAT12, readable on any PC | `mkfat` |
| `format -t minix` | MINIX v1, for system and program disks | `mkfs` |
| `format -t alci` (later) | the new format of the B1b study | its `mkfs`, written with the host tools |

Without `-t`, `format` asks which kind of disk to make (documents for
any PC, Alci programs, and later the new format), with documents as the
default answer. Then `format` writes the label (section 3), and, for a Personal Storage
disk, takes the next number. `disk new` becomes `format -t fat` plus the
Personal Storage number. `-q` skips the low level for a floppy that is
already formatted.

## 9. Steps

Each step is measured and tested on 86Box XT, T1200 and AT before the
next:

1. **Labels and the `disk` command.**
   - Labels in the release images: `mkrelease.sh`, `mkextra.sh`.
   - `disk`, `disk label`.
   - Check that `fsck` keeps the MINIX label.
2. **Protection** (section 4): background writes within 1 second, the
   identity check after a pause, and no panic for a changed disk that is
   not the root.
   - Acceptance tests on throwaway images, one and two drives: swaps with
     files open for reading and for writing, with pending writes, with a
     missing or write-protected disk.
   - After each test, checksums of both disks compared after a reboot.
3. **Catalogue and the shell message.**
4. **`/disks`, the agent and Personal Storage on two drives.**
5. **One drive: disk 1 away** (section 7).

Step 2 shares code with B2 (track-grouped writes). Steps 1 and 3 need no
kernel change.

## 10. Decisions (2026-12-01)

1. Disk names of the release set: "Alci 0.3 disk 1 System", "disk 2
   Desktop", "disk 3 Tools". Changed 2026-12-10 from "disk 2 Tools",
   "disk 3 Network": Alci Write grew and the build put every program on
   disk 3, so disk 2 holds the desktops for the other screens, Alci Write
   and its fonts. The disk the desktop needs stays in drive B, and its free
   room is kept for Alci Write. The network programs beyond disk 1 (the SSH
   client, E8) go on disk 3 while it has room, on a disk 4 Network after.
   The build (`mkextra.sh`) puts every program not on disk 1 on disk 3 and
   stops when they do not fit: moving programs to another disk is a change
   written here first.
2. Background writes: option A (on the way back to a program, with the
   track grouping of B2).
3. Low-level formatting: a `format` command with one type per filesystem
   (section 8).
4. With a network, the missing-command message offers the download (ept)
   before asking for the disk.

## 11. Write-protected disks (done 2026-12-01)

A floppy with its notch covered (or any disk the BIOS reports as
write-protected, status 03):
- the driver does not retry the refused write and says it once:
  `VFS: /dev/fd0 is write-protected, now read-only`;
- the filesystem on it becomes read-only, so a program that writes gets
  `Read-only file system` at once. Before, the write seemed to succeed, the
  data stayed in the cache, and about a second later (the write deadline of
  B2) it was lost after five retries per block, each one printed;
- at boot this happens when the kernel marks the root filesystem in use,
  before `init`: the root is reported as `readonly`, and `rc.sys` makes a
  RAM disk on `/tmp` (256K in extended or expanded memory when there is
  some, else 64K or 24K of main memory), so `vi`, `sort` and the shell's
  temporary files work. Login on the 720K disk 1: 2 s longer;
- a disk changed for a writable one stays read-only until it is mounted
  again.

Measured on 86Box (IBM XT, Alci 720K disk 1; 386, ELKS 1.44M): see
`alci/upstream/README.md`, where the same change is prepared for ELKS.
Test tools: `WP=1` write-protects the boot floppy in `t86.py`/`st86.py`,
`FDTYPE=35_2hd` gives `st86.py` a 1.44M drive, `FINALSHOT=<png>` saves
the screen after the last command.
