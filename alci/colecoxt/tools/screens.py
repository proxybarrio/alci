"""What the 8086 video engine must leave in video memory, display mode by
display mode, computed from the exact TMS9918 picture (tms_oracle.py).
Also the default colour maps and a PNG view of a video memory dump."""

from tms_oracle import screen

# TMS9918 palette (RGB)
TMS = [(0, 0, 0), (0, 0, 0), (33, 200, 66), (94, 220, 120), (84, 85, 237),
       (125, 118, 252), (212, 82, 77), (66, 235, 245), (252, 85, 84),
       (255, 121, 120), (212, 193, 84), (230, 206, 128), (33, 176, 59),
       (201, 91, 186), (204, 204, 204), (255, 255, 255)]
# CGA 16 colours (IRGB)
CGA16 = [(0, 0, 0), (0, 0, 170), (0, 170, 0), (0, 170, 170), (170, 0, 0), (170, 0, 170),
         (170, 85, 0), (170, 170, 170), (85, 85, 85), (85, 85, 255), (85, 255, 85),
         (85, 255, 255), (255, 85, 85), (255, 85, 255), (255, 255, 85), (255, 255, 255)]
# default 320x200 palette: 1, bright (black, cyan, magenta, white)
CGA4_DEFAULT = [0, 11, 13, 15]
MONO_PAT = [(0, 0), (2, 0), (2, 1), (3, 1), (3, 3)]     # level -> dot pairs, even/odd line
REGION = {0: (0xB8000, 0x4000), 1: (0xB8000, 0x4000), 2: (0xB8000, 16000), 4: (0xA0000, 64000)}


def _near(rgb, pal):
    return min(range(len(pal)), key=lambda i: sum((a - b) ** 2 for a, b in zip(rgb, pal[i])))


def lum(rgb):
    return 0.299 * rgb[0] + 0.587 * rgb[1] + 0.114 * rgb[2]


def default_map(mode, cga4=CGA4_DEFAULT):
    if mode == 0:
        return [_near(c, [CGA16[i] for i in cga4]) for c in TMS]
    if mode == 1:
        return [min(4, int(lum(c) * 5 / 256)) for c in TMS]
    if mode in (2, 3):
        return [_near(c, CGA16) for c in TMS]
    return list(range(16))


def picture(vram, regs, w, h, ox, oy):
    """w x h picture with the TMS screen at (ox, oy) and the backdrop around"""
    scr = screen(vram, regs)
    back = regs[7] & 15
    out = [[back] * w for _ in range(h)]
    for y in range(192):
        out[oy + y][ox:ox + 256] = scr[y]
    return out


def expected(mode, vram, regs, vmap):
    if mode == 4:
        pic = picture(vram, regs, 320, 200, 32, 4)
        return [c for row in pic for c in row]
    if mode in (0, 1):
        pic = picture(vram, regs, 320, 200, 32, 4)
        out = [None] * 0x4000
        for y in range(200):
            base = (y & 1) * 0x2000 + (y >> 1) * 80
            for bx in range(80):
                v = 0
                for k in range(4):
                    c = pic[y][bx * 4 + k]
                    two = vmap[c] if mode == 0 else MONO_PAT[vmap[c]][y & 1]
                    v = v << 2 | two
                out[base + bx] = v
        return out
    if mode == 2:
        scr = screen(vram, regs)
        back = regs[7] & 15
        out = [None] * 16000
        for row in range(100):
            for col in range(80):
                dots = []
                for half in range(2):
                    dx, dy = col * 2 + half - 16, row - 2
                    c = scr[dy * 2][dx * 2] if 0 <= dx < 128 and 0 <= dy < 96 else back
                    dots.append(c)
                o = (row * 80 + col) * 2
                out[o] = 0xDE
                out[o + 1] = vmap[dots[0]] << 4 | vmap[dots[1]]
        return out
    if mode == 3:                         # four planes of 8000 bytes, one after another
        pic = picture(vram, regs, 320, 200, 32, 4)
        out = []
        for k in range(4):
            for y in range(200):
                for bx in range(40):
                    v = 0
                    for x in range(8):
                        v = v << 1 | ((vmap[pic[y][bx * 8 + x]] >> k) & 1)
                    out.append(v)
        return out
    raise ValueError(mode)


class EgaCard:
    """what an EGA card does with the writes of the video engine: planes,
    map mask, latches, bit mask, write modes 0 (no set/reset) and 2"""

    def __init__(self):
        self.planes = [bytearray(0x10000) for _ in range(4)]
        self.latch = [0] * 4
        self.seq_i = self.gc_i = 0
        self.map_mask = 0x0F
        self.gc = [0] * 9
        self.gc[8] = 0xFF

    def port(self, p, v, size):
        if size == 2:
            self.port(p, v & 0xFF, 1)
            self.port(p + 1, v >> 8, 1)
            return
        if p == 0x3C4:
            self.seq_i = v
        elif p == 0x3C5 and self.seq_i == 2:
            self.map_mask = v & 15
        elif p == 0x3CE:
            self.gc_i = v
        elif p == 0x3CF and self.gc_i < 9:
            self.gc[self.gc_i] = v

    def read(self, off):
        self.latch = [self.planes[k][off] for k in range(4)]

    def write(self, off, v):
        mode, mask = self.gc[5] & 3, self.gc[8]
        if self.gc[1] or self.gc[3]:
            raise ValueError('EGA set/reset or rotate not modelled')
        for k in range(4):
            if not self.map_mask >> k & 1:
                continue
            d = v if mode == 0 else (0xFF if v >> k & 1 else 0)
            if mode not in (0, 2):
                raise ValueError('EGA write mode %d not modelled' % mode)
            self.planes[k][off] = (d & mask) | (self.latch[k] & ~mask & 0xFF)

    def dump(self):
        return b''.join(bytes(self.planes[k][:8000]) for k in range(4))


def to_png(mode, mem, vmap, path, cga4=CGA4_DEFAULT):
    from PIL import Image
    if mode == 4:
        img = Image.new('RGB', (320, 200))
        img.putdata([TMS[b & 15] for b in mem[:64000]])
        img = img.resize((640, 400), Image.NEAREST)
    elif mode in (0, 1):
        w = 320 if mode == 0 else 640
        img = Image.new('RGB', (w, 200))
        px = img.load()
        for y in range(200):
            base = (y & 1) * 0x2000 + (y >> 1) * 80
            for bx in range(80):
                b = mem[base + bx]
                for k in range(4):
                    two = (b >> (6 - 2 * k)) & 3
                    if mode == 0:
                        px[bx * 4 + k, y] = CGA16[cga4[two]]
                    else:
                        px[bx * 8 + 2 * k, y] = (255, 255, 255) if two & 2 else (0, 0, 0)
                        px[bx * 8 + 2 * k + 1, y] = (255, 255, 255) if two & 1 else (0, 0, 0)
        img = img.resize((640, 400), Image.NEAREST)
    elif mode == 3:
        img = Image.new('RGB', (320, 200))
        px = img.load()
        for y in range(200):
            for x in range(320):
                c = 0
                for k in range(4):
                    c |= ((mem[k * 8000 + y * 40 + x // 8] >> (7 - x % 8)) & 1) << k
                px[x, y] = CGA16[c]
        img = img.resize((640, 400), Image.NEAREST)
    else:
        img = Image.new('RGB', (160, 100))
        px = img.load()
        for row in range(100):
            for col in range(80):
                a = mem[(row * 80 + col) * 2 + 1]
                px[col * 2, row] = CGA16[a >> 4]
                px[col * 2 + 1, row] = CGA16[a & 15]
        img = img.resize((640, 400), Image.NEAREST)
    img.save(path)
