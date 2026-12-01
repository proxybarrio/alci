#!/usr/bin/env python3
"""Kernel memory, static part: section sizes per area and per object.

Reads the linker map to know which objects are linked, then the section
sizes of those objects (ia16-elf-size), since the map shows read-only
data as zero. Common symbols are taken from the map.
Usage (from the top of the tree): alci/scripts/kmap.py [N largest]"""
import re, sys, os, subprocess, collections
TOP = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
K = os.path.join(TOP, 'elks')
SIZE = os.path.join(TOP, 'cross/bin/ia16-elf-size')
MAP = os.path.join(K, 'arch/i86/boot/system-full.map')
top = int(sys.argv[1]) if len(sys.argv) > 1 else 25
txt = open(MAP).read()
linked = set()
for m in re.finditer(r'^ \.text\S*\s+0x[0-9a-f]+\s+0x[0-9a-f]+\s+(\S+)$|^ \.text\S*\n\s+0x[0-9a-f]+\s+0x[0-9a-f]+\s+(\S+)$', txt, re.M):
    linked.add(m.group(1) or m.group(2))
for m in re.finditer(r'^ \.\S+\s+0x[0-9a-f]+\s+0x[0-9a-f]+\s+(\S+)$|^ \.\S+\n\s+0x[0-9a-f]+\s+0x[0-9a-f]+\s+(\S+)$', txt, re.M):
    linked.add(m.group(1) or m.group(2))
linked = {f for f in linked if 'libgcc' not in f}
common = collections.Counter()
sec = txt.split('Allocating common symbols', 1)[1].split('\n\n', 2)[1]
for m in re.finditer(r'^(\S+)\s+0x([0-9a-f]+)\s+(\S+)$', sec, re.M):
    common[m.group(3)] += int(m.group(2), 16)
def kind(s):
    if s == '.text': return 'near'
    if s.startswith('.fartext.init'): return 'init'
    if s.startswith('.fartext'): return 'far'
    if s == '.bss': return 'bss'
    if s == '.data' or s.startswith('.rodata') or s == '.nildata': return 'data'
    return None
objs = collections.defaultdict(collections.Counter)
archives = {}
for f in linked:
    m = re.match(r'(.*\.a)\((.*)\)$', f)
    if m: archives.setdefault(m.group(1), set()).add(m.group(2))
    else: archives.setdefault(f, None)
for a, members in archives.items():
    out = subprocess.run([SIZE, '-A', a], cwd=K, capture_output=True, text=True).stdout
    for block in out.split('\n\n'):
        lines = [l for l in block.split('\n') if l.strip()]
        if not lines: continue
        h = re.match(r'(\S+)\s+(\(ex .*\))?:', lines[0])
        if not h: continue
        mem = h.group(1)
        if members is not None and mem not in members: continue
        name = (a[:-2] + '/' + mem) if members is not None else a
        for l in lines[2:]:
            p = l.split()
            if len(p) >= 2 and p[1].isdigit():
                k = kind(p[0])
                if k: objs[name][k] += int(p[1])
for f, n in common.items():
    m = re.match(r'(.*\.a)\((.*)\)$', f)
    objs[(m.group(1)[:-2] + '/' + m.group(2)) if m else f]['bss'] += n
cols = ('near', 'far', 'init', 'data', 'bss')
def area(o):
    p = o.split('/')
    if p[0] == 'arch': return '/'.join(p[:4]) if p[2] == 'drivers' else '/'.join(p[:3])
    if p[0] == 'fs' and len(p) > 2 and p[1] in ('minix', 'msdos', 'romfs'): return 'fs/' + p[1]
    return p[0]
areas = collections.defaultdict(collections.Counter)
tot = collections.Counter()
for o, c in objs.items():
    areas[area(o)].update(c); tot.update(c)
def row(n, c):
    return '| %s | %s | %d |' % (n, ' | '.join(str(c[k]) for k in cols), sum(c[k] for k in cols if k != 'init'))
hdr = '| %s | near code | far code | far code freed after boot | data | bss | resident |\n|---|---|---|---|---|---|---|'
print(hdr % 'Area')
for a, c in sorted(areas.items(), key=lambda x: -sum(v for k, v in x[1].items() if k != 'init')):
    print(row(a, c))
print(row('**total**', tot))
print('\nLargest objects\n\n' + hdr % 'Object')
for o, c in sorted(objs.items(), key=lambda x: -sum(v for k, v in x[1].items() if k != 'init'))[:top]:
    print(row(o, c))
