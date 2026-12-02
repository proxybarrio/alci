#!/usr/bin/env python3
"""
ttf2wpf.py: an outline font (TrueType) drawn as bitmaps into the word
processor's font file (.wpf, the format of tools/geosfont.py), one size a
pixel a point, without grey (FreeType's hinting, one bit), each letter
cut to its advance as the GEOS fonts are.

    ttf2wpf.py <family name> <out .wpf> <regular .ttf> <bold .ttf> SIZES

SIZES: point sizes, a "b" after one adds its bold (12b). Used for the
Alci Sans, Alci Serif and Alci Mono fonts, made from the Liberation
fonts (SIL Open Font License 1.1): a font made from them is a Modified
Version and may not carry their reserved names (Liberation, Arimo,
Tinos, Cousine), hence the names of its own.
"""
import struct
import sys
from PIL import Image, ImageDraw, ImageFont

FIRST, LAST = 32, 255


def card_set(path, pt):
    font = ImageFont.truetype(path, pt)
    asc, desc = font.getmetrics()
    h = asc + desc
    offs, x, cols = [], 0, []
    for c in range(FIRST, LAST + 1):
        offs.append(x)
        if 0x7f <= c < 0xa0:
            continue
        ch = chr(c)
        w = int(round(font.getlength(ch)))
        if w <= 0:
            continue
        im = Image.new('1', (w, h), 0)
        d = ImageDraw.Draw(im)
        d.fontmode = '1'                    # no grey: one bit
        d.text((0, 0), ch, font=font, fill=1)
        cols.append((x, im))
        x += w
    offs.append(x)
    stride = (x + 7) // 8
    strip = bytearray(stride * h)
    for x0, im in cols:
        px = im.load()
        for y in range(h):
            for i in range(im.width):
                if px[i, y]:
                    strip[y * stride + (x0 + i) // 8] |= 0x80 >> ((x0 + i) % 8)
    # the underline two rows under the baseline, if there is room
    under = min(asc + 1, h - 1)
    return h, asc, under, offs, stride, bytes(strip)


def main():
    name, out, reg, bold = sys.argv[1:5]
    sets = []
    for a in sys.argv[5:]:
        pt = int(a.rstrip('b'))
        sets.append((pt, 0, reg))
        if a.endswith('b'):
            sets.append((pt, 0x20, bold))
    sets.sort(key=lambda s: (s[1], s[0]))
    head = b'WPF1' + name.encode('latin-1')[:16].ljust(16, b'\0') + bytes([len(sets), 0])
    pos = len(head) + 12 * len(sets)
    dirs, blobs = b'', b''
    for pt, style, path in sets:
        h, base, under, offs, stride, strip = card_set(path, pt)
        blob = struct.pack('<%dH' % len(offs), *offs) + strip
        dirs += struct.pack('<BBBBBBHI', pt, style, h, base, under, 0, stride, pos)
        blobs += blob
        pos += len(blob)
    open(out, 'wb').write(head + dirs + blobs)
    print('%s: %s, %d sizes, %d bytes' % (out, name, len(sets), pos))


if __name__ == '__main__':
    main()
