"""Build table.bin, the 64 KB address table the runtime finds in ES:
the word at 2*addr (mod 64 KB) is the 8086 offset of the translated code
for Z80 address addr, or rt_bad (the interpreter) where there is none.
Inputs: game.tbl (address, label) from the translator and game.map from NASM."""
import struct
import sys


def read_map(path):
    syms, on = {}, False
    for line in open(path):
        if line.startswith('Real'):
            on = True
            continue
        p = line.split()
        if on and len(p) == 3:
            syms[p[2]] = int(p[0], 16)
    return syms


def main():
    b = sys.argv[1]
    import os
    size = os.path.getsize(b + '/game.bin')
    if size > 0x10000:
        sys.exit('game.bin is %d bytes: the code does not fit one 8086 segment' % size)
    syms = read_map(b + '/game.map')
    tab = [syms['rt_bad']] * 0x8000
    for line in open(b + '/game.tbl'):
        addr, lbl = line.split()
        tab[int(addr) & 0x7FFF] = syms[lbl]
    with open(b + '/table.bin', 'wb') as f:
        f.write(struct.pack('<32768H', *tab))


if __name__ == '__main__':
    main()
