"""Choose the CGA 320x200 palette for one game: the four colours (one of
the four CGA palettes and any of the 16 colours as background) that show
its pictures best, and the TMS -> 0-3 map. Pictures: the VRAM snapshots
of the reference run (snapNNNNN.bin, every 2 seconds).

Cost of a choice: for every pixel, the distance between its TMS colour and
the CGA colour it gets; plus, for every pair of side-by-side pixels of
different TMS colours, a penalty when both get the same CGA colour (a
shape would vanish into its background).

Writes a JSON file: {"port3d9": ..., "cga4": [4 CGA colours], "map": [16]}.
"""

import glob
import json
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from screens import TMS, CGA16          # noqa: E402
from tms_oracle import screen           # noqa: E402

PALETTES = {(0, 0): [2, 4, 6], (0, 1): [10, 12, 14], (1, 0): [3, 5, 7], (1, 1): [11, 13, 15]}


def stats(run):
    count = [0] * 16
    pairs = {}
    for f in sorted(glob.glob(os.path.join(run, 'snap*.bin'))):
        d = open(f, 'rb').read()
        scr = screen(d[:0x4000], d[0x4000:0x4008])
        for row in scr[::2]:                 # every other line is plenty
            for x in range(256):
                count[row[x]] += 1
                if x and row[x] != row[x - 1]:
                    k = (min(row[x], row[x - 1]), max(row[x], row[x - 1]))
                    pairs[k] = pairs.get(k, 0) + 1
    return count, pairs


def dist(a, b):
    return sum((x - y) ** 2 for x, y in zip(a, b))


def choose(count, pairs):
    best = None
    for (pal, hi), cols in PALETTES.items():
        for bg in range(16):
            four = [bg] + cols
            rgb = [CGA16[c] for c in four]
            m = [min(range(4), key=lambda i: dist(TMS[c], rgb[i])) for c in range(16)]
            cost = sum(count[c] * dist(TMS[c], rgb[m[c]]) for c in range(16))
            cost += sum(n * 60000 for (a, b), n in pairs.items() if m[a] == m[b])
            if best is None or cost < best[0]:
                best = (cost, pal, hi, bg, four, m)
    _, pal, hi, bg, four, m = best
    return {'port3d9': pal << 5 | hi << 4 | bg, 'cga4': four, 'map': m}


def main():
    run, out = sys.argv[1], sys.argv[2]
    count, pairs = stats(run)
    if not sum(count):
        sys.exit('no VRAM snapshots in ' + run)
    res = choose(count, pairs)
    json.dump(res, open(out, 'w'))
    print('CGA palette: port 3D9h = %02xh, colours %s' % (res['port3d9'], res['cga4']))


if __name__ == '__main__':
    main()
