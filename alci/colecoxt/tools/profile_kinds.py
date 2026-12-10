"""Group a co-simulation bus profile by Z80 instruction kind."""
import os, sys
from collections import Counter
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'translator'))
from z80terms import decode as term_of
rom = open(sys.argv[1], 'rb').read()
bios = open(sys.argv[3], 'rb').read() if len(sys.argv) > 3 else b''
mem = lambda x: rom[x - 0x8000] if 0x8000 <= x < 0x8000 + len(rom) else (bios[x] if x < len(bios) else 0)
c = Counter()
for line in open(os.path.join(sys.argv[2], 'prof.tsv')):
    a, v = map(int, line.split())
    t = term_of(mem, a)[1]
    head = t.split('(')[0]
    if head in ('ld', 'alu', 'block', 'cb', 'rot'):
        inner = t[len(head) + 1:]
        head += ':' + inner.split(',')[0].split('(')[0] + ('' if head != 'ld' else '<-' + inner.split(',', 1)[1].split('(')[0])
    c[head] += v
tot = sum(c.values())
for k, v in c.most_common(18):
    print('%-22s %5.1f%%' % (k, 100.0 * v / tot))
