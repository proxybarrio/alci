#!/usr/bin/env python3
# usage: alci.py <hard disk image> <FAT floppy> <file on it, or -> <name> [ms to wait]
# Boots Alci on the 86Box XT (8088 4.77 MHz, CGA, 640 KB) from a hard disk
# image with the console on the screen (README.md), mounts the FAT floppy
# in B on /mnt, types `ctk -W /mnt/<file>` and times it as os8088.py does.
import sys, os, json
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from box import Box, crop_key
import seq

hd, fat, f, name = sys.argv[1:5]
waitto = int(sys.argv[5]) if len(sys.argv) > 5 else 60000
out = os.environ.get('OUT', '/tmp')
b = Box(None, fat, video='cga', hd=hd)
b.q('wait text 300000 # '); b.step(1000)
b.type('mount -t msdos /dev/fd1 /mnt\n', gap=30)
b.step(8000)
K = crop_key(top=0, bottom=190)         # the bar's clock left out
T = crop_key(top=30, bottom=185)        # the text area
b.type('ctk -W' + ('' if f == '-' else ' /mnt/' + f), gap=30)
b.step(300)
t0 = b.ms(); b.press(0x1c)
trace = []
while b.ms() - t0 < waitto:
    b.step(250); fr = b.frame(); trace.append((b.ms() - t0, T(fr), K(fr)))
res = {'text_ms': next(t for t, h, k in trace if h == trace[-1][1])}
b.save('%s/%s_open.png' % (out, name))
seq.run(b, K, res)
b.save('%s/%s_end.png' % (out, name))
print(name, json.dumps(res), flush=True)
b.close()
