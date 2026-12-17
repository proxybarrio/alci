# Alci Write, the word processor (task D8): design

Name: Alci Write (decided 2026-12-02; "geoWrite" is a trademark of the
GEOS companies and Apache 2.0 grants no rights to names). The program
file stays `wp.prg`.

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

The rule since step 3: wherever the C64 version has an answer (data
layout, fonts, drawing, speed, memory, the look), the word processor
takes the C64's; PC/GEOS and others only for what the C64 lacks.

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
  C64's streaming): done with the text in pieces (3t).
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
3. Character formatting and proportional fonts (brought forward from
   step 7): codes in the text as on the C64, bold, italic, underline,
   font and size; the GEOS bitmap fonts with the two caches.
4. Paragraph formatting: margins, indent, alignment, tabs, line spacing;
   a ruler (done, 3f).
5. RTF save and open (done, 3g).
6. Pages: page table, lazy pagination, page breaks, header and footer.
7. Selection, cut and paste.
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

## 3d. Step 3 done (2026-12-02)

- Formatting as geoWrite keeps it: codes inside the text, not run arrays.
  A code is five bytes, ESC, family, size, style, END (each value offset
  so that it is never a control character); the formatting in force at a
  position is the last code before it, and every line of the screen's
  table keeps the formatting at its start, so any line is measured and
  drawn alone. Run arrays (PC/GEOS) would need their own storage and
  updating on every edit; the codes cost nothing until used.
- Keys: Ctrl-B bold, Ctrl-K italic, Ctrl-U underline, Ctrl-F the next
  family, Ctrl-G the next size (9, 10, 12, 14, 18, 24); also buttons. A
  key right after a code changes that code instead of adding another; the
  cursor never stops inside a code; a letter typed at the start of a
  paragraph takes the paragraph's formatting.
- Fonts: Berkeley, University (the default, 12 points), Esquire and Bison
  from FreeGEOS (`alci/contiki/fonts/README.md`), converted on the PC into
  the C64's form: per size the offsets of the letters and one strip of
  pixel rows with all of them side by side. Two caches as on the C64: the
  widths of up to 12 sizes (450 bytes each), always there for layout;
  the strips, 32 KB at most, least recently used out first, read from the
  file only to draw. Bold, italic and underline are drawn when a font has
  no such face (bold one pixel wider, italic slanted one pixel every three
  rows). Without font files the program draws with a built-in font made
  from the desktop's own, its letters as wide as their ink (as the C64
  has BSW in its kernal).
- Drawing: the canvas is now one pixel row after another (`ctk_gfx_bitmap_rows`),
  a letter is ORed in a byte at a time from its strip, the row's address
  worked out once per row; each canvas row remembers how far it holds ink,
  so wiping and moving touch only that much (also on the screen,
  `ctk_gfx_scroll_px` moves by pixel rows). Lines take the height of
  their tallest font.
- Speed on the 86Box XT (8088 at 4.77 MHz, CGA, `ctk -Bw`, University
  12): a letter at the end of a line 57 ms, at the start of a paragraph of
  five lines 57 ms, Enter 87 ms (on average with one scroll of the view),
  opening 2.9 s. The first build took 140 ms a letter and 229 ms an
  Enter: the line was walked again from its start for every key, a byte
  of a letter cost a multiplication, and rows were cleared with the
  libc's far `memset`, which goes a byte at a time in C. Now the walk
  goes on from where it stopped, the multiplication is once per row, and
  clearing and moving use `rep stosw` and `rep movsw`.
- `wp.prg` 18.2 KB. `tools/wptest` also types formatting keys and checks
  that the cursor is never inside a code; it runs on 40 and 80 columns,
  with cells of 8, 14 and 16 pixels, and without font files. It found
  seven faults before release (among them the underline of a trailing
  space drawn by one path and not the other, and a font set used after
  the cache had given it away).
- Checked on QEMU (VGA, EGA, CGA four colours), also without fonts.

## 3e. Accented letters (2026-12-02)

- Programs of the desktop get letters beyond ASCII in Latin-1 (0xa0 to
  0xff), the code of the word processor's text and fonts; the desktop's
  own keys stay in 0x80 to 0x9f, so the two never meet. Before, a
  national keymap of the kernel (which sends code page 437) gave è as
  0x8a, the code of End.
- The desktop turns code page 437 from the console into Latin-1, and
  gives every keyboard dead keys: Alt and an accent, then the letter.
  Alt-` grave (à è ì ò ù), Alt-' acute (é á í ó ú ý), Alt-^ circumflex,
  Alt-" diaeresis, Alt-~ tilde (ñ ã õ), Alt-, cedilla (ç); capitals too.
  The accent then a space gives the accent alone; then any other key,
  the accent and that key.
- The GEOS fonts have all of Latin-1. The built-in font (the window
  font, ASCII only) draws an accented letter as the letter and a small
  accent above it when the letter leaves two rows free (all of them on
  screens with tall cells; on 8x8 cells the lower-case ones), the cedilla
  below.

## 3f. Step 4: paragraphs and the ruler (2026-12-02)

- A paragraph's ruler is a code in the text, as geoWrite's ruler escape:
  RULER, left margin and first line (pixels from the page's left edge),
  right margin (from its right edge), alignment and spacing, eight tab
  stops, END; 25 bytes, every byte inside 64 or more, so it is never
  taken for a new line or another code. A ruler code only ever opens a
  paragraph and holds for the paragraphs after it up to the next one; the
  formatting kept at the start of each screen line holds the ruler too.
- Changing the ruler of the cursor's paragraph writes its code (or puts
  one in) and, as geoWrite's `reinsertCurrentRuler`, opens the next
  paragraph with a copy of the ruler it had, so that only that paragraph
  changes. Joining two paragraphs takes the second one's ruler away and,
  the same way, keeps it for the paragraphs after.
- Alignment left, centred, right, justified (the spaces of a line broken
  by wrapping widened, the extra pixels shared out from the left; the
  last line of a paragraph and lines with tabs stay left); spacing single,
  one and a half, double; tabs at the ruler's stops, then every 32 pixels
  from the left margin. Typing at the end of a line still draws one
  letter when the paragraph is left-aligned or justified.
- Keys: Ctrl-E the next alignment, Ctrl-P the next spacing, Tab a tab
  (CTK gives the window the Tab key when none of its buttons has the
  focus: `patches/ctk-tab-key.patch`). The ruler bar above the text shows
  the cursor's paragraph's ruler; with the pointer, a click near a mark
  takes it (the first line's mark in the upper half, the left margin's in
  the lower) and a second click on the ruler puts it there; a click away
  from the marks sets a tab, a taken tab dropped off the ruler goes away,
  Esc leaves a taken mark where it was. The desktop's keyboard pointer
  (F6) does the same without a mouse.
- `tools/wptest` sets random rulers (margins, first line, tabs) among the
  keys, and checks every 97 keys that every ruler code opens a paragraph.
  It found two faults the old texts never showed: a word cut because it
  was longer than a line went back up two lines when it got shorter, and
  the line after a deleted new line kept the first-line margin.
- 86Box XT: a letter 60 ms, at the start of a paragraph 61 ms, Enter
  94 ms; `wp.prg` 23.8 KB.

## 3g. Step 5: RTF (2026-12-02)

- RTF is the program's own format: a new text is saved as RTF (a name
  without an extension gets `.rtf`); a name ending in `.txt`, or a file
  that was plain text when opened, is saved as plain text (the letters
  only). Opening tells RTF by its `{\rtf` start.
- Written: for each paragraph `\pard` with its ruler (`\li \fi \ri`,
  `\ql \qc \qr \qj`, `\sl` with `\slmult1`, `\tx`), then at each change
  the font (`\plain \f \fs \b \i \ul`); letters beyond ASCII as `\'xx`.
  Sizes stay in points; the text area stands for an A4 page (11906 twips,
  page margins 0, the margins are the paragraphs' indents). The GEOS
  faces are written with the name of the face other programs have that
  looks most like them, the GEOS name as the alternative (`\falt`):
  Berkeley as Verdana, University as Arial, Esquire as Arial Narrow,
  Bison as Courier New; reading maps those names back.
- Read: the same words, also `\u` (Latin-1 kept, quotes and dashes
  mapped), code page 1252 bytes, `\tab \line \page \cell \row`,
  `\bullet`, `\~`; the font table by name (Verdana, Tahoma, Geneva:
  Berkeley; narrow and condensed faces: Esquire; Courier and monospaced:
  Bison; the rest: University); colours, styles, pictures, headers,
  footers, footnotes and every `\*` group skipped. A paragraph's margins
  are scaled from the file's page to the text area. The reader keeps its
  state (24 nested groups, 32 fonts) in about 250 bytes taken only while
  reading.
- Checked: `tools/wptest` saves every random text as RTF, reads it back
  and compares letter by letter the letter, its font and its ruler, on
  every screen geometry; RTF from LibreOffice and pandoc opens (text,
  bold, italic, sizes, accents, quotes, bullets); RTF saved here opens in
  LibreOffice with the same text, sizes, styles and indents. Saved and
  opened again on QEMU.
- The desktop's loader now reads a packed program's code to the top of
  its own far segment and unpacks it in place there, instead of through
  a near buffer as big as the packed code: `wp.prg` (28.9 KB, code 29 KB)
  no longer fitted in the desktop's near memory. Opening the editor got
  faster too (1.16 s to 0.97 s on the 86Box XT); the word processor opens
  in 3.9 s (3.2 s before RTF).

## 3h. Selection, clipboard, more styles (2026-12-02)

The plan from here (decided 2026-12-02): Alci Write gets every function
of geoWrite 2.1 (its menus: File, Edit, Font, Style, Options, Page) and
the ones added here, before other desktop work: (1) selection, cut, copy,
paste and the missing styles; (2) pages, page breaks, previous/next/go
to page, first page number, narrow or wide page, header and footer with
date, time and page number, title page, preview; (3) search and replace
(whole or partial word, this page or all); (4) print to PDF, then to
printers; (5) undo and redo (Ctrl-Z, Ctrl-Y, many levels), revert to the
saved file, rename; (6) pictures in the
text, with hide pictures; (7) Liberation fonts, `.docx` import, decimal
tabs. Later, when it is all there: make it much faster (opening above
all).

Done in this step:

- Selection: Shift and the arrows, Home and End; the pointer held down
  and moved; Ctrl-A selects everything. Shown inverted. Typing, Enter,
  Tab, Backspace and Delete replace or take out the selection; a style,
  font or size key applies to the whole selection (the codes inside it
  changed in place, one at its start, one at its end that puts back what
  followed).
- Ctrl-X, Ctrl-C, Ctrl-V. The desktop has one clipboard for all its
  programs (`desk.h`: `clip_put`, `clip_get`, `clip_version`) holding
  plain text in far memory; Alci Write also keeps its own copy with the
  codes and pastes that while the clipboard still holds what it put
  there, so fonts and rulers come with the text. Taking text out keeps
  the font of what follows and the rulers of the paragraphs after; a
  pasted ruler never lands inside a paragraph.
- Styles as in geoWrite's Style menu: outline (Ctrl-L: the letter drawn
  hollow, one pixel around), superscript (Ctrl-R) and subscript (Ctrl-D)
  (two thirds of the size, raised by half the ascent or lowered by a
  third), plain text (Ctrl-T); in RTF `\outl`, `\super`, `\sub`.
- The kernel sends Shift with the arrows, Home and End as xterm does
  (`ESC [ 1 ; 2 A`), from the grey keys and from the keypad's (NumLock
  off, the only arrows of an XT keyboard), and ignores the shifts a
  keyboard adds by itself around the grey keys; the desktop turns them
  into `CH_SHIFT_UP` and the like.
- `tools/wptest` also types Shift and the arrows, cut, copy, paste,
  select all and the new styles; at the end it pastes the whole text
  after itself and checks the letters and fonts. It found: an empty
  selection that came back to life when the cursor moved, rulers and
  font codes put before the ruler opening a paragraph, positions left
  stale after a ruler was set, and the height of a line that starts in
  a superscript computed below zero (a glyph drawn into the next line).
- `wp.prg` 34 KB (code 36 KB, data and bss 9.5 KB). 86Box XT: a letter
  62 ms, Enter 95 ms, opening 4.1 s.

## 3i. Pages, first part (2026-12-02)

- The page: as geoWrite's narrow page, 496 pixels wide (a pixel a point:
  about A4's text width) where the window is wider, else the window's
  width; its text as high as A4's proportions leave after a margin of a
  twelfth above and below (584 pixels at 496). The ruler's scale stops at
  the page's right edge, marked; RTF maps the page to A4 (11906 twips).
- Lines go on a page while they fit; the first line that does not fit,
  or the line after a page break, starts the next page, shown with a gap
  and a dashed line above it. A page break is a byte in the text (0x0C,
  form feed: `\page` in RTF, a form feed in plain text) that ends its
  line; F2 puts one in.
- The page table, kept lazily as geoWrite does: the start of every page
  known so far (from the first page on) with the formatting there, in far
  memory (400 pages). A change drops the pages from its paragraph on;
  they are found again by laying out lines when needed: going to a page,
  scrolling up past a page's top. Each screen line knows its page and its
  place on it; the view's top line knows where the line above it ended.
- F7 the page before, F8 the page after (F1, F3 and F5 belong to the
  desktop; the desktop now passes F7 to F10 on, F6 stays its keyboard
  pointer); the status line shows the cursor's page.
- `tools/wptest` puts in page breaks and moves by pages; with `WPPG` set
  it also checks every line's page and place against a pagination from
  the first page. That found: the line above the view taken as ending at
  the top of its page; a page start kept after a change to its own first
  line; codes rewritten in place (a selection's font, a ruler) not
  dropping the pages after them; a line whose height changed while the
  lines after it stayed in place; and a word moving up into the line
  above the view because the view's second line was typed into.
- A dotted right edge of the page drawn in every line made every line
  "inked" across the page, so the screen was sent 62 cells a row: Enter
  went from 95 to 363 ms. The edge is now marked on the ruler only.
  86Box XT: a letter 62 ms, Enter 99 ms; `wp.prg` 37 KB.

## 3j. Pages, second part: header, footer, page options (2026-12-02)

- The header and the footer are texts of their own, as in geoWrite: on
  every page, the header in the page's top margin and the footer in its
  bottom one (the twelfth of the page above and below the text), so they
  never move the text's lines. Each is edited with the same engine: F9
  (header) or F10 (footer) puts its blocks in the engine's place while the
  text's blocks wait aside (a copy of the block table in far memory); the
  same key, or the other one, goes back to the text, its view, cursor and
  pages as left. While edited the status line says "Header" or "Footer"
  instead of the page. A header holds up to 8 blocks (16 KB).
- Fields, a byte each, shown as what they stand for: F2 the page's number
  (`#` while edited; the number when pages are printed), F7 today's date
  ("2 Dec 2026"), F8 the time ("14:05"), from the PC's clock read as UTC
  (computed here: no `mktime`). In the text F2, F7 and F8 keep their
  meaning (page break, page before, page after).
- F4, the page dialog: a page to go to (its number as printed), the first
  page's number, and a title page (no header nor footer on page 1). The
  status line shows the page's number as printed.
- RTF: `{\header ...}` and `{\footer ...}` (also read: `\headerr`,
  `\footerr`; `\headerl`, `\headerf` and the like skipped), fields as
  `{\field{\*\fldinst PAGE}{\fldrslt ...}}` (DATE and TIME with a
  format), read back as fields, `\chpgn` too; `\titlepg`; `\pgnstarts`.
- Codes are now put in whole or not at all (`ins`): a text or header that
  is full could leave half a code, which `tools/wptest` found once headers
  had a limit. It also found a view left with the old lines' ink below
  the text's end when the lines above it shrank (rows below the last line
  now wiped there too).
- `tools/wptest` presses F9 and F10 at random, types fields, and checks
  the header and the footer through the RTF round trip with a title page
  and a first number. `wp.prg` 41 KB.

## 3k. Search and replace (2026-12-02)

- Ctrl-F opens geoWrite 2.1's search box: a word to find, its
  replacement, whole words or parts of words, all the text or the
  cursor's page; Next, Replace (the selection if it is a match, then the
  next one), All (every match, laid out once at the end, how many said).
  A short selection is taken as the word to find. Letters match whatever
  their fonts (codes between them are skipped), upper and lower case
  alike (Latin-1 too). In a header or footer the search covers it.
  The next font moved from Ctrl-F to Ctrl-Q (the Font button as before;
  Ctrl-Q turned out to be the desktop's own quit key, so the Font button
  is the way).
- CTK draws nothing of a window under a dialog; a patch
  (`patches/ctk-dialog-canvas.patch`) lets the canvas of the window just
  under it be drawn, then the dialog again over it, so the match found is
  seen selected while the box stays open.
- `tools/wptest` searches, replaces and replaces all at random, and
  checks that what is selected after a search is the word (and a whole
  word when asked). `wp.prg` 43 KB.

## 3l. Preview and print to PDF (2026-12-02)

- Ctrl-W shows the page whole, as printed (geoWrite's preview): A4, the
  text's lines where the layout puts them, the header in the top margin
  and the footer in the bottom one (not on page 1 with a title page),
  fields filled in. The page is drawn in far memory (43 KB at 496 pixels
  wide), then shrunk into the window: rows taken by d (to fit the
  height), pixels across by d over the screen's pixel shape (2.4 times
  taller than wide on CGA), a pixel inked when enough of its block is;
  white bytes are skipped, so the shrinking costs little. PgDn and PgUp
  (and the arrows, F7, F8, Home, End) turn the pages; Esc or Ctrl-W goes
  back; any other key goes back and acts on the text.
- Ctrl-P in the preview prints to PDF: its name asked (the text's, with
  `.pdf`), every page written. The letters are the standard PDF fonts
  (Helvetica in its four styles for the three sans fonts, Courier for
  Bison; no font in the file), each word placed where the screen has it,
  in a size that makes the font as wide as the screen font's letters on
  average, and stretched (80 to 125%) to the word's width, so the lines
  break as on the screen. Underline as a bar, outline as stroked
  letters, super and subscript raised and smaller. The widths come from
  the Adobe Core 14 metrics (`tools/pdfwidths.py` makes the table).
- The lines of a page are laid out one at a time through the view's
  first line (`measure`), so a page may have any number of lines.
- Found on the XT build: a program's own function reached through a
  pointer goes through the desktop's slots, and a near call to that
  address from the program's code lands in the wrong segment. The
  printing first chose its output through a function pointer and crashed
  the desktop; it now uses a flag. Rule: no pointers to a program's own
  functions except those the desktop calls (callbacks).
- The rows' ink table (`ink`) moved to far memory: the near heap is the
  desktop's, shared by every program.
- `tools/wptest` opens the preview at random, turns pages, goes back,
  and at the end writes the PDF and checks it with `qpdf --check`.
  `wp.prg` 50 KB (51 KB of code): next, the reading and writing of files
  may move to a module of their own before the code reaches 64 KB.

## 3m. Undo, redo, the File menu (2026-12-02)

- Undo (Ctrl-Z) and redo (Ctrl-Y), many levels: every change to the text
  is logged as it is made (a byte put in, a byte taken out, a byte written
  over, the last two with the byte), in a ring of 4096 entries (16 KB of
  far memory, taken at the first change); the changes of one action form
  a step that starts with a mark holding the cursor, letters typed one
  after another stay in one step. Undo plays the last step back and puts
  the cursor where it was; redo plays it forward; a new change drops what
  could be redone; when the ring is full the oldest steps go whole. The
  codes rewritten in place (a selection's font, a ruler) go through one
  function (`put_at`) so they are logged too. Switching to the header or
  footer, opening and New forget the history.
- Found on the XT build: ia16-gcc got `(unsigned char)(x >> 22)` wrong
  for a 32-bit `x` (redo put in wrong letters); the byte and the type are
  now taken from the high word first.
- The File button (in place of Open, Save and New, which leaves the
  status line more room) opens geoWrite's file menu: Open, Save, Save as,
  Rename, Revert (the file as last saved), New, Print (the preview, where
  Ctrl-P writes the PDF), Back; the arrows move in it, Enter chooses.
  New, Open and Revert now ask first when the text is not saved (Save,
  Throw out, Back), as closing did.
- Pasting a copy that begins with a ruler at the start of a paragraph
  without one put the ruler after a font code, inside the paragraph
  (found when the header's rulers were checked): the ruler now goes first.
- `tools/wptest` undoes and redoes one action at random and checks the
  text byte for byte against the text before and after it, and presses
  Ctrl-Z and Ctrl-Y among the other keys.

## 3n. Pictures, and the importer (2026-12-02)

- Pictures in the text, as geoWrite's photo scraps: one bit a pixel, up
  to the page's width less 16 pixels and 200 pixels high, held in far
  memory (64 at most). In the text a picture is a code as long as a font
  code: PIC (0x1C), its number in two bytes, 32, END; it stands on the
  baseline like a big letter, so a line grows to hold it, and a line may
  break before or after it. The cursor steps over it, Backspace and
  Delete take it out, copy and paste and undo carry it.
- File menu, Picture...: a PNG (any colour type and depth, not
  interlaced), a BMP (1, 4, 8, 24 or 32 bits, not packed) or a Netpbm
  file (PBM, PGM, PPM) is read, shrunk by a whole factor to fit,
  turned grey and dithered (Floyd and Steinberg) to one bit.
- The page dialog (F4) shows pictures or only their frames (geoWrite's
  "hide pictures", for speed); the preview and the PDF always show them.
  The preview samples a picture's pixels instead of inking a shrunk pixel
  for any ink in its block, so that greys stay grey.
- RTF: a picture is written as a PNG (`\pngblip`, deflate blocks stored,
  not packed), which Word and LibreOffice read; read back from the same.
  PDF: an image mask in place. LibreOffice keeps a raised letter raised
  past `\plain` and loses what follows it, so the writer now says
  `\nosupersub` after a raised or lowered letter (found when the RTF was
  opened in LibreOffice, `soffice --convert-to`).
- The code reached the limit of a program (64 KB less the room the
  module builder moves it by: about 56 KB). Reading files moved into the
  importer, `wpin.prg` (`wpin.c`), a program of its own that the word
  processor loads when it needs it (`LOADER_LOAD` with a request,
  `wpin.h`): it reads RTF straight into the word processor's text (the
  blocks, the header and footer, the pictures, through pointers: both
  share the desktop's data segment) and reads picture files. Its inflate
  follows RFC 1951 as Mark Adler's puff does (written here). What the
  two share is in `wpcore.h`. `wp.prg` 50 KB (51 KB of code), `wpin.prg`
  13 KB.
- `tools/wptest` puts in made-up pictures at random, hides and shows
  them, and checks them through the RTF round trip (size and bits);
  it links `wpin.c` and starts it as the loader would. With `WPIMG` it
  reads a picture file and writes what came out.

## 3o. Alci Sans, Serif and Mono; decimal tabs (2026-12-02)

- Three more font families, drawn as bitmaps from the Liberation fonts
  2.1.5 (`tools/ttf2wpf.py`: FreeType's hinting at one bit, a pixel a
  point, each letter cut to its advance as in the GEOS fonts): Alci Sans,
  Alci Serif, Alci Mono, sizes 9 to 24 (Mono to 18), bold drawn for 10,
  12, 14. Their widths are those of Arial, Times New Roman and Courier
  New (and of the PDF's Helvetica, Times and Courier), so a document from
  Word or LibreOffice breaks its lines nearly as there, and the PDF's
  letters fit the screen's without stretching. Licence: the Liberation
  fonts are under the SIL Open Font License 1.1 with the Reserved Font
  Names Liberation, Arimo, Tinos and Cousine; a font made from them by
  changing its format is a Modified Version, which may not carry those
  names: hence Alci Sans and the others (`fonts/README.md`,
  `fonts/LICENSE-OFL-1.1.txt`, copied to `/lib/ctk/ofl.txt` with them).
  The Font button goes through seven families, skipping those whose
  file is not on the disk (a floppy has only some).
- RTF: the font table says `Arial`, `Times New Roman` or `Courier New`
  with the font's own name as `\falt`; the importer reads `\falt` first,
  so University stays University and Alci Sans Alci Sans, and maps other
  programs' fonts to the nearest: Arial, Helvetica, Arimo to Alci Sans;
  Times, Tinos, Georgia to Alci Serif; Courier, Consolas to Alci Mono;
  Verdana, Tahoma to Berkeley; narrow ones to Esquire; the rest by their
  kind (`\froman` serif, `\fmodern` mono, else sans).
- PDF: Alci Serif prints in Times, Alci Mono and Bison in Courier.
- Decimal tabs: a click on a tab stop takes it, a second click on the
  same spot makes it a decimal stop (a dot in its mark), or a left one
  again. A decimal stop puts the decimal point (the last `.` or `,` of
  the word after the tab; none: the word's end) on the stop. In the
  ruler code the stop's position keeps it in its top bit; RTF `\tqdec`.
  Typing in a paragraph with a decimal stop takes the slower way (the
  word before the point moves as letters come).
- Putting a picture at the start of a paragraph put it before the
  ruler code (found by `tools/wptest`): it now goes after it.

## 3p. Word's .docx read (2026-12-02)

- Open reads a `.docx` too (a file starting with `PK`): the importer
  finds the zip's directory at its end, takes `word/document.xml`, the
  default font from `word/styles.xml`, the first header and footer
  (`header1.xml`, `footer1.xml`), inflates each as it reads it (the same
  inflate as for PNG, now fed from the zip member) and follows the XML's
  tags as they come, with no tree: paragraphs with their alignment,
  indents, line spacing and tab stops (decimal ones too); runs with bold,
  italic, underline, outline, raised and lowered, size and font (by name,
  as for RTF); tabs, line and page breaks; tables as rows of cells
  between tabs; headings bigger and bold; page, date and time fields
  (`fldSimple` and the begin/separate/end kind); UTF-8 and entities to
  Latin-1, quotes and dashes to their ASCII forms. Not read: pictures,
  the page's own margins (they come at the end of the file: A4 with
  Word's 1440-twip margins is taken).
- A text read from `x.docx` is saved as `x.rtf` (the word processor
  writes RTF, not `.docx`).
- Checked with files LibreOffice wrote (`soffice --convert-to docx`) from
  RTF and HTML, in `tools/wptest` and on the desktop in QEMU.
  `wpin.prg` 18 KB.

## 3q. Opening faster (2026-12-02)

- Measured on the 86Box XT (8088, 4.77 MHz, hard disk), `ctk -Bw`, which
  now also says when the program was read and started ("loaded"): the
  word processor opened in 5.1 s, of which 2.9 s reading it and 2.2 s
  drawing its window. Now 3.6 s (2.7 and 0.9):
  - the canvas of a window just cleared is drawn only where it has ink
    (`ctk-gfx.c`): the cells were drawn blank one by one, 1.8 s for an
    empty page; which cells hold ink is found a pixel row at a time with
    the string instruction (`repe scasb`), 0.16 s;
  - the loader's fixes: the 2300 of the 2500 that add the data's
    address to a word of the code are done in a loop of the processor's
    own instructions (0.27 s in C);
  - a program not packed (`CM`) has its code read straight into its
    segment, as a packed one does (it went through a near buffer, which
    a 52 KB program could not have). Not packing the word processor
    would save another 0.5 s on a hard disk (the unpacking takes 0.64 s,
    the reading of the 14 KB more 0.4 s less than that), at the cost of
    room on the floppies: `NOPACK=1 make` builds such programs, for a
    hard disk release to decide.
- What is left: reading the packed code (1.3 s, the disk), unpacking it
  (0.64 s), the data and fixes (0.37 s), the first page with its font
  (0.27 s), the window (0.5 s). A program closed and opened again is
  kept in memory by the loader and opens at once.

## 3r. The wide view for CGA (2026-12-08)

- CGA's 640x200 on a 4:3 monitor has pixels 2.4 times as tall as wide,
  so a font drawn a pixel a point looks squeezed and its thin letters
  are hard to read. The C64 has the same problem in a smaller form, and
  geoWrite answers it by showing only part of the page and scrolling it
  sideways. Alci Write now does the same on such screens.
- `tools/wpfwide.py` makes a `.wp2` from each `.wpf`: every letter
  exactly twice as wide. Letters of the outline fonts (Alci Sans, Serif,
  Mono) are drawn again by FreeType at 144 by 72 dots an inch, hinted
  for the wide pixels, so their strokes fall on whole pixels. The GEOS
  bitmap fonts have their pixels doubled, which gives them the
  proportions they were drawn for. Byte 21 of the header says 2.
- The text is still laid out in points: a letter's width is its wide
  width halved, so the line and page breaks are those of the narrow
  view, the PDF and the print. Only the drawing changes. A point is two
  pixels across, and the view's left edge (`hx`) moves when the cursor
  comes within a quarter of the view of an edge, in steps of 8 points.
  Synthetic bold, outline, italic slant, underline, the selection,
  pictures, the cursor and the ruler follow the same rule.
- The narrow view on such screens is drawn at 1.25 pixels a point, not
  one: the most that keeps the page's line whole (496 points, 620
  pixels in a 624-pixel window), and letters a quarter wider, so less
  squeezed. The layout is still in points: a letter goes at its point
  times 1.25, so the next may start a pixel into it or a pixel after.
  The letters come from a `.wp5` file (`tools/wpfwide.py -5`, FreeType
  at 90 by 72 dots an inch, the outline fonts only), or are made once
  in memory from the strip, each column taken from the column nearest
  to its middle (the GEOS fonts, and the floppies where there is no
  `.wp5`). Elsewhere (EGA, VGA) the narrow view is a pixel a point, as
  before.
- A family without its `.wp2` has its `.wpf` letters doubled while they
  are drawn. Printing and the preview are drawn a pixel a point, with
  each pair of wide pixels made one.
- On by default when the cell is 8 pixels high, the window at least 512
  pixels wide and the screen at least three times as wide as high (CGA,
  Tandy, T1200). File menu: Zoom, or Ctrl-] (F5 is the desktop's), turns
  it on and off.
- The `.wp2` and `.wp5` files are on the hard disk image (438 KB more). The
  floppies have no room for them: there the narrow letters are doubled.
- `tools/wptest` runs the 640x200 screen too; the check counts how often
  the view moved sideways (hundreds of times a run).
- The module was built with `-fno-reorder-functions`: GCC had put two
  rarely called functions in `.text.unlikely` at the end of the code,
  more than 32 KB from what they call, which the linker refused.

## 3s. The toolbar as geoWrite's menu row (2026-12-08)

- The row of buttons (File, B, I, U, Font, Pt) and the status label are
  now one bitmap the program draws, as it draws the ruler: the words
  File, Font and Size between dotted lines, B, I and U, four pictures of
  the alignments (left, centred, right, justified), the file's name and
  the page at the right end. B, I, U and the alignment in force at the
  cursor are drawn inverted. A click does what the key does; a click on
  an alignment sets it (before, only Ctrl-E went round them).
- In the desktop's small bar font (`elks/font-bar.h`), a free pixel row
  at the top, so nothing touches the title bar.
- Esc, with nothing selected and no ruler mark taken, opens the File
  menu (the buttons could be reached with the keys; the bitmap cannot).
- The ruler numbers the inches (72 points), as geoWrite's, except where
  a mark is.
- The toolbar reads the style at the cursor with x_of, keeping x_of's
  memory as it was: the walk can come between a change and its layout.
- Two-colour screens: the desktop's buttons have no line at the top, a
  shadow under them and on the right, a pixel down and right of the
  box's sides (the light from the top left).

## 3t. The text in pieces (2026-12-08)

Every place in the text was a 32-bit number (the whole document in
memory, up to 384 KB). On the 8088 each sum, comparison and step on such
a number costs several instructions, and the document had to fit in
memory. Now the document is in pieces, as geoWrite's on the C64 (each
page a record of at most 7 KB, the page being edited the only one in
memory, the places in it 16-bit): the engine works in a window on the
document, its places 16-bit; documents from elsewhere (RTF, .docx, text)
of any length still open, cut in pieces as they are read and written
back whole.

- P0: the type `tpos` (`wpcore.h`) for every place in the text, apart
  from the program's other 32-bit numbers.
- P1: places that must outlive a window are the document's (`dpos`,
  32-bit): the page table and where the pages are to be found again
  (`pdirty`), the undo log, search, the header and footer views, printing.
- P2: the window. The document is a list of blocks (`dblk`, `dblen`); the
  window is a run of them (`blk = ab + wb`, `nblk`, `len`), `wbase` bytes
  from the document's start, `wafter` bytes before its end. Its start and
  end are a paragraph's, made the start of a block by cutting one
  (`w_start_at`: about the distance wanted before the place, else the
  next paragraph's start before it, else the start of its own paragraph
  if the window still holds the place well); the formatting in force at
  its start is kept (`wst`, which `state_at` starts from). Only inside a
  paragraph longer than three quarters of the window does it start
  elsewhere (a place out of any code, `d_clean`; `wpara` 0): its lines
  are laid out from there, and changing that paragraph's ruler there is
  refused ("A paragraph too long for this"). It moves:
  - before each key (`w_keep`) when the cursor, the view or a selection
    comes within a quarter of it from an edge with more text beyond;
    every place the view holds (cursor, selection, lines, the justified
    spaces) moves with it (`w_shift`);
  - when the cursor goes far (`w_at`: a page, a match found, undo);
  - along a walk through the document (`w_fwd`: the pages, search,
    saving, printing), parked (`w_park`): the view's places are left
    alone and the window put back after (`w_unpark`).
  Neighbouring small blocks are made one as it moves (`d_merge`), as the
  moves cut blocks. A header or a footer is a document of its own (the
  engine's `ab` and `al` point to its blocks), always whole in the
  window; the far copy of the text's block table that switching to it
  needed is gone. A selection longer than the window allows is cut to
  what fits around the cursor; Ctrl-A on a text longer than the window
  selects as much as it holds ("A long text: part selected").
- P3: `tpos` is 16-bit, the window at most 56 KB (`WMAX`), no change ever
  taking it past `WCAP` (0xff00): the window moves before each key, undo
  and replace all move it as they go, and so does a long paste.
- P4: the work file. When far memory runs short, a block away from the
  window is written to `/tmp/wp<pid>.tmp`, a slot of 2 KB each, and its
  memory given back (`spill`, `wf_spill` in `wpcore.h`, also used by the
  importer); its pointer holds the slot (segment 0) until the window
  comes back to it (`b_load`). A block read back keeps its slot while it
  is not changed (`bslot`, in far memory, taken with the work file): sent
  out again, nothing is written, and such blocks go first. So a walk
  through the document (saving, printing, counting pages) only reads.
  Reading a byte of a block outside the window (looking for a
  paragraph's start) goes through a copy of one block (`d_at`, `dbuf`);
  the formatting at a new window's start is read forward from the old
  window's end or from the page known last before it (`d_fwd`), not back
  through the work file. The text never takes the last 48 KB of far
  memory (`RESERVE`: fonts, the undo log, the clipboard), but for its
  first two areas of 16 KB, which it needs to work at all (on a 512 KB
  XT there may be no more). When memory
  cannot hold a whole window, or holding it would leave no block for the
  keys to come (`spare`), the window is read from the place wanted
  outwards and placed again at a size that fits (`wcut`). Blocks read
  from a file are filled whole (`LFILL`; a key in a full block splits it),
  and neighbouring blocks are made one up to a whole block as the window
  moves, so 192 blocks still hold 384 KB. The work file goes when the
  program closes.

Measured (`ia16-elf-gcc -Os`, `lib/wp.prg`; 86Box XT, 8088 at 4.77 MHz,
CGA, hard disk, `ctk -Bw`, two runs each):

| | code | data + bss | open | a letter | Enter | a letter at a paragraph's start |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| before (P0) | 56,508 | 15,054 | 4180 ms | 82 ms | 198 ms | 157 ms |
| P2, 32-bit places | 61,590 | 15,212 | | | | |
| P3, 16-bit places | 56,575 | 14,932 | 4190 ms | 81 ms | 194 ms | 155 ms |
| P4, the work file | 61,433 | 15,084 | 4430 ms | 81 ms | 195 ms | 155 ms |

16-bit places pay for the window (with 32-bit places it cost about 5 KB
of code); typing is a little faster; the work file adds about 5 KB of
code, and opening takes the time of reading it (about 24 ms a
kilobyte). Near memory (the desktop's, shared by the open programs) is
as before: the work file's own tables are in far memory, taken when it
is first needed.

Long texts, on the same XT (`ctk -Bw <file>` in a test build of the
desktop, `-DWPBENCH_FILE`: the same keys on the file, then Ctrl-S; the
file saved compared byte for byte with `tools/wptest` doing the same on
the PC, `WPBWIN`, `WPBWOUT`):

| | text | memory | open | a letter | Enter | a letter at a paragraph's start | Ctrl-S |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| before (P0) | 100 KB | 640 KB | 46.2 s | 1294 ms | 4266 ms | 185 ms | 37.9 s |
| P4 | 100 KB | 640 KB | 47.5 s | 1277 ms | 4219 ms | 181 ms | 34.7 s |
| P4 | 300 KB | 640 KB | 136.1 s | 1282 ms | 4219 ms | 181 ms | 130.9 s |
| P4 | 300 KB | 512 KB | 144.3 s | 1301 ms | 4219 ms | 181 ms | 142.7 s |

The 300 KB text has about 120 of its 147 blocks in the work file at 640 KB,
about 145 at 512 KB. Saving it
took 1480 s in the first version of the work file: every block read
back was written out again, and the formatting at a new window's start
was looked for back through the work file. Now a block read back and
not changed is dropped without writing (its slot still holds it), and
the formatting is read forward from the window's end or a page known
(`d_fwd`); `state_at` finds the last code with the string instruction
(`last_end`), a block at a time.

Typing in a screen full of text costs the drawing of the lines that
change (a letter that rewraps a paragraph, Enter that moves every line
below), as before the pieces; the window adds nothing to it.

`tools/wptest` checks it all: long texts (`WPBIG`) in small windows
(`WPWIN`) that move often, the window checked after every key (its
blocks, their place, its start, the formatting there, every block of it
in memory), the pages from scratch, the RTF and the PDF written through
a small window compared byte for byte with those written through a large
one; with text memory short (`WPMEM`), blocks going to the work file,
and the document after every key compared with that of the same keys
with all of it in memory. Faults it found that were there before: a
font set in use given away by the cache while a decimal tab measured
the word after it (more than 12 fonts and sizes near each other: a wrong
letter drawn; the set is now pinned); replace all finding nothing
leaving the old selection drawn; undo after a change of more than
4096 bytes at once (a long paste or cut) going round its log for ever:
such a change now empties the log ("Nothing to undo"); and a ruler
change that ran out of memory after copying the ruler to the next
paragraph leaving the view as it was. Replace all now also keeps the
cursor where it was (it was left at the last match).

Still open:

- Ctrl-A on a long text selects only what the window holds; copying and
  formatting the whole document through the pieces is a later step.
- A paragraph longer than three quarters of the window (42 KB) is laid
  out from the window's start when the window starts inside it.
- Undo keeps 4096 changes: a single change longer than that (a paste or
  cut of more than 4 KB) cannot be undone.
- Long random runs of `tools/wptest` (`WPBIG`, with a small window or
  without one) find two faults the window takes no part in, there
  before P4: seeds 630 and 1365 (`WPBIG=50000 WPPG=1`) a line placed a
  few pixels off a fresh layout of the pages, seed 1255 (`WPBIG=70000`,
  80 by 25 with 14-pixel cells) a letter of the footer lost when saved
  as RTF and read back. Not yet found.
- With memory too short even for a smaller window (the work file cannot
  be read back), the window is left empty and the program says "Memory
  full".

## 3u. Timed on the screen, against os8088 (2026-12-08)

Alci Write was timed against os8088's word processors on the 86Box XT
(`alci/docs/wp-os8088.md`, scripts in `alci/tests/wpcmp/`), from the key to
the screen. That found what `ctk -Bw` does not see, the same on the image
from before the text in pieces (P0):

- The second page down from the start of a text moves the view one line
  at a time, about one a second, for some 11 s, and leaves copies of the
  last line drawn over each other below the text. Page up the same.
- End at a line's end, after two pages down: 4.7 s before anything
  changes.
- A letter in the text's first paragraph: 0.7 to 1.2 s. Enter or
  Backspace there: 6.3 to 7 s.
- On the seventh line of the first screen, with nothing changed before,
  a letter takes 64 to 74 ms, as `ctk -Bw` says.

Next, in this order (the reasons in `wp-os8088.md`): these faults; the
font table in RTF written so os8088's WORD and SCRIBE read it; Word 1 and
2 `.DOC` read; a scroll bar; Edit and Format menus; line and column on
the status line; pictures as `\wbitmap`; sort, renumber and table of
contents; Font and Size as lists; printing; spelling.

## 3v. The screen kept right, Enter and the page keys faster (2026-12-09)

What 3u found, looked into with `tools/wptest`, which now keeps a model
of what the screen shows (`WPSCR`: the cells the program sends, joined
until the desktop draws them, and the scrolls, which move the screen's
pixels at once) and compares it with the canvas after every key, and
with `WPKEYS` (keys on a file opened with `WPLOAD`, for valgrind):

- The copies of a line left on the screen: `ctk_gfx_bitmap_part` only
  notes the cells to send; the desktop draws them after the event. A
  scroll moved the screen's pixels while cells were still waiting, so
  they were drawn later where their pixels had been. `ctk_gfx_scroll_px`
  now draws what waits first (the redraw still to come draws nothing),
  and `scroll` moves the screen before the canvas, so what it draws is
  still what was there.
- Page down and up: one line down (or up) at a time, each a scroll with
  its layout and two moves of the whole canvas, on the screen and in
  memory. Now the view starts again where the lines whole on the screen
  end, less one (`page_key`), and is drawn once.
- Enter, Backspace that joins lines: every line below was drawn again,
  letter by letter. Now all the lines are measured first; those that are
  the same as before (same start, and a sum of what their drawing depends
  on) and only moved have their pixels moved, rows and ink (`move_lines`),
  then the rest is drawn.
- The End key and line down waited for the work above to be drawn.
- RTF: the GEOS names of the faces are no longer written as `\falt`
  groups in the font table (os8088's WORD and SCRIBE ended the table at
  the first one and showed the rest as text). The file says
  `{\*\generator Alci Write;}` before the table, and the importer then
  takes font n as family n; other files are read by name as before.

On the 86Box XT (CGA, the wide view, a 4 KB text, `tests/wpcmp`; ms from
the key to the screen, before -> after): Enter in the middle 4604 -> 524,
Enter at the start 6324 -> 1744, Backspace there 6844 -> 2404, End 4704
-> 64, line down 264 -> 64. Page down 11,096 (line by line) -> 6,744, the
time of drawing a whole view: on the XT a line of the wide view takes
about half a second to draw, and a letter at a paragraph's start, which
lays out and draws its lines again, 0.7 to 1.2 s. The drawing itself is
the next step. `wp.prg` code 61,433 -> 62,987 bytes, near data +384;
`ctk` +32 bytes.

## 3w. Drawing faster in the wide view without .wp2 files (2026-12-09)

A profile on the 86Box XT, taken from outside (the automation socket's
`regs` every 2 ms of emulated time; the module's symbols written by
`tools/mkmod.py` when `MKMOD_SYMS` is set, the desktop's from a link map,
the kernel's from `system.map`), of a page down on the floppies' fonts
(no `.wp2`): nearly half the time in drawing letters, all of it in the
slow C path, as the wide view doubled each narrow letter bit by bit
(`src8`, `dbl4`) while the assembly path takes only a strip already at
the view's size.

- The narrow letters doubled once, as the 1.25 letters are made
  (`get_s5`, now for the zoom asked, 5 or 8): each byte of the strip
  turned into two through `dbl4`, each letter at twice its place. The
  wide view without `.wp2` then goes through the assembly path. Twice the
  strip's memory, counted in `STRIPS` as the others.
- Page up found the line n lines above by laying out its paragraph again
  for each line (`line_start`); now each paragraph above is laid out
  once, the last n line starts kept (`lines_back`).
- `tools/wptest`: `WPNOWIDE` hides the `.wp2` files (a run in `make`),
  `WPNOMADE` takes the old path, to compare the views (the same, byte
  for byte, on four documents).

On the 86Box XT, CGA, a 4 KB text, from the key to the screen (3u before
-> 3v -> now): page down 11.1 -> 6.7 -> 2.8 to 3.7 s; page up 11.6 -> 7.7
-> 3.9 to 4.9 s; a letter at the start 1.2 -> 1.2 -> 0.4 to 0.7 s; Enter
at the start 6.3 -> 1.7 -> 1.2 s; Backspace there 6.8 -> 2.4 -> 1.6 s;
opening from the command 16.8 -> 13.5 s. What remains is the drawing of
the letters themselves (a fifth of a page down) and the layout of the
lines (`line_end`, `cwidth`, `wid`, a fifth). `wp.prg` 63,485 bytes of
code (62,987 in 3v).

## 3x. The next page made while the desktop waits (2026-12-09)

A page down drew the whole view from the new top: 2.8 to 3.7 s on the
XT for os8088's WORD's 28 ms / 0.7 s, which shows a page made before.
Alci Write now does the same in the desktop's idle call (`desk_hook`'s
`idle`, `pp_idle`):

- 0.7 s after the last key, with no selection and the text in memory
  (no work file), the page below the view is laid out and drawn into a
  canvas of its own in far memory, one line a call (`desk_wake_soon` asks
  for the next call within 50 ms). Its line tables go to far memory
  between calls (`tab_io`; the view's are kept meanwhile and put back,
  with `x_of`'s cache and the cells waiting to be sent).
- The page is good while nothing it depends on changed (`struct ppkey`:
  a count of the text's changes, `gen_text`, the zoom, the sideways
  place, the size of the view, the selection, the top line, the window on
  the document); a page down then swaps the two canvases and loads the
  tables (and gives the canvas widget its new bitmap).
- A key waiting stops the line being drawn (`ctk_arch_keyavail`, exported
  by the desktop): the line is drawn again from its start at the next
  call. The desktop no longer waits in `select` when the idle call has
  read a key.
- Memory: the canvas, its row table and two copies of the line tables,
  about 20 KB on CGA; given back when the text asks for a block
  (`new_block`) and at quit.
- Copies between the near tables and far memory need `fcopy` (two
  segments): `fmove` keeps to one, which `tools/wptest` cannot see (one
  flat memory). The screen model of `tools/wptest` now draws from the
  canvas widget's bitmap (a swap not given to it shows), and its idle
  calls stop a line now and then as a key would.

The page above is not made: its code did not fit. `wp.prg` has 65,372
bytes of code, 116 under what one segment takes with the loader's
margin; the loader now decodes a packed program that close to 64 KB from
a segment of its own, and decodes data and fixes in far memory (the
desktop's near heap could not hold them next to the program's data).
The next feature needs Alci Write split in two modules.

On the 86Box XT, CGA, the 25 KB text, the same keys as 3u, first / done
in ms (without the pages made ahead -> with them; the keys 2 s apart,
and 8 s before the page keys): page down 2,804 / 2,984 -> 64 / 248
(again, 8 s later, 84 / 244; 2 s later the page is not ready: 3.7 s as
before); page up 3.3 s as before; a line down 48 -> 104 to 144; End 84
-> 184 to 204; letters in the middle 64 to 324 -> 124 to 384, Enter 504
/ 684 -> 564 / 724, Backspace the same (1.5 s). A key typed while a page
is being made waits 40 to 120 ms more; typing faster than a key every
0.7 s never starts one.

## 3y. A second code segment, and the page above made too (2026-12-10)

Alci Write's code had reached the 64 KB of one segment (3x). The
functions called seldom now live in a second one: gcc-ia16 compiles a
function declared `__far` with `__attribute__((far_section))` (`FARC` on
a declaration, `FARS` before a definition and `__far` after it, in
`wp.c`) into `.fartext`, called with `lcall`; from there a near function
is called through `__ia16_far_call_thunk` (libgcc), its address in BX.
`wp.o` is compiled with `-msegment-relocation-stuff` for this (the other
programs keep `-mno-segment-relocation-stuff`).

- Far: reading and writing files (load, RTF, text, PNG pictures), the
  preview, print to PDF, search and replace, undo's replay, the header
  and footer views, the page dialog, the File menu, copy and paste,
  formatting a selection: 18 KB. The near code went from 65,372 to
  50,274 bytes; calls through the thunk cost 2.4 KB.
- `tools/mkmod.py`: `.fartext` linked from FARBASE (`module.ld`); two
  more links move each code segment, and the words that move are fixes
  of two new kinds, 3 the far code's segment and 4 the code's. A word
  that moves with TEXTPAD in the far code is a near address for the
  thunk (`mov $f, %bx`) or an lcall's offset into the code: left as it
  is (a slot only for a function's address given away). An import the
  far code calls (its address in BX) is called through its stub. The
  far code follows the rest of the file ("FT", its size, its packed
  size, LZSA1); the magic is "Cm" or "Cz" then. `MKMOD_SYMS` also
  writes `<name>.prg.fsym`; `MKMOD_KEEP` keeps the links.
- The loader: a second segment for the far code, read and decoded after
  the data; fixes in it applied in C (900 of them, a fraction of a
  second on the XT); kept and freed with the program, as its code.
  `ctk` grows by 560 bytes.

With the room, the page above is made too (the one in the direction of
the last page key first). On the 86Box XT, the 25 KB text, 8 s between
the page keys, first / done in ms: page down 64 / 248 and 104 / 276,
page up 124 / 308 and 184 / 360 (3.3 s before); os8088's WORD 28 / 684
and 32 / 580. The other keys as in 3x. Opened, previewed, printed to
PDF and saved on the XT as before.

## 3z. Scroll bars (2026-12-10)

A bar on the right of the text and one below it, drawn by the program
in two bitmap widgets as the ruler is (cells of 8 by the cell height,
far memory): arrows at the ends, a dotted track, a black thumb. The
window is a cell wider and a row taller for them (the text keeps the
size it had less that cell and row).

- On the right, the view's place in the document by bytes: the thumb's
  length is the part shown, its place where the view starts. The arrows
  move the view a line (the cursor kept in it, on the nearest whole
  line), the track a page (as Page Up and Down, so the pages made ahead
  serve), the thumb dragged takes the view, when let go, to the line at
  that place, the cursor at its start.
- Below, the view across the page in the wide view (or whenever the
  page is wider than the window): the arrows move it 32 points, the
  track three quarters of the view, the thumb dragged takes it there; the
  cursor moves into the view if it was left out.
- They work through keys no keyboard sends (`SB_UP`, `SB_DOWN`,
  `SB_JUMP`, `SB_SIDE`), so the usual path after a key runs (the window
  on the document, undo, the status); `tools/wptest` presses them among
  its random keys. The thumbs are drawn again only when they move
  (`sb_show`, from `update`).
- Found on the way: a click in the text typed an Enter. CTK activates
  the widget under the pointer when the button is let go, and the
  activation of the canvas stood for Enter (the canvas holds the focus
  while the pointer is over it). An activation that follows the
  button's release is now the click's.

Tried on the 86Box XT with the mouse driven from the automation socket
(the pointer found on screenshots): a line down and up with the arrows,
a page with the track, the thumb dragged to page 7, the lower track
moving the view sideways. Alci Write's code: 53,093 bytes near, 17,970
far.

## 3za. Fewer lines measured and drawn after an edit (2026-12-10)

- A page down or up pressed while the page is still being made (3x)
  takes what is made: the lines drawn so far shown at once, the others
  drawn there one by one. Keys 2 s apart: page down 3.7 s -> 2.2 s.
- After a letter, an Enter or a Backspace, the lines below that only
  moved are no longer measured again: what measuring found that does not
  hang on the page (end, formatting at the end, height, ascent, page
  break, alignment, justification) is kept per line in far memory
  (`struct oline`) at the start of a layout, and a line that starts where
  an old one started, with the same formatting, past the text that
  changed (`lo_ok`, set by the typing and deleting paths: the letter
  before its start unchanged too), takes it from there; only its place on
  its page is found again (`place`, split out of `measure`).
- The line after a joined one (Backspace on a line's first letter) was
  drawn again in any case, in case it stopped being a paragraph's first:
  now only if its look changed.
- On the 86Box XT, the 25 KB text: Enter in the middle 544 -> 304 ms,
  Backspace in the middle 1,404 -> 924 ms, Enter at the start 1,244 ->
  924 ms. What is left of the Backspace is drawing: the joined line and
  the two at the bottom of the view (the last one was cut before), about
  120 ms each in the wide view, and the copy to the screen of the rows
  between them (one rectangle of changed cells).
- Drawing a letter (`glyph1`'s assembly path): the canvas row's address
  worked out once and moved on a row at a time, the rows outside the
  part asked for skipped before the loop (a multiply and two compares a
  pixel row less). The letters doubled for the wide view when the family
  has no .wp2 start each at a byte, so their rows need one shift instead
  of two. Page down with keys 2 s apart 2.2 -> 2.0 s, Enter 304 -> 224 ms,
  Backspace 924 -> 844 ms; the screens the same as before, byte for byte.
- Then all of a letter's rows in one assembly block (the strip and canvas
  rows moved on by their strides kept on the stack, DS being the
  strip's); the rows it inked marked as far as the letter goes, a bound
  as `ink` asks. The button bar's words drawn a row byte at a time
  instead of a pixel at a time (the bar is drawn again when the text is
  first changed, or the page or style changes). On the XT: page down
  with keys 2 s apart 2.0 -> 1.5 s, page up 3.0 -> 2.8 s, Backspace 844
  -> 744 ms, the first letter typed 364 -> 204 ms; the screens the same.
- Lines that only moved go on the screen as they go in the canvas: their
  rows moved in video memory (`ctk_gfx_scroll_px`), only the rows of the
  cells around them drawn from the canvas; and each run of lines drawn is
  shown at once and alone (`update_now`, the desktop's new
  `ctk_gfx_bitmap_now`), so a line at the top and one at the bottom no
  longer make one rectangle of everything between them. The first change
  on the screen after a Backspace in the middle 744 -> 344 ms, after an
  Enter at the start 764 -> 304 ms; the last one about the same.

## 3zb. Lines changed by an edit moved instead of drawn (2026-12-10)

- A letter typed or taken out changes the lines around it only by
  moving their letters along: the letters before it stay where they
  are, those after it move by its width, and a word that goes to the
  next line (or comes back) moves that line's letters too. Such a line is
  now made from what its row held (`shift_line`): each pixel row copied,
  the part before the edit kept, the part past it moved by bits (a byte
  at a time in assembly, `bits_or`), and only the rest drawn (the new
  letter, a word that came from another line). The typing and deleting
  paths say what the edit was (`ed_a`, `ed_b`, `ed_w`: a plain letter
  only).
- Only where the result is the same, pixel for pixel, as drawing the
  line whole: the normal and the wide view (1.25 places each letter on
  its own rounding, so letters do not move by one amount there), the
  view not scrolled sideways, the old line and the moved letters in one
  formatting without codes, tabs, fields or italic, the line and the
  lines above and below it with all their pixels inside their own rows,
  no selection, no page gap, not justified. A letter cut by the view's
  right edge before is drawn, not moved. Anything else: drawn whole, as
  before. `tools/wptest` checks every such line against the same line
  drawn whole (`WPSHCHK`), in a new run of plain typing (`WPPLAIN`).
- A letter's rows with ink found once (its first and past-last row,
  kept after the letters' places in `offs` and `o5`): the blank rows
  above and below are not drawn. A letter of one byte or less (most of
  them outside the wide view) drawn by a shorter loop: a word of the
  strip's row masked, moved once, or-ed into two bytes, the strides in
  registers. The letters' widths in a table in each set (`cw`), read
  straight in the loops that measure (`WID`). Blocks of text copied with
  the assembly copy (`bcopy_` was a byte at a time).
- The page above made ahead (3y) walked back through the text without
  looking at the keyboard, and the desktop asks the keyboard only at one
  call in eight: a letter typed then waited up to 400 ms. The walks now
  give up for a key (begun again later), asking the keyboard at once.
- The button bar, drawn again when the text is first changed (the name
  gets its `*`), now draws only the name and the page when the buttons
  show what they showed (`tools/wptest` checks it against the bar drawn
  whole): the first letter in the middle 204 -> 144 ms. The widths walk
  of a moved line in assembly (`xlat` on the set's table), and the
  letters kept before the edit left in place instead of copied back.
- On the 86Box XT, the 25 KB text (`tests/wpcmp`): letters at the
  start of the text 364/464/704 -> 224/284/364 ms, Enter there 1,000 ->
  864 ms to the last row, Backspace there 1,252 -> 1,052 ms, Backspace
  in the middle 964 -> 796 ms, page down with keys 2 s apart 1,484 ->
  1,004 ms, page up 2,764 -> 1,944 ms; the screens the same as before.
- Letters up to two bytes wide (most of them in the wide view) drawn by
  the short loop too, a byte's columns at a time (`glyph_cols`, two
  passes for a wide one).
- A page key that takes a page half made (3za) puts what is made on the
  screen at once and each line after it as it is drawn (`update_now`):
  page down with keys close, first change 1,004 -> 84 ms (the page done
  at 1,284 ms instead of 1,168: the screen is sent in pieces). A page
  drawn whole (`draw_all`: page up with nothing made, a jump) shows each
  line as it is drawn: page up 1,944 -> 1,004 ms to the first change.
- Not yet for the narrow 1.25 view (the CGA view when it is chosen):
  there drawing the letters again is all that is faster. On the XT,
  letters at the start 484/464/644 -> 344/364/564 ms, the switch to that
  view 5.2 -> 3.1 s to the first change; the screens the same as before,
  with and without the .wp2 files.

## 3zc. Measuring and drawing a page faster (2026-12-12)

- `line_end` walks runs of plain letters in assembly (widths by `xlat`
  from the set's table, the last space noted, stopping at a code, a tab,
  a field, a new line or the right edge); `line_h` skips them with a
  compare loop. A paragraph's start is found backwards a block at a
  time (`para_back`, the string instruction of `last_end`).
- A page drawn whole draws and shows each line as soon as it is measured
  (`lay_line`), so the first lines are on the screen before the last are
  measured.
- Plain letters are drawn straight from `draw_span` (`fast_glyph`): the
  strip, the rows' places and the letters' places, widths and trims
  worked out once for the font in use (near arrays), each letter then
  two calls of the assembly loop; the canvas rows' ink raised once per
  run. Anything else goes through `glyph` as before. The row of the
  letters worked out again only when the font or style changes.
- The CGA copy of the canvas to the screen moves two bytes at a time.
- A new line typed or taken out is an edit `shift_line` follows too; a
  new paragraph typed before one (or an empty one taken out) lets the
  lines after it move with their pixels.
- On the XT, 25 KB text, against WORD (`wp-os8088.md`): page up again
  800 ms (WORD 792), page down again 1,048 (812), page up with nothing
  made 444 / 1,584 (32 / 580), letters at the start 204 to 344 (164),
  Enter at the start 716 (384), Backspace there 900 (732), in the middle
  Enter 404 (1,660) and Backspace 664 (1,160).

## 3zd. What others did on slow machines (2026-12-12)

- geoWrite on the C64 (pagetable.com, "Inside geoWrite", keyboard
  handling): the letters that wait when a key is handled are put in
  together and drawn once, a DEL among them taking one back, any other
  key ending the run. Done (`type_over`, `typed_n`, `ctk_arch_peekkey`):
  16 letters at the start of the 25 KB text, 7 a second, done 1.06 ->
  0.36 s after the last; 12 a second, 2.16 -> 1.06 s.
- Trixter's notes on the 8088 (oldskool.org, 2013) and the VOGONS CGA
  threads: every byte costs 4 cycles to fetch, code or data, so short
  code and word moves win; video memory on the CGA adds 3 to 8 wait
  cycles to each access, so it is read and written as little as
  possible. Done: the canvas copied and video memory moved two bytes at a
  time (not on EGA and VGA, whose latches want a byte at a time).
- Windows 2 bitmap fonts keep each letter in columns of 8 pixels, one
  byte under the other, left-aligned (no shift of the source), and the
  Windows 3.1 driver notes say to skip empty bytes. Our letters'
  rows without ink are already skipped (3zb); letters stored by columns
  and left-aligned are the next step for the strips.
- Abrash (Graphics Programming Black Book, ch. 25-26): a letter that falls
  on a byte boundary needs no rotation and one write a byte: a case worth
  its own loop.
- The CGA cannot scroll part of the screen by hardware (only the start
  address, the whole screen), so moving lines stays a copy.
- The Craft of Text Editing (Finseth, ch. 7): after an edit the
  cursor's line drawn first, and the redisplay stopped when a key
  comes, the rest drawn later. Tried and measured on the XT, not kept
  (2026-12-12). Lines left for later lose the shift by pixels (their
  rows no longer hold their old letters), so only lines drawn whole can
  wait; asking the keyboard is a system call (`select`) that costs
  several milliseconds on the XT, once a line. 16 letters at the start
  of the 25 KB text: no gain (12 a second, done 2.29 s after the first
  key either way). Single keys 20 to 70 ms slower (Backspace at the
  start 852 -> 900-920 ms, Enter in the middle 396 -> 444 ms); the
  cursor's line first helped one case (third letter at the start, first
  change 324 -> 244 ms). Tried again the next day with the keyboard
  asked at most every 40 ms, timed by the kernel's tick count read in
  its memory (`/dev/kmem`, `MEM_GETDS` and `MEM_GETJIFFADDR`, as ktcp
  does: no system call): still no gain typing fast (16 letters at the
  start, 7 a second: done 2.50 -> 2.60 s after the first key; 12 a
  second: 2.29 s either way), and Enter at the start 696 -> 736-752 ms.
  Typing at the start, the lines below are shifted, which costs little,
  so there is almost nothing left to put off; not kept.
- GEOS and Windows draw a string in one loop over its letters (the
  driver's text routine), not a call a letter. Done (2026-12-12): after
  the first letter of a line, the plain letters that follow are drawn by
  one loop of assembly (`wp_glyph_run`), which stops at anything else
  (codes, fields, letters not looked at yet, wider than two bytes or cut
  by the view) and leaves it to `draw_span`; the rows' places of a font
  are worked out once, no longer once a line. The profile of a page
  drawn had the calls and tests of each letter (`fast_glyph`,
  `draw_span`) costing more than the rows' own loop. XT, 25 KB text:
  page down again 1,060 -> 776 ms, page up with nothing made 1,584 ->
  1,332 ms, page up again 780 -> 560 ms, Backspace at the start 852 ->
  820 ms, Enter at the start 716 -> 696 ms; screens the same, in the
  normal and the narrow view, with and without the `.wp2` fonts. While
  a page is made ahead, the loop takes 8 letters at a time, so keys are
  still looked at.
- Two small costs found in the profile of an Enter at the start
  (2026-12-13): the sum that tells a line that only moved (`line_sum`)
  multiplied by 33 forty times a line, and a multiplication costs some
  120 cycles on the 8088 (about 1 ms a line, 25 ms an Enter): now a
  shift and an add, a word at a time; and lines moved down were moved a
  byte at a time (`std; rep movsb`), now a word at a time. XT: Enter at
  the start 696 -> 664 ms, Backspace at the start 820 -> 784 ms, Enter
  in the middle 388 -> 356 ms; screens the same.
- Lines that only moved (an Enter, a line joined) are moved in the
  canvas and then copied to the screen at once, no longer moved in video
  memory too: on the CGA a move there reads video memory as well as
  writing it, slower than writing the rows from the canvas. XT:
  Backspace in the middle 684 -> 584 ms, Backspace at the start 784 ->
  780 ms, the rest the same (2026-12-13). On EGA and VGA the move by
  latches was quicker than this copy, but those machines are quick
  enough either way.
- Tried and not kept (2026-12-13): the words a split or a join carries
  to the next line taken as pixels from the old line above or below
  (its rows kept before the new line is made, moved by bits like
  `shift_line`). It worked, and the tests checked every such line
  against the line drawn whole, but on the XT it was slower: since the
  letters are drawn a run at a time, moving a row's bits costs about as
  much a byte as drawing a letter, and the rows had to be kept first
  (Enter at the start 664 -> 716 ms). Not shifting lines at all after an
  Enter: Enter at the start 664 -> 616-632 ms, but the Backspace after it
  16-32 ms slower; not kept either.
- Letters up to 32 pixels wide drawn by the fast paths (`fast_glyph`,
  `wp_glyph_run`), 8 columns at a time; they stopped at 16. Counted on
  the XT, with a marker in each way out of the fast path: in the wide
  view the letters past 16 pixels were nearly all those that fell back
  to the slow way (`glyph1`), a quarter of the time of a page drawn.
- A page made ahead swaps the line tables of the view with its own four
  times for each line it makes; all 65 lines of them, some 3 KB a time,
  which a key waited for. Only the lines in use now go (up to the first
  with no start, their count kept in the last byte).
- XT, 25 KB text, with both (2026-12-13): page down again 776 ->
  728-752 ms, page up with nothing made 1,332 -> 1,248 ms, page up again
  560 -> 496 ms, Enter at the start 668 -> 632 ms, Backspace at the start
  780 -> 748 ms, Enter in the middle 356 -> 340-356 ms; screens the same
  in both views, with and without the `.wp2` fonts.
- Counted on the XT with counters in memory (2026-12-14; markers made of
  equal functions misled first, the compiler folds them into one): of
  the letters that reached `fast_glyph` while a page went up, 207 of 226
  went the slow way, all for the same reason: too near the right edge.
  In the wide view every line runs past the window's right edge, and the
  letters there, invisible or cut, each went through `glyph1` and made
  the fast path's setup again for the next. Now a line's drawing stops
  at the right edge, the letter cut there drawn by the fast path with
  its columns past the edge left out, and a line cut by the top or the
  bottom of the view drawn by the fast path too, its rows outside left
  out (`g_rlo`, `g_rhi`). XT, 25 KB text: page down again 728 -> 384 ms
  (WORD 812), page up with nothing made 1,252 -> 984-1,000 ms, page up
  again 496 -> 300-368 ms, Enter at the start 632 -> 548 ms, Backspace at
  the start 748 -> 548 ms (WORD 732), Backspace in the middle 616 ->
  432-500 ms; screens the same in both views, with and without the
  `.wp2` fonts.
- With letters this fast to draw, the lines a typed letter rewraps are
  drawn again rather than shifted (`shift_line` kept for Enter and for
  what is taken out): XT, letters at the start 200 / 200 / 316 -> 172-184
  / 180-184 / 264-268 ms (WORD 164), 16 letters at the start, 7 a second,
  done 2.60 -> 2.40 s after the first key; Enter and Backspace at the
  start the same.
- Tried and not kept (2026-12-14): the canvas sent to the screen by its
  exact pixel rows and, on each, only as far as the ink goes (on the
  canvas or, as last drawn, on the screen: the desktop kept that width
  per row, so nothing old could stay; the test's screen model checked
  it after every key, and caught that the test's own redraw had been
  sending the canvas). Counted on the XT: a page up sent 7,900 bytes of
  10,650, three quarters, as the wide view's lines run to the edge and
  the lines' rows nearly fill the page; page up 984 -> 936-952 ms, Enter
  at the start 580-600 -> 632 ms. Too little for the code it took.
- A page up starts from the top a page down left (`pgs`, the last six):
  its lines are counted down to the view's top (a few `line_end`), so
  the walk back from the paragraph's start through the text is not
  needed; a change before a kept top, a view drawn again for anything
  but a page key, another zoom or the window moved on the document drop
  them. The tests check every such page up against the long way (some
  4,000 a run). XT: page up with nothing made 984 -> 936-948 ms, page up
  again 300-368 -> 232 ms.

## 3ze. Where the remaining gaps are, and what could close them (2026-12-14)

After 3zd, Alci Write is ahead of os8088 WORD on most XT keys (page down
with the page made, page up with the page made, Enter and Backspace in the
middle of the text) and behind on four: a page up that finds no page made
(916-920 ms against 580), Enter at the start of the text (596-600 against
384), the third letter typed at the start (248-252 against 164) and the time
until the first change shows on a page up (284 against 32). This section
says where those milliseconds go, what other programs on the same class of
machine did, and which steps follow, in order.

### Measured costs on the XT (86Box, checked against real 5150 figures)

A micro benchmark (`tests/xtbench/cgab.c`) timed the moves the editor
uses, in µs per byte: RAM `rep stosw` 1.70, CGA `rep stosw` 3.26, CGA `rep stosb` 3.79,
RAM to CGA with inversion (`lodsw/not/stosw`) 8.56 in a `loop`, 6.42 unrolled
eight times (now in ctk), RAM to CGA `rep movsw` 4.56, CGA to CGA `rep movsw`
6.59, OR of one byte in CGA 15.26 and in RAM 13.04. The 86Box figures agree
with the real-5150 numbers os8088 published, so the emulator is a fair judge.
Two facts follow. Writing to CGA costs about twice RAM for plain stores but
only 17% more for read-modify-write, because the 8088 itself is the limit
there. And the copy from canvas to screen still costs more per byte than the
drawing of a whole letter row into the canvas.

Profile of a page up with no page made (T69): about 150 ms before the first
line (line ends checked, 16 ms of disk reads, page numbering, 20 ms to clear
the canvas), then about 750 ms of drawing, of which 30% is the letter loops,
31% the copy to the screen (55% of that the copy loop itself), 11% measuring
lines, 3% struct copies and 2% module swapping. Enter at the start: about
80 ms of layout, 150 ms moving the lines below (canvas move plus copy),
160 ms drawing, 50 ms of final copy.

### What others did

- os8088 `font_run` draws a run of letters one pixel row at a time across
  the whole run, keeping the row in registers and storing each output byte
  once; their notes give 2.84 times the speed of letter by letter. A call
  costs mostly its fixed setup, so they pay it once per run.
- Microsoft's text output of the late 1980s (US patent 5,021,974, filed
  1988) updates the bitmap one byte column at a time: for each scan line of
  a column it combines the bytes of every letter that falls in that column,
  shifted by phase, and writes one byte. Separate routines handle one to
  eight letters per column so there is no general loop. The goal stated is
  the fewest writes to the display.
- Windows BitBlt of the same period built its inner loop as machine code on
  the stack for each case (sizes, phase, interlace), with the interlaced CGA
  stride flipped by an XOR after each line. Constants in the code replace
  registers and memory reads.
- GEM's advice for fast text was to clear the background of a whole string
  once and to avoid clipping; both are what the fast path here already does.
- WORD moves lines for Enter with one screen scroll (17 ms) and redraws only
  until the new lines match the old ones (448 -> 117 ms in their Set 117.3).

### Steps, in the order they should be tried

1. Row-major composer for a run (os8088, Microsoft column method). Build
   each pixel row of a run of letters in registers and store every canvas
   byte once with a plain store, never OR. The letter loops are 30% of a page
   and the OR costs 13 µs a byte against 1.7 for a store: the estimate is
   two to two and a half times on that part, about 150 ms on a whole page and
   30-60 ms on an edit. It fits the existing run (same letters, same row
   limits); the cost is a second asm loop and a scratch row of 80 bytes.
2. Enter and Backspace move the lines below on the screen itself, CGA to
   CGA by bank (two `rep movsw` per bank, 6.59 µs a byte), as WORD does,
   and the canvas by `fmove` as now, without the copy of the moved range.
   Estimate 60-90 ms off Enter at the start.
3. Page up without a page made: show the first line before the rest. Move
   page numbering and the canvas clear after the first line is on screen and
   clear by rows as they are drawn. Target the first change under 100 ms; the
   full page drops with step 1.
4. Line breaks kept per paragraph (os8088 checkpoints): measuring is 11% of
   a page, and a page up re-measures lines it has measured before.
5. Canvas kept in screen polarity, so the copy is a `rep movsw` (4.56
   against 6.42): about 25 ms a page. Invasive, every drawing routine flips;
   only after 1-4.
6. Small: struct copies by word moves, fewer module swaps during a page.

Not worth retrying, from 3zd and earlier: the copy limited to the ink width
(about 40 ms, with risk), the cursor line drawn first with the rest
interrupted by a key, and pulling pixels from neighbouring lines.

## 3zf. The steps of 3ze, tried and measured (2026-12-15)

Each step was measured on the 86Box XT with the 25 KB text, the same
keys as before, twice (the desktop's idle work, the pages made ahead, is
at another point when a key comes after 60.0 or 60.7 s from opening: a
key that comes during a step of it waits for that step). Every screen
compared with the one before the changes, pixel for pixel: the text
opened and after the keys, the narrow view, the wide view with the .wp2
fonts. `tools/wptest` passed after each change.

1. Row-major composer (os8088's `font_run`, the Microsoft column method):
   not kept. A test of the loops alone on the XT (`tests/xtbench/gb.c`, a
   line of 72 letters 5 to 9 pixels wide, 12 rows): the column loop in
   use 62.3 ms a line, a row loop over the whole run 59.0 ms. os8088's
   2.84 times is for letters in byte-aligned 8 x 8 cells, where a row is
   a load and a store; a proportional letter still needs its shift, and
   the row loop its bookkeeping of where each letter's bytes fall. What
   the test showed instead: the letters' rows copied once into a table
   (a word a row, the letter's columns from bit 15 down: no mask, no byte
   swap), drawn by an unrolled list of rows entered by their count: 43.0
   ms. Done (`gc_pick`, `gc_make`, `gr_copied`, `gr_rows`): two fonts
   kept, a letter copied the first time it is drawn, given back first
   when memory is short. The module's code addresses are not moved by
   the loader: the list's address is taken from where the code runs
   (`call`, `pop`), an absolute one crashed the program.
2. Enter and Backspace moving the lines on the screen itself, as WORD's
   scroll: not built. On the XT a CGA to CGA `rep movsw` costs 6.59 µs a
   byte, the canvas copy to the screen 6.42: nothing to gain. WORD's
   scroll is fast because its view is about a fifth of ours.
3. The first change of a page up: from 284 to 104-124 ms.
   - A page drawn whole no longer wipes the canvas first: each line wipes
     its rows as far as they hold ink, the rows below the text after
     (the canvas is wiped once when the program starts).
   - After an edit the start of its paragraph was found a byte at a time
     through the document (`pg_fix`, 30 ms on a long paragraph); now a
     block at a time in the window.
   - A page up back to a top a page down left takes that top's page and
     place from it (`pgs`): no walk from the page's start, 30 lines or so
     of measuring. In `tools/wptest` every such page is checked against
     the walk.
   - Each line of a page drawn whole goes to the screen by its own pixel
     rows (`ctk_gfx_bitmap_px`), not by the cells it touches: lines of 21
     rows over cells of 8 sent a third of their rows twice.
4. Lines found kept (`line_end`, 64 of them by place, while the text,
   the window, the page width, the zoom are the same): a page up walked
   each line two or three times (`lines_back`, `pg_walk`, the layout).
   Kept only for page keys and pages made ahead; with edits too, every
   edit paid for keeping lines never asked for again (20-30 ms). In
   `tools/wptest` every line taken from them is walked too and compared.

Found on the way:

- The pages made ahead copied the view's tables four times a line, all
  65 lines each time (3 KB): their end was taken at the first line with
  no start, and the lines past the view keep their old starts. Now up to
  the first line below the view. The copies were a fifth of the time the
  desktop spends making pages, and a key that came during one waited.
- `memcpy` and `memcmp` came from the desktop through the module's
  stubs, a byte at a time; gcc calls `memcpy` for every structure copied
  (a line's formatting, 28 bytes). The program has its own now, a word at
  a time (`tools/mkmod.py`: a module may define a name the desktop also
  exports). They were 8 % of a page up.
- The program's near code reached 65.3 KB of 64: four functions called
  seldom moved to the far code (`s5_file`, `ruler_click`, `hf_swap_in`,
  `read_sizes`).

On the XT, before / after (two samples each, ms to the last change),
os8088's WORD in brackets:

| key | before | after | WORD |
|---|---|---|---|
| page down again | 364 | 216 | 812 |
| page up, nothing made: first change | 284 | 104-124 | 32 |
| page up, nothing made: done | 916-920 | 700 | 580 |
| page up again | 212-216 | 180-184 | 792 |
| Enter in the middle | 296 | 284 | 1,660 |
| Backspace in the middle | 416 | 396-400 | 1,160 |
| letters at the start | 176-252 | 156-280 | 164 |
| Enter at the start | 596-600 | 532-552 | 384 |
| Backspace at the start | 532-536 | 496-500 | 732 |

Still behind WORD: page up with nothing made (120 ms), its first change
(70-90 ms), Enter at the start (150 ms), the third letter at the start
(80-110 ms). What these are made of now, and what is left to try: 3zg.

## 3zg. What the keys still slower than WORD are made of (2026-12-15)

Profiles on the XT after 3zf (a sample every 2 ms; the kernel's share in
them is mostly the timer's interrupt caught at each 10 ms step, not work):

- Enter at the start (532-552 ms): a step of the page made ahead that was
  going on when the key came, 40; the layout of the lines below (their
  sums, their old places), 100; the lines moved in the canvas, 30, and
  sent to the screen, 120; lines drawn, 150; the last copy, 50.
- The third letter at the start (248-280 ms): the page-ahead step, 40;
  the layout, 50; three lines drawn, 100; their copy, 30.
- Page up with nothing made (700 ms): the walks to the new top, 40; then
  each line drawn and sent: the letters about 40 %, the copy to the
  screen about 25 %, structure copies (`memcpy`) 4 %.

What is left to try, in order:

1. The page made ahead gives way sooner: tried, not kept (2026-12-16).
   After the table copies were cut (3zf) a key coming during a step
   waits about 6 ms for the line to stop, 12 for the tables back, then
   the desktop's own turn: profiled on Enter at the start. The page's
   canvas wiped 2 KB at a time with a key let in between, and its tables
   not kept again when its line was left for a key: the same times, with
   the keys 2 s apart and 0.4 s apart, two samples each; wiped in a step
   of its own, pages were ready later and page keys slower (page down
   again 216 -> 284 ms).
2. Enter at the start draws four lines: the two the Enter made, the one
   that comes in at the bottom, and the one before it, which was cut by
   the bottom of the view and so has no pixels to move (`move_lines`
   takes only lines that were whole; `tools/wptest` with `WPLOAD` and
   the same keys). A canvas a line taller than the view, the cut line
   drawn whole into it, would let that one move too: some 30 ms.
3. The canvas kept in the screen's polarity: the copy becomes a
   `rep movsw` (4.56 µs a byte against 6.42), about 25 ms a page and 20
   on Enter. Every drawing routine changes (ink cleared to ones), so it
   comes after the others.
4. Fewer structure copies: a line's formatting passed by pointer where
   it is only read.

`wp-bench-2026-12-15.md`, written the same day from `tests/wpcmp`, found
End at 1.8 s and Enter and Backspace in the middle at 1.7 and 2.2 s. Here,
with the keys 0.4 s apart as there (`latency`) and every font of
`contiki/fonts` installed, those keys take 0.06 and 0.3 to 0.4 s, before
3zf and after (and page down again 948 -> 812 ms, page up with nothing
made 980 -> 716-732, page up again 816 -> 728, Backspace at the start
644 -> 496). The difference was the line: there End took the cursor past the
view's right edge, and the view moved sideways and was drawn whole. Here
with one more line down first, End took 1,692 ms before 3zf and 1,568
after, and a letter typed after it (the view moving back) 1,800 and 1,600.
Two causes, both fixed:

- In a view moved sideways most of each line is left of it, and every
  one of those letters went the slow way (`glyph`) to draw nothing. Now a
  letter wholly left of the view (64 points from its start: the widest
  letter, slanted and outlined, is well under that) is passed over; the
  run of plain letters is not tried left of the view. In `tools/wptest`
  each one passed over is drawn too and must change nothing.
- The ruler, drawn again for the new left edge, was drawn a point at a
  time, each point working out the view's width with a 32-bit division:
  300 ms. Its line is now drawn from its first pixel to its last, the
  scale's ticks a column at a time, the width worked out once. In
  `tools/wptest` every ruler drawn is compared with the old drawing.

End past the view's edge 1,692 -> 1,152 ms, the letter after it 1,800 ->
1,248; the narrow view 4,468 -> 4,168 ms (its ruler).

Tried after (2026-12-17), not kept: the view moved sideways by moving
the canvas's pixels a byte at a time and drawing only the strip that
comes in (`side_move`), as lines moved up and down are. On the XT, End
past the edge 1,152 -> 952 ms, the letter after it 1,248 -> 1,200, and
the first change of End later (84 -> 564 ms: the strip is sent whole,
not a line at a time). The strip is most of the view after such a jump.
And drawing only a strip is not the same as drawing the view: an
outlined letter hollowed again cuts into its neighbours, a picture cut
by the left edge is drawn from where the cut falls, a slanted letter
near an edge is placed by where the view starts. `tools/wptest` found
each of these against a drawing from scratch; with all of them handled
the gain did not pay for the risk. One fix of that work kept: a picture
cut by the left edge lost the whole byte the edge fell in (`put8`). What is left of
them is the page drawn whole (750 ms, as a page up) and the copy of the
ruler, the bars and the page to the screen.

## 4. Licences

- PC/GEOS code (Apache 2.0): logic rewritten in C, the file keeps the
  notice and says what changed; the program also ships the Apache
  `LICENSE` and `NOTICE`.
- GEOS fonts (Apache 2.0): `alci/contiki/fonts/`, with the licence and a
  README saying where they come from and how they were converted.
- Alci Sans, Serif, Mono (SIL OFL 1.1, from the Liberation fonts): with
  the licence and their copyright lines; names of their own, as the
  licence asks of a Modified Version.
- geoWrite for the C64: study only, nothing copied.
- The word processor is a program of its own; it must not link the GPL
  files of the ELKS libc (`time/mktime.c`, `termcap/termcap.c`,
  `termcap/tparam.c`) (TASKS D8, decided 2026-12-02).

## 5. Decided (2026-12-02)

- Step 2 starts with the desktop's own font; proportional fonts come at
  step 7 (later brought forward to step 3, with the C64 as the model).
- Smallest machine: 512 KB, with a hard disk or with floppies only. With
  the desktop loaded (about 47 KB of code and its data segment) and the
  kernel, about 250 KB stay free on 512 KB: room for the program, its
  modules and a document of more than 100 KB in memory. Below 512 KB the
  desktop and a document do not fit together. On floppies the word
  processor and its fonts go on a disk of the 720K set with room (disk 3
  had about 220 KB free). Since then: on disk 2 Desktop with the desktops
  for the other screens, Alci Sans and Alci Serif (`alci/docs/disks.md`
  section 10, 2026-12-10).
- Fonts: FreeGEOS (section 2, Screen and fonts).
