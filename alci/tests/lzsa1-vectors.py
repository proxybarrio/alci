#!/usr/bin/env python3
# lzsa1-vectors.py <dir> [kernel]: test blocks for lzsa1-unit.c, each path of
# the decoder: one-byte and word runs, 16-bit match and literal lengths,
# 256 + n lengths, text, program code (from a kernel image if given), tiny
# blocks. Packs them with elks/tools/bin/lzsa (-f1 -r) into <name>.lz.
import os, random, subprocess, sys
out = sys.argv[1]; os.makedirs(out, exist_ok=True)
top = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..')
lzsa = os.path.join(top, 'elks', 'tools', 'bin', 'lzsa')
random.seed(7)
rnd = lambda n: bytes(random.getrandbits(8) for _ in range(n))
v = {
    'z0': bytes(16384),
    'w2': b'\x12\x34' * 8000,
    'rn': rnd(9000),
    'r3': rnd(300) + bytes(400) + rnd(260) + b'ab' * 200,
    'mx': b''.join(bytes([random.choice(b'abcd')]) * random.randint(1, 40)
                   for _ in range(800))[:16000],
    'tx': open(os.path.join(top, 'README.md'), 'rb').read()[:16000],
    'sm': b'x',
    's3': b'abcabcabcabc',
}
if len(sys.argv) > 2:
    k = open(sys.argv[2], 'rb').read()
    v['k1'], v['k2'] = k[1000:17384], k[40000:52000]
for n, d in v.items():
    raw = os.path.join(out, n + '.raw')
    open(raw, 'wb').write(d)
    subprocess.run([lzsa, '-f1', '-r', raw, os.path.join(out, n + '.lz')],
                   check=True, stdout=subprocess.DEVNULL)
