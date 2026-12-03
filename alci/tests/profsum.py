#!/usr/bin/env python3
"""profsum.py: the exact cycle profile of 86Box's 8088 (86box-prof.patch)
summed by function.

usage: profsum.py <dump> [--per N] [--top N] [--kernel system.map NEARCS FARCS]
                  [--seg CS name symfile]...

The dump (automation: `prof clear`, `prof start`, ..., `prof stop`,
`prof dump <file>`) holds, for every physical address an instruction
started at, the CS it ran under, the cycles it took and how many times it
ran (records of four little-endian 32-bit words). The calls of a function
are the runs of its first instruction. Each CS given is named by a symbol file: lines
"<hex offset> <name>" (e.g. from `ia16-elf-nm` of a program, offsets of its
text segment); the kernel by its system.map, text at 0x10000 + IP under
NEARCS and far text at 0x20000 + IP under FARCS. CS 0 is the time the CPU
was halted (idle). --per N divides the times by N (keys typed, seconds).
"""
import bisect, collections, struct, sys

HZ = 4772727                            # the PC/XT's 8088


def load_syms(path):
    s = []
    for l in open(path):
        p = l.split()
        if len(p) >= 2:
            try:
                s.append((int(p[0], 16), p[-1]))
            except ValueError:
                pass
    s.sort()
    return s, [a for a, _ in s]


def main():
    a = sys.argv[1:]
    dump, per, top, segs, kern = a[0], 1.0, 40, {}, None
    i = 1
    while i < len(a):
        if a[i] == '--per':
            per = float(a[i + 1]); i += 2
        elif a[i] == '--top':
            top = int(a[i + 1]); i += 2
        elif a[i] == '--seg':
            segs[int(a[i + 1], 16)] = (a[i + 2], load_syms(a[i + 3])); i += 4
        elif a[i] == '--kernel':
            ks = []
            for l in open(a[i + 1]):
                p = l.split()
                if len(p) == 3 and p[1] in 'tTW':
                    ks.append((int(p[0], 16), p[2]))
            ks.sort()
            kern = (int(a[i + 2], 16), int(a[i + 3], 16), ks, [x for x, _ in ks]); i += 4
        else:
            sys.exit(__doc__)
    d = open(dump, 'rb').read()
    c = collections.Counter()
    calls = collections.Counter()
    for o in range(0, len(d), 16):
        addr, cs, cy, n = struct.unpack('<IIII', d[o:o + 16])
        entry = False
        ip = (addr - cs * 16) & 0xffff
        if cs == 0:
            name = '(halted)'
        elif kern and cs in (kern[0], kern[1]):
            x = (0x10000 if cs == kern[0] else 0x20000) + ip
            j = bisect.bisect_right(kern[3], x) - 1
            name = 'kernel:' + kern[2][j][1]
            entry = kern[3][j] == x
        elif cs in segs:
            tag, (s, keys) = segs[cs]
            j = bisect.bisect_right(keys, ip) - 1
            name = tag + ':' + (s[j][1] if j >= 0 else '?')
            entry = j >= 0 and keys[j] == ip
        elif cs >= 0xf000:
            name = 'BIOS'
        else:
            name = 'CS %04x' % cs
        c[name] += cy
        if entry:
            calls[name] += n
    busy = sum(v for k, v in c.items() if k not in ('(halted)', 'kernel:idle_halt'))
    ms = lambda v: v * 1000.0 / HZ / per
    print('busy %.1f ms, halted %.1f ms (per unit)' % (ms(busy), ms(c['(halted)'])))
    groups = collections.Counter()
    for k, v in c.items():
        if k not in ('(halted)', 'kernel:idle_halt'):
            groups[k.split(':')[0]] += v
    for k, v in groups.most_common():
        print('  %-12s %8.2f ms' % (k, ms(v)))
    for k, v in c.most_common(top + 2):
        if k in ('(halted)', 'kernel:idle_halt'):
            continue
        print('%8.2f ms %5.1f%% %7.1f calls  %s' % (ms(v), v * 100.0 / busy, calls[k] / per, k))


main()
