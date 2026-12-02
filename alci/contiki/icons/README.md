# Alci desktop icons

Icons for the 16 programs of the Contiki 1.x desktop and for Alci Write, one set for each
screen family (see `alci/docs/screens.md` for the pixel shapes). On the
8088 the icons keep the idea of the Contiki originals, only cleaner; the
stronger the screen, the more refined the drawing, with the same idea.

![All sets](preview.png)

## Sets

| Set | Screen | Icon size | Colours | Bytes per icon | Whole set (`.ais`) |
| --- | --- | --- | --- | --- | --- |
| `cga640-mono` | CGA 640x200 (also EGA and VGA in that mode) | 80x32 pixels, 10x4 cells of 8x8 | 2 | 320 | 5,332 |
| `cga320-4col` | CGA 320x200, palette 1, high intensity | 40x32 pixels, 5x4 cells of 8x8 | 4: black, cyan, magenta, white | 320 | 5,338 |
| `hires640x400-mono` | 640x400 (Olivetti M24, AT&T 6300, Toshiba T3100, Quaderno) | 96x64 pixels, 12x4 cells of 8x16 | 2 | 768 | 12,500 |
| `t1200-lcd-mono` | Toshiba T1200 LCD, 640x200 (pixel shape 0.68) | 56x32 pixels, 7x4 cells of 8x8 | 2 | 224 | 3,796 |
| `hercules-mono` | Hercules 720x348 | 80x42 pixels, 10x3 cells of 8x14 | 2 | 420 | 6,932 |
| `ega640x350-16col` | EGA 640x350 with the enhanced colour display | 72x42 pixels | 16 chosen from the 64 EGA colours (palette registers) | 1,512 | 24,446 |
| `vga640-16col` | VGA 640x480, 16 colours | 104x80 pixels | 16, palette of its own (the VGA DAC is reprogrammed) | 4,160 | 66,814 |
| `mcga320-256col` | MCGA (and VGA) 320x200, 256 colours | 40x32 pixels, 5x4 cells of 8x8 | 40 of a palette of its own, transparent background | 1,280 | |
| `tandy320-16col` | Tandy 1000 and PCjr 320x200, 16 colours | 40x32 pixels | the 16 standard colours, on the light grey desktop (7) | 640 | |
| `cga320-4col-32x24`, `tandy320-16col-32x24`, `mcga320-256col-32x24` | the same 320x200 screens, as built into the desktop | 32x24 pixels, centred in 5x3 cells of 8x8 | those of the 40x32 set they come from | | |
| `tandy640-4col` | Tandy 1000 SL/TL/RL and PCjr 640x200, 4 colours | 80x32 pixels | 4: black, light cyan, yellow, white (local indices 0-3) | 640 | |
| `svga-64` | Super VGA 800x600 and 1024x768, 256 colours | 64x64 pixels | 61 of a palette of its own, transparent background | 4,096 | |
| `modern-64`, `modern-128` | modern PCs | 64x64, 128x128 | full colour, transparent background (PNG) | | |

The two CGA sets are drawn by hand, pixel by pixel (`src/cga/`). The
640x400, VGA, T1200, Hercules and EGA sets are cleaned conversions of
their design sheets, the modern sets are taken from them at full colour.
The MCGA and Tandy 320x200 sets are drawn on their own grid; the Tandy
640x200 set is reduced from its design sheet and cleaned by hand; the Super
VGA set is the modern set mapped to 61 colours and cleaned of stray pixels.
The 32x24 sets of the 320x200 screens are reduced from their 40x32 sets by
`tools/shrink32x24.py`, which removes one column in five and one row in
four without mixing colours, and draws the calculator again.
The Hercules palette entry (mint green) is only for previews: the colour
is the monitor's phosphor.

Alci Write's icon, `write` (a typewriter, a sheet and a fountain pen), is
reduced for every set from its design sheet, `src/write/design.png`, by
`src/write/render.py`: the picture drawn for each screen type is fitted to
the set's icon box at the screen's pixel shape and reduced block by block
into the set's palette (the outline kept, the colours by majority; the
two-colour sets show the coloured parts as a checker). Its 32x24 forms
come from `tools/shrink32x24.py`.

The names are those of the Contiki programs: `about`, `calculator`,
`dhcp`, `directory`, `editor`, `email`, `ftp`, `irc`, `netconf`,
`processes`, `shell`, `telnet`, `telnetd`, `vnc`, `www`, `webserver`.

## Where they go

- Built into the desktop: the default set of the machine's family is
  compiled in from `out/<set>.h` (static arrays, sizes as `#define`s).
- Installed later: the other sets are single files, `out/<set>.ais`, that
  ept installs on request (planned place on disk: `/lib/icons/`), like the
  display drivers of old Windows. A boot disk carries only its family.

## Formats

`out/<set>.h` and `out/<set>.ais` hold the same bitmaps.

- Cell layout (the CGA and 640x400 sets): the icon is cut into text cells,
  stored left to right, top to bottom; inside a cell one byte per pixel row
  at 1 bit per pixel, two bytes at 2 bits per pixel, leftmost pixel in the
  most significant bits. This is the order the CTK drawing layer writes to
  video memory, so a cell is copied as it is. At 1 bit per pixel, 1 is ink
  and 0 is paper, as in the theme patterns of `ctk-cga.c`. At 2 bits per
  pixel the values are the CGA palette 1 colours: 0 black, 1 cyan,
  2 magenta, 3 white.
- Row layout (the VGA and EGA sets): plain rows, 4 bits per pixel, two pixels per
  byte, left pixel in the high nibble. The palette is given as 8-bit RGB;
  divide by 4 for the VGA DAC; for the EGA each channel is 0, 85, 170 or
  255, i.e. one of the 64 EGA colours to load into the palette registers.

`.ais` file, little endian:

| Field | Size |
| --- | --- |
| magic `AIS1` | 4 |
| bits per pixel | 1 |
| cell width, cell height (0, 0 for the row layout) | 1 + 1 |
| palette entries | 1 |
| icon width, icon height in pixels | 2 + 2 |
| number of icons | 1 |
| paper (background) colour index | 1 |
| palette, R G B per entry | 3 each |
| per icon: name, zero padded, then the bitmap | 12 + bitmap |

## Rebuilding

    python3 src/cga/render.py png        # the two hand-drawn CGA sets
    python3 src/write/render.py png      # Alci Write's icon in every set
    python3 tools/shrink32x24.py         # the 32x24 sets
    python3 tools/mkicons.py png out     # .h and .ais from the PNGs
    python3 tools/preview.py png preview.png

The scripts need Python 3 with Pillow and NumPy. Each CGA icon is a short
function in `src/cga/mono.py` (640x200) or `src/cga/col.py` (320x200) that
places rectangles, lines, ellipses and single pixels; change a number,
render again. The 640x400, VGA and modern sets are edited as PNG files
(indexed PNG for 640x400 and VGA, keeping their palettes).
