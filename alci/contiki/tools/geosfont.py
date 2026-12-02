#!/usr/bin/env python3
"""
geosfont.py: the bitmap fonts of FreeGEOS (FontData/*.fnt, Apache 2.0)
turned into the word processor's font files (.wpf).

    geosfont.py <FreeGEOS .fnt> <out .wpf> [point sizes...]

A .wpf keeps each size as one strip of bits per pixel row with a table of
where each letter starts in it, as the fonts of GEOS on the Commodore 64
did: a letter's width is the distance to the next one, and drawing a
letter is taking its bits out of the rows. Letters are the codes of ISO
8859-1 (Latin-1), 32 to 255; FreeGEOS keeps them in the order of the
Macintosh's character set, so they are moved to their Latin-1 codes here.

File (all numbers little-endian):
    "WPF1", family name (16 bytes, zero-padded), number of sizes (1 byte),
    one byte unused;
    for each size, 12 bytes: point size, style (0x20 bold, 0 plain),
        height in pixels, baseline (pixel rows above it), underline row,
        one byte unused, bytes per strip row (2), where the size starts in
        the file (4);
    each size: 225 words, the bit where each of the letters 32..255 starts
    in the strip (the 225th: the strip's end), then the strip, height rows
    of "bytes per strip row" bytes, bit 7 of the first byte on the left.
"""
import struct
import sys

FIRST, LAST = 32, 255


def wbf(d, o):
    return d[o + 1] | (d[o + 2] << 8)


def parse(path):
    d = open(path, 'rb').read()
    if d[:4] != b'BSWF':
        raise SystemExit('%s: not a GEOS font' % path)
    name = d[0x0d:0x0d + 20].split(b'\0')[0].decode('latin-1')
    sizes = []
    o = 0x29
    while o + 10 <= len(d):
        style, pt = d[o], struct.unpack('<H', d[o + 2:o + 4])[0]
        ds, lo, hi = struct.unpack('<HHH', d[o + 4:o + 10])
        if pt == 0 or pt > 100:
            break
        sizes.append((style, pt, lo | (hi << 16)))
        o += 10
    return d, name, sizes


def fontbuf(d, pos):
    b = d[pos:]
    fb = {'height': wbf(b, 13), 'baseline': wbf(b, 25), 'first': b[40],
          'last': b[41], 'under': wbf(b, 43)}
    ct = 58 + 8 + 2 + 1 + 2                 # the character table
    chars = {}
    for c in range(fb['first'], fb['last'] + 1):
        e = b[ct + (c - fb['first']) * 8: ct + (c - fb['first']) * 8 + 8]
        off, width, flags = struct.unpack('<H', e[0:2])[0], wbf(e, 2), e[5]
        glyph = None
        if off and not (flags & 0x08):
            pw, nr = b[off], b[off + 1]
            yo, xo = struct.unpack('bb', b[off + 2:off + 4])
            bpr = (pw + 7) // 8
            rows = [int.from_bytes(b[off + 4 + r * bpr: off + 4 + (r + 1) * bpr], 'big')
                    for r in range(nr)]
            glyph = (pw, bpr, yo, xo, rows)
        chars[c] = (width, glyph)
    fb['chars'] = chars
    return fb


def geos_code(c):
    """the FreeGEOS (Macintosh order) code of Latin-1 letter c, or None"""
    if c < 128:
        return c
    try:
        m = bytes([c]).decode('latin-1').encode('mac_roman')
    except UnicodeEncodeError:
        return None
    return m[0] if len(m) == 1 else None


def card_set(fb):
    h = fb['height']
    offs, x = [], 0
    pixels = [[] for _ in range(h)]         # (x, bit) set
    for c in range(FIRST, LAST + 1):
        offs.append(x)
        g = geos_code(c)
        width, glyph = fb['chars'].get(g, (0, None)) if g is not None else (0, None)
        if g is None or (glyph is None and width == 0):
            continue
        if glyph:
            pw, bpr, yo, xo, rows = glyph
            for r, bits in enumerate(rows):
                y = yo + r
                if not 0 <= y < h:
                    continue
                for i in range(pw):
                    if (bits >> (bpr * 8 - 1 - i)) & 1:
                        px = xo + i
                        if 0 <= px < width:         # nothing past the letter
                            pixels[y].append(x + px)
        x += width
    offs.append(x)
    stride = (x + 7) // 8
    strip = bytearray(stride * h)
    for y in range(h):
        for px in pixels[y]:
            strip[y * stride + px // 8] |= 0x80 >> (px % 8)
    return offs, stride, bytes(strip)


def main():
    src, out = sys.argv[1], sys.argv[2]
    want = [int(a) for a in sys.argv[3:]]
    d, name, sizes = parse(src)
    sets = []
    for style, pt, pos in sorted(sizes, key=lambda s: (s[0], s[1])):
        if want and pt not in want:
            continue
        fb = fontbuf(d, pos)
        offs, stride, strip = card_set(fb)
        sets.append((pt, style & 0x20, fb, offs, stride, strip))
    head = b'WPF1' + name.encode('latin-1')[:16].ljust(16, b'\0') + bytes([len(sets), 0])
    pos = len(head) + 12 * len(sets)
    dirs, blobs = b'', b''
    for pt, style, fb, offs, stride, strip in sets:
        blob = struct.pack('<%dH' % len(offs), *offs) + strip
        under = min(fb['under'], fb['height'] - 1)
        dirs += struct.pack('<BBBBBBHI', pt, style, fb['height'], fb['baseline'],
                            under, 0, stride, pos)
        blobs += blob
        pos += len(blob)
    open(out, 'wb').write(head + dirs + blobs)
    print('%s: %s, %d sizes, %d bytes' % (out, name, len(sets), pos))


if __name__ == '__main__':
    main()
