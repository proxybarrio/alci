#!/usr/bin/env python3
"""pdfwidths.py <dir of the Adobe Core 14 .afm files>: the width table of
Helvetica and Helvetica-Bold that wp.c keeps for its PDF (letters 32 to
255 in WinAnsi, quarters of a thousandth). The AFM files come with many
programs (matplotlib's mpl-data/fonts/pdfcorefonts, TeX Live)."""
import sys
from fontTools import agl
EXTRA = {0x20: 'space', 0xa0: 'space', 0x2d: 'hyphen', 0xad: 'hyphen',
         0xb2: 'twosuperior', 0xb3: 'threesuperior', 0xb9: 'onesuperior'}
def widths(fn):
    w = {}
    for line in open(fn):
        if line.startswith('C '):
            d = {}
            for p in [p.strip() for p in line.split(';')]:
                if p.startswith('WX'):
                    d['w'] = int(p.split()[1])
                if p.startswith('N '):
                    d['n'] = p.split()[1]
            if 'n' in d:
                w[d['n']] = d['w']
    return w
rows = []
for name in ['Helvetica', 'Helvetica-Bold']:
    w = widths(sys.argv[1] + '/' + name + '.afm')
    row = []
    for c in range(32, 256):
        g = EXTRA.get(c, agl.UV2AGL.get(c))
        v = 0 if 0x7f <= c < 0xa0 else w[g]
        row.append((v + 2) // 4)
    rows.append(row)
print('static const unsigned char pdfw[2][224] = {')
for k, row in enumerate(rows):
    print('  {')
    for i in range(0, 224, 16):
        print('    ' + ', '.join('%d' % v for v in row[i:i + 16]) + (',' if i < 208 else ''))
    print('  }' + (',' if k == 0 else ''))
print('};')
