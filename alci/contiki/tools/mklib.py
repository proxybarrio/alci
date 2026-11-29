#!/usr/bin/env python3
"""mklib.py LIB PRG...: put the desktop's programs (tools/mkmod.py) in one
file, read by loader-elks.c: one file per text grid on the disks takes one
inode and one directory lookup instead of one per program.
File: "CL", number of programs; per program its name (14 bytes, NUL
padded) and the offset of its module in the file; the modules."""
import os, struct, sys
out, prgs = sys.argv[1], sorted(sys.argv[2:])
head = 4 + 16 * len(prgs)
index, body = b'', b''
for p in prgs:
    name = os.path.basename(p).encode()
    assert len(name) <= 14, name
    index += struct.pack('<14sH', name, head + len(body))
    body += open(p, 'rb').read()
assert head + len(body) < 65536
open(out, 'wb').write(struct.pack('<2sH', b'CL', len(prgs)) + index + body)
print('%s: %d programs, %d bytes' % (out, len(prgs), head + len(body)))
