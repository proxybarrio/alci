"""Decode Z80 instructions into Prolog terms for the translator.

Operand terms:
  r(a) r(b) r(c) r(d) r(e) r(h) r(l)   8-bit registers
  m(hl) m(bc) m(de)                    byte at the address in the pair
  mi(N)                                byte at absolute address N
  imm(N)                               8-bit constant
  rp(bc) rp(de) rp(hl) rp(sp) rp(af)   register pairs
  imm16(N) mw(N)                       16-bit constant, word at address N
Index registers (IX/IY) are reported as unsupported for now.
"""

R8 = ['b', 'c', 'd', 'e', 'h', 'l', None, 'a']
RP = ['bc', 'de', 'hl', 'sp']
RP2 = ['bc', 'de', 'hl', 'af']
CC = ['nz', 'z', 'nc', 'c', 'po', 'pe', 'p', 'm']
ALU = ['add', 'adc', 'sub', 'sbc', 'and', 'xor', 'or', 'cp']
ROT = ['rlc', 'rrc', 'rl', 'rr', 'sla', 'sra', 'sll', 'srl']


def r8(i):
    return 'm(hl)' if i == 6 else 'r(%s)' % R8[i]


def decode(mem, a):
    """Return (size, term string)."""
    b = [mem((a + k) & 0xFFFF) for k in range(4)]
    w = lambda k: b[k] | (b[k + 1] << 8)
    rel = lambda: (a + 2 + ((b[1] ^ 0x80) - 0x80)) & 0xFFFF
    op = b[0]
    x, y, z = op >> 6, (op >> 3) & 7, op & 7
    p, q = y >> 1, y & 1

    if op == 0xCB:
        o = b[1]
        cx, cy, cz = o >> 6, (o >> 3) & 7, o & 7
        if cx == 0:
            return 2, 'cb(%s,%s)' % (ROT[cy], r8(cz))
        return 2, '%s(%d,%s)' % (['', 'bit', 'res', 'set'][cx], cy, r8(cz))

    if op == 0xED:
        o = b[1]
        ex, ey, ez = o >> 6, (o >> 3) & 7, o & 7
        ep, eq = ey >> 1, ey & 1
        if ex == 1:
            if ez == 0:
                return 2, 'in_c(%s)' % ('f' if ey == 6 else 'r(%s)' % R8[ey])
            if ez == 1:
                return 2, 'out_c(%s)' % ('zero' if ey == 6 else 'r(%s)' % R8[ey])
            if ez == 2:
                return 2, '%s(rp(%s))' % ('sbchl' if eq == 0 else 'adchl', RP[ep])
            if ez == 3:
                if eq == 0:
                    return 4, 'ld(mw(%d),rp(%s))' % (w(2), RP[ep])
                return 4, 'ld(rp(%s),mw(%d))' % (RP[ep], w(2))
            if ez == 4:
                return 2, 'neg'
            if ez == 5:
                return 2, 'retn'
            if ez == 6:
                return 2, 'im'
            return 2, ['ld_i_a', 'ld_r_a', 'ld_a_i', 'ld_a_r', 'rrd', 'rld', 'nop', 'nop'][ey]
        if ex == 2 and ey >= 4 and ez <= 3:
            name = [['ldi', 'cpi', 'ini', 'outi'], ['ldd', 'cpd', 'ind', 'outd'],
                    ['ldir', 'cpir', 'inir', 'otir'], ['lddr', 'cpdr', 'indr', 'otdr']][ey - 4][ez]
            return 2, 'block(%s)' % name
        return 2, 'nop'

    if op in (0xDD, 0xFD):
        return index_decode(mem, a, 'ix' if op == 0xDD else 'iy')

    if x == 0:
        if z == 0:
            if y == 0:
                return 1, 'nop'
            if y == 1:
                return 1, 'ex_af'
            if y == 2:
                return 2, 'djnz(%d)' % rel()
            if y == 3:
                return 2, 'jp(%d)' % rel()
            return 2, 'jpc(%s,%d)' % (CC[y - 4], rel())
        if z == 1:
            if q == 0:
                return 3, 'ld(rp(%s),imm16(%d))' % (RP[p], w(1))
            return 1, 'addhl(rp(%s))' % RP[p]
        if z == 2:
            if q == 0:
                return [(1, 'ld(m(bc),r(a))'), (1, 'ld(m(de),r(a))'),
                        (3, 'ld(mw(%d),rp(hl))' % w(1)), (3, 'ld(mi(%d),r(a))' % w(1))][p]
            return [(1, 'ld(r(a),m(bc))'), (1, 'ld(r(a),m(de))'),
                    (3, 'ld(rp(hl),mw(%d))' % w(1)), (3, 'ld(r(a),mi(%d))' % w(1))][p]
        if z == 3:
            return 1, '%s(rp(%s))' % ('inc16' if q == 0 else 'dec16', RP[p])
        if z == 4:
            return 1, 'inc(%s)' % r8(y)
        if z == 5:
            return 1, 'dec(%s)' % r8(y)
        if z == 6:
            return 2, 'ld(%s,imm(%d))' % (r8(y), b[1])
        return 1, ['rot(rlca)', 'rot(rrca)', 'rot(rla)', 'rot(rra)',
                   'daa', 'cpl', 'scf', 'ccf'][y]
    if x == 1:
        if op == 0x76:
            return 1, 'halt'
        return 1, 'ld(%s,%s)' % (r8(y), r8(z))
    if x == 2:
        return 1, 'alu(%s,%s)' % (ALU[y], r8(z))
    # x == 3
    if z == 0:
        return 1, 'retc(%s)' % CC[y]
    if z == 1:
        if q == 0:
            return 1, 'pop(%s)' % RP2[p]
        return 1, ['ret', 'exx', 'jp_hl', 'ld(rp(sp),rp(hl))'][p]
    if z == 2:
        return 3, 'jpc(%s,%d)' % (CC[y], w(1))
    if z == 3:
        if y == 0:
            return 3, 'jp(%d)' % w(1)
        if y == 2:
            return 2, 'out_n(%d)' % b[1]
        if y == 3:
            return 2, 'in_n(%d)' % b[1]
        return 1, [None, None, None, None, 'ex_sp_hl', 'ex_de_hl', 'di', 'ei'][y]
    if z == 4:
        return 3, 'callc(%s,%d)' % (CC[y], w(1))
    if z == 5:
        if q == 0:
            return 1, 'push(%s)' % RP2[p]
        return 3, 'call(%d)' % w(1)
    if z == 6:
        return 2, 'alu(%s,imm(%d))' % (ALU[y], b[1])
    return 1, 'rst(%d)' % (y * 8)


def index_decode(mem, a, ix):
    """DD/FD prefix: HL becomes IX/IY, (HL) becomes (IX+d)."""
    b = [mem((a + k) & 0xFFFF) for k in range(5)]
    op = b[1]
    disp = (b[2] ^ 0x80) - 0x80
    mx = 'm(%s,%d)' % (ix, disp)
    x, y, z = op >> 6, (op >> 3) & 7, op & 7
    p, q = y >> 1, y & 1
    w = lambda k: b[k] | (b[k + 1] << 8)
    if op == 0xCB:
        o = b[3]
        cx, cy, cz = o >> 6, (o >> 3) & 7, o & 7
        if cz != 6 and cx != 1:
            return 4, 'unsupported(undocumented_index_cb)'
        if cx == 0:
            return 4, 'cb(%s,%s)' % (ROT[cy], mx)
        return 4, '%s(%d,%s)' % (['', 'bit', 'res', 'set'][cx], cy, mx)
    if op in (0xDD, 0xFD, 0xED):
        return 1, 'nop'                      # prefix ignored, next one applies
    if op == 0x21:
        return 4, 'ld(rp(%s),imm16(%d))' % (ix, w(2))
    if op == 0x22:
        return 4, 'ld(mw(%d),rp(%s))' % (w(2), ix)
    if op == 0x2A:
        return 4, 'ld(rp(%s),mw(%d))' % (ix, w(2))
    if op == 0x23:
        return 2, 'inc16(rp(%s))' % ix
    if op == 0x2B:
        return 2, 'dec16(rp(%s))' % ix
    if x == 0 and z == 1 and q == 1:
        rp = RP[p] if p != 2 else ix
        return 2, 'addix(%s,rp(%s))' % (ix, rp)
    if op == 0x34:
        return 3, 'inc(%s)' % mx
    if op == 0x35:
        return 3, 'dec(%s)' % mx
    if op == 0x36:
        return 4, 'ld(%s,imm(%d))' % (mx, b[3])
    if x == 1 and op != 0x76:
        if z == 6:
            return 3, 'ld(r(%s),%s)' % (R8[y], mx)
        if y == 6:
            return 3, 'ld(%s,r(%s))' % (mx, R8[z])
        return 2, 'unsupported(undocumented_index_reg)'
    if x == 2:
        if z == 6:
            return 3, 'alu(%s,%s)' % (ALU[y], mx)
        return 2, 'unsupported(undocumented_index_reg)'
    if op == 0xE1:
        return 2, 'pop(%s)' % ix
    if op == 0xE5:
        return 2, 'push(%s)' % ix
    if op == 0xE3:
        return 2, 'ex_sp_ix(%s)' % ix
    if op == 0xE9:
        return 2, 'jp_ix(%s)' % ix
    if op == 0xF9:
        return 2, 'ld(rp(sp),rp(%s))' % ix
    # any other opcode: the prefix has no effect except costing 4 T-states
    from_base = decode(lambda k: mem(k), (a + 1) & 0xFFFF)
    return 1 + from_base[0], from_base[1]
