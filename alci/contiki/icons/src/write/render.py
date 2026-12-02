"""The Alci Write icon (a typewriter, a sheet and a fountain pen, after the
design sheet design.png) on the grid of each set: python3 render.py PNGDIR

The small sets are one pixel drawing (MASTER, 30x32, one letter a role),
scaled whole pixels where it can and coloured from each set's palette; the
two-colour sets draw it as line art. The modern sets are the design
sheet's full-colour picture scaled down."""
import os, sys
import numpy as np
from PIL import Image
from scipy import ndimage

HERE = os.path.dirname(os.path.abspath(__file__))
CELLS = {'true': (1304, 603, 1486, 833)}


def master():
    HALF = [
    "..........OOOOO",
    "..........OWWWW",
    "..OOO.....OWWWW",
    ".OGGGOOOOOOOOOO",
    ".OGgGWWWWWWWWWW",
    ".OGgGOOOOOOOOOO",
    "..OOOBBBBBBOOOG",
    "...OBHHHHBBOKKK",
    "..OBBBBBBBBBOOO",
    ".OBBBBBBBBBBBBB",
    ".OBOOOOOOOOOOOO",
    ".OBOKYYKYYKYYKY",
    ".OBOKKKKKKKKKKK",
    "OBBOKYYKYYKYYKY",
    "OBBOKKKKKKKKKKK",
    "OBBOOOOOOOOOOOO",
    "ODDDDDDDDDDDDDD",
    ".OOOOOOOOOOOOOO",
    ]
    W, H = 30, 32
    g = np.full((H, W), '.', dtype='<U1')
    for y, row in enumerate(HALF):
        for x, c in enumerate(row + row[::-1]):
            g[y, x] = c
    def edges(y):
        return (8, 22) if y < 21 else (7, 21) if y < 27 else (6, 20)
    for y in range(14, 32):
        l, r = edges(y)
        for x in range(l, r + 1):
            g[y, x] = 'O' if (y in (14, 31) or x in (l, r)) else 'P'
    for k, y in enumerate((17, 19, 21, 23, 25)):
        l, r = edges(y)
        for x in range(l + 3, r - (3 if k < 4 else 7)):
            g[y, x] = 'L'
    for y in range(28, 31):                       # the curled corner
        l, _ = edges(y)
        for x in range(l + 1, l + y - 26):
            g[y, x] = 'S'
        g[y, l + y - 26] = 'O'
    g[27, 7] = 'O'
    # the fountain pen, nib down to the left
    C = {13: 27, 14: 27, 15: 26, 16: 26, 17: 25, 18: 24, 19: 24, 20: 23, 21: 22, 22: 22, 23: 21, 24: 20, 25: 20, 26: 19}
    for y, c in C.items():
        for x, ch in ((c - 2, 'O'), (c - 1, 'N'), (c, 'N'), (c + 1, 'n'), (c + 2, 'O')):
            if 0 <= x < W: g[y, x] = ch
        if y in (17, 18):
            g[y, c - 1] = g[y, c] = 'G'; g[y, c + 1] = 'g'
    for x in (26, 27, 28): g[12, x] = 'O'
    for y, row in ((27, "OGGgO"), (28, "OGGO"), (29, "OGO"), (30, "OO")):
        for i, ch in enumerate(row):
            g[y, 16 + i] = ch
    return g


def sheet():
    s = Image.open(os.path.join(HERE, 'design.png'))
    bg = Image.new('RGBA', s.size, (255, 255, 255, 255))
    bg.alpha_composite(s.convert('RGBA'))
    return np.asarray(bg.convert('RGB')).astype(int)


def cut(sh, cell):
    x0, y0, x1, y1 = CELLS[cell]
    a = sh[y0:y1, x0:x1]
    # the drawing: what the white round it does not reach
    # (the outline closed first: the sheet is soft, its lines have gaps)
    dark = ndimage.binary_dilation(a.max(-1) < 140, iterations=3)
    light = (a.min(-1) > 225) & ~dark
    lab, _ = ndimage.label(light)
    edge = set(np.unique(np.concatenate([lab[0], lab[-1], lab[:, 0], lab[:, -1]]))) - {0}
    outside = np.isin(lab, list(edge))
    ys, xs = np.where(~outside)
    return a[ys.min():ys.max() + 1, xs.min():xs.max() + 1], outside[ys.min():ys.max() + 1, xs.min():xs.max() + 1]


MONO = {'O': 1, 'B': 0, 'D': 1, 'H': 0, 'K': 1, 'Y': 0, 'W': 0, 'P': 0, 'S': 0, 'L': 1, 'G': 0, 'g': 1, 'N': 0, 'n': 1, '.': 0}
C4 = {'O': (0,0,0), 'B': (255,85,255), 'D': (255,85,255), 'H': (255,255,255), 'K': (0,0,0), 'Y': (255,255,255), 'W': (255,255,255),
      'P': (255,255,255), 'S': (85,255,255), 'L': (0,0,0), 'G': (85,255,255), 'g': (0,0,0), 'N': (255,85,255), 'n': (0,0,0), '.': None}
T4 = dict(C4, B=(85,255,255), D=(85,255,255), N=(85,255,255), G=(255,255,85), S=(255,255,85))
T16 = {'O': (0,0,0), 'B': (255,85,255), 'D': (170,0,170), 'H': (255,255,255), 'K': (0,0,0), 'Y': (255,255,255), 'W': (255,255,255),
       'P': (85,255,255), 'S': (255,255,255), 'L': (0,0,170), 'G': (255,255,85), 'g': (170,85,0), 'N': (255,85,255), 'n': (170,0,170), '.': None}
EGA = {'O': (0,0,0), 'B': (85,85,255), 'D': (0,0,85), 'H': (170,170,255), 'K': (0,0,85), 'Y': (255,255,255), 'W': (255,255,255),
       'P': (255,255,255), 'S': (170,170,170), 'L': (0,0,255), 'G': (255,255,0), 'g': (255,170,0), 'N': (85,85,255), 'n': (0,0,85), '.': None}
VGA = {'O': (12,40,110), 'B': (25,110,236), 'D': (12,40,110), 'H': (160,168,226), 'K': (58,64,80), 'Y': (250,251,252), 'W': (250,251,252),
       'P': (251,248,222), 'S': (208,214,249), 'L': (25,110,236), 'G': (245,205,30), 'g': (252,230,148), 'N': (25,110,236), 'n': (12,40,110), '.': None}
RICH = {'O': (17,23,39), 'B': (53,120,204), 'D': (24,43,96), 'H': (105,167,239), 'K': (17,23,39), 'Y': (217,237,255), 'W': (255,255,255),
        'P': (245,245,236), 'S': (183,197,215), 'L': (36,77,150), 'G': (232,173,54), 'g': (255,227,109), 'N': (53,120,204), 'n': (24,43,96), '.': None}
def scale(g, sx, sy):
    H, W = g.shape
    nh, nw = int(round(H * sy)), int(round(W * sx))
    ys = (np.arange(nh) / sy).astype(int); xs = (np.arange(nw) / sx).astype(int)
    return g[ys][:, xs]
SETS = {  # set: (size, sx, sy, roles)
    'cga640-mono': ((80, 32), 2, 1, MONO), 't1200-lcd-mono': ((56, 32), 1.5, 1, MONO),
    'hercules-mono': ((80, 42), 1.6, 1.3125, MONO), 'hires640x400-mono': ((96, 64), 2, 2, MONO),
    'cga320-4col': ((40, 32), 1, 1, C4), 'tandy640-4col': ((80, 32), 2, 1, T4), 'tandy320-16col': ((40, 32), 1, 1, T16),
    'ega640x350-16col': ((72, 42), 1.5, 1.3125, EGA), 'vga640-16col': ((104, 80), 2, 2.5, VGA),
    'mcga320-256col': ((40, 32), 1, 1, RICH), 'svga-64': ((64, 64), 2, 2, RICH),
}
def main():
  P = sys.argv[1]
  g = master()
  for name, ((W, H), sx, sy, roles) in SETS.items():
      s = scale(g, sx, sy)
      h, w = s.shape
      ox, oy = (W - w) // 2, (H - h) // 2
      ref = Image.open(f'{P}/{name}/editor.png'); p = ref.getpalette(); t = ref.info.get('transparency')
      if roles is MONO:
          lum = [sum(p[3 * i:3 * i + 3]) for i in range(2)]
          ink = 0 if lum[0] < lum[1] else 1
          if name == 'hercules-mono': ink = 1 - ink
          out = np.full((H, W), 1 - ink, np.uint8)
          for y in range(h):
              for x in range(w):
                  v = MONO[s[y, x]]
                  if v == 'c': v = 1 if (x + y) % 2 == 0 else 0
                  out[oy + y, ox + x] = ink if v == 1 else 1 - ink
          o = Image.fromarray(out, 'P'); o.putpalette(p); o.save(f'{P}/{name}/write.png'); continue
      n = t if t is not None else 16
      pal = np.array([p[3 * i:3 * i + 3] for i in range(n)])
      bgi = t if t is not None else int(np.asarray(ref)[0, 0])
      out = np.full((H, W), bgi, np.uint8)
      for y in range(h):
          for x in range(w):
              c = roles[s[y, x]]
              if c is None: continue
              d = ((pal - np.array(c)) ** 2).sum(1)
              assert d.min() == 0, (name, c)
              out[oy + y, ox + x] = int(d.argmin())
      o = Image.fromarray(out, 'P'); o.putpalette(p)
      o.save(f'{P}/{name}/write.png', transparency=t) if t is not None else o.save(f'{P}/{name}/write.png')

  sh = sheet()
  for name, W in (('modern-64', 64), ('modern-128', 128)):
    a, outside = cut(sh, 'true')
    ys, xs = a.shape[:2]
    s = min(W / xs, W / ys)
    im = Image.fromarray(a.astype(np.uint8)).resize((round(xs * s), round(ys * s)), Image.LANCZOS)
    m = Image.fromarray((~outside * 255).astype(np.uint8)).resize(im.size, Image.LANCZOS)
    o = Image.new('RGBA', (W, W), (0, 0, 0, 0))
    o.paste(im.convert('RGBA'), ((W - im.width) // 2, (W - im.height) // 2), m)
    o.save(os.path.join(P, name, 'write.png'))


if __name__ == '__main__':
    main()
