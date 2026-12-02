# Word processor (task D8): design

Status: approved 2026-12-02 (section 5).

The word processor is a program of the Contiki desktop (D7), loaded like the
editor and the calculator (`alci/contiki/README.md`). It runs on an 8088 at
4.77 MHz, first on machines with a hard disk and 512-640 KB. It saves RTF,
reads RTF and plain text, and later imports the text and basic styles of
Word `.docx` (decided 2026-12-01).

Its engine comes from the text library of PC/GEOS (FreeGEOS, Apache 2.0).
The ideas for speed, small memory and simple code come from geoWrite 2.1
for the Commodore 64 (reverse-engineered source, `RELATED.md`); that source
has no free licence and is used for study only, no code is taken from it.

## 1. The two sources

### PC/GEOS: the text library and GeoWrite

`Library/Text` (about 140,000 lines of 8086 assembler) is the text object
of GEOS: storage, attributes, line layout, drawing, selection, search and
spelling, undo, clipboard. `Appl/GeoWrite` (about 52,000 lines) adds the
document: articles flowing through page regions, headers and footers,
master pages, graphics through the GrObj library. All of it is built on
the GEOS object system (messages, chunks, VM files), so neither can be
carried over as it is: at that size and with that runtime they would not
fit a desktop program on Alci. What is taken is the design and, where a
routine is worth it, its logic rewritten in C, with the Apache notice kept
in the files that take it.

What is taken from it:

- Text and attributes apart. The text is plain characters; formatting
  lives in run arrays: a run is (position where it starts, token), and
  the token indexes an element array of distinct attribute sets, shared and
  counted, so ten thousand bold words cost one bold element (`vTextC.def`:
  `TextRunArrayElement`, `TextElementArrayHeader`). Three run arrays:
  character attributes (font, size, styles, colour), paragraph attributes
  (margins, tabs, alignment, spacing), graphics.
- Small and large storage. The same routines work on text kept in one
  block (small) or in a paged huge array in a file (large); GEOS chooses
  per object (`tlSmall*` and `tlLarge*` in `TextLine`).
- A line array: for each line its character count, height, baseline,
  justification adjustment and fields (the pieces between tabs)
  (`text.def`: `LineInfo`, `FieldInfo`).
- Incremental calculation: after an edit, lines are recalculated from the
  one that changed, and the calculation stops as soon as a line starts
  where it started before (`textCalcObject.asm`); only the lines that
  changed are drawn again.
- Optimized update (`textOptimizedUpdate.asm`): when one line changed,
  the text there is left-aligned and the change is at its end (typing),
  only the new characters are drawn. With keys waiting in the buffer the
  drawing is put off, so typing never waits for the screen.
- Undo in chains of actions, one chain for each user command (`TextUndo`).

### geoWrite 2.1 for the C64

A 64 KB machine with 23 KB left for the program, WYSIWYG with proportional fonts, rulers,
images, headers and footers, 61 pages. Its articles (pagetable.com,
"Inside geoWrite") and source show:

- One page per record. The document is a file of records, one per page,
  each at most 7,000 bytes. Moving to a page reads one record; editing in a
  page needs no disk access.
- Each page record starts with the state in force there (the ruler and
  the current font), so a page can be laid out alone.
- Lazy pagination. Text typed into a page simply lengthens it in memory;
  pages are recomputed only when the user leaves the page, the buffer is
  full, or something that changes the layout happens (printer, header).
  The rest of the document is read as a stream, 256 bytes at a time, while
  pages are recomputed. The price: repaginating a long document is slow.
- The line table of the screen (`lintab_*`): for each of the 21 lines on
  screen, the text pointer, y, height, baseline, font and style at its
  start, justification and width. Any line is drawn or measured again from
  its own start, without reading from the top of the page.
- Two font caches: one for metrics only (height, baseline, the 96 widths;
  8 fonts, about 800 bytes), used for layout, selection and pagination;
  one for the glyphs (7,000 bytes, least recently used out first, fonts
  kept end to end so that no hole is left). Layout never needs glyphs.
- No redraw behind menus and dialogs: the pixels under them are saved and
  put back. The buffer is as big as the largest dialog, not the screen.
- Code in overlays: a resident core (editing, fonts, the overlay loader)
  and records swapped into one slot for paste, rulers, files, search,
  printing.
- Values that are costly to compute are stored in the file (header and
  footer heights, the page height used for the last pagination).

## 2. Design for Alci

### Where things live

Desktop programs have their code in a segment of their own but their data
in the desktop's data segment (64 KB shared with the desktop and the other
programs). So the word processor keeps in near memory only its state, the
line table of the screen and small caches; the text, the runs, the
attribute elements, the page table and the glyph cache go in far memory
(`fmemalloc`), as the editor already does with its text.

### The document in memory

- Text: in blocks of up to 4 KB in far memory, each with its length; an
  edit moves bytes only inside one block, and a full block is split. On
  512-640 KB this keeps a document of a few hundred KB in memory; above
  that, blocks go to a work file on disk (the GEOS large format, the
  C64's streaming), a later step.
- Formatting: three run arrays (characters, paragraphs, images) with
  shared, counted attribute elements (from GEOS). A run array is small: a
  normal document has a few hundred runs.
- Pages: a table of the positions where each page starts, with the state
  at that point (from the C64: a page can be laid out alone). Kept up to
  date lazily: up to the page on screen while editing, the whole document
  before saving, printing or going to the end (from the C64).

### Layout and drawing

- A line table for the lines on screen (C64 `lintab`, GEOS `LineInfo`):
  start position, y, height, baseline, width, justification, the attribute
  runs in force at its start.
- After an edit: recalculate from the changed line, stop when a line
  starts where it did before, draw only the lines that changed (GEOS).
- Typing at the end of a left-aligned line draws only the new character;
  with keys waiting, drawing waits (GEOS). This is what makes typing keep
  up on an 8088.
- Menus and dialogs: the desktop redraws what they covered today; save
  and restore of the pixels under them (C64) only if measuring shows the
  redraw is too slow.

### Screen and fonts

The desktop draws in character cells (8x8, 8x14, 8x16, per screen). The
word processor needs a pixel area inside its window: a new CTK widget
(a canvas) that a program draws into with clipping to its window. This is
the largest piece of work on the desktop side.

Fonts, in two stages:

1. The desktop's own fonts (one size per screen), bold drawn twice one
   pixel apart, italic slanted, underline as a line: no font files.
   Characters stay fixed width, so layout is simple and fast; this already
   gives styles, alignment, margins, tabs and pages.
2. Proportional bitmap fonts in a few sizes, with the two caches of the
   C64 (metrics for layout, glyphs for drawing, least recently used out
   first). From FreeGEOS (`FontData`, decided 2026-12-02):
   - GEOS's own bitmap fonts (Berkeley, University, Esquire, Bison, LED):
     already drawn for the screen, in several sizes each (Berkeley 9, 10,
     12, 14 and more), under the Apache 2.0 of the whole tree. Read
     directly, nothing to compute on the 8088.
   - URW Nimbus Roman, Sans and Mono (the families of Times, Helvetica and
     Courier, under the GPL in FreeGEOS): outlines there, too slow to draw
     on an 8088; converted to bitmaps in a few sizes when the images are
     built, on the PC, and shipped as separate font files with their
     licence. The word processor reads them as data and links none of
     their code, so their licence does not reach the program.
   If a font's licence ever turns out not to allow this, the fallback is
   the fonts that AbiWord or LibreOffice ship, converted the same way.

### Files

- Save: RTF, the subset the program uses (fonts, size, bold, italic,
  underline, margins, indents, alignment, tabs, page breaks, header and
  footer). Word, LibreOffice and WordPad open it.
- Open: RTF (unknown groups skipped), plain text.
- Later: `.docx` text and basic styles (inflate and a small XML reader).
- The page table is not saved in RTF: it is rebuilt when the file opens,
  lazily, page by page.

### Code in pieces

The program is one desktop module for editing and drawing. Rarely used
parts (RTF reading and writing, search and replace, printing, `.docx`)
are separate modules loaded when needed and given back after (the C64's
overlays, with the desktop's loader). The desktop module stays small.

## 3. Steps

Each step is measured on the 86Box XT (typing speed, memory, size) before
the next.

1. Canvas widget in the desktop: a pixel area in a window, with clipping,
   on all twelve screens.
2. Engine with the desktop font: text blocks, line table, incremental
   recalculation, the typing fast path; plain text open and save. Target:
   typing at 4.77 MHz without lag.
3. Character formatting: run arrays and attribute elements, bold, italic,
   underline; selection.
4. Paragraph formatting: margins, indent, alignment, tabs, line spacing;
   a ruler.
5. RTF save and open.
6. Pages: page table, lazy pagination, page breaks, header and footer.
7. Proportional fonts and the two caches.
8. Printing (module).
9. Undo, search and replace, `.docx` import.

## 3b. Step 1 done (2026-12-02)

- The canvas is the desktop's bitmap widget (the web browser's pictures):
  one-bit pixels in far memory, cell after cell, each cell `CH` bytes
  from the top. Two desktop functions for programs (`ctk-gfx.c`):
  `ctk_gfx_bitmap_part` draws again only the cells that changed (joined
  into one rectangle until the desktop draws), `ctk_gfx_glyph` gives the
  rows of the window font, to draw letters at any pixel.
- `wp.prg` (1.8 KB, in the desktop's menu): a window that is all canvas;
  letters typed are as wide as their ink plus one pixel (a first look at
  proportional text with the font every screen has), Enter, Backspace,
  Ctrl-L. Lines still break inside words: the engine is step 2.
- Checked on all twelve screens: QEMU (CGA two and four colours, EGA, EGA
  two colours, VGA, VGA two colours, MCGA) and 86Box (Hercules, Tandy
  1000 in 320x200 and 640x200, the Olivetti 640x400 card, Toshiba T1200
  LCD).
- Timed on the 86Box XT (8088, 4.77 MHz, CGA, `ctk -Bw`): 74 ms from a key
  to the screen (the desktop's editor: 58 ms), Enter 42 ms, opening 2.2 s
  from the hard disk. The first try took 191 ms a key: the partial redraw
  went through every cell of the canvas to find the changed ones; it now
  starts at the changed rectangle.

## 3c. Step 2 done (2026-12-02)

- Text in blocks of 2 KB in far memory, cut from areas of 16 KB, a full
  block split in two (up to 384 KB of text); positions are offsets in the
  whole text, the last block found is remembered.
- Lines break after the last space that fits and after a new line; one
  line is one row of cells (the desktop's font, letters as wide as their
  ink).
- The screen's line table, the layout again from the line before a
  change until a line starts where it did, only those rows drawn again;
  a row sends to the screen only the cells that held ink or will hold it,
  so an empty row costs nothing. A letter at the end of a line draws only
  itself. Moving the view a line copies the rows in video memory
  (`ctk_gfx_scroll`) and draws the new one. When a change in the top row
  lets the line above it (off the screen) take a word, the view starts
  with that line.
- Keys: letters, Enter, Backspace, Delete, arrows, Home, End, Page Up and
  Down, Tab; Open, Save, New (the editor's file dialog), a click places
  the cursor; plain text files; the quit question knows an unsaved text.
- `wp.prg` 10.8 KB with the file dialog.
- 86Box XT, 8088 at 4.77 MHz, CGA (`ctk -Bw`): a letter at the end of a
  line 57 ms, at the start of a paragraph of five lines 59 ms, Enter 48 ms
  (the desktop's editor: 58 ms a letter). Typing keeps up.
- `tools/wptest`: the engine built on the PC with stand-ins for the
  desktop; random keys, and after each one the line table must equal a
  layout made from scratch, the canvas a drawing made from scratch, the
  cursor on the screen. It found two faults before release: rows drawn
  before their end was known, and the top row not following a word moved
  to the line above. 8 x 20,000 keys pass (`make -C tools/wptest`).
- Checked on QEMU (EGA, CGA four colours).

## 4. Licences

- PC/GEOS code (Apache 2.0): logic rewritten in C, the file keeps the
  notice and says what changed; the program also ships the Apache
  `LICENSE` and `NOTICE`.
- geoWrite for the C64: study only, nothing copied.
- The word processor is a program of its own; it must not link the GPL
  files of the ELKS libc (`time/mktime.c`, `termcap/termcap.c`,
  `termcap/tparam.c`) (TASKS D8, decided 2026-12-02).

## 5. Decided (2026-12-02)

- Step 2 starts with the desktop's own font; proportional fonts come at
  step 7.
- Smallest machine: 512 KB, with a hard disk or with floppies only. With
  the desktop loaded (about 47 KB of code and its data segment) and the
  kernel, about 250 KB stay free on 512 KB: room for the program, its
  modules and a document of more than 100 KB in memory. Below 512 KB the
  desktop and a document do not fit together. On floppies the word
  processor and its fonts go on a disk of the 720K set with room (disk 3
  has about 220 KB free).
- Fonts: FreeGEOS (section 2, Screen and fonts).
