"""The Alci Write icon (a typewriter, a sheet and a fountain pen) drawn on
the grid of each set: python3 render.py PNGDIR

One drawing in a 100x100 box, placed on each set's pixels with lines one
pixel wide there, in colours of the set's own palette (roles below); the
320x200 sets at 32x24 come from shrink32x24.py as for the other icons."""
import os, sys
import numpy as np
from PIL import Image, ImageDraw

# roles: O outline, B body, D body dark, H body light, K keyboard, Y keys,
# P paper, Q paper shade, L text lines, G gold, g gold dark, N pen, X paper
# round the drawing (None: transparent)
MONO = dict(O=1, B=1, D=1, H=0, K=1, Y=0, P=0, Q=0, L=1, G=0, g=1, N=0, X=0)
SETS = {
    # set: size, roles as RGB
    'cga640-mono': ((80, 32), 'mono'),
    'hercules-mono': ((80, 42), 'mono'),
    'hires640x400-mono': ((96, 64), 'mono'),
    't1200-lcd-mono': ((56, 32), 'mono'),
    'cga320-4col': ((40, 32), dict(O=(0, 0, 0), B=(255, 85, 255), D=(255, 85, 255), H=(255, 255, 255),
                                   K=(0, 0, 0), Y=(255, 255, 255), P=(255, 255, 255), Q=(85, 255, 255),
                                   L=(0, 0, 0), G=(85, 255, 255), g=(85, 255, 255), N=(255, 85, 255),
                                   X=(0, 0, 0))),
    'tandy640-4col': ((80, 32), dict(O=(0, 0, 0), B=(85, 255, 255), D=(85, 255, 255), H=(255, 255, 255),
                                     K=(0, 0, 0), Y=(255, 255, 255), P=(255, 255, 255), Q=(255, 255, 255),
                                     L=(0, 0, 0), G=(255, 255, 85), g=(255, 255, 85), N=(85, 255, 255),
                                     X=(0, 0, 0))),
    'tandy320-16col': ((40, 32), dict(O=(0, 0, 0), B=(85, 85, 255), D=(0, 0, 170), H=(85, 255, 255),
                                      K=(0, 0, 0), Y=(255, 255, 255), P=(255, 255, 255), Q=(170, 170, 170),
                                      L=(0, 0, 170), G=(255, 255, 85), g=(170, 85, 0), N=(85, 85, 255),
                                      X=(170, 170, 170))),
    'ega640x350-16col': ((72, 42), dict(O=(0, 0, 0), B=(85, 85, 255), D=(0, 0, 85), H=(170, 170, 255),
                                        K=(0, 0, 85), Y=(255, 255, 255), P=(255, 255, 255), Q=(170, 170, 170),
                                        L=(0, 0, 255), G=(255, 255, 0), g=(255, 170, 0), N=(0, 0, 255),
                                        X=(255, 255, 255))),
    'vga640-16col': ((104, 80), dict(O=(12, 40, 110), B=(25, 110, 236), D=(12, 40, 110), H=(160, 168, 226),
                                     K=(58, 64, 80), Y=(250, 251, 252), P=(250, 251, 252), Q=(208, 214, 249),
                                     L=(25, 110, 236), G=(245, 205, 30), g=(252, 230, 148), N=(25, 110, 236),
                                     X=(250, 251, 252))),
}
RICH = dict(O=(17, 23, 39), B=(53, 120, 204), D=(24, 43, 96), H=(105, 167, 239), K=(16, 29, 50),
            Y=(217, 237, 255), P=(255, 255, 255), Q=(183, 197, 215), L=(36, 77, 150), G=(232, 173, 54),
            g=(255, 227, 109), N=(53, 120, 204), X=None)
SETS['mcga320-256col'] = ((40, 32), RICH)
SETS['svga-64'] = ((64, 64), RICH)
SETS['modern-64'] = ((64, 64), RICH)
SETS['modern-128'] = ((128, 128), RICH)


def draw(W, H, col):
    """the drawing on W x H pixels, colours from col (role -> value)"""
    bg = col['X'] if col['X'] is not None else (1, 2, 3)
    im = Image.new('RGB', (W, H), bg)
    d = ImageDraw.Draw(im)
    X = lambda x: int(round(x * (W - 1) / 100))
    Y = lambda y: int(round(y * (H - 1) / 100))
    P = lambda pts: [(X(x), Y(y)) for x, y in pts]
    def rect(x0, y0, x1, y1, f, o='O'):
        d.rectangle([X(x0), Y(y0), X(x1), Y(y1)], fill=col[f], outline=col[o] if o else None)
    def poly(pts, f, o='O'):
        d.polygon(P(pts), fill=col[f], outline=col[o] if o else None)
    # the sheet in the roller, the knobs, the platen
    rect(31, 0, 69, 22, 'P')
    rect(36, 6, 64, 6, 'L', None) if H >= 40 else None
    rect(36, 11, 60, 11, 'L', None) if H >= 40 else None
    rect(6, 15, 17, 31, 'G')
    rect(83, 15, 94, 31, 'G')
    rect(15, 19, 85, 28, 'P')
    # the body, its darker foot
    poly([(19, 28), (81, 28), (97, 68), (3, 68)], 'B')
    poly([(8, 58), (92, 58), (97, 68), (3, 68)], 'D')
    if H >= 40:
        d.line(P([(22, 31), (78, 31)]), fill=col['H'])
    rect(45, 28, 55, 34, 'G')
    # the keyboard: rows of keys
    rect(25, 40, 75, 54, 'K', None)
    rows = 2 if H < 40 else 3
    for r in range(rows):
        y = 43 + r * (10 / rows) + (1 if rows == 2 else 0)
        n = max(4, int((X(72) - X(28)) / (3 if W < 60 else 4)))
        for k in range(n):
            x = 29 + k * (42 / (n - 1)) if n > 1 else 50
            px, py = X(x), Y(y)
            if W >= 90 or H >= 60:
                d.rectangle([px - 1, py - 1, px + 1, py], fill=col['Y'])
            else:
                d.point((px, py), fill=col['Y'])
    # the sheet in front, its curled corner, the lines of text
    poly([(21, 57), (73, 55), (77, 99), (25, 99)], 'P')
    poly([(25, 89), (33, 99), (25, 99)], 'Q')
    nl = 3 if H < 40 else 4
    for k in range(nl):
        y = 66 + k * (24 / nl)
        x1 = 63 if k % 2 == 0 else 56
        d.line(P([(31, y), (x1, y)]), fill=col['L'])
    # the fountain pen, nib down to the left
    w = max(2, int(round(min(W, H * 1.3) * 0.08)))
    a, b = (98, 52), (70, 93)
    d.line(P([a, b]), fill=col['O'], width=w + 2)
    d.line(P([a, b]), fill=col['N'], width=w)
    d.line(P([(93, 59), (91, 62)]), fill=col['G'], width=w)       # the band
    poly([(74, 86), (79, 91), (66, 99)], 'G', 'g' if W >= 60 else 'O')        # the nib
    return im


def palette_of(path):
    im = Image.open(path)
    p, t = im.getpalette(), im.info.get('transparency')
    return im, p, t


def main():
    out = sys.argv[1]
    for name, (size, roles) in SETS.items():
        W, H = size
        os.makedirs(os.path.join(out, name), exist_ok=True)
        dst = os.path.join(out, name, 'write.png')
        if roles == 'mono':
            ref, p, t = palette_of(os.path.join(out, name, 'editor.png'))
            lum = [sum(p[3 * i:3 * i + 3]) for i in range(2)]
            ink = 0 if lum[0] < lum[1] else 1         # the dark entry
            if name == 'hercules-mono':
                ink = 1 - ink                         # light on black there
            col = {k: (255, 255, 255) if v == 0 else (0, 0, 0) for k, v in MONO.items()}
            a = np.asarray(draw(W, H, col))[:, :, 0]
            idx = np.where(a < 128, ink, 1 - ink).astype(np.uint8)
            o = Image.fromarray(idx, 'P'); o.putpalette(p); o.save(dst)
            continue
        im = draw(W, H, roles)
        if name.startswith('modern'):
            a = np.asarray(im).copy()
            alpha = np.where((a == (1, 2, 3)).all(-1), 0, 255).astype(np.uint8)
            Image.fromarray(np.dstack([a, alpha]), 'RGBA').save(dst)
            continue
        ref, p, t = palette_of(os.path.join(out, name, 'editor.png'))
        n = t if t is not None else len(p) // 3
        pal = np.array([p[3 * i:3 * i + 3] for i in range(n)])
        a = np.asarray(im).astype(int)
        dist = ((a[:, :, None, :] - pal[None, None]) ** 2).sum(-1)
        idx = dist.argmin(-1)
        if t is not None:
            idx[(a == (1, 2, 3)).all(-1)] = t
        elif dist.min(-1).max() > 0:
            raise SystemExit('%s: a colour not in the palette' % name)
        o = Image.fromarray(idx.astype(np.uint8), 'P'); o.putpalette(p)
        o.save(dst, transparency=t) if t is not None else o.save(dst)


if __name__ == '__main__':
    main()
