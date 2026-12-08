# Fonts of the word processor

`berkeley.wpf`, `universi.wpf`, `esquire.wpf` and `bison.wpf` are the
bitmap fonts Berkeley, University, Esquire and Bison of PC/GEOS, taken from
`FontData` of FreeGEOS (https://github.com/bluewaysw/pcgeos, commit
83e675d0646a8b64c12bd53ec7f0bad4d3880705), released there under the Apache
License 2.0 (`LICENSE-Apache-2.0.txt`).

They were converted with `tools/geosfont.py` from the GEOS `.fnt` files
(the bitmap point sizes only) into the format the word processor reads:
for each size, the 225 bit offsets of the characters 32 to 255 and one
strip of pixel rows holding all the letters side by side, as the
Commodore 64 GEOS keeps its fonts. Character codes are mapped from the
GEOS set (Mac Roman) to Latin-1, and each letter is cut to its advance
width. The pixels are unchanged.

| File | Sizes (points) |
|---|---|
| universi.wpf | 9, 10, 12, 14, 18, 24 |
| berkeley.wpf | 9, 10, 12, 14, 18 |
| esquire.wpf | 9, 10, 12, 14, 18, plain and bold |
| bison.wpf | 9, 12, 14 |

`alcisans.wpf`, `alciserf.wpf` and `alcimono.wpf` are the fonts Alci
Sans, Alci Serif and Alci Mono: bitmaps drawn with
`tools/ttf2wpf.py` (FreeType's hinting, one bit, each letter cut to its
advance) from the Liberation fonts 2.1.5 (Liberation Sans, Serif and
Mono), whose widths are those of Arial, Times New Roman and Courier New,
so documents from other programs keep their line breaks and the PDF's
standard fonts fit them. A font drawn from them is a Modified Version
under the SIL Open Font License 1.1 (`LICENSE-OFL-1.1.txt`, which keeps
their copyright lines) and may not use the Reserved Font Names
(Liberation, Arimo, Tinos, Cousine): hence names of their own.

| File | Sizes (points) |
|---|---|
| alcisans.wpf | 9, 10, 12, 14, 18, 24; bold 10, 12, 14 |
| alciserf.wpf | 9, 10, 12, 14, 18, 24; bold 10, 12, 14 |
| alcimono.wpf | 9, 10, 12, 14, 18; bold 10, 12, 14 |

The `.wp2` files are the same fonts twice as wide, for the word
processor's wide view on CGA's 640x200, whose pixels are about twice as
tall as wide: made by `tools/wpfwide.py`, which doubles the pixels of
the GEOS fonts and draws the letters of Alci Sans, Serif and Mono again
from the Liberation fonts with FreeType at 144 by 72 dots an inch. Each
letter is exactly twice as wide as in the `.wpf`. The `.wp5` files are
Alci Sans, Serif and Mono a quarter wider, for the narrow view on the
same screens (`tools/wpfwide.py -5`, FreeType at 90 by 72 dots an
inch). Same licences as the `.wpf` they come from.

The release puts them in `/lib/ctk/`, next to `any.lib`, on the images
with room for them (the hard disk image has them all), with the licence they come under
(`apache.txt`, `ofl.txt`). Without them the
word processor draws with its built-in font, made from the desktop's own.
