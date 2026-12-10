"""Generate interp.asm: the Z80 interpreter of the ColecoXT runtime (8086).

The translated program falls back to this interpreter when it reaches an
address with no translated code: code copied into RAM, self-modifying code,
paths never seen in the reference run. The interpreter keeps the Z80 state
exactly where the translated code keeps it, so control can pass both ways:

  A=AL BC=CX DE=DX HL=BX IX=DI IY=[rt_iy] SP=SP (canonical RAM copy)
  rt_ipc   Z80 PC
  rt_iflg  Z80 flags as an 8086 FLAGS word (S Z H C in place)
  rt_pk    where P/V is: 0 = PF (parity), 1 = OF (overflow)
  rt_nf    the N flag (for DAA and PUSH AF)

Before every instruction the interpreter looks the PC up in the address
table: if there is translated code there it jumps to it. RAM addresses are
always interpreted. Memory writes outside RAM are ignored, as on the console.

One handler per opcode, generated here; the output is plain NASM.
"""

import sys

R8 = {0: 'ch', 1: 'cl', 2: 'dh', 3: 'dl', 4: 'bh', 5: 'bl', 7: 'al'}
LF = ['push word [cs:rt_iflg]', 'popf']          # Z80 flags -> FLAGS
SF = ['pushf', 'pop word [cs:rt_iflg]']          # FLAGS -> Z80 flags
NEXT = ['jmp int_next']


def zpush(reg):
    """Z80 PUSH: the Z80 stack is reached through rt_zsp (the interpreter runs
    on a private 8086 stack, so nothing it does writes below the Z80 SP)"""
    return ['mov si, [cs:rt_zsp]', 'lea si, [si-2]', 'mov [cs:rt_zsp], si', 'mov [si], %s' % reg]


def zpop(reg):
    return ['mov si, [cs:rt_zsp]', 'mov %s, [si]' % reg, 'lea si, [si+2]', 'mov [cs:rt_zsp], si']


def pk(k):
    return ['mov byte [cs:rt_pk], %d' % k]


def nf(n):
    return ['mov byte [cs:rt_nf], %d' % n]


def hl_get(mode, reg='si'):
    return {'hl': ['mov %s, bx' % reg], 'ix': ['mov %s, di' % reg],
            'iy': ['mov %s, [cs:rt_iy]' % reg]}[mode]


def hl_set(mode):
    return {'hl': ['mov bx, si'], 'ix': ['mov di, si'], 'iy': ['mov [cs:rt_iy], si']}[mode]


def idx_addr(mode):
    return ['call i_ixa' if mode == 'ix' else 'call i_iya']


def get8(r, mode):
    """value of register r (Z80 numbering) into AH; (HL)/(IX+d) need the address ready"""
    if r == 7:
        return ['mov ah, al']
    if r == 6:
        return ['mov si, bx', 'call i_rd'] if mode == 'hl' else ['mov si, [cs:iv_a]', 'call i_rd']
    if r in (4, 5) and mode != 'hl':
        off = 1 if r == 4 else 0
        if mode == 'ix':
            return ['mov [cs:iv_w], di', 'mov ah, [cs:iv_w+%d]' % off]
        return ['mov ah, [cs:rt_iy+%d]' % off]
    return ['mov ah, %s' % R8[r]]


def put8(r, mode):
    if r == 7:
        return ['mov al, ah']
    if r == 6:
        return ['mov si, bx', 'call i_wr'] if mode == 'hl' else ['mov si, [cs:iv_a]', 'call i_wr']
    if r in (4, 5) and mode != 'hl':
        off = 1 if r == 4 else 0
        if mode == 'ix':
            return ['mov [cs:iv_w], di', 'mov [cs:iv_w+%d], ah' % off, 'mov di, [cs:iv_w]']
        return ['mov [cs:rt_iy+%d], ah' % off]
    return ['mov %s, ah' % R8[r]]


def cond(cc, skip):
    """lines that jump to `skip` when condition cc (0..7) is false"""
    if cc in (4, 5):        # po, pe: parity or overflow, by where P is
        par_skip, ovf_skip = ('jpe', 'jo') if cc == 4 else ('jpo', 'jno')
        return ['cmp byte [cs:rt_pk], 0', 'jne .ovf'] + LF + \
               ['%s %s' % (par_skip, skip), 'jmp .take', '.ovf:'] + LF + \
               ['%s %s' % (ovf_skip, skip), '.take:']
    j = {0: 'jz', 1: 'jnz', 2: 'jc', 3: 'jnc', 6: 'js', 7: 'jns'}[cc]
    return LF + ['%s %s' % (j, skip)]


ALU = ['add', 'adc', 'sub', 'sbb', 'and', 'xor', 'or', 'cmp']


def alu(y):
    out = (LF if y in (1, 3) else []) + ['%s al, ah' % ALU[y]]
    if y == 4:
        out += ['lahf', 'or ah, 0x10', 'sahf']      # AND sets H
    elif y in (5, 6):
        out += ['lahf', 'and ah, 0xef', 'sahf']     # OR, XOR clear H
    return out + SF + pk(1 if y in (0, 1, 2, 3, 7) else 0) + nf(1 if y in (2, 3, 7) else 0)


def szp_keep_c(reg):
    """S Z P from reg, C kept, H=0, P in PF"""
    return ['mov bp, [cs:rt_iflg]', 'and bp, 1', 'test %s, %s' % (reg, reg), 'pushf', 'pop si',
            'and si, 0xF7EE', 'or si, bp', 'mov [cs:rt_iflg], si'] + pk(0)


def rp16(p, mode):
    return {0: 'cx', 1: 'dx', 2: None, 3: 'sp'}[p]


def main_op(op, mode):
    """handler lines for an unprefixed (mode hl) or DD/FD-prefixed opcode;
    None when the prefix does not change the instruction"""
    idx = mode != 'hl'
    x, y, z = op >> 6, (op >> 3) & 7, op & 7
    p, q = y >> 1, y & 1
    if op in (0xDD, 0xFD):
        return ['jmp i_pre_%s' % ('ix' if op == 0xDD else 'iy')]
    if op == 0xED:
        return ['call i_fetch', 'mov [cs:iv_op], ah', 'mov bp, [cs:iv_op]', 'shl bp, 1',
                'jmp [cs:i_tab_ed+bp]'] if not idx else None
    if op == 0xCB:
        if idx:
            return idx_addr(mode) + ['mov byte [cs:iv_x], 1', 'call i_fetch', 'jmp i_cbdo']
        return ['mov byte [cs:iv_x], 0', 'call i_fetch', 'jmp i_cbdo']
    if x == 1:
        if op == 0x76:
            if idx:
                return None
            return ['jmp int_halt']
        d, s = y, z
        if idx:
            if d == 6 or s == 6:
                md = ms = 'hl'
                pre = idx_addr(mode)
                if d == 6:
                    md = mode
                if s == 6:
                    ms = mode
            elif d in (4, 5) or s in (4, 5):
                md = ms = mode
                pre = []
            else:
                return None
        else:
            md = ms = 'hl'
            pre = []
        return pre + get8(s, ms) + put8(d, md) + NEXT
    if x == 2:
        if idx and z not in (4, 5, 6):
            return None
        pre = idx_addr(mode) if idx and z == 6 else []
        return pre + get8(z, mode) + alu(y) + NEXT
    if x == 0:
        if z == 0:
            if idx:
                return None
            if y == 0:
                return NEXT
            if y == 1:
                return ['xchg al, [cs:rt_alt_a]', 'mov ah, [cs:rt_iflg]', 'xchg ah, [cs:rt_alt_f]',
                        'mov [cs:rt_iflg], ah'] + NEXT
            if y == 2:
                return ['dec ch', 'jz .n', 'jmp i_jrel', '.n:', 'inc word [cs:rt_ipc]'] + NEXT
            if y == 3:
                return ['jmp i_jrel']
            return cond(y - 4, '.n') + ['jmp i_jrel', '.n:', 'inc word [cs:rt_ipc]'] + NEXT
        if z == 1:
            if idx and q == 0 and p != 2:
                return None
            if q == 0:
                if p == 2:
                    return ['call i_fetchw'] + hl_set(mode) + NEXT
                if p == 3:
                    return ['call i_fetchw', 'call i_ldsp'] + NEXT
                return ['call i_fetchw', 'mov %s, si' % rp16(p, mode)] + NEXT
            src = {0: ['mov [cs:iv_v2], cx'], 1: ['mov [cs:iv_v2], dx'], 2: ['mov [cs:iv_v2], si'],
                   3: ['mov bp, [cs:rt_zsp]', 'mov [cs:iv_v2], bp']}[p]
            return hl_get(mode) + ['mov [cs:iv_v], si'] + src + \
                ['mov ah, [cs:iv_v2]', 'add [cs:iv_v], ah', 'mov ah, [cs:iv_v2+1]', 'adc [cs:iv_v+1], ah',
                 'lahf', 'and ah, 0x11', 'and byte [cs:rt_iflg], 0xEE', 'or [cs:rt_iflg], ah',
                 'mov si, [cs:iv_v]'] + hl_set(mode) + nf(0) + NEXT
        if z == 2:
            if idx and p != 2:
                return None
            if q == 0:
                if p == 0:
                    return ['mov si, cx', 'mov ah, al', 'call i_wr'] + NEXT
                if p == 1:
                    return ['mov si, dx', 'mov ah, al', 'call i_wr'] + NEXT
                if p == 2:
                    return hl_get(mode, 'bp') + ['mov [cs:iv_v], bp', 'call i_fetchw', 'call i_wrw'] + NEXT
                return ['call i_fetchw', 'mov ah, al', 'call i_wr'] + NEXT
            if p == 0:
                return ['mov si, cx', 'call i_rd', 'mov al, ah'] + NEXT
            if p == 1:
                return ['mov si, dx', 'call i_rd', 'mov al, ah'] + NEXT
            if p == 2:
                return ['call i_fetchw', 'call i_rdw', 'mov si, [cs:iv_v]'] + hl_set(mode) + NEXT
            return ['call i_fetchw', 'call i_rd', 'mov al, ah'] + NEXT
        if z == 3:
            if idx and p != 2:
                return None
            ins = 'inc' if q == 0 else 'dec'
            if p == 2:
                if mode == 'iy':
                    return ['%s word [cs:rt_iy]' % ins] + NEXT
                return ['%s %s' % (ins, 'bx' if mode == 'hl' else 'di')] + NEXT
            if p == 3:
                return ['%s word [cs:rt_zsp]' % ins] + NEXT
            return ['%s %s' % (ins, rp16(p, mode))] + NEXT
        if z in (4, 5):
            if idx and y not in (4, 5, 6):
                return None
            pre = idx_addr(mode) if idx and y == 6 else []
            ins = 'inc' if z == 4 else 'dec'
            return pre + get8(y, mode) + LF + ['%s ah' % ins] + SF + pk(1) + nf(z - 4) + \
                put8(y, mode) + NEXT
        if z == 6:
            if idx and y not in (4, 5, 6):
                return None
            pre = idx_addr(mode) if idx and y == 6 else []
            return pre + ['call i_fetch'] + put8(y, mode) + NEXT
        if z == 7:
            if idx:
                return None
            if y < 4:
                ins = ['rol', 'ror', 'rcl', 'rcr'][y]
                return LF + ['%s al, 1' % ins, 'sbb bp, bp', 'and bp, 1',
                             'and word [cs:rt_iflg], 0xFFEE', 'or [cs:rt_iflg], bp'] + nf(0) + NEXT
            if y == 4:
                return ['cmp byte [cs:rt_nf], 0', 'jne .s'] + LF + ['daa'] + SF + ['jmp .e', '.s:'] + \
                    LF + ['das'] + SF + ['.e:'] + pk(0) + NEXT
            if y == 5:
                return ['not al', 'or byte [cs:rt_iflg], 0x10'] + nf(1) + NEXT
            if y == 6:
                return ['or byte [cs:rt_iflg], 1', 'and byte [cs:rt_iflg], 0xEF'] + nf(0) + NEXT
            return ['mov ah, [cs:rt_iflg]', 'xor byte [cs:rt_iflg], 1', 'and byte [cs:rt_iflg], 0xEF',
                    'test ah, 1', 'jz .z', 'or byte [cs:rt_iflg], 0x10', '.z:'] + nf(0) + NEXT
    # x == 3
    if z == 0:
        if idx:
            return None
        return cond(y, '.n') + zpop('bp') + ['mov [cs:rt_ipc], bp', '.n:'] + NEXT
    if z == 1:
        if q == 0:
            if idx and p != 2:
                return None
            if p == 2:
                return {'hl': zpop('bx'), 'ix': zpop('di'),
                        'iy': zpop('bp') + ['mov [cs:rt_iy], bp']}[mode] + NEXT
            if p == 3:
                return zpop('bp') + ['mov si, bp', 'mov [cs:iv_w], si', 'mov al, [cs:iv_w+1]', 'mov ah, [cs:iv_w]',
                        'mov [cs:rt_fraw], ah', 'sahf', 'pushf', 'pop si', 'and si, 0xF7FF',
                        'test ah, 4', 'jz .p', 'or si, 0x800', '.p:', 'mov [cs:rt_iflg], si'] + pk(1) + \
                    nf(0) + ['test ah, 2', 'jz .n'] + nf(1) + ['.n:'] + NEXT
            return zpop(rp16(p, mode)) + NEXT
        if idx and p in (0, 1):
            return None
        if p == 0:
            return zpop('bp') + ['mov [cs:rt_ipc], bp'] + NEXT
        if p == 1:
            return ['xchg cx, [cs:rt_alt_bc]', 'xchg dx, [cs:rt_alt_de]', 'xchg bx, [cs:rt_alt_hl]'] + NEXT
        if p == 2:
            return hl_get(mode) + ['mov [cs:rt_ipc], si'] + NEXT
        return hl_get(mode) + ['call i_ldsp'] + NEXT
    if z == 2:
        if idx:
            return None
        return ['call i_fetchw', 'mov [cs:iv_v2], si'] + cond(y, '.n') + \
            ['mov si, [cs:iv_v2]', 'mov [cs:rt_ipc], si', '.n:'] + NEXT
    if z == 3:
        if idx and y != 4:
            return None
        if y == 0:
            return ['call i_fetchw', 'mov [cs:rt_ipc], si'] + NEXT
        if y == 2:
            return ['call i_fetch', 'push cx', 'mov cl, ah', 'call rt_out_cl', 'pop cx'] + NEXT
        if y == 3:
            return ['call i_fetch', 'push cx', 'mov cl, ah', 'call rt_in_cl', 'pop cx'] + NEXT
        if y == 4:
            return {'hl': ['mov si, [cs:rt_zsp]', 'xchg bx, [si]'], 'ix': ['mov si, [cs:rt_zsp]', 'xchg di, [si]'],
                    'iy': ['mov si, [cs:rt_zsp]', 'mov bp, [cs:rt_iy]', 'xchg bp, [si]',
                           'mov [cs:rt_iy], bp']}[mode] + NEXT
        if y == 5:
            return ['xchg bx, dx'] + NEXT
        return ['mov byte [cs:rt_iff], %d' % (y - 6)] + NEXT
    if z == 4:
        if idx:
            return None
        return ['call i_fetchw', 'mov [cs:iv_v2], si'] + cond(y, '.n') + \
            ['mov bp, [cs:rt_ipc]'] + zpush('bp') + ['mov si, [cs:iv_v2]', 'mov [cs:rt_ipc], si', '.n:'] + NEXT
    if z == 5:
        if q == 0:
            if idx and p != 2:
                return None
            if p == 2:
                return {'hl': zpush('bx'), 'ix': zpush('di'),
                        'iy': ['mov bp, [cs:rt_iy]'] + zpush('bp')}[mode] + NEXT
            if p == 3:
                return ['mov si, [cs:rt_iflg]', 'mov [cs:iv_w], si', 'mov ah, [cs:iv_w]', 'and ah, 0xD1',
                        'cmp byte [cs:rt_pk], 0', 'jne .o', 'test si, 4', 'jmp .t', '.o:', 'test si, 0x800',
                        '.t:', 'jz .np', 'or ah, 4', '.np:', 'cmp byte [cs:rt_nf], 0', 'je .nn', 'or ah, 2',
                        '.nn:', 'mov [cs:iv_b], al', 'mov al, ah', 'mov ah, [cs:iv_b]'] + zpush('ax') + \
                    ['mov al, [cs:iv_b]'] + NEXT
            return zpush(rp16(p, mode)) + NEXT
        if idx:
            return None
        if p == 0:
            return ['call i_fetchw', 'mov [cs:iv_v2], si', 'mov bp, [cs:rt_ipc]'] + zpush('bp') + \
                ['mov si, [cs:iv_v2]', 'mov [cs:rt_ipc], si'] + NEXT
        return None     # prefixes handled above
    if z == 6:
        if idx:
            return None
        return ['call i_fetch'] + alu(y) + NEXT
    if idx:
        return None
    return ['mov bp, [cs:rt_ipc]'] + zpush('bp') + ['mov word [cs:rt_ipc], 0x%02x' % (y * 8)] + NEXT


def rot(y):
    ins = ['rol ah, 1', 'ror ah, 1', 'rcl ah, 1', 'rcr ah, 1', 'shl ah, 1', 'sar ah, 1',
           None, 'shr ah, 1'][y]
    body = ['stc', 'rcl ah, 1'] if y == 6 else [ins]     # SLL (undocumented): shift in a 1
    return (LF if y in (2, 3) else []) + body + \
        ['sbb bp, bp', 'and bp, 1', 'test ah, ah', 'pushf', 'pop si', 'and si, 0xF7EE',
         'or si, bp', 'mov [cs:rt_iflg], si'] + pk(0) + nf(0)


def cbxy(n):
    """CB operations, one handler per (x, y); the operand is already in AH
    (i_cbget) and goes back through i_cbput"""
    x, y = n >> 3, n & 7
    if x == 0:
        return rot(y) + ['call i_cbput'] + NEXT
    if x == 1:
        return ['mov bp, [cs:rt_iflg]', 'and bp, 1', 'test ah, 0x%02x' % (1 << y), 'pushf', 'pop si',
                'and si, 0xF7EE', 'or si, 0x10', 'or si, bp', 'mov [cs:rt_iflg], si'] + pk(0) + nf(0) + NEXT
    if x == 2:
        return ['and ah, 0x%02x' % (~(1 << y) & 0xFF), 'call i_cbput'] + NEXT
    return ['or ah, 0x%02x' % (1 << y), 'call i_cbput'] + NEXT


CB_CORE = r"""
; CB prefix: AH = opcode, iv_x = 1 when the operand is (IX/IY+d) at iv_a
i_cbdo:
    mov [cs:iv_op], ah
    call i_cbget
    mov bp, [cs:iv_op]
    shr bp, 1
    shr bp, 1
    and bp, 0x3E                ; (x, y) * 2
    jmp [cs:i_tab_cbxy+bp]
i_cbget:                        ; AH = the operand
    cmp byte [cs:iv_x], 0
    jne .m
    mov bp, [cs:iv_op]
    and bp, 7
    shl bp, 1
    jmp [cs:i_tab_get+bp]
.m: mov si, [cs:iv_a]
    jmp i_rd
i_cbput:                        ; AH back to the operand
    cmp byte [cs:iv_x], 0
    je .r
    mov si, [cs:iv_a]
    call i_wr
    mov bp, [cs:iv_op]
    and bp, 7
    cmp bp, 6
    je .d                       ; undocumented: the result also goes to a register
.r: mov bp, [cs:iv_op]
    and bp, 7
    shl bp, 1
    jmp [cs:i_tab_put+bp]
.d: ret
i_g0: mov ah, ch
      ret
i_g1: mov ah, cl
      ret
i_g2: mov ah, dh
      ret
i_g3: mov ah, dl
      ret
i_g4: mov ah, bh
      ret
i_g5: mov ah, bl
      ret
i_g6: mov si, bx
      jmp i_rd
i_g7: mov ah, al
      ret
i_p0: mov ch, ah
      ret
i_p1: mov cl, ah
      ret
i_p2: mov dh, ah
      ret
i_p3: mov dl, ah
      ret
i_p4: mov bh, ah
      ret
i_p5: mov bl, ah
      ret
i_p6: mov si, bx
      jmp i_wr
i_p7: mov al, ah
      ret
i_tab_get: dw i_g0, i_g1, i_g2, i_g3, i_g4, i_g5, i_g6, i_g7
i_tab_put: dw i_p0, i_p1, i_p2, i_p3, i_p4, i_p5, i_p6, i_p7
iv_x:      db 0
"""


def ed_op(op):
    x, y, z = op >> 6, (op >> 3) & 7, op & 7
    p, q = y >> 1, y & 1
    if x == 1:
        if z == 0:
            return ['mov [cs:iv_b], al', 'call rt_in_cl', 'mov ah, al', 'mov al, [cs:iv_b]'] + \
                szp_keep_c('ah') + nf(0) + (put8(y, 'hl') if y != 6 else []) + NEXT
        if z == 1:
            return (get8(y, 'hl') if y != 6 else ['mov ah, 0']) + \
                ['push ax', 'mov al, ah', 'call rt_out_cl', 'pop ax'] + NEXT
        if z == 2:
            ins = 'sbb' if q == 0 else 'adc'
            if p == 3:
                return ['mov bp, [cs:rt_zsp]', 'mov [cs:iv_v2], bp'] + LF + ['%s bx, [cs:iv_v2]' % ins] + SF + pk(1) + \
                    nf(1 - q) + NEXT
            return LF + ['%s bx, %s' % (ins, {0: 'cx', 1: 'dx', 2: 'bx'}[p])] + SF + pk(1) + nf(1 - q) + NEXT
        if z == 3:
            reg = {0: 'cx', 1: 'dx', 2: 'bx', 3: 'bp'}[p]
            if q == 0:
                return (['mov bp, [cs:rt_zsp]'] if p == 3 else []) + \
                    ['mov [cs:iv_v], %s' % reg, 'call i_fetchw', 'call i_wrw'] + NEXT
            if p == 3:
                return ['call i_fetchw', 'call i_rdw', 'mov si, [cs:iv_v]', 'call i_ldsp'] + NEXT
            return ['call i_fetchw', 'call i_rdw', 'mov %s, [cs:iv_v]' % reg] + NEXT
        if z == 4:
            return ['neg al'] + SF + pk(1) + nf(1) + NEXT
        if z == 5:
            return zpop('bp') + ['mov [cs:rt_ipc], bp'] + NEXT
        if z == 6:
            return NEXT
        if y == 0:
            return ['mov [cs:rt_i], al'] + NEXT
        if y == 2:
            return ['mov al, [cs:rt_i]'] + LF + ['call rt_iff_flags'] + SF + pk(1) + nf(0) + NEXT
        if y == 3:
            return LF + ['call rt_ld_a_r'] + SF + pk(1) + nf(0) + NEXT
        if y in (4, 5):
            if y == 5:      # RLD
                body = ['mov [cs:iv_b], al', 'and byte [cs:iv_b], 0x0F', 'push cx', 'mov cl, 4', 'mov ch, ah',
                        'shr ch, cl', 'shl ah, cl', 'or ah, [cs:iv_b]', 'and al, 0xF0', 'or al, ch', 'pop cx']
            else:           # RRD
                body = ['push cx', 'mov cl, 4', 'mov ch, ah', 'and ch, 0x0F', 'shr ah, cl',
                        'mov [cs:iv_b], al', 'shl byte [cs:iv_b], cl', 'or ah, [cs:iv_b]',
                        'and al, 0xF0', 'or al, ch', 'pop cx']
            return ['mov si, bx', 'call i_rd'] + body + ['mov si, bx', 'call i_wr'] + \
                szp_keep_c('al') + nf(0) + NEXT
        return NEXT
    if x == 2 and z <= 3 and y >= 4:
        dec = y & 1
        rep = y >= 6
        st = '-1' if dec else '+1'
        loop = ['.l:'] if rep else []
        if z == 0:          # LDI LDD LDIR LDDR
            body = ['mov si, bx', 'call i_rd', 'mov si, dx', 'call i_wr', 'lea bx, [bx%s]' % st,
                    'mov si, dx', 'lea dx, [si%s]' % st, 'dec cx']
            tail = ['jcxz .d', 'jmp .l', '.d:'] if rep else []
            return loop + body + tail + ['mov si, [cs:rt_iflg]', 'and si, 0xF7EF', 'jcxz .z', 'or si, 0x800',
                                         '.z:', 'mov [cs:rt_iflg], si'] + pk(1) + nf(0) + NEXT
        if z == 1:          # CPI CPD CPIR CPDR
            body = ['mov si, bx', 'call i_rd', 'lea bx, [bx%s]' % st, 'dec cx', 'cmp al, ah']
            tail = ['jz .d', 'jcxz .d', 'jmp .l', '.d:', 'cmp al, ah'] if rep else []
            return loop + body + tail + ['pushf', 'pop si', 'mov bp, [cs:rt_iflg]', 'and bp, 1',
                                         'and si, 0xF7FE', 'or si, bp', 'jcxz .z', 'or si, 0x800', '.z:',
                                         'mov [cs:rt_iflg], si'] + pk(1) + nf(1) + NEXT
        if z == 2:          # INI IND INIR INDR
            body = ['mov [cs:iv_b], al', 'call rt_in_cl', 'mov ah, al', 'mov al, [cs:iv_b]', 'mov [cs:iv_b2], ah',
                    'mov si, bx', 'call i_wr', 'lea bx, [bx%s]' % st, 'dec ch']
            tail = ['jnz .l'] if rep else []
            fl = ['mov ah, cl', 'dec ah' if dec else 'inc ah', 'add ah, [cs:iv_b2]']
        else:               # OUTI OUTD OTIR OTDR
            body = ['mov si, bx', 'call i_rd', 'mov [cs:iv_b2], ah', 'push ax', 'mov al, ah',
                    'call rt_out_cl', 'pop ax', 'lea bx, [bx%s]' % st, 'dec ch']
            tail = ['jnz .l'] if rep else []
            fl = ['mov ah, bl', 'add ah, [cs:iv_b2]']
        return loop + body + tail + fl + ['sbb bp, bp', 'and bp, 1', 'test ch, ch', 'pushf', 'pop si',
                                          'and si, 0xF7FE', 'or si, bp', 'mov [cs:rt_iflg], si'] + pk(0) + \
            nf(0) + ['test byte [cs:iv_b2], 0x80', 'jz .n'] + nf(1) + ['.n:'] + NEXT
    return NEXT     # undefined ED opcodes do nothing


CORE = r"""
; ---- Z80 interpreter (generated by gen_interp.py) ---------------------
; entry from translated code: SI = Z80 address, FLAGS = Z80 flags
rt_bad:
rt_interp:
    mov [cs:rt_ipc], si
    mov [cs:rt_zsp], sp         ; the Z80 SP; the interpreter runs on its own stack
    mov bp, cs
    mov ss, bp
    mov sp, rt_istack_top
    pushf
    pop word [cs:rt_iflg]
    mov byte [cs:rt_pk], 1      ; not known: P assumed in OF
    mov byte [cs:rt_nf], 0
int_next:
    mov si, [cs:rt_ipc]
    mov bp, si
    and bp, 0xE000
    cmp bp, 0x6000
    je int_step                 ; RAM: always interpreted
    mov bp, si
    mov bp, [es:bp+si]
    cmp bp, rt_bad
    je int_step
    mov [cs:rt_ijmp], bp        ; translated code from here: hand over
    push word [cs:rt_iflg]
    popf
    mov bp, ds
    mov ss, bp
    mov sp, [cs:rt_zsp]
    jmp word [cs:rt_ijmp]       ; SI = Z80 address, as after a table jump
int_step:                       ; one Z80 instruction at [rt_ipc]
    cmp byte [rt_nmi_pending], 0
    jne int_nmi
    call i_fetch
    mov [cs:iv_op], ah
    mov bp, [cs:iv_op]
    shl bp, 1
    jmp [cs:i_tab+bp]
int_nmi:                        ; frame interrupt or frame to draw: the runtime does it
    push word [cs:rt_iflg]
    popf
    mov si, ds
    mov ss, si
    mov sp, [cs:rt_zsp]
    mov si, [cs:rt_ipc]
    jmp rt_take_nmi
int_halt:                       ; HALT: the runtime waits (PC is already past it)
    push word [cs:rt_iflg]
    popf
    mov si, ds
    mov ss, si
    mov sp, [cs:rt_zsp]
    mov si, [cs:rt_ipc]
    jmp rt_halt_wait

i_fetch:                        ; AH = byte at PC, PC+1
    mov si, [cs:rt_ipc]
    inc word [cs:rt_ipc]
    call rt_canon_si
    mov ah, [si]
    ret
i_fetchw:                       ; SI = word at PC, PC+2
    call i_fetch
    mov [cs:iv_w], ah
    call i_fetch
    mov [cs:iv_w+1], ah
    mov si, [cs:iv_w]
    ret
i_rd:                           ; AH = byte at Z80 address SI
    call rt_canon_si
    mov ah, [si]
    ret
i_wr:                           ; byte AH to Z80 address SI (RAM only)
    mov bp, si
    and bp, 0xE000
    cmp bp, 0x6000
    jne .x
    call rt_canon_si
    mov [si], ah
.x: ret
i_rdw:                          ; [i_v] = word at SI
    mov [cs:iv_a2], si
    call i_rd
    mov [cs:iv_v], ah
    mov si, [cs:iv_a2]
    inc si
    call i_rd
    mov [cs:iv_v+1], ah
    ret
i_wrw:                          ; word [i_v] to SI
    mov [cs:iv_a2], si
    mov ah, [cs:iv_v]
    call i_wr
    mov si, [cs:iv_a2]
    inc si
    mov ah, [cs:iv_v+1]
    call i_wr
    ret
i_ixa:                          ; i_a = IX + d (d = next byte)
    mov si, di
    jmp i_xa
i_iya:
    mov si, [cs:rt_iy]
i_xa:
    push si
    call i_fetch
    pop si
    push ax
    mov al, ah
    cbw
    add si, ax
    pop ax
    mov [cs:iv_a], si
    ret
i_ldsp:                         ; LD SP,nn: SP = SI moved into the RAM copy
    lea si, [si-1]
    call rt_canon_si
    lea si, [si+1]
    mov [cs:rt_zsp], si
    ret
i_jrel:                         ; PC = PC + d (d = next byte)
    call i_fetch
    push ax
    mov al, ah
    cbw
    add [cs:rt_ipc], ax
    pop ax
    jmp int_next
i_pre_ix:
    call i_fetch
    mov [cs:iv_op], ah
    mov bp, [cs:iv_op]
    shl bp, 1
    jmp [cs:i_tab_ix+bp]
i_pre_iy:
    call i_fetch
    mov [cs:iv_op], ah
    mov bp, [cs:iv_op]
    shl bp, 1
    jmp [cs:i_tab_iy+bp]

rt_ipc:     dw 0
rt_zsp:     dw 0
rt_ijmp:    dw 0
            align 2
rt_istack:  times 128 dw 0      ; the interpreter's own 8086 stack
rt_istack_top:
rt_iflg:    dw 0
rt_pk:      db 0
rt_nf:      db 0
iv_b:        db 0
iv_b2:       db 0
iv_op:       dw 0
iv_w:        dw 0
iv_v:        dw 0
iv_v2:       dw 0
iv_a:        dw 0
iv_a2:       dw 0
"""


LINKED = ('rt_out_cl', 'rt_in_cl', 'rt_iff_flags', 'rt_ld_a_r')


def emit(out, label, lines):
    """runtime routines shared with translated code return through BP"""
    out.append('%s:' % label)
    k = 0
    for l0 in lines:
        if l0.startswith('call ') and l0[5:] in LINKED:
            k += 1
            ls = ['mov bp, .r%d' % k, 'jmp %s' % l0[5:], '.r%d:' % k]
        else:
            ls = [l0]
        for l in ls:
            out.append(('%s' if l.endswith(':') and l.startswith('.') or (l.startswith('.') and ': ' in l) else '    %s') % l)
    return
    for l in lines:
        out.append(('%s' if l.endswith(':') and l.startswith('.') or (l.startswith('.') and ': ' in l) else '    %s') % l)


def main():
    out = [CORE, CB_CORE]
    tables = {'': [], '_ix': [], '_iy': [], '_ed': []}
    cbt = []
    for n in range(32):
        emit(out, 'i_cbxy_%02x' % n, cbxy(n))
        cbt.append('i_cbxy_%02x' % n)
    out.append('i_tab_cbxy:')
    for i in range(0, 32, 8):
        out.append('    dw ' + ', '.join(cbt[i:i + 8]))
    for op in range(256):
        emit(out, 'i_%02x' % op, main_op(op, 'hl'))
        tables[''].append('i_%02x' % op)
        for mode in ('ix', 'iy'):
            body = main_op(op, mode)
            if body is None:
                tables['_' + mode].append('i_%02x' % op)
            else:
                emit(out, 'i_%s_%02x' % (mode, op), body)
                tables['_' + mode].append('i_%s_%02x' % (mode, op))
        emit(out, 'i_ed_%02x' % op, ed_op(op))
        tables['_ed'].append('i_ed_%02x' % op)
    for k, v in tables.items():
        out.append('i_tab%s:' % k)
        for i in range(0, 256, 8):
            out.append('    dw ' + ', '.join(v[i:i + 8]))
    sys.stdout.write('\n'.join(out) + '\n')


if __name__ == '__main__':
    main()
