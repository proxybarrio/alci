#!/usr/bin/env python3
# usage: prof.py <hard disk image> <FAT floppy> <file> <keys> <ms a key> [keys before]
# A profile of Alci Write from outside: boots as alci.py does, opens the
# file, presses the keys before (8 s each, not sampled), then each key,
# and for <ms a key> of emulated time reads CS:IP every 2 ms (86Box's
# `regs`). Writes the samples to $OUT/prof.json and prints the code
# segments seen most; profmap.py names the functions. Keys: d u PgDn PgUp,
# n down, e End, E Enter, B Backspace, a the letter a.
import sys, os, json, collections
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from box import Box

hd, fat, f, keys, ms = sys.argv[1:6]
pre = sys.argv[6] if len(sys.argv) > 6 else ''
out = os.environ.get('OUT', '/tmp')
codes = {'d': 0x51, 'u': 0x49, 'n': 0x50, 'e': 0x4f, 'E': 0x1c, 'B': 0x0e, 'a': 0x1e, 'h': 0x47}
b = Box(None, fat, video='cga', hd=hd)
b.q('wait text 300000 # '); b.step(1000)
b.type('mount -t msdos /dev/fd1 /mnt\n', gap=30); b.step(8000)
b.type('ctk -W /mnt/' + f + '\n', gap=30)
b.step(45000)
for k in pre:
    b.press(codes[k], hold=20); b.step(8000)
samples = []
for k in keys:
    b.press(codes[k], hold=20)
    t0 = b.ms()
    while b.ms() - t0 < int(ms):
        b.step(2)
        r = b.q('regs'); samples.append((r['cs'], r['eip'] & 0xffff))
json.dump(samples, open(os.path.join(out, 'prof.json'), 'w'))
print(collections.Counter(cs for cs, ip in samples).most_common(6))
b.close()
