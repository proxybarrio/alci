"""Render a TMS9918 snapshot (16 KB VRAM + 8 registers) to PNG.

Used only to check by eye that the reference run plays the game.
Supports Graphics I and Graphics II plus sprites (8x8 or 16x16).
"""

import sys

from PIL import Image

PAL = [(0, 0, 0), (0, 0, 0), (33, 200, 66), (94, 220, 120), (84, 85, 237),
       (125, 118, 252), (212, 82, 77), (66, 235, 245), (252, 85, 84),
       (255, 121, 120), (212, 193, 84), (230, 206, 128), (33, 176, 59),
       (201, 91, 186), (204, 204, 204), (255, 255, 255)]


def render(vram, r):
    img = Image.new('RGB', (256, 192), PAL[r[7] & 15])
    px = img.load()
    g2 = bool(r[0] & 2)
    name = (r[2] & 15) * 0x400
    for row in range(24):
        for col in range(32):
            ch = vram[name + row * 32 + col]
            if g2:
                third = (row // 8) * 0x800
                pat = (r[4] & 4) * 0x800 + third + ch * 8
                colr = (r[3] & 0x80) * 0x40 + third + ch * 8
            else:
                pat = (r[4] & 7) * 0x800 + ch * 8
                colr = r[3] * 0x40 + ch // 8
            for y in range(8):
                bits = vram[pat + y]
                c = vram[colr + (y if g2 else 0)]
                fg, bg = c >> 4, c & 15
                for x in range(8):
                    col_i = fg if bits & (0x80 >> x) else bg
                    if col_i:
                        px[col * 8 + x, row * 8 + y] = PAL[col_i]
    sat = (r[5] & 0x7F) * 0x80
    spg = (r[6] & 7) * 0x800
    big = bool(r[1] & 2)
    size = 16 if big else 8
    for s in range(32):
        y, x, n, c = vram[sat + s * 4: sat + s * 4 + 4]
        if y == 0xD0:
            break
        y = (y + 1) & 0xFF
        if y > 0xE0:
            y -= 256
        if c & 0x80:
            x -= 32
        if big:
            n &= 0xFC
        for yy in range(size):
            for xx in range(size):
                blk = (xx // 8) * 16 + (yy // 8) * 8 + (yy % 8)
                b = vram[spg + n * 8 + blk]
                if b & (0x80 >> (xx % 8)) and c & 15:
                    X, Y = x + xx, y + yy
                    if 0 <= X < 256 and 0 <= Y < 192:
                        px[X, Y] = PAL[c & 15]
    return img.resize((512, 384), Image.NEAREST)


if __name__ == '__main__':
    d = open(sys.argv[1], 'rb').read()
    render(d[:0x4000], d[0x4000:0x4008]).save(sys.argv[2])
