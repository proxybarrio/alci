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

The release puts them in `/lib/ctk/`, next to `any.lib`, on the images
with room for them (the hard disk image has all four). Without them the
word processor draws with its built-in font, made from the desktop's own.
