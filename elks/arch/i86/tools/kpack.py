#!/usr/bin/env python3
"""kpack.py <Image> (ALCI): packs the kernel part of a /linux image with
LZSA1, for setup.S to unpack at boot (CONFIG_KERNEL_LZSA).

The image is the 512-byte INITSEG sector, setup_sects sectors of setup, then
the a.out kernel (syssize paragraphs). The kernel is cut into blocks of 32 KB
of output, each packed alone (fs/lzsa1dec.S decodes within one segment) and
stored as one paragraph holding its packed length, then the packed bytes
padded to a paragraph. INITSEG byte 0x1f7 = 1 says the kernel is packed and
word 0x1f8 gives the packed size in paragraphs; syssize stays the unpacked
size. Setup moves the packed blocks below the top of memory (or below the
boot loader's stack, at the top of its 64 KB) and unpacks them to
DEF_SYSSEG, whose output then grows towards them: checked here for the
smallest memory given (-m, KB). Uses the lzsa compressor ($LZSA).
"""
import os, struct, subprocess, sys, tempfile

LZSA = os.environ.get('LZSA', 'lzsa')
BLOCK = 0x8000
DEF_SYSSEG = 0x1400
STACK_PARAS = 0x40          # left free below the top of memory (stack)
MARGIN = 64                 # writer may run this far past its check


def pack(data):
    with tempfile.TemporaryDirectory() as d:
        i, o, b = (os.path.join(d, n) for n in ('in', 'out', 'back'))
        open(i, 'wb').write(data)
        subprocess.run([LZSA, '-f1', '-r', '-c', i, o], check=True, capture_output=True)
        subprocess.run([LZSA, '-d', '-f1', '-r', o, b], check=True, capture_output=True)
        c = open(o, 'rb').read()
        if open(b, 'rb').read() != data:
            raise SystemExit('kpack: LZSA1 round trip failed')
        return c


def main():
    args = sys.argv[1:]
    memkb = 256
    if args[:1] == ['-m']:
        memkb = int(args[1]); args = args[2:]
    path = args[0]
    img = bytearray(open(path, 'rb').read())
    if img[0x1f7]:
        raise SystemExit('kpack: %s is packed already' % path)
    ss = img[0x1f1]
    syssize, = struct.unpack_from('<H', img, 0x1f4)
    head = img[:512 + ss * 512]
    kern = bytes(img[512 + ss * 512:])
    kern += bytes(syssize * 16 - len(kern))      # whole paragraphs
    out = bytearray()
    steps = []                                   # (packed offset, unpacked offset)
    for off in range(0, len(kern), BLOCK):
        c = pack(kern[off:off + BLOCK])
        steps.append((len(out), off))
        out += struct.pack('<H', len(c)) + bytes(14) + c
        out += bytes(-len(out) % 16)
    csize = len(out) // 16
    # in-place check: block k is read from src + its offset while the output
    # of block k (up to 32 KB past its start) must stay below it
    top = memkb * 64 - STACK_PARAS
    gap = (top - csize - DEF_SYSSEG) * 16
    for pin, pout in steps:
        if gap + pin < pout + BLOCK + MARGIN:
            raise SystemExit('kpack: no room to unpack in %d KB' % memkb)
    img = head + out
    img[0x1f7] = 1
    struct.pack_into('<H', img, 0x1f8, csize)
    open(path, 'wb').write(img)
    print('kpack: kernel %d -> %d bytes' % (len(kern), len(out)), file=sys.stderr)


main()
