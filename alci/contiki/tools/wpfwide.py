#!/usr/bin/env python3
"""
wpfwide.py: a font file (.wpf) made twice as wide (.wp2), for screens
whose pixels are twice as tall as wide (CGA's 640x200 on a 4:3 monitor),
or a quarter wider (.wp5, with -5: the narrow view on such screens, the
page's line still whole in the window).

    wpfwide.py [-5] <in .wpf> <out> [<regular .ttf> <bold .ttf>]

With -5 a letter w pixels wide becomes (5w + 2) / 4: the word processor
lays out in points and draws the letter at its point times 1.25, so the
next one may start a pixel into it or after a gap of one. Only from the
outline fonts (FreeType at 90 by 72 dots an inch); the word processor
makes the bitmap fonts' itself, a column of each letter from the column
nearest to its middle.

Every letter of the wide file is exactly twice as wide as in the narrow
one, so a text lays out the same in both (the word processor counts in
points, half pixels on the wide screen) and only the drawing changes.

With the outline fonts the narrow file was drawn from (tools/ttf2wpf.py),
each letter is drawn again by FreeType at 144 by 72 dots an inch (one bit,
hinted for the wide pixels: strokes fall on whole pixels instead of
being doubled) and set in the middle of its doubled width. Without them
(the GEOS bitmap fonts) each pixel is doubled, which gives the letters
the proportions they were drawn for, on square pixels.

The header's byte 21 (unused in a .wpf) says 2: twice as wide.
"""
import struct
import sys

FIRST, LAST = 32, 255
N = LAST - FIRST + 2                       # 225 offsets


def read_wpf(path):
    d = open(path, 'rb').read()
    if d[:4] != b'WPF1':
        raise SystemExit('%s: not a .wpf' % path)
    name, n = d[4:20], d[20]
    sets = []
    for i in range(n):
        pt, sty, h, base, under, _, stride, pos = struct.unpack(
            '<BBBBBBHI', d[22 + 12 * i: 34 + 12 * i])
        offs = list(struct.unpack('<%dH' % N, d[pos:pos + 2 * N]))
        strip = d[pos + 2 * N: pos + 2 * N + stride * h]
        sets.append(dict(pt=pt, sty=sty, h=h, base=base, under=under,
                         stride=stride, offs=offs, strip=strip))
    return name, sets


def bit(strip, stride, x, y):
    return (strip[y * stride + (x >> 3)] >> (7 - (x & 7))) & 1


def doubled(s, c, w):
    """the letter's pixels, each twice: rows of 2w bits"""
    x0 = s['offs'][c - FIRST]
    rows = []
    for y in range(s['h']):
        r = []
        for x in range(w):
            b = bit(s['strip'], s['stride'], x0 + x, y)
            r += [b, b]
        rows.append(r)
    return rows


def drawn(face, s, c, w2):
    """the letter drawn by FreeType for the wide pixels, in the middle of
    w2 columns, its baseline on the narrow file's"""
    import freetype
    rows = [[0] * w2 for _ in range(s['h'])]
    if face.get_char_index(c) == 0:
        return None
    face.load_char(chr(c), freetype.FT_LOAD_RENDER | freetype.FT_LOAD_TARGET_MONO)
    g = face.glyph
    bm = g.bitmap
    adv = (g.advance.x + 32) >> 6
    dx = (w2 - adv) // 2 + g.bitmap_left
    top = s['base'] - g.bitmap_top
    for y in range(bm.rows):
        for x in range(bm.width):
            if bm.buffer[y * bm.pitch + (x >> 3)] & (0x80 >> (x & 7)):
                X, Y = dx + x, top + y
                if 0 <= X < w2 and 0 <= Y < s['h']:
                    rows[Y][X] = 1
    return rows


def wide_set(s, face, k=2):
    """k: 2 twice as wide, 5 a quarter wider"""
    offs = s['offs']
    if face is not None:
        face.set_char_size(s['pt'] * 64, s['pt'] * 64, 144 if k == 2 else 90, 72)
    noffs, glyphs, x = [], [], 0
    for c in range(FIRST, LAST + 1):
        noffs.append(x)
        w = offs[c - FIRST + 1] - offs[c - FIRST]
        if w == 0:
            continue
        n = 2 * w if k == 2 else (5 * w + 2) // 4
        rows = drawn(face, s, c, n) if face is not None else None
        if rows is None:
            if k != 2:
                raise SystemExit('-5: the outline fonts only')
            rows = doubled(s, c, w)
        glyphs.append((x, rows))
        x += n
    noffs.append(x)
    stride = (x + 7) // 8
    strip = bytearray(stride * s['h'])
    for x0, rows in glyphs:
        for y, r in enumerate(rows):
            for i, b in enumerate(r):
                if b:
                    strip[y * stride + (x0 + i) // 8] |= 0x80 >> ((x0 + i) % 8)
    return noffs, stride, bytes(strip)


def main():
    args = sys.argv[1:]
    k = 2
    if args and args[0] == '-5':
        k = 5
        args = args[1:]
    src, out = args[:2]
    faces = {}
    if len(args) >= 4:
        import freetype
        faces = {0: freetype.Face(args[2]), 0x20: freetype.Face(args[3])}
    name, sets = read_wpf(src)
    head = b'WPF1' + name + bytes([len(sets), k])
    pos = len(head) + 12 * len(sets)
    dirs, blobs = b'', b''
    for s in sets:
        offs, stride, strip = wide_set(s, faces.get(s['sty']), k)
        blob = struct.pack('<%dH' % N, *offs) + strip
        dirs += struct.pack('<BBBBBBHI', s['pt'], s['sty'], s['h'], s['base'],
                            s['under'], 0, stride, pos)
        blobs += blob
        pos += len(blob)
    open(out, 'wb').write(head + dirs + blobs)
    print('%s: %d sizes, %d bytes' % (out, len(sets), pos))


if __name__ == '__main__':
    main()
