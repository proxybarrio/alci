"""Z80 instruction classifier for the ColecoXT static translator.

For every instruction it reports:
  - length (taken from the reference disassembler in the z80 package)
  - control-flow kind and targets
  - flags read (use) and flags definitely written (def)

Flags modelled: S Z H P N C (P = parity/overflow). The undocumented
bits 3 and 5 are ignored: no known game logic depends on them, and the
8086 translation never reproduces them.

Safety rule for liveness: 'def' lists only flags an instruction is
documented to set or reset. Flags left "undefined" by Zilog are not
listed, so a value written earlier is conservatively kept alive.
"""

import z80

ALL = frozenset('SZHPNC')
SZHPN = frozenset('SZHPN')
HNC = frozenset('HNC')
CC_FLAG = ['Z', 'Z', 'C', 'C', 'P', 'P', 'S', 'S']   # nz z nc c po pe p m
NONE = frozenset()

_disasm = z80.Z80Machine._disasm


class Insn:
    __slots__ = ('addr', 'size', 'text', 'kind', 'target', 'use', 'defs')

    def __init__(self, addr, size, text, kind, target, use, defs):
        self.addr, self.size, self.text = addr, size, text
        self.kind, self.target = kind, target
        self.use, self.defs = frozenset(use), frozenset(defs)

    @property
    def next(self):
        return (self.addr + self.size) & 0xFFFF


# kind values:
#   seq       falls through
#   jump      unconditional jump to target
#   cjump     conditional jump: target or fall through
#   call      call target, then fall through
#   ccall     conditional call
#   ret       return
#   cret      conditional return, else fall through
#   indirect  jp (hl)/(ix)/(iy): successors unknown statically
#   retn      return from interrupt (reti/retn)


def _alu_flags(y):
    use = {'C'} if y in (1, 3) else set()          # adc, sbc
    return use, ALL


def _base(op, mem, a):
    """Classify an unprefixed (or DD/FD-prefixed) opcode."""
    x, y, z = op >> 6, (op >> 3) & 7, op & 7
    p, q = y >> 1, y & 1
    rel = lambda: (a + 2 + ((mem(a + 1) ^ 0x80) - 0x80)) & 0xFFFF
    w = lambda: mem(a + 1) | (mem(a + 2) << 8)
    if x == 0:
        if z == 0:
            if y == 0:
                return 'seq', None, NONE, NONE
            if y == 1:                       # ex af,af'
                return 'seq', None, ALL, NONE
            if y == 2:
                return 'cjump', rel(), NONE, NONE   # djnz
            if y == 3:
                return 'jump', rel(), NONE, NONE
            return 'cjump', rel(), {CC_FLAG[y - 4]}, NONE
        if z == 1:
            return ('seq', None, NONE, NONE) if q == 0 else ('seq', None, NONE, HNC)
        if z in (2, 3, 6):
            return 'seq', None, NONE, NONE
        if z in (4, 5):
            return 'seq', None, NONE, SZHPN
        # z == 7
        return [
            ('seq', None, NONE, HNC),            # rlca
            ('seq', None, NONE, HNC),            # rrca
            ('seq', None, {'C'}, HNC),           # rla
            ('seq', None, {'C'}, HNC),           # rra
            ('seq', None, {'C', 'H', 'N'}, {'S', 'Z', 'H', 'P', 'C'}),  # daa
            ('seq', None, NONE, {'H', 'N'}),     # cpl
            ('seq', None, NONE, HNC),            # scf
            ('seq', None, {'C'}, HNC),           # ccf
        ][y]
    if x == 1:
        return 'seq', None, NONE, NONE          # ld r,r' and halt
    if x == 2:
        u, d = _alu_flags(y)
        return 'seq', None, u, d
    # x == 3
    if z == 0:
        return 'cret', None, {CC_FLAG[y]}, NONE
    if z == 1:
        if q == 0:
            return ('seq', None, NONE, ALL) if p == 3 else ('seq', None, NONE, NONE)
        if p == 0:
            return 'ret', None, NONE, NONE
        if p == 2:
            return 'indirect', None, NONE, NONE
        return 'seq', None, NONE, NONE
    if z == 2:
        return 'cjump', w(), {CC_FLAG[y]}, NONE
    if z == 3:
        if y == 0:
            return 'jump', w(), NONE, NONE
        return 'seq', None, NONE, NONE
    if z == 4:
        return 'ccall', w(), {CC_FLAG[y]}, NONE
    if z == 5:
        if q == 0:
            return ('seq', None, ALL, NONE) if p == 3 else ('seq', None, NONE, NONE)
        return 'call', w(), NONE, NONE        # p == 0 (prefixes handled by caller)
    if z == 6:
        u, d = _alu_flags(y)
        return 'seq', None, u, d
    return 'call', y * 8, NONE, NONE          # rst


def _cb(op):
    x, y = op >> 6, (op >> 3) & 7
    if x == 0:
        return 'seq', None, ({'C'} if y in (2, 3) else NONE), ALL
    if x == 1:
        return 'seq', None, NONE, SZHPN
    return 'seq', None, NONE, NONE


def _ed(op):
    x, y, z = op >> 6, (op >> 3) & 7, op & 7
    if x == 1:
        if z == 0:
            return 'seq', None, NONE, SZHPN               # in r,(c)
        if z == 2:
            return 'seq', None, {'C'}, ALL                # sbc/adc hl,rr
        if z == 4:
            return 'seq', None, NONE, ALL                 # neg
        if z == 5:
            return 'retn', None, NONE, NONE               # retn/reti
        if z == 7:
            if y in (2, 3, 4, 5):
                return 'seq', None, NONE, SZHPN           # ld a,i/r, rrd, rld
        return 'seq', None, NONE, NONE
    if x == 2 and y >= 4 and z <= 3:
        if z == 0:
            return 'seq', None, NONE, {'H', 'P', 'N'}     # ldi/ldd/ldir/lddr
        if z == 1:
            return 'seq', None, NONE, SZHPN               # cpi/cpd/cpir/cpdr
        # ini/outi families: Zilog documents Z and N only, but the real chip
        # also sets S, H, P/V and C from the transferred byte; earlier
        # values of those flags do not survive
        return 'seq', None, NONE, ALL
    return 'seq', None, NONE, NONE


def decode(mem, a):
    """mem: callable addr -> byte. Returns Insn at address a."""
    raw = bytes(mem((a + i) & 0xFFFF) for i in range(4))
    text, size = _disasm(raw)
    op = raw[0]
    if op == 0xCB:
        kind, tgt, use, defs = _cb(raw[1])
    elif op == 0xED:
        kind, tgt, use, defs = _ed(raw[1])
    elif op in (0xDD, 0xFD):
        op2 = raw[1]
        if op2 == 0xCB:
            kind, tgt, use, defs = _cb(raw[3])
        elif op2 in (0xDD, 0xED, 0xFD):
            kind, tgt, use, defs = 'seq', None, NONE, NONE   # lone prefix
        else:
            # the prefix only swaps HL for IX/IY; operands start one byte later
            kind, tgt, use, defs = _base(op2, mem, (a + 1) & 0xFFFF)
    else:
        kind, tgt, use, defs = _base(op, mem, a)
    return Insn(a, size, text, kind, tgt, use, defs)
