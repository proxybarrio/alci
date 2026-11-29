#!/usr/bin/env python3
"""mklib.py LIB FILE...: put the desktop's programs (tools/mkmod.py) and
icon files (icons/tools/mkgfx.py --bin) in one file, read by loader-elks.c:
one inode and one directory lookup instead of one per file.
File: "CB", number of entries (16 bits); per entry its name (16 bytes, NUL
padded) and the offset of its file (32 bits); the files."""
import os, struct, sys
out, prgs = sys.argv[1], sorted(sys.argv[2:])
head = 4 + 20 * len(prgs)
index, body = b'', b''
for p in prgs:
    name = os.path.basename(p).encode()
    assert len(name) <= 16, name
    index += struct.pack('<16sI', name, head + len(body))
    body += open(p, 'rb').read()
open(out, 'wb').write(struct.pack('<2sH', b'CB', len(prgs)) + index + body)
print('%s: %d files, %d bytes' % (out, len(prgs), head + len(body)))
