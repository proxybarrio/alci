#!/usr/bin/env python3
"""a88 tests: small programs and the exact instructions they must become,
and mistakes the translator must refuse. Run: python3 test.py"""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import a88  # noqa: E402

HEAD = 'extern byte tab[]; extern word w[];\n'


def code(src, cpu='8088'):
    c = a88.A88(a88.lex(HEAD + src, 't'), 't', cpu)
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
    return body


def fails(src, words):
    try:
        a88.A88(a88.lex(HEAD + src, 't'), 't', '8088').program()
    except a88.Err as e:
        return all(w in str(e) for w in words), str(e)
    return False, 'accepted'


SAME = [
    # (source, instructions)
    ('proc t() { al = 0; }', ['xorb %al %al']),
    ('proc t() { ax = bx + 1; }', ['movw %bx %ax', 'incw %ax']),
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
    ('proc t() { var p: si; lodsb; p += 2; }', ['pushw %si', 'lodsb', 'addw $2 %si']),
]
SAME_186 = [
    ('proc t() { ax <<= 3; }', ['shlw $3 %ax']),
]

WRONG = [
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
]


def main():
    bad = 0
    for cases, cpu in ((SAME, '8088'), (SAME_186, '186')):
        for src, want in cases:
            try:
                got = code(src, cpu)
            except a88.Err as e:
                got = ['error: ' + str(e)]
            # entry and exit pushes and pops are checked where listed
            core = [g for g in got if g not in ('pushw %si', 'popw %si') or 'pushw %si' in want]
            if core != want:
                bad += 1
                print('FAIL', src, '\n  want', want, '\n  got ', got)
    for src, words in WRONG:
        ok, msg = fails(src, words)
        if not ok:
            bad += 1
            print('FAIL (should refuse)', src, '->', msg)
    n = len(SAME) + len(SAME_186) + len(WRONG)
    print('%d of %d tests passed' % (n - bad, n))
    sys.exit(1 if bad else 0)


if __name__ == '__main__':
    main()
