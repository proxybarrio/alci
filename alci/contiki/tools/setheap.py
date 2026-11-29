#!/usr/bin/env python3
"""setheap.py PROGRAM MAX: give an ELKS a.out program the heap that is left
in its 64 KB data segment after data, bss and stack, at most MAX bytes.
The desktop keeps the data of the programs it loads in its heap
(loader-elks.c), and the screen types differ in data and bss."""
import struct, sys
p, most = sys.argv[1], int(sys.argv[2], 0)
b = bytearray(open(p, 'rb').read())
data, bss = struct.unpack_from('<II', b, 12)
heap, stack = struct.unpack_from('<HH', b, 24)
heap = min(most, 0xFFF0 - 0x100 - data - bss - stack) & ~15
struct.pack_into('<H', b, 24, heap)
open(p, 'wb').write(b)
print('%s: heap %d' % (p, heap))
