"""After a first build: list the conditional jumps (JP cc, JR cc, DJNZ) whose
target lies within reach of an 8086 short jump, as near/1 facts for a
second translation. That build only shrinks code, so they stay in reach."""
import re
import sys

b = sys.argv[1]
syms, on = {}, False
for line in open(b + '/game.map'):
    if line.startswith('Real'):
        on = True
        continue
    p = line.split()
    if on and len(p) == 3:
        syms[p[2]] = int(p[0], 16)
z = {int(k[2:], 16): v for k, v in syms.items() if k.startswith('z_')}
out = []
for line in open(b + '/game.pl'):
    m = re.match(r'insn\((\d+),(\d+),(jpc\(\w+,(\d+)\)|djnz\((\d+)\))\)\.', line)
    if not m:
        continue
    a, size = int(m.group(1)), int(m.group(2))
    t = int(m.group(4) or m.group(5))
    end = z.get(a + size)          # the jump sits at the end of its block
    if end is None or t not in z or a not in z:
        continue
    d = z[t] - end
    if -100 <= d <= 100:
        out.append('near(%d).' % a)
open(b + '/near.pl', 'w').write('\n'.join(out) + '\n')
print('short conditional jumps: %d' % len(out))
