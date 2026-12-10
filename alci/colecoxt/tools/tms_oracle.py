"""Exact TMS9918A picture, as colour indices: the reference the 8086 video
engine is checked against, frame by frame.

screen(vram, regs) returns 192 rows of 256 colour indices (0-15) with the
backdrop already in place of transparent pixels. Covered: Graphics I,
Graphics II (with the table masks), Text, Multicolor, blanking, sprites
8x8/16x16, magnified or not, early clock, at most four on a line (the
fifth and later are not shown there), lower number in front, colour 0
transparent. Not covered: sprite collision and fifth-sprite status bits.
"""


NO_LIMIT = False          # True: every sprite line shown (the engine's option bit 2)


def sprite_lines(vram, r):
    """per sprite (in priority order): (top, size, mag, x, colour, pattern
    rows) for the sprites the chip processes; stops at Y=D0h"""
    sat = (r[5] & 0x7F) * 0x80
    spg = (r[6] & 7) * 0x800
    big, mag = bool(r[1] & 2), 1 + (r[1] & 1)
    size = 16 if big else 8
    out = []
    for s in range(32):
        y, x, n, c = vram[sat + s * 4: sat + s * 4 + 4]
        if y == 0xD0:
            break
        top = y - 255 if y >= 0xE0 else y + 1
        if c & 0x80:
            x -= 32
        if big:
            n &= 0xFC
        rows = []
        for yy in range(size):
            bits = vram[spg + n * 8 + (yy & 7) + (yy >> 3) * 8]
            if big:
                bits = bits << 8 | vram[spg + n * 8 + 16 + (yy & 7) + (yy >> 3) * 8]
            else:
                bits <<= 8
            rows.append(bits)          # 16 bits, leftmost pixel in bit 15
        out.append((top, size, mag, x, c & 15, rows))
    return out


def screen(vram, r):
    back = r[7] & 15
    scr = [[back] * 256 for _ in range(192)]
    if not r[1] & 0x40:                    # display off: backdrop only
        return scr
    m1, m2, m3 = r[1] & 0x10, r[1] & 0x08, r[0] & 0x02
    name = (r[2] & 15) * 0x400
    if m1:                                  # Text: 40 x 24 of 6x8, colours from R7
        pg = (r[4] & 7) * 0x800
        fg, bg = r[7] >> 4, r[7] & 15
        fg = fg or back
        bg = bg or back
        for row in range(24):
            for col in range(40):
                ch = vram[name + row * 40 + col]
                for y in range(8):
                    bits = vram[pg + ch * 8 + y]
                    for x in range(6):
                        scr[row * 8 + y][8 + col * 6 + x] = fg if bits & (0x80 >> x) else bg
        return scr                          # no sprites in Text mode
    if m2:                                  # Multicolor: 4x4 blocks
        pg = (r[4] & 7) * 0x800
        for row in range(24):
            for col in range(32):
                ch = vram[name + row * 32 + col]
                for y in range(8):
                    b = vram[pg + ch * 8 + (row & 3) * 2 + (y >> 2)]
                    for x in range(8):
                        c = (b >> 4) if x < 4 else (b & 15)
                        scr[row * 8 + y][col * 8 + x] = c or back
    else:
        for row in range(24):
            for col in range(32):
                ch = vram[name + row * 32 + col]
                if m3:
                    idx = (row >> 3) * 256 + ch
                    pat = (r[4] & 4) * 0x800 + (idx & (((r[4] & 3) << 8) | 0xFF)) * 8
                    colr = (r[3] & 0x80) * 0x40 + (idx & (((r[3] & 0x7F) << 3) | 7)) * 8
                else:
                    pat = (r[4] & 7) * 0x800 + ch * 8
                    colr = r[3] * 0x40 + (ch >> 3)
                for y in range(8):
                    bits = vram[pat + y]
                    c = vram[colr + (y if m3 else 0)]
                    fg, bg = (c >> 4) or back, (c & 15) or back
                    line = scr[row * 8 + y]
                    for x in range(8):
                        line[col * 8 + x] = fg if bits & (0x80 >> x) else bg
    # sprites: decide per line which are shown (first four), then paint the
    # shown ones from the back so that lower numbers end up in front
    spr = sprite_lines(vram, r)
    count = [0] * 192
    shown = []
    for s, (top, size, mag, x, c, rows) in enumerate(spr):
        h = size * mag
        lines = []
        for ly in range(h):
            Y = top + ly
            if 0 <= Y < 192:
                if count[Y] < 4 or NO_LIMIT:
                    count[Y] += 1
                    lines.append(ly)
        shown.append(lines)
    for s in range(len(spr) - 1, -1, -1):
        top, size, mag, x, c, rows = spr[s]
        if not c:
            continue
        for ly in shown[s]:
            bits = rows[ly // mag]
            line = scr[top + ly]
            for px in range(size * mag):
                if bits & (0x8000 >> (px // mag)):
                    X = x + px
                    if 0 <= X < 256:
                        line[X] = c
    return scr
