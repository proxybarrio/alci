"""The Alci Write icon on the grid of each set, reduced from its design
sheet (design.png, one picture a screen type): python3 render.py PNGDIR

For each set the picture of its screen type is cut out of the sheet, fitted
to the set's icon box at the screen's pixel shape, and reduced block by
block: every pixel of the sheet first takes the nearest colour of the set's
palette, then a block becomes the outline colour where enough of it is
outline, otherwise its most frequent colour; outside the drawing it is the
paper (or transparent). Two-colour sets show the coloured parts as a
checker of ink and paper."""
import os, sys
import numpy as np
from PIL import Image
from scipy import ndimage

DARK = 0.4                      # the share of outline that makes a block outline
HERE = os.path.dirname(os.path.abspath(__file__))
# the pictures on the sheet: left, top, right, bottom (inside their frames)
CELLS = {'cga320': (33, 177, 206, 409), 'cga640': (253, 177, 424, 409),
         'tandy320': (469, 177, 640, 409), 'tandy640': (685, 177, 853, 409),
         'ega': (906, 187, 1061, 399), 'vga16': (1122, 187, 1278, 400),
         'mcga': (1339, 187, 1494, 398), 'svga': (552, 603, 738, 830),
         'true': (1304, 603, 1486, 833)}
# set: (size, pixel shape w/h, cell of the sheet, kind)
SETS = {
    'cga640-mono': ((80, 32), 0.4167, 'cga640', 'mono'),
    'hercules-mono': ((80, 42), 0.644, 'cga640', 'mono'),
    'hires640x400-mono': ((96, 64), 0.833, 'cga640', 'mono'),
    't1200-lcd-mono': ((56, 32), 0.68 * 0.4167 / 0.42, 'cga640', 'mono'),
    'cga320-4col': ((40, 32), 0.833, 'cga320', 'pal'),
    'tandy320-16col': ((40, 32), 0.833, 'tandy320', 'pal'),
    'tandy640-4col': ((80, 32), 0.4167, 'tandy640', 'pal'),
    'ega640x350-16col': ((72, 42), 0.729, 'ega', 'pal'),
    'vga640-16col': ((104, 80), 1.0, 'vga16', 'pal'),
    'mcga320-256col': ((40, 32), 0.833, 'mcga', 'pal'),
    'svga-64': ((64, 64), 1.0, 'svga', 'pal'),
    'modern-64': ((64, 64), 1.0, 'true', 'rgb'),
    'modern-128': ((128, 128), 1.0, 'true', 'rgb'),
}
# colours of the sheet a palette lacks, taken as another (Tandy 640x200
# has no magenta: its body is cyan, the cyan parts white)
SUBST = {'tandy640-4col': [((255, 85, 255), (85, 255, 255)), ((85, 255, 255), (255, 255, 255)),
                           ((200, 60, 200), (85, 255, 255))]}


RICH = [0, 6, 7, 8, 9, 5, 33, 32, 3, 22, 23, 21, 36]
USE = {'mcga320-256col': RICH, 'svga-64': RICH}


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


def boxes(src_h, src_w, W, H, shape):
    """the target pixel -> source rectangle map, the drawing fitted and centred"""
    # displayed size of the target box, in square units
    dw, dh = W * shape, H
    s = min(dw / src_w, dh / src_h)
    tw, th = src_w * s / shape, src_h * s        # in target pixels
    ox, oy = (W - tw) / 2, (H - th) / 2
    fx, fy = src_w / tw, src_h / th
    return ox, oy, tw, th, fx, fy


def reduce(idx, out, W, H, shape, ncol, dark):
    """idx: sheet pixels as palette indices (-1 outside); dark: outline index"""
    sh_, sw_ = idx.shape
    ox, oy, tw, th, fx, fy = boxes(sh_, sw_, W, H, shape)
    res = np.full((H, W), -1, int)
    for ty in range(H):
        for tx in range(W):
            sx0, sx1 = (tx - ox) * fx, (tx + 1 - ox) * fx
            sy0, sy1 = (ty - oy) * fy, (ty + 1 - oy) * fy
            a, b = int(max(0, np.floor(sx0))), int(min(sw_, np.ceil(sx1)))
            c, d = int(max(0, np.floor(sy0))), int(min(sh_, np.ceil(sy1)))
            if a >= b or c >= d:
                continue
            blk = idx[c:d, a:b].ravel()
            if (blk < 0).mean() > 0.5:
                continue
            blk = blk[blk >= 0]
            if (blk == dark).mean() > DARK:
                res[ty, tx] = dark
                continue
            v, n = np.unique(blk[blk != dark] if (blk != dark).any() else blk, return_counts=True)
            res[ty, tx] = v[n.argmax()]
    return res


def nearest(a, pal):
    d = ((a[..., None, :] - pal[None, None]) ** 2).sum(-1)
    return d.argmin(-1)


def main():
    out = sys.argv[1]
    sh = sheet()
    for name, (size, shape, cell, kind) in SETS.items():
        W, H = size
        a, outside = cut(sh, cell)
        dst = os.path.join(out, name, 'write.png')
        os.makedirs(os.path.dirname(dst), exist_ok=True)
        if kind == 'rgb':
            # full colour: the drawing scaled down whole, white round it clear
            ys, xs = a.shape[:2]
            s = min(W / xs, H / ys)
            im = Image.fromarray(a.astype(np.uint8)).resize((round(xs * s), round(ys * s)), Image.LANCZOS)
            m = Image.fromarray((~outside * 255).astype(np.uint8)).resize(im.size, Image.LANCZOS)
            o = Image.new('RGBA', (W, H), (0, 0, 0, 0))
            o.paste(im.convert('RGBA'), ((W - im.width) // 2, (H - im.height) // 2), m)
            o.save(dst)
            continue
        ref = Image.open(os.path.join(out, name, 'editor.png'))
        p, t = ref.getpalette(), ref.info.get('transparency')
        if kind == 'mono':
            # ink where the sheet is dark; the coloured parts a checker
            lum = a.mean(-1)
            sat = a.max(-1) - a.min(-1)
            cls = np.where(lum < 90, 0, np.where((sat > 90) & (lum < 215), 1, 2))   # 0 ink 1 colour 2 paper
            cls[outside] = -1
            r = reduce(cls, None, W, H, shape, 3, 0)
            yy, xx = np.mgrid[0:H, 0:W]
            ink = (r == 0) | ((r == 1) & ((xx + yy) % 2 == 0))
            lum_p = [sum(p[3 * i:3 * i + 3]) for i in range(2)]
            inkidx = 0 if lum_p[0] < lum_p[1] else 1
            if name == 'hercules-mono':
                inkidx = 1 - inkidx               # light on black there
            res = np.where(ink, inkidx, 1 - inkidx).astype(np.uint8)
            o = Image.fromarray(res, 'P'); o.putpalette(p); o.save(dst)
            continue
        n = t if t is not None else (len(p) // 3 if len(p) // 3 <= 16 else 16)
        if name in ('cga320-4col', 'tandy640-4col'):
            n = 4
        pal = np.array([p[3 * i:3 * i + 3] for i in range(n)])
        # the sheet's grain smoothed first, so that a flat colour stays one
        b = np.stack([ndimage.median_filter(a[..., k], size=5) for k in range(3)], -1)
        src = b.copy()                          # (all from the sheet's colours)
        for f, to in SUBST.get(name, []):
            m = (np.abs(src - np.array(f)).sum(-1) < 120)
            b[m] = to
        # the shared palettes of MCGA and Super VGA have many near shades:
        # the sheet's colours only from those the drawing needs
        keep = USE.get(name)
        if keep:
            sub = nearest(b, pal[keep])
            idx = np.array(keep)[sub]
        else:
            idx = nearest(b, pal)
        idx[outside] = -1
        dark = int(np.argmin(pal.sum(1)))
        r = reduce(idx, None, W, H, shape, n, dark)
        if t is not None:
            r[r < 0] = t
        else:
            # paper round the drawing: the set's paper (its editor's corner)
            r[r < 0] = int(np.asarray(ref)[0, 0])
        o = Image.fromarray(r.astype(np.uint8), 'P'); o.putpalette(p)
        o.save(dst, transparency=t) if t is not None else o.save(dst)


if __name__ == '__main__':
    main()
