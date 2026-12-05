#!/usr/bin/env python3
"""a88 tests: small programs and the exact instructions they must become,
and mistakes the translator must refuse. Run: python3 test.py"""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import a88  # noqa: E402

HEAD = 'extern byte tab[]; extern word w[];\n'


PRE = 'ax = 0; bx = 0; cx = 0; dx = 0; si = 0; di = 0; es = ax; '
NPRE = 7                        # the instructions PRE becomes


def setup(src):
    """registers given a value first, so that each test reads only what
    it means to (the flow checks refuse reading a register never set)"""
    k = src.index('{', src.index('proc')) + 1
    return src[:k] + ' ' + PRE + src[k:]


def code(src, cpu='8088'):
    c = a88.A88(a88.lex(HEAD + setup(src), 't'), 't', cpu)
    c.line0 = 1
    text = c.program()
    body = []
    on = False
    for line in text.split('\n'):
        if line.startswith('t:'):
            on = True
            continue
        if line.startswith('.Lret_t:'):
            break
        if on and line.strip() not in ('pushw\t%bp', 'movw\t%sp,\t%bp'):
            body.append(' '.join(line.replace(',', ' ').split()))
    rest = [b for b in body if b not in ('pushw %si', 'pushw %di', 'pushw %es')]
    return rest[NPRE:]


ISR = [
    # (source, every line from the label to iret)
    ('interrupt proc t() { }', ['t:', '.Lret_t:', 'iret']),
    ('interrupt proc t() { ds = data; w[0] += 1; al = 0x20; out(0x20, al); }',
     ['t:', 'pushw %ax', 'pushw %ds', 'movw %cs:t__dsk %ds', 'addw $1 w', 'movb $32 %al',
      'outb %al $32', '.Lret_t:', 'popw %ds', 'popw %ax', 'iret']),
    # the registers instructions write without a statement naming them
    ('interrupt proc t() { ds = data; cld; si = &tab; ax = 0; es = ax; di = 0; cx = 3; rep_movsb; }',
     ['t:', 'pushw %ax', 'pushw %cx', 'pushw %si', 'pushw %di', 'pushw %ds', 'pushw %es',
      'movw %cs:t__dsk %ds', 'cld', 'movw $tab %si', 'xorw %ax %ax', 'mov %ax %es', 'xorw %di %di',
      'movw $3 %cx', 'rep movsb', '.Lret_t:', 'popw %es', 'popw %ds', 'popw %di', 'popw %si', 'popw %cx',
      'popw %ax', 'iret']),
    ('interrupt proc t() { dx = 0x60; in(al, dx); ah = 0; bp = ax; }',
     ['t:', 'pushw %ax', 'pushw %dx', 'pushw %bp', 'movw $96 %dx', 'inb %dx %al', 'xorb %ah %ah',
      'movw %ax %bp', '.Lret_t:', 'popw %bp', 'popw %dx', 'popw %ax', 'iret']),
    ('interrupt proc t() { asm "nop"; }',
     ['t:', 'pushw %ax', 'pushw %bx', 'pushw %cx', 'pushw %dx', 'pushw %si', 'pushw %di', 'pushw %bp',
      'pushw %ds', 'pushw %es', 'nop', '.Lret_t:', 'popw %es', 'popw %ds', 'popw %bp', 'popw %di',
      'popw %si', 'popw %dx', 'popw %cx', 'popw %bx', 'popw %ax', 'iret']),
]


def isr_code(src, cpu='8088'):
    c = a88.A88(a88.lex(HEAD + src, 't'), 't', cpu)
    c.program()
    text = a88.assemble([c], 'small')
    out, on = [], False
    for line in text.split('\n'):
        if line == 't:':
            on = True
        if on:
            out.append(' '.join(line.replace(',', ' ').split()))
            if line.strip() == 'iret':
                break
    return out


def fails(src, words, pre=True):
    try:
        a88.A88(a88.lex(HEAD + (setup(src) if pre else src), 't'), 't', '8088').program()
    except a88.Err as e:
        return all(w in str(e) for w in words), str(e)
    return False, 'accepted'


SAME = [
    # (source, instructions)
    ('const K = 5 + (0 - 1); proc t() { ax = K; }', ['movw $4 %ax']),
    ('proc t() { al = 0; }', ['xorb %al %al']),
    ('proc t() { ax = bx + 1; }', ['movw %bx %ax', 'addw $1 %ax']),
    ('proc t() { ++ax; }', ['incw %ax']),
    ('proc t() { ax = bx | 0xffff + 0x80; }', ['movw %bx %ax', 'orw $65535 %ax', 'addw $128 %ax']),
    ('proc t() { ax = bx | (0xff00 + 0x80); }', ['movw %bx %ax', 'orw $65408 %ax']),
    ('proc t() { al = (3 * 4); }', ['movb $12 %al']),
    ('proc t() { al = ~-tab[3]; }', ['movb tab+3 %al', 'negb %al', 'notb %al']),
    ('proc t() { al = ~(al | ah); }', ['orb %ah %al', 'notb %al']),
    ('proc t() { ax <<= 8; }', ['movb %al %ah', 'xorb %al %al']),
    ('proc t() { ax <<= 3; }', ['shlw $1 %ax', 'shlw $1 %ax', 'shlw $1 %ax']),
    ('proc t() { bx = &tab[si + 4]; }', ['lea tab+4(%si) %bx']),
    ('proc t() { es:byte[di + 2] |= al; }', ['orb %al %es:2(%di)']),
    ('proc t() { if(al == 3) { bl = 1; } }', ['cmpb $3 %al', 'jne .La1', 'movb $1 %bl', '.La1:']),
    ('proc t() { if(!--cx) goto out; out: }', ['decw %cx', 'jz .Lt_out', '.Lt_out:']),
    ('proc t() { do { --al; } while(al s> 2); }', ['.La1:', 'decb %al', '.La2:', 'cmpb $2 %al', 'jg .La1', '.La3:']),
    ('proc t() { if(al < 3 && bl) { cl = 1; } }',
     ['cmpb $3 %al', 'jae .La1', 'testb %bl %bl', 'jz .La1', 'movb $1 %cl', '.La1:']),
    ('proc t() { if(al == 1 || bl == 2) { cl = 1; } }',
     ['cmpb $1 %al', 'je .La2', 'cmpb $2 %bl', 'jne .La1', '.La2:', 'movb $1 %cl', '.La1:']),
    ('proc t() { repeat 2 as i { tab[i] = al; } }', ['movb %al tab', 'movb %al tab+1']),
    ('proc t(word n) { ax = n; }', ['movw 4(%bp) %ax']),
    ('proc t() { var p: si; lodsb; p += 2; }', ['lodsb', 'addw $2 %si']),
]
SAME_186 = [
    ('proc t() { ax <<= 3; }', ['shlw $3 %ax']),
]

WRONG = [
    ('extern far fp; proc t() { les(di); }', ['two operands']),
    ('extern far fp; proc t() { les(fp, di); }', ['far pointer in memory']),
    ('proc t() { push(ax, bx); }', ['one operand']),
    ('proc t() { pop(5); }', ['16-bit register']),
    ('proc t() { pop(cs); }', ['not cs']),
    ('proc t() { push(al); }', ['16-bit register']),
    ('proc t() { swap(ax, 3); }', ['not constants']),
    ('proc t() { swap(ax, es); }', ['segment registers']),
    ('proc t() { swap(al, bx); }', ['8-bit and a 16-bit']),
    ('proc t() { neg(5); }', ['register or memory']),
    ('proc t() { rcl(ax, 1, 2); }', ['one or two']),
    ('macro M { M; } proc t() { M; }', ['uses itself']),
    ('macro A { B; } macro B { A; } proc t() { A; }', ['uses itself']),
    ('const K = 1 << (0 - 1); proc t() { ax = K; }', ['shifted by -1']),
    ('const K = 1 << 40; proc t() { ax = K; }', ['shifted by 40']),
    ('proc t() { ax = 1', ['ends too early']),
    ('extern word w[]; proc t() { ax >>= w[2]; }', ['constant or by cl']),
    ('extern byte buf[]; const R[] = { 1, 2 }; proc t() { al = buf[R[2]]; }', ['outside the table']),
    ('extern byte buf[]; const R[] = { 1, 2 }; proc t() { al = buf[R[0 - 1]]; }', ['outside the table']),
    ('proc t() { var a: al; lodsb; }', ['lodsb', 'al', 'variable a']),
    ('proc t() { var a: ax, b: ah; }', ['share']),
    ('proc t(word n) { bp = ax; ax = n; }', ['argument n read after bp was changed']),
    ('proc t() { tab[1] = w[2]; }', ['two memory operands']),
    ('proc t() { al = bx; }', ['8-bit and a 16-bit']),
    ('proc t() { es = 5; }', ['segment register']),
    ('proc t(byte cx) { }', ['cx is a register']),
    ('proc t() { al = byte[ax]; }', ['cannot address memory']),
    ('proc t() { al = byte[bx + bp]; }', ['at most one of bx, bp']),
    ('proc t() { var a: cl; loop { } }', ['loop counts in cx']),
    ('proc t() { push(3); }', ['-m186']),
    ('proc t() { al = cl; al = 9 + ; }', ['expected']),
    ('proc t() { ax = bx - ax; }', ['ax is overwritten before it is used']),
    ('proc t() { goto nowhere; }', ['never placed']),
    ('proc t() { push(ax); }', ['still pushed']),
    ('proc t() { pop(ax); }', ['nothing pushed']),
    ('proc t() { if(al) { push(ax); } }', ['paths arrive']),
    ('proc t() { ds = ax; al = tab[1]; }', ['C variable', 'ds']),
    ('proc t() { std; }', ['direction flag']),
    ('proc t(word n) { bp = ax; if(al) { bp = n; } }', ['read after bp was changed']),
]
# mistakes found by following the jumps, on code that sets nothing first
WRONG_FLOW = [
    # interrupt procs: nothing is known on entry
    ('interrupt proc t() { w[0] = 1; }', ['before ds = data']),
    ('interrupt proc t() { bx = 0; al = byte[bx]; }', ['before ds = data']),
    ('interrupt proc t() { ds = data; si = &tab; lodsb; }', ['cld first']),
    ('interrupt proc t() { ds = data; cx = 2; si = &tab; ax = 0; es = ax; di = 0; rep_movsb; }', ['cld first']),
    ('interrupt proc t() { ax = bx; }', ['bh, bl may be read before it is set']),
    ('interrupt proc t() { di = 0; ax = 0; cld; stosb; }', ['es used before']),
    ('interrupt proc t() { ax = 0; ds = ax; w[0] = 1; }', ['C variable read through ds']),
    ('interrupt proc t() { ds = data; ax = 0; if (al) { ds = ax; } w[0] = 1; }', ['C variable read through ds']),
    ('interrupt proc t() { ax = 0; push(ax); pop(ds); bx = 0; al = byte[bx]; }', ['before ds = data']),
    ('interrupt proc t() { bx = 0; ax = 0; if (al) { ds = data; } al = byte[bx]; }', ['before ds = data']),
    ('interrupt proc t(word a) { }', ['takes no arguments']),
    ('proc t() { ds = data; }', ['for interrupt procs']),
    ('proc t() { out(300, al); }', ['0 to 255 or dx']),
    ('proc t() { al = 0; out(0x20, bl); }', ['moves al or ax']),
    ('proc t() { in(al, cx); }', ['0 to 255 or dx']),
    ('proc t() { in(bl, 0x60); }', ['moves al or ax']),
    ('proc t() { out(0x20); }', ['two operands']),
    ('proc t() { out(0x20, al); }', ['al may be read before it is set']),
    ('proc t() { ax = bx; }', ['bh, bl may be read before it is set']),
    ('proc t() { al = 0; if(al) { bl = 1; } cl = bl; }', ['bl may be read before it is set']),
    ('proc t() { ax = 0; di = 0; stosb; }', ['es used before the routine set it']),
    ('proc t() { ax = 0; es:byte[bx] = al; }', ['bh, bl may be read before it is set']),
    ('proc t() { bx = 0; ax = 0; es:byte[bx] = al; }', ['es used before']),
    ('proc t() { al = 1; ++al; if(carry) { al = 0; } }', ['INC, DEC', 'write += 1']),
    ('proc t() { ax = 1; ax <<= 8; if(zero) { al = 0; } }', ['shift by 8']),
    ('proc t() { ax = 1; bx = ax; if(carry) { al = 0; } }', ['does not set the flags']),
    ('proc t() { ax = 1; if(al) { ax = 2; } if(zero) { al = 0; } }', ['several places']),
    ('proc t() { cx = 3; ax = 0; ds = ax; loop { al = tab[0]; } }', ['C variable']),
    ('proc t() { ax = 0; ds = ax; push(ds); pop(ds); al = tab[1]; }', ['C variable']),
    ('proc t() { ax = 0; push(ax); ds = ax; pop(ds); al = tab[1]; }', ['C variable']),
]
# right code that the flow checks must accept
RIGHT_FLOW = [
    'interrupt proc t() { }',
    'interrupt proc t() { ds = data; w[0] += 1; al = 0x20; out(0x20, al); }',
    'interrupt proc t() { ds = data; cld; si = &tab; lodsb; push(ds); pop(es); di = &tab; stosb; }',
    'interrupt proc t() { push(ds); ds = data; w[0] = 1; pop(ds); }',
    'interrupt proc t() { ds = data; ax = 0; if (al) { return; } w[0] = 1; }',
    'interrupt proc t() { std; ds = data; }',
    'extern far fp; interrupt proc t() { ds = data; push(ds); lds(si, fp); al = byte[si + 3]; cld; lodsb; pop(ds); ah = 0; w[0] = ax; }',
    'interrupt proc t() { ds = data; ax = 0; push(ds); if (al) { pop(ds); push(ds); } pop(ds); bx = 0; al = byte[bx]; }',
    'proc t() { dx = 0x3da; in(al, dx); in(ax, 0x40); out(dx, ax); out(255, al); }',
    'proc t() { cld; std; cld; }',
    'proc t() { ax = 0; push(ax); if(al) { bl = 1; } else { bl = 2; } pop(ax); cl = bl; }',
    'proc t() { ax = 0; ds = ax; al = byte[si + 0] ; }',
    'proc t() { push(ds); ax = 0; ds = ax; pop(ds); al = tab[1]; }',
    'proc t(word n) { cx = n; ax = 0; loop { ++al; } dl = al; }',
    'proc t() { bx = 0; al = 1; al += 1; if(carry) { bl = 1; } }',
]


def main():
    bad = 0
    for cases, cpu in ((SAME, '8088'), (SAME_186, '186')):
        for src, want in cases:
            try:
                got = code(src, cpu)
            except a88.Err as e:
                got = ['error: ' + str(e)]
            if got != want:
                bad += 1
                print('FAIL', src, '\n  want', want, '\n  got ', got)
    for src, want in ISR:
        try:
            got = isr_code(src)
        except a88.Err as e:
            got = ['error: ' + str(e)]
        if got != want:
            bad += 1
            print('FAIL', src, '\n  want', want, '\n  got ', got)
    for src, words in WRONG:
        ok, msg = fails(src, words)
        if not ok:
            bad += 1
            print('FAIL (should refuse)', src, '->', msg)
    for src, words in WRONG_FLOW:
        ok, msg = fails(src, words, pre=False)
        if not ok:
            bad += 1
            print('FAIL (should refuse)', src, '->', msg)
    for src in RIGHT_FLOW:
        src2 = src.replace('al = byte[si + 0]', 'si = 0; al = byte[si]')
        try:
            a88.A88(a88.lex(HEAD + src2, 't'), 't', '8088').program()
        except a88.Err as e:
            bad += 1
            print('FAIL (should accept)', src2, '->', e)
    n = len(SAME) + len(SAME_186) + len(ISR) + len(WRONG) + len(WRONG_FLOW) + len(RIGHT_FLOW)
    print('%d of %d tests passed' % (n - bad, n))
    sys.exit(1 if bad else 0)


if __name__ == '__main__':
    main()
