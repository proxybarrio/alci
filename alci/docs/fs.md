# Filesystem study (task B1b)

The question: is there a filesystem for 8088/8086 machines that is more
efficient than MINIX v1, the one Alci and ELKS use today? Efficiency
here means speed and space on disk, weighed equally: a gain in one is
not accepted if it costs the other. It is measured on the release
floppies and on the hard-disk install. Alci must keep reading and
writing DOS (FAT12/16) and MINIX (ELKS) disks. ELKS should be able to
read the new format through a translator.

Study only: no kernel code was written. Figures as of 2026-12-01, release
0.2-preview images.

## 1. Designs looked at

| Design | What it brings | Why not as is |
|---|---|---|
| MINIX v1 (today) | small code (8.3 KB resident in Alci), simple, ELKS compatible | 1 KB blocks, a fixed inode table sized at format time, indirect blocks after 7 KB, 14-character names, 64 MB per partition |
| OS-9 RBF | file data as a list of segments (extents), allocation by clusters | 24-bit sector numbers and a disk layout tied to OS-9 |
| LEAN | extents, 512-byte sectors, modern and documented | 64-bit fields everywhere: large structures and slow arithmetic on an 8088 |
| littlefs | survives power cuts by design | made for flash (copy on write, wear levelling): extra writes and about 14 KB of code |
| Fuzix, V7 | close to MINIX | same limits as MINIX |

None fits as it is. What works well on these machines comes from
several of them: extents (RBF, LEAN), the inode data kept in the
directory entry (FAT, and in part RBF), and 512-byte units (LEAN).

## 2. Method

`alci/scripts/fssim.py` (with `alci/scripts/minixfs.py`, a MINIX v1
reader) takes the files of a real image and lays them out again in each
candidate format. It then replays workloads on a model of the disk:

- **Floppy model.** The model includes:
  - seek: 6 ms per step on 360K/720K drives, 3 ms on the others, 15 ms head settle;
  - rotation: 300 rpm, 360 rpm for the 1.2M;
  - the Alci BIOS driver, which reads from the asked sector to the end of the track into a track cache (27 KB during boot, 9 KB after);
  - the 64 KB block cache of the kernel.
- **MFM hard disk (XT, ST-225 class).** One command per block. Seek takes 3 ms plus 0.18 ms per cylinder; the disk turns at 3600 rpm.
- **CompactFlash on XT-IDE.** No mechanics: 1.5 ms per command plus 0.45 ms per sector, the cost of programmed I/O on an 8088.

**Calibration.** For a 45 KB copy plus sync on the 720K floppy, block by
block, the model gives 13.1 s; the B1 measurement on 86Box gave 16.4 s
(the model leaves out reading the source file). The figures are for
comparing formats, not exact predictions. The CPU time of parsing
directories is not in the model.

**Workloads:**
- **boot:** the files read while booting, in the order of a floppy controller trace of the 720K disk 1 (`/bootopts`, `/linux`, `init`, `rc.sys`, `sh`, `clock`, `date`, `getty`, `login`, `/etc/passwd`...);
- `ls -l /bin`;
- the cold start of `ls`, `vi`, `ctk` and `grep`;
- a 45 KB and a 1 KB file written and synced: block by block as today, and grouped by track as B2 plans;
- reading every file.

**Formats:**

| Name | What it is |
|---|---|
| `minix` | the image as it is |
| `minix-sort` | MINIX v1 rebuilt with the files in boot order: layout only, same format |
| `minix512` | MINIX v1 with 512-byte blocks: block size only |
| `ext512` | the proposed format (section 6) |
| `ext512-tab` | the same with a separate inode table, to see what inodes in the directories bring |
| `*-run` | file data read in multi-sector commands, one per track for each run of adjacent blocks (hard disk; the floppy driver already reads whole tracks) |

## 3. Space

Free space left on each release image with the same files:

| Image | MINIX v1 (today) | minix512 | ext512-tab | ext512 | gain |
|---|---|---|---|---|---|
| 360K | 17 KB | 25 KB | 36 KB | 43 KB | +26 KB |
| 360K (256 KB machines) | 25 KB | 34 KB | 45 KB | 53 KB | +28 KB |
| 720K disk 1 | 46 KB | 67 KB | 88 KB | 98 KB | +52 KB |
| 720K disk 2 | 51 KB | 62 KB | 81 KB | 84 KB | +33 KB |
| 720K disk 3 | 214 KB | 238 KB | 253 KB | 255 KB | +41 KB |
| 720K (256 KB machines) | 132 KB | 151 KB | 173 KB | 182 KB | +50 KB |
| 1.2M | 20 KB | 55 KB | 97 KB | 110 KB | +90 KB |
| 1.44M | 69 KB | 111 KB | 156 KB | 169 KB | +100 KB |
| hard disk, 32 MB | 2505 KB used | 2435 KB used | 2317 KB used | 2301 KB used | -204 KB used |

Where the space comes from (720K disk 1, 52 KB in all):
- 512-byte blocks, which halve the waste in the last block of each file: 21 KB;
- no inode table: MINIX reserves 192 inodes of 32 bytes at format time, used or not, 69 of them for device files;
- no bitmaps of their own (the free map of a floppy fits in the superblock);
- no indirect blocks.

MINIX also limits a 720K disk to 192 files at format time; the proposed
format has no such limit.

## 4. Speed on floppies

720K disk 1 (seconds of the model; in brackets, controller commands and
seeks):

| Workload | MINIX v1 | minix-sort | minix512 | ext512 |
|---|---|---|---|---|
| boot | 19.4 (51, 27) | 18.4 (50, 26) | 17.6 (47, 26) | 16.6 (42, 22) |
| `ls -l /bin` | 2.60 (7, 4) | 1.20 (5, 1) | 1.01 (5, 2) | 0.80 (3, 1) |
| start `ls` | 3.61 (9, 5) | 2.20 (7, 3) | 2.02 (6, 3) | 2.01 (6, 3) |
| start `vi` | 6.41 (16, 9) | 5.20 (15, 7) | 4.81 (13, 7) | 4.82 (13, 6) |
| start `ctk` | 6.01 (15, 8) | 5.01 (14, 6) | 4.41 (12, 6) | 4.22 (11, 6) |
| start `grep` | 3.61 (9, 5) | 2.20 (7, 3) | 2.01 (6, 3) | 1.82 (5, 2) |
| write 45 KB, block by block | 13.1 | 13.0 | 21.6 | 21.4 |
| write 45 KB, by track | 5.20 | 5.20 | 4.84 | 4.84 |
| write 1 KB, by track | 1.20 | 1.20 | 0.87 | 0.89 |
| read every file | 66.6 | 65.8 | 65.6 | 58.6 |

The 1.44M:

| Workload | MINIX v1 | ext512 |
|---|---|---|
| boot | 11.0 | 8.6 |
| `ls -l /bin` | 2.40 | 0.42 |
| start `ls` | 2.40 | 0.86 |
| start `vi` | 4.00 | 2.61 |
| read every file | 75.0 | 59.2 |

The 1.2M:

| Workload | MINIX v1 | ext512 |
|---|---|---|
| boot | 10.3 | 8.5 |
| `ls -l /bin` | 1.85 | 0.68 |
| start `vi` | 3.84 | 2.69 |

The 360K:

| Workload | MINIX v1 | ext512 |
|---|---|---|
| boot | 18.6 | 16.2 |
| start `ls` | 2.01 | 1.42 |
| read every file | 32.8 | 29.8 |

Full tables are produced by `fssim.py speed`.

What this says:

1. **The format brings 13 to 22% on boot and 25 to 80% on `ls -l` and
   program starts.** On `ls -l` the directory already holds what `ls`
   needs, so there is no trip to the inode table at the start of the
   disk.
2. **Layout alone gives a good part of it** (`minix-sort`): the release
   images place files in an order unrelated to boot. Writing them in
   boot order is possible today, with MINIX, in the image tools.
3. **512-byte blocks need writes grouped by track.** Written block by
   block, as the kernel does today, they make writes 1.6 times slower:
   twice the commands, each waiting most of a rotation. With track-grouped
   writes (planned in B2) they are as fast or faster than MINIX. So the new
   format depends on B2.

## 5. Speed on the hard disk

32 MB image, fresh (as installed):

| Workload | MINIX v1 | ext512 (block by block) | minix-sort-run | ext512-run |
|---|---|---|---|---|
| boot, MFM | 3.91 | 7.06 | 1.24 | 1.28 |
| `ls -l /bin`, MFM | 0.20 | 0.18 | 0.15 | 0.05 |
| start `vi`, MFM | 1.19 | 2.22 | 0.36 | 0.42 |
| read every file, MFM | 45.8 | 80.8 | 13.9 | 13.1 |
| boot, CF | 1.14 | 1.98 | 0.34 | 0.34 |
| read every file, CF | 13.2 | 22.7 | 3.7 | 3.5 |

After use: `fssim.py age` fills the disk to 70% with copies of the
image's files, then deletes a random file and writes a new one 4000
times. MINIX takes the first free blocks from the start, as ELKS does;
the extent allocator takes the smallest free run that holds the whole
file.

| Format | pieces per file (mean, max) | read all, MFM: block by block / by run | read all, CF: block by block / by run |
|---|---|---|---|
| MINIX v1 | 2.42, 28 | 706 s / 336 s | 166 s / 55 s |
| ext512 | 1.52, 118 | (not used) / 285 s | (not used) / 48 s |

What this says:

1. **On a hard disk the gain comes from reading files in multi-sector
   commands, not from the format: three times faster** (fresh disk, MFM
   and CF alike). Extents make it direct, since a file is one or a few
   runs known from its directory entry. MINIX can do it too on a fresh
   disk, with read-ahead of adjacent blocks; after use its files are
   split (2.4 pieces on average against 1.5), and the extents keep a 15%
   lead.
2. **512-byte blocks read one at a time would be a step back on the hard
   disk** (twice the commands). The format must come with the
   multi-sector path for program loading and large reads.
3. **MINIX v1 cannot pass 64 MB per partition; the proposed format
   reaches 8 GB.** XT-IDE with CompactFlash makes larger partitions
   common.
4. In space the hard disk gains little in proportion (204 KB on 2.5
   MB), but `ext512` holds about 5% more files at the same fill.

## 6. The proposed format (draft)

**Units and the start of the disk.**
- Units are 512-byte sectors.
- Sector 0: boot sector.
- Sector 1: superblock, which holds the free-sector bitmap when it fits (up to 3800 sectors: every floppy). Hard disks have bitmap sectors after it (16 for 32 MB).
- No inode table.

**Directory entry.** Entries never cross a sector, so changing a file
writes one sector of its directory.

| Field | Bytes |
|---|---|
| entry length, name length | 1 + 1 |
| mode | 2 |
| uid, gid | 1 + 1 |
| size | 4 |
| modification time | 4 |
| number of extents | 1 |
| extents, 5 bytes each (24-bit start sector, 16-bit length): up to 4 here, more in an extent sector the entry points to | 5 each |
| name, up to 30 characters (the format allows 255) | up to 30 |

- Device files keep their device number in place of the extents.
- Symbolic links keep their target in the entry.
- A typical file takes about 26 bytes, against 48 in MINIX (16-byte entry and 32-byte inode).

**Inode numbers.** For the kernel, an inode number is the entry's
position (sector and offset), as the ELKS FAT code already does. Hard
links are not in the first version: none of the release images has one.

**Allocation.**
- New files go in the smallest free run that holds them, near their directory.
- Image tools place files in boot order, each directory just before its files.

**Consistency after a crash or a pulled disk.** Writes go in this order:
data, then the bitmap, then the directory entry.
- A crash leaves at worst sectors marked used that no file owns; fsck
  rebuilds the bitmap by walking the directories, which hold all the
  metadata.
- A rename writes the new entry first, then removes the old one, so a
  crash leaves two entries, never none.

**Boot.**
- The kernel is one extent.
- The boot sector reads one run of sectors, with no inode or indirect
  block to follow. The trace shows MINIX going back for an indirect block
  while loading `/linux`.

**Kernel cost (estimate):**
- 6 to 8 KB of code, against 8.3 KB for MINIX today.
- It is simpler in places: no indirect blocks, no inode table.
- It adds code elsewhere: variable-length entries and a run allocator.

## 7. Compatibility

**DOS (FAT).** Stays as it is.

**MINIX (ELKS) disks.** Two options:
- **A.** Keep MINIX in the kernel next to the new format: about 7 KB
  more resident than today.
- **B.** The new format replaces MINIX in the kernel, and a program
  (like `dos`, from the code of the host tool `mfs`) lists, reads and
  writes MINIX disks: about 1 to 2 KB less resident than today. Mounting
  a MINIX disk as a directory would no longer be possible.

B1 showed what a few KB mean on 256 KB machines.

**ELKS.** A program in the style of `dos` (`ls`, `get`, `put`, `rm`)
written in portable C and shared with the host tools (mkfs, fsck,
genfs). ELKS could also take the kernel code itself later, if its
maintainers want it.

## 8. Risks and open points

- **CPU cost.** Variable-length directory entries cost CPU time on an
  8088, and the model does not count it. To measure on a prototype.
- **No hard links**, and inode numbers change on rename (as with FAT):
  programs that keep inode numbers across renames are rare on ELKS.
- **Depends on B2:** without track-grouped writes, 512-byte blocks make
  writes slower.
- **Effort:** kernel filesystem, mkfs, fsck, genfs and image tools, the
  boot sector, the ELKS program. This is the largest change since the
  fork.

## 9. Proposal

The study shows a real gain on both sides, so the answer is yes, in this
order:

1. **Now, on MINIX, no new format:** write the release images in boot
   order (image tools). That brings boot and program starts most of the
   way the new layout would on floppies.
2. **B2:** track-grouped writes at sync, and a multi-sector read path for
   program loading. This speeds up MINIX at once (writes on floppy 2.5
   times faster, programs from hard disk 3 times faster) and is the
   condition for the new format.
3. **The new format:**
   - first the host tools (mkfs, genfs, fsck, the ELKS program) with
     this simulator as a check;
   - then the kernel code, measured against these tables on 86Box;
   - choose A or B for MINIX before the kernel step.

   What it adds over 1 and 2:
   - 26 to 100 KB more on each floppy;
   - no file limit set at format time;
   - `ls -l` and program starts faster still;
   - partitions above 64 MB;
   - files that stay in one piece on a used hard disk.

## 10. Measured: release images in boot order (2026-12-01)

Step 1 of section 9, done on MINIX. ELKS already wrote the boot files
first (`image/Image.all`, read by `mfs addfs`). Alci adds three things:
- the files read at login, then the commands used most and the desktop,
  in that order ("?path" lines, skipped when an image lacks the file);
- directories created with all the blocks their entries will need, so
  that the second block of `/bin` is no longer written after all the
  programs (`mfs addfs`, counted in the template);
- the device files made before `genfs`, so `/dev` stays at the start.

Free space is unchanged on every image.

Measured on 86Box, IBM XT, 720K disk 1, each command alone after a fresh
boot and login (seconds):

| | before | after |
|---|---|---|
| boot to `login:` | 50.76 | 50.58 |
| `ls` | 1.32 | 1.29 |
| `grep root /etc/passwd` | 1.26 | 1.43 |
| `ps` | 1.58 | 1.35 |
| `df` | 1.93 | 1.93 |
| `more /etc/motd` | 1.88 | 0.87 |
| `ls -l /bin` | 6.73 | 6.34 |
| copy of a 1 KB file + sync | 4.84 | 4.43 |
| the seven commands together | 19.54 | 17.64 |

The gain is about 10%, well below the model of section 4. The reasons:
- the boot files were already in order;
- what the model leaves out weighs more on the real machine: the CPU
  (`ls -l /bin` is 6 s of it), the floppy motor stopping and starting
  again while `rc.sys` waits for the date, and the program text cache.

A variant with the kernel written last was 1.7 s slower to reach
`login:`. `getty` no longer shared a track with `date`, so it was read
after the date question, with the motor off. The kernel stays where ELKS
put it.

The model is good for ranking formats and layouts. Real gains must be
measured on 86Box.
