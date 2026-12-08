#!/usr/bin/env python3
# usage: os8088.py <system floppy> <document floppy> <name> [ms to wait]
# Boots os8088 on the 86Box XT (8088 4.77 MHz, CGA, 640 KB) with a system
# floppy whose \AUTOSTRT holds a link to a document on B: (README.md), so
# Word starts with it. Prints when the text was on the screen and the
# answer to the keys of seq.py, measured on the screen (box.py).
import sys, os, json
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from box import Box, crop_key
import seq

sysimg, data, name = sys.argv[1:4]
waitto = int(sys.argv[4]) if len(sys.argv) > 4 else 240000
out = os.environ.get('OUT', '/tmp')
b = Box(sysimg, data, video='cga')
K = crop_key(top=12)                    # the menu bar's clock left out
T = crop_key(top=100, bottom=185)       # the text area
b.step(40000)
# The serial mouse moved once: with no pointer, os8088 takes the keypad's
# arrows for its keyboard mouse (its SPEC.md 9.6) and Word never sees them.
for i in range(6):
    b.step(5000); b.q('mouse 3 2 0'); b.step(200); b.q('mouse -3 -2 0'); b.step(200)
trace = []
n = 0
while b.ms() < waitto:
    b.step(250); n += 1
    if n % 40 == 0:                     # and again, so no screen saver starts
        b.q('mouse 1 0 0'); b.step(100); b.q('mouse -1 0 0'); b.step(100)
    fr = b.frame(); trace.append((b.ms(), T(fr), K(fr)))
res = {'text_ms': next(t for t, h, k in trace if h == trace[-1][1])}
b.save('%s/%s_open.png' % (out, name))
seq.run(b, K, res)
b.save('%s/%s_end.png' % (out, name))
print(name, json.dumps(res), flush=True)
b.close()
