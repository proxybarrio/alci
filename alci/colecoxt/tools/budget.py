"""How many Z80 instructions fit in one 8086 code segment, from a build
that did not fit: the translated code is z80_entry .. rt_vdp_ctrl_w in
game.map, the rest is the runtime and the interpreter. Leaves room for the
PC side (pc.asm) too. Prints the number for export_pl.py --max-insns.

usage: budget.py BUILD_DIR [PREVIOUS_BUDGET]"""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from mktable import read_map  # noqa: E402

PC_EXTRA = 0x0C00        # pc.asm and some margin


def main():
    b = sys.argv[1]
    syms = read_map(os.path.join(b, 'game.map'))
    total = os.path.getsize(os.path.join(b, 'game.bin'))
    code = syms['rt_vdp_ctrl_w'] - syms['z80_entry']
    rest = total - code
    n = sum(1 for line in open(os.path.join(b, 'game.pl')) if line.startswith('insn('))
    if len(sys.argv) > 2:
        n = min(n, int(sys.argv[2]))
    room = 0xFFF0 - PC_EXTRA - rest
    print(max(1000, int(n * room / max(code, 1) * 0.95)))


if __name__ == '__main__':
    main()
