#!/usr/bin/env python3
# usage: profmap.py <prof.json> <cs>=<symbols> ...
# The samples of prof.py by function. <symbols>: a module's .prg.sym
# (MKMOD_SYMS=1 make lib/wp.prg), a link map of the desktop
# (-Wl,-Map=...: its .text from 0x10000) or the kernel's system.map; the
# segments as prof.py printed them (decimal).
import sys, re, json, bisect, collections

def syms(path):
    L = []
    for l in open(path):
        p = l.split()
        m = re.match(r'^\s+0x0*1([0-9a-f]{4})\s+([A-Za-z_]\w*)$', l)
        if m:                                       # a link map
            L.append((int(m.group(1), 16), m.group(2)))
        elif len(p) == 2 and re.match(r'^[0-9a-f]{4}$', p[0]):
            L.append((int(p[0], 16), p[1]))         # a .prg.sym
        elif len(p) >= 3 and p[1] in 'tT':
            L.append((int(p[0], 16) & 0xffff, p[2]))  # system.map
    return sorted(L)

s = json.load(open(sys.argv[1]))
maps = {}
for a in sys.argv[2:]:
    cs, path = a.split('=', 1)
    maps[int(cs)] = (path.split('/')[-1], syms(path))
c = collections.Counter()
for cs, ip in s:
    if cs in maps:
        name, L = maps[cs]
        i = bisect.bisect_right(L, (ip, '~')) - 1
        c[name + ':' + (L[i][1] if i >= 0 else '?')] += 1
    else:
        c['cs %04x' % cs] += 1
for k, v in c.most_common(30):
    print('%5.1f%% %s' % (100.0 * v / len(s), k))
