"""Explain why flag F is live after instruction A: print a path to its reader."""
import sys, os
from collections import defaultdict, deque
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'tools'))
from z80cls import decode
rom_path, run, A, F = sys.argv[1], sys.argv[2], int(sys.argv[3], 16), sys.argv[4]
rom = open(rom_path, 'rb').read()
bios = open(sys.argv[5], 'rb').read() if len(sys.argv) > 5 else b''
mem = lambda x: rom[x - 0x8000] if 0x8000 <= x < 0x8000 + len(rom) else (bios[x] if x < len(bios) else 0)
def R(n, d='facts'):
    p = os.path.join(run, d, n)
    return [l.split() for l in open(p)] if os.path.exists(p) else []
edges = defaultdict(set)
for a, b in R('flow.facts') + R('retsite.csv', 'out'):
    edges[int(a)].add(int(b))
img = {(int(a), f) for a, f in R('img_use.facts')}
use = {int(a) for a, f in R('use.facts') if f == F and (int(a), f) not in img}
dfs = {int(a) for a, f in R('def.facts') if f == F}
unk = {int(a) for (a,) in R('unknown_out.facts')} | {int(a) for (a,) in R('orphan_ret.csv', 'out')}
pops_of = defaultdict(set)
for p, q in R('saved.facts'):
    pops_of[int(p)].add(int(q))
prev = {}
dq = deque()
for b in edges[A]:
    prev[b] = A; dq.append(b)
while dq:
    a = dq.popleft()
    hit = a in use or a in unk
    if hit:
        path = [a]
        while path[-1] != A:
            path.append(prev[path[-1]])
        for p in reversed(path):
            print('%04x %s' % (p, decode(mem, p).text))
        print('-> read here' if a in use else '-> unknown successor')
        break
    nxt = set()
    if a in pops_of:                       # saved copy restored at the pop
        for q in pops_of[a]:
            nxt |= edges[q]
    if a not in dfs:
        nxt |= edges[a]
    for b in nxt:
        if b not in prev:
            prev[b] = a; dq.append(b)
