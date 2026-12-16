# TIGER OS for the Color Computer: a study for Alci

Study of 2026-12-15, from the release disks of TIGER 0.750 (and 0.716,
0.740 for the notes), shared by its author in the TRS-80 Color Computer
group: `TIGEROS.DSK` and `APPS.DSK` (720K), the hard disk images and the
two "what's new" notes. The disks were read with a small reader of the
OS-9 RBF file system written for this study. Ideas only: nothing here is
copied code.

The source has since been published at
<https://github.com/sporadicmongoose/TIGER-OS> (seen 2026-12-16). It is
free software: the Kernal, managers, drivers and system programs are
GPL-2.0-or-later with a program exception; the UI library, toolkit and
headers LGPL-2.1-or-later with a static-linking exception; manuals and
design documents CC-BY-SA-4.0; the fonts keep their own licences. Code
taken from it into Alci must keep its licence and notices. Development
there is tested in XRoar (CoCo 2, NTSC and PAL) and MAME (`coco2b`), and
`tools/sim6809.py` with `tools/simboot.py` boots a TIGER disk headless
with no ROMs, imitating Disk BASIC's DOS command.

## What TIGER is

A graphical system for the TRS-80 Color Computer (6809 at 0.89 MHz,
64 KB on a Color Computer 1 or 2, more with a MOOH card or on a Color
Computer 3), in the look of GEOS 2.0 on the C64 and saying it is
compatible with GEOS 2.0's calls: deskTop, menus, windows, TigerWRITE,
TigerPAINT, TigerBASIC, Solitaire, a Calculator, a Notepad, a Zork
player. Its screen is 256x192 in two colours. Its disks use the OS-9
file system (RBF) and 8.3 names. Its author says the code is written
with Claude's help, under his responsibility. Alpha software: each note
lists what broke.

## How it is built

1. **A small core, everything else a module loaded when needed.** The
   kernal is 27 KB (`.KERNAL`); `System/` holds about fifty modules of
   0.6 to 7 KB: the deskTop (12 KB), System Info, the Task Manager, File
   Manager, Disk Copy, Format, the drivers (floppy, IDE, SDC, MOOH SD,
   DriveWire, Becker, the virtual hard disk of emulators, each about
   1 KB), the libraries (File Selector, Toolkit, Text Box, UI Library,
   Panels, Sprites), the managers (I/O, VM, Disk Cache, Swap Windows,
   Scheduler). A part used seldom is split off as it is noticed (the
   Trash's open, put back and empty; Floppy Format out of the boot
   driver; the Scheduler loaded the first time a program starts a task).
2. **TigerWRITE in overlays, as geoWrite.** `TW Code` is 7.6 KB; thirteen
   overlays (`TW Ov A` to `M`, 0.3 to 0.8 KB) hold the rest, read from
   the disk when their command is used, and `TW Overlays` (14 KB) is the
   same set in one file. On a 64 KB machine the program, a page and the
   system fit together this way.
3. **geoWrite's own file format.** TigerWRITE's documents are geoWrite's
   ("Write Image V2.1"), one page per VLIR record, kept in a container of
   their own ("GEO", then the GEOS directory entry, the 256-byte info
   block, the record index, the records: the layout of the C64's CVT
   transfer format). The sample letter says TigerWRITE opens it and saves
   it again byte for byte; inside are geoWrite's ruler (0x11) and font
   (0x17) escapes, tabs and page breaks as on the C64. Text flows from
   page to page as it is typed where there is a swap file or more memory;
   on a stock 64 KB one page is edited at a time.
4. **Fonts in GEOS's format**, from two sources with licences:
   California, Roma and Manx from the Cronyx X11 bitmap fonts (use,
   change and distribution allowed with the copyright kept), University,
   Dwinelle, Cory, Tolman and Bubble drawn from SIL OFL fonts (Fredoka
   One, Gochi Hand, UnifrakturMaguntia, VT323 among them). A "Font
   Licences" file on the disk carries the notices.
5. **The look in a theme.** Windows, menus, dialog boxes and buttons are
   drawn from small scripts (TigerDraw) in a theme, with rounded boxes,
   inverted areas and little pictures; the theme knows whether it draws
   on black and white or on a colour television, and the system itself
   stays black and white (colour only for a program's content). Title
   text is centred between set margins and cut at a whole word before
   the stripes.
6. **Memory beyond the machine.** A swap file (made and resized from
   Settings), a Swap Windows driver for what is under a window, a disk
   cache; on a MOOH or a Color Computer 3 a program has 56 KB of its own
   and calls the system through a checked gateway; a watchdog checks the
   system's code and repairs it from a copy (or stops the program on a
   stock 64 KB).
7. **Devices by name.** FD0:, HD0:, SD0:, DW0:, KBD0:, MS0:, JOY0:, SND0:,
   CLK0:, SCR0:, with the disk's volume name beside them; drive letters
   only for old GEOS programs. A device table built at each start.
8. **Settings in a registry** on hard disks (a protected file of named
   settings), in a preferences file on floppies.

## How it is used

- **One key for the menu bar**, IBM's CUA: CLEAR alone opens it, the
  arrows move, ENTER chooses, BREAK leaves; ENTER and BREAK work in every
  dialog box, and a dotted outline marks the button ENTER presses.
- **Dimmed items legible:** a dimmed menu item lights one dot in four
  instead of a checkerboard, so small text still reads.
- **One chord, three jobs:** SHIFT+CLEAR+BREAK once opens the Task
  Manager over any program, twice goes back to the deskTop, seven times
  within two seconds restarts the system.
- **Task Manager** in four pages (Tasks, Performance, Devices, Modules):
  live CPU, memory and swap graphs that sweep across and redraw one
  column a second (cheap on a slow machine), the CPU split between the
  system and the program.
- **Pages with tabs** for System Info (System, Memory, Drives,
  Devices); **Settings** as a panel of large icons (Drives, Memory,
  Clock, Display, Keyboard Mouse, Joystick, Sound, Multi-Pak); **Disk
  Utilities** as a window of icons (Rename, Copy, Verify, Format, RS-DOS).
- **TigerWRITE**: geoWrite's menu row (file, edit, options, page, font,
  style) and paragraph row (LEFT, CENTER, RIGHT, FULL, SPACING 1, 1.5, 2
  as check boxes), a status bar with page, line and column, "show
  marks" for paragraph ends and tabs, insert and overwrite.

## TigerWRITE's editing, from its source

Read from `apps/tigerwrite/` (`tigerwrite.asm`, `twedit.asm`,
`twpage.asm`) on 2026-12-16, for the keys where Alci Write is slow
(docs/wp-bench-2026-12-15.md). TigerWRITE was not timed: on a 64 KB
CoCo 2 under MAME it loaded and went back to the desktop, and a 6809 at
0.89 MHz would not compare with the XT anyway. The source answers the
question better than a timing would.

- **One page in memory.** The document is geoWrite's: one record per
  page, at most 7000 bytes each. Only the page shown is in the buffer;
  a page is written back when it is left. Every insert or delete moves
  at most one page of bytes, however long the document. Alci Write's
  mid-text Enter and Backspace cost grows with the text after the
  cursor; this is the bound TigerWRITE gets for free.
- **The cursor's line alone.** After a key, the line is measured
  again. If it still ends at the same place, is as tall and holds the
  cursor, only that line is drawn. Otherwise the whole page is drawn
  again. Enter and a Backspace that joins paragraphs always take the
  slow path there too; what keeps them bearable is the page limit.
- **The cursor mark saved, not redrawn.** The screen bytes under the
  cursor line are kept and put back to move it: moving within a line
  draws nothing else.
- **Line ends by a key chord.** CLEAR+LEFT and CLEAR+RIGHT go to the
  line's start and end, CLEAR+UP and CLEAR+DOWN to the page's: a place
  in the page buffer, no text measured beyond the line.
- **Its own key queue of 64.** Keys typed during a long draw were lost
  past the Kernal's 16; each line drawn now takes the waiting keys into
  TigerWRITE's queue, so nothing typed is lost while the page redraws.
- **Repagination as a separate pass**, in an overlay: text that grows
  past a page is moved on by that pass, not by every key.

For Alci Write this suggests: bound the bytes an edit moves (pieces or
pages already help; check that mid-text Enter and Backspace touch only
the piece they are in), redraw only the cursor's line when its end does
not move, keep keys typed during a redraw, and find a line's end from
the line table instead of measuring forward.

## Against Alci

Already in Alci, reached on its own road: the document in pieces with
16-bit places and a work file (`wp.md` 3t), seldom-used code out of the
way (Alci Write's second code segment, `wp.md` 3y; the importer as a
module), geoWrite's menu row and ruler, GEOS and OFL fonts with their
licences, the C64 as the model.

To bring (TASKS D10):

1. **geoWrite's file format** in Alci Write: open and save "Write Image
   V2.1" (C64 and TIGER documents), page per record as the pieces
   already are; TIGER's sample letter and the C64 geoWrite disks as the
   tests, byte for byte back.
2. **Overlays read when needed** for what the far segment now keeps in
   memory all the time (PDF, preview, search, page dialog): memory for a
   longer document on a 512 KB machine. To be measured before it is
   done: the far segment costs nothing on disk and no wait.
3. **Fonts:** the Cronyx bitmap fonts as candidates (already pixels,
   sharp on CGA); a reader for the C64's GEOS font files (VLIR, one size
   a record), so GEOS fonts go straight into Alci's format.
4. **The status bar's line and column** and **interline 1, 1.5, 2** as
   pictures on Alci Write's paragraph row.
5. **Dimmed items one dot in four** and **the dotted outline of the
   default button** in the desktop's dialogs.
6. **One key for the menu bar:** F1 already opens the desktop's; checked
   in every program and dialog that arrows, ENTER and Esc work the same.
7. **A Task Manager / System Info with pages**: memory, disks, programs,
   CPU, its graphs redrawn one column at a time.
8. **Settings as a panel of icons**, and **Disk Utilities** (rename,
   copy, verify, format) as one window.
9. **One key chord** that brings the desktop back from any program, and
   restarts it when held on.

Each one at a time, checked before the next.
