#!/usr/bin/env python3
"""a88 tests: small programs and the exact instructions they must become,
and mistakes the translator must refuse. Run: python3 test.py"""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import a88
import flow  # noqa: E402
import shutil  # noqa: E402

AS = os.environ.get('AS') or shutil.which('ia16-elf-as') or os.path.join(
    os.environ.get('ELKS_TREE', os.path.join(os.environ.get('ALCI_ROOT', '/home/claude'), 'elks')), 'cross', 'bin', 'ia16-elf-as')

HEAD = 'extern byte tab[]; extern word w[];\n'


PRE = 'ax = 0; bx = 0; cx = 0; dx = 0; si = 0; di = 0; es = ax; '
NPRE = 7                        # the instructions PRE becomes


def setup(src):
    """registers given a value first, so that each test reads only what
    it means to (the flow checks refuse reading a register never set)"""
    if 'proc' not in src:
        return src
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


FULL = [
    # (source, every line from t: up to .size t)
    ('sub t(in: si; out: ax; clobbers: bx) { bx = si; cx = 5; ax = bx + cx; }',
     ['t:', 'pushw %cx', 'movw %si %bx', 'movw $5 %cx', 'movw %bx %ax', 'addw %cx %ax', '.Lret_t:', 'popw %cx', 'ret']),
    ('sub t(in: ax; out: ax) { ax += 1; }', ['t:', 'addw $1 %ax', '.Lret_t:', 'ret']),
    ('sub t(in: ax; out: ax) { if (ax == 0) { return; } ax += bx; }' if False else
     'sub t(in: ax, bx; out: ax) { if (ax == 0) { return; } ax += bx; }',
     ['t:', 'testw %ax %ax', 'jne .La1', 'jmp .Lret_t', '.La1:', 'addw %bx %ax', '.Lret_t:', 'ret']),
    ('proc t() { bx = 1; }', ['t:', 'movw $1 %bx', '.Lret_t:', 'ret']),
    ('proc t() { bp = 1; }', ['t:', 'pushw %bp', 'movw $1 %bp', '.Lret_t:', 'popw %bp', 'ret']),
    ('sub s(clobbers: si) { si = 1; } proc t() { call s; }',
     ['t:', 'pushw %si', 'call s', '.Lret_t:', 'popw %si', 'ret']),
    ('entry t(in: ax) { bx = ax; goto word[bx]; }', ['t:', 'movw %ax %bx', 'jmp *(%bx)']),
    ('extern cs far old; interrupt proc t() { ax = 1; goto far old; }',
     ['t:', 'pushw %ax', 'movw $1 %ax', 'jmp .Lchain_t_0', '.Lret_t:', 'popw %ax', 'iret',
      '.Lchain_t_0:', 'popw %ax', 'ljmp *%cs:old']),
    ('extern cs far old; proc t() { call far old as int; }',
     ['t:', 'pushw %si', 'pushw %di', 'pushw %es', 'pushw %ds', 'pushw %bp', 'pushfw', 'lcall *%cs:old',
      '.Lret_t:', 'popw %bp', 'popw %ds', 'popw %es', 'popw %di', 'popw %si', 'ret']),
    ('extern far fp; proc t() { call far fp (in: -; out: ax); }', ['t:', 'lcall *fp', '.Lret_t:', 'ret']),
    ('sub s(in: si; out: ax); proc t() { si = 1; call si (in: si; out: ax); call ax like s; } sub s(in: si; out: ax) { ax = si; }',
     ['t:', 'pushw %si', 'movw $1 %si', 'call *%si', 'call *%ax', '.Lret_t:', 'popw %si', 'ret']),
    ('proc t(word a) { ax = a; bx = a; cl = 3; si = a; mul(word[bx + 2]); imul(cl); div(a); idiv(byte[si]); }',
     ['t:', 'pushw %bp', 'movw %sp %bp', 'pushw %si', 'movw 4(%bp) %ax', 'movw 4(%bp) %bx', 'movb $3 %cl',
      'movw 4(%bp) %si', 'mulw 2(%bx)', 'imulb %cl', 'divw 4(%bp)', 'idivb (%si)', '.Lret_t:', 'popw %si',
      'popw %bp', 'ret']),
    ('proc t() { ax = 1; bx = 2; cx = 3; dx = 4; si = 5; di = 6; ax += 7; ax += bx + carry; dx -= cx + carry; '
     'si += carry; di -= carry; byte[bx] += al + carry; }',
     ['t:', 'pushw %si', 'pushw %di', 'movw $1 %ax', 'movw $2 %bx', 'movw $3 %cx', 'movw $4 %dx', 'movw $5 %si',
      'movw $6 %di', 'addw $7 %ax', 'adcw %bx %ax', 'sbbw %cx %dx', 'adcw $0 %si', 'sbbw $0 %di',
      'adcb %al (%bx)', '.Lret_t:', 'popw %di', 'popw %si', 'ret']),
    ('proc t() { si = &tab; di = &tab; push(ds); pop(es); ax = 1; cx = 2; cld; '
     'cmpsb; cmpsw; scasb; scasw; repe_cmpsb; repne_cmpsw; repe_scasw; repne_scasb; }',
     ['t:', 'pushw %si', 'pushw %di', 'pushw %es', 'movw $tab %si', 'movw $tab %di', 'push %ds', 'pop %es',
      'movw $1 %ax', 'movw $2 %cx', 'cld', 'cmpsb', 'cmpsw', 'scasb', 'scasw', 'repe cmpsb', 'repne cmpsw',
      'repe scasw', 'repne scasb', '.Lret_t:', 'popw %es', 'popw %di', 'popw %si', 'ret']),
    ('extern cs word cv; extern ss byte sv; extern es word ev; proc t() { ax = cv; bx = 1; al = sv[bx]; '
     'push(ds); pop(es); bx = ev; }',
     ['t:', 'pushw %es', 'movw %cs:cv %ax', 'movw $1 %bx', 'movb %ss:sv(%bx) %al', 'push %ds', 'pop %es',
      'movw %es:ev %bx', '.Lret_t:', 'popw %es', 'ret']),
    ('data cs word cw[4] = {1, 2}; proc t() { ax = cw[2]; cw[0] = ax; ax = &cw; }',
     ['t:', 'movw %cs:cw+2 %ax', 'movw %ax %cs:cw', 'movw $cw %ax', '.Lret_t:', 'ret']),
]

# whole routines in a model: (source, model, lines from t: up to .size t)
FULL_M = [
    ('proc t() { ax = 3; int 0x10 (in: ax; out: ax; clobbers: bx); }', 'small',
     ['t:', 'movw $3 %ax', 'int $16', '.Lret_t:', 'ret']),
    ('proc t() { int 0x21; }', 'small',
     ['t:', 'pushw %si', 'pushw %di', 'pushw %es', 'pushw %ds', 'pushw %bp', 'int $33', '.Lret_t:', 'popw %bp',
      'popw %ds', 'popw %es', 'popw %di', 'popw %si', 'ret']),
    ('proc t() { pushf; popf; cld; hlt; }', 'small', ['t:', 'pushfw', 'popfw', 'cld', 'hlt', '.Lret_t:', 'ret']),
    ('interrupt proc t() { ax = 1; asm "nop" reads(ax) writes(bx); }', 'small',
     ['t:', 'pushw %ax', 'pushw %bx', 'movw $1 %ax', 'nop', '.Lret_t:', 'popw %bx', 'popw %ax', 'iret']),
    ('interrupt proc t() { asm "nop\\nnop" writes(flags); }', 'small', ['t:', 'nop', 'nop', '.Lret_t:', 'iret']),
    ('data cs word sseg; interrupt proc t() stack(sseg, 0x400) { ax = 1; }', 'small',
     ['t:', 'movw %ss %cs:t__oss', 'movw %sp %cs:t__osp', 'movw %cs:sseg %ss', 'movw $1024 %sp', 'pushw %ax',
      'movw $1 %ax', '.Lret_t:', 'popw %ax', 'movw %cs:t__oss %ss', 'movw %cs:t__osp %sp', 'iret',
      '.p2align 1', 't__oss:', '.word 0', 't__osp:', '.word 0']),
    ('data cs word sseg; extern cs far old; interrupt proc t() stack(sseg, 0x400) { goto far old; }', 'small',
     ['t:', 'movw %ss %cs:t__oss', 'movw %sp %cs:t__osp', 'movw %cs:sseg %ss', 'movw $1024 %sp',
      'jmp .Lchain_t_0', '.Lret_t:', 'movw %cs:t__oss %ss', 'movw %cs:t__osp %sp', 'iret', '.Lchain_t_0:',
      'movw %cs:t__oss %ss', 'movw %cs:t__osp %sp', 'ljmp *%cs:old', '.p2align 1', 't__oss:', '.word 0',
      't__osp:', '.word 0']),
    ('entry t() { pushf; popf; iret; }', 'small', ['t:', 'pushfw', 'popfw', 'iret']),
    ('proc t(word a) { ax = a; }', 'flat',
     ['t:', 'pushw %bp', 'movw %sp %bp', 'pushw %ds', 'pushw %cs', 'popw %ds', 'movw 6(%bp) %ax', '.Lret_t:',
      'popw %ds', 'popw %bp', 'lret']),
    ('proc t() { ds = ax; }' if False else 'proc t() { bx = 1; }', 'flat',
     ['t:', 'pushw %ds', 'pushw %cs', 'popw %ds', 'movw $1 %bx', '.Lret_t:', 'popw %ds', 'lret']),
    ('interrupt proc t() { ds = data; w[0] += 1; }', 'flat',
     ['t:', 'pushw %ds', 'push %cs', 'pop %ds', 'addw $1 w', '.Lret_t:', 'popw %ds', 'iret']),
    ('sub s(in: ax; out: ax) { ax += 1; } proc t() { ax = 1; call s; }', 'flat',
     ['t:', 'pushw %ds', 'pushw %cs', 'popw %ds', 'movw $1 %ax', 'call s', '.Lret_t:', 'popw %ds', 'lret']),
]

# the lines a declaration of data becomes: (source, label, lines from the label to the next blank)
DATA = [
    ('data word d[4] = {1, 2}; proc t() { }', 'd', ['d:', '.word 1 2', '.fill 2 2 0']),
    ('data byte d[] = {1, 0xff, -1}; proc t() { }', 'd', ['d:', '.byte 1 255 255']),
    ('data byte d = 7; proc t() { }', 'd', ['d:', '.byte 7']),
    ('data word d; proc t() { }', 'd', ['d:', '.fill 1 2 0']),
    ('sub s() { } data word d[] = {&s, &tab + 2}; proc t() { }', 'd', ['d:', '.word s tab+2']),
    ('data byte d[20] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16}; proc t() { }', 'd',
     ['d:', '.byte 0 1 2 3 4 5 6 7 8 9 10 11 12 13 14 15', '.byte 16', '.fill 3 1 0']),
]

# flow checks met directly, for what a88 refuses before them: (lines, words)
FLOW_RAW = [
    (['\txorw\t%ax,\t%ax', '\tmovb\t$3,\t%bl', '\tmulb\t%bl', '\tjz\t.Lx', '.Lx:'], ['flag zf']),
    (['\txorw\t%ax,\t%ax', '\tmovb\t$3,\t%bl', '\timulb\t%bl', '\tjs\t.Lx', '.Lx:'], ['flag sf']),
    (['\txorw\t%bx,\t%bx', '\tcall\t*%bx', '\tjz\t.Lx', '.Lx:'], ['flag zf']),
    (['\txorw\t%bx,\t%bx', '\tcall\t*%bx', '\tmovw\t%si,\t%ax', '.Lx:'], ['si may be read before']),
    (['\txorw\t%ax,\t%ax', '\tmovb\t$3,\t%bl', '\tdivb\t%bl', '\tjc\t.Lx', '.Lx:'], ['flag cf']),
    (['\txorw\t%ax,\t%ax', '\txorw\t%dx,\t%dx', '\tmovw\t$3,\t%bx', '\tdivw\t%bx', '\tjo\t.Lx', '.Lx:'],
     ['flag of']),
    (['\tmovw\t$3,\t%bx', '\tdivw\t%bx', '.Lx:'], ['ah, al, dh, dl may be read before']),
    (['\txorw\t%ax,\t%ax', '\tmovw\t$3,\t%bx', '\tdivw\t%bx', '.Lx:'], ['dh, dl may be read before']),
    (['\tpushfw', '\tpopfw'], ['direction flag may still be set']),
]


# -mauto: (source, model, text that must be there, text that must not)
AUTO = [
    ('sub s() { } proc t() { call s; }', 'small', ['call\ts__8088', 'call\ts__186', 's__186:'], []),
    ('sub s() { } data word d[] = {&s}; proc t() { bx = 0; call d[bx] like s; }', 'small',
     ['d__8088:', 'd__186:', '.word\ts__186', 'call\t*d__186(%bx)'], []),
    ('data word d[] = {1, 2}; proc t() { ax = d[2]; }', 'small', ['d:', 'movw\td+2,\t%ax'], ['d__186']),
    ('interrupt proc t() { }', 'small', ['t:'], ['t__8088', 'a88_cpu186']),
    ('entry t() { goto bx; }' if False else 'entry t(in: bx) { goto bx; }', 'small', ['t:'], ['t__8088', 'a88_cpu186']),
    ('sub s() { } proc t() { call s; }', 'medium', ['.fartext.a88.t_all$'], ['.fartext.a88.t$', '.fartext.a88.s$']),
    ('data cs word c = 1; proc t() { ax = c; }', 'medium', ['.fartext.a88.t_all$', 'movw\t%cs:c,\t%ax'], []),
    ('proc t() { } proc u() { }', 'flat',
     ['a88_entries:\n\t.byte\t0xe9\n\t.word\tt-(.+2)\n\t.byte\t0xe9\n\t.word\tu-(.+2)\n\t.byte\t0xe9\n\t.word\ta88_init-(.+2)',
      'cmpb\t$0,\t%cs:a88_cpu186', 'a88_init:', 'movb\t%al,\t%cs:a88_cpu186', 'a88_cpu186:', '\tlret'],
     ['.data', '.section']),
    ('data word d[2] = {1, 2}; proc t() { ax = d[2]; }', 'flat', ['d:\n\t.word\t1, 2'], ['.data']),
]


def auto_text(src, model):
    builds = []
    for cpu, suf, tag in (('8088', '__8088', 'e'), ('186', '__186', 'v')):
        b = a88.A88(a88.lex(HEAD + src, 't'), 't', cpu, model, suf, tag)
        b.program()
        builds.append(b)
    return a88.assemble(builds, model)


# the listing: (source, rows that must be in it, as offset, bytes, size, cycles, line, instruction)
LISTING = [
    ('proc t() { ax = 1; bx = 2; mul(bx); div(bl); cli; sti; }',
     ['0000  B80100          3      12     2   movw $1, %ax', '0006  F7E3            2     126     2   mulw %bx',
      '0008  F6F3            2      85     2   divb %bl', '000a  FA              1       4     2   cli']),
    ('proc t(word a) { ax = a; if (ax == 0) { return; } bx = w[2]; cl = 3; ax <<= cl; }',
     ['0003  8B4604          3      21     2   movw 4(%bp), %ax', '0006  85C0            2       8     2   testw %ax, %ax',
      '0008  7502            2    16/4     2   jne .La1', '000a  EB08            2      15     2   jmp .Lret_t', '000c  8B1E0200        4      18     2   movw w+2, %bx',
      '0012  D3E0            2    8+4n     2   shlw %cl, %ax']),
]


def full_code(src, cpu='8088', model='small'):
    c = a88.A88(a88.lex(HEAD + src, 't'), 't', cpu, model)
    text = c.program()
    out, on = [], False
    for line in text.split('\n'):
        if line == 't:':
            on = True
        if on:
            if line.startswith('\t.size\tt,'):
                break
            out.append(' '.join(line.replace(',', ' ').split()))
    return out


def data_lines(src, label):
    c = a88.A88(a88.lex(HEAD + src, 't'), 't', '8088')
    text = c.program().split('\n')
    k = text.index(label + ':')
    out = [label + ':']
    for line in text[k + 1:]:
        if line.endswith(':') or line.strip().startswith(('.p2align', '.data', '.text', '.section')) or not line:
            break
        out.append(' '.join(line.replace(',', ' ').split()))
    return out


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
    ('proc t() { ax = w.w[1]; al = w.b[3]; al = byte w[1]; ax = word w[3]; }',
     ['movw w+2 %ax', 'movb w+3 %al', 'movb w+1 %al', 'movw w+3 %ax']),
    ('proc t() { ax >>= 8; }', ['movb %ah %al', 'xorb %ah %ah']),
    ('proc t() { bx <<= 8; }', ['movb %bl %bh', 'xorb %bl %bl']),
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
    # group C: odd offsets in tables of words, rep with a segment prefix, mov ss without mov sp
    ('proc t() { ax = w[1]; }', ['an odd offset in a table of words']),
    ('proc t() { w[3] = ax; }', ['an odd offset in a table of words']),
    ('extern far fp; proc t() { ax = fp[3]; }', ['an odd offset in a table of words']),
    ('data cs word c[4]; proc t() { ax = c[5]; }', ['an odd offset in a table of words']),
    ('proc t() { asm "rep movsb %cs:(%si), %es:(%di)"; }', ['rep with a segment prefix']),
    ('proc t() { asm "cs\\nrep movsb"; }', ['rep with a segment prefix']),
    ('proc t() { asm "repe cmpsb %es:(%si), %es:(%di)"; }', ['rep with a segment prefix']),
    ('proc t() { asm ".byte 0x2e\\nrep movsb"; }', ['rep with a segment prefix']),
    ('proc t() { ss = ax; ax = 1; }', ['ss is written and the next instruction does not write sp']),
    ('proc t() { asm "movw %ax, %ss\\nnop"; }', ['ss is written and the next instruction does not write sp']),
    ('proc t() { push(ax); pop(ss); bx = 1; }', ['ss is written and the next instruction does not write sp']),
    # group B: int, pushf and popf, iret, asm with effects, an interrupt's own stack, -mflat
    ('proc t() { int 300; }', ['0 to 255']),
    ('proc t() { iret; }', ['iret ends an entry routine']),
    ('proc t() { asm "nop" reads(sp); }', ['not a register asm can declare']),
    ('proc t() { asm "nop" reads(ax) reads(bx); }', ['reads given twice']),
    ('proc t() stack(w, 1) { }', ['for interrupt procs']),
    ('interrupt proc t() stack(w, 0x400) { }', ['a word in the code segment']),
    ('data cs word s; interrupt proc t() stack(s, bx) { }', ['top of the stack is a constant']),
    ('proc t() { asm "stc"; if (carry) { ax = 0; } }', ['does not set the flags']) if False else
    ('proc t() { asm "nop" writes(ax); if (carry) { ax = 0; } }', ['does not declare writes(flags)']),
    ('proc t() { int 0x10 (out: ax); if (carry) { ax = 0; } }', ['does not give back the flags']),
    # group A: subs, calls, entry routines, data, mul and div, adc, strings
    ('sub t(in: si; out: ax) { bx = si; }', ['output', 'may not be set']),
    ('sub s(clobbers: bx) { bx = 1; } proc t() { var p: bx; p = 1; call s; }', ['where variable p lives']),
    ('sub s(clobbers: ax) { ax = w[0]; } interrupt proc t() { cld; call s; }', ['expects ds to hold the data']),
    ('sub s() { } proc t() { std; call s; cld; }', ['direction flag perhaps set']),
    ('entry t() { ax = 1; }', ['cannot end or return']),
    ('entry t() { return; }', ['does not return']),
    ('extern far fp; proc t() { goto far fp; }', ['only in an entry routine']),
    ('extern far fp; interrupt proc t() { goto far fp; }', ['through cs']),
    ('proc t() { goto bx; }', ['only in an entry routine']),
    ('proc t() { mul(5); }', ['no constant']),
    ('proc t() { mul(word[bx]); if (zero) { ax = 0; } }', ['only carry and overflow']),
    ('proc t() { bl = 3; div(bl); if (carry) { ax = 0; } }', ['does not set the flags']),
    ('proc t() { div(w); }', ['also writes']) if False else ('proc t() { var v: dx; v = 1; div(word[bx]); }', ['where variable v lives']),
    ('proc t() { var v: ah; v = 1; mul(bl); }', ['where variable v lives']),
    ('data byte d[2] = {1, 2, 3}; proc t() { }', ['3 values for 2 places']),
    ('data byte d = 300; proc t() { }', ['does not fit']),
    ('data byte d = {1}; proc t() { }', ['gives a table']),
    ('data ds word d = 1; proc t() { }', ['code segment with cs']),
    ('data word d[] = {&nothere}; proc t() { }', ['not declared']),
    ('data byte d[] = {&tab}; proc t() { }', ['an address takes a word']),
    ('extern cs word cv; proc t() { ax = es:cv; }', ['lives in cs, not in es']),
    ('extern cs word cv; proc t() { ax = ds:cv; }', ['lives in cs, not in ds']),
    ('extern cs word cv; extern word cv; proc t() { }', ['another kind of extern']),
    ('sub s(); proc t() { }', ['never written']),
    ('sub s(in: ax); sub s(in: bx) { } proc t() { }', ['declared twice, or not as before']),
    ('sub t(out: al) { ax = 1; }', ['names only a part']),
    ('sub t(out: ax; clobbers: ax) { ax = 1; }', ['both an output and clobbered']),
    ('sub t(in: sp) { }', ['not a register a contract can name']),
    ('sub t(ds: elsewhere) { }', ['data, other or any']),
    ('sub t(inn: ax) { }', ['a contract has in, out']),
    ('proc t() { call nothere; }', ['unknown name']),
    ('extern far fp; proc t() { call fp as int; }', ['call far ... as int']),
    ('proc t() { call al; }', ['16-bit register']),
    ('proc t() { call byte[bx]; }', ['a word in memory']),
    ('sub s() { } proc t() { call cx like t; }', ['no sub of that name']),
    ('sub cx() { }', ['is a register']),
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
    ('proc t() { cli; }', ['interrupts are disabled at the return']),
    ('proc t() { ax = 0; if (ax) { cli; } }', ['interrupts may be disabled at the return']),
    ('sub t() { cli; }', ['interrupts are disabled at the return']),
    ('proc t() { ax = 0x202; push(ax); popf; cld; }', ['interrupts may be disabled at the return']),
    ('proc t() { asm "cli"; }', ['interrupts are disabled at the return']),
    ('proc t() { asm "nop" reads(ax); }', ['asm reads ah, al, which may not be set']),
    ('proc t() { asm "nop" writes(bx); ax = cx; }', ['ch, cl may be read before']),
    ('proc t() { asm "nop" reads(flags); }', ['asm reads cf']),
    ('proc t() { pushf; popf; }', ['direction flag may still be set']),
    ('proc t() { bx = 1; int 0x21; ax = bx; }', ['bh, bl may be read before']),
    ('interrupt proc t() { int 0x10 (in: ax); }', ['its input ah, al may not be set']),
    ('proc t() { pushf; }', ['still pushed']),
    ('sub s(in: si; out: ax) { ax = si; } proc t() { call s; }', ['its input si may not be set']),
    ('sub s(clobbers: bx) { bx = 1; } proc t() { bx = 1; call s; ax = bx; }', ['bh, bl may be read before']),
    ('sub s(in: al; es: set; clobbers: di) { di = 0; cld; stosb; } proc t() { al = 1; call s; }', ['expects es set']),
    ('sub s(in: flags) { } proc t() { call s; }', ['its input cf']),
    ('sub s(out: flags) { } proc t() { }', ['output cf']),
    ('sub t(in: si) { ax = bx; }', ['bh, bl may be read before']),
    ('sub t() { ax = bp; }', ['bp may be read before']),
    ('sub t(ds: other) { ax = w[0]; }', ['C variable read through ds']),
    ('sub t(ds: any) { bx = 0; al = byte[bx]; }', ['before ds = data']),
    ('sub t() { cld; di = 0; stosb; }', ['al may be read before']),
    ('sub t(in: al) { cld; di = 0; stosb; }', ['es used before']),
    ('sub t() { std; }', ['direction flag may still be set']),
    ('sub t() { ax = 1; push(ax); }', ['still pushed']),
    ('extern far fp; proc t() { call far fp; ax = w[0]; }', ['before ds = data']),
    ('extern far fp; proc t() { bx = 1; call far fp; ax = bx; }', ['bh, bl may be read before']),
    ('extern far fp; proc t() { ax = 1; call far fp (in: ax; clobbers: ax); bx = ax; }', ['ah, al may be read before']),
    ('proc t() { si = &tab; push(ds); pop(es); di = &tab; cx = 3; cld; repe_cmpsb; if (zero) { ax = 1; } }',
     ['sets the flag zf']),
    ('entry t(in: ax) { bx = cx; goto word[bx]; }', ['ch, cl may be read before']),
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
    'proc t() { cli; ax = 1; sti; }',
    'proc t() { pushf; cli; ax = 1; popf; cld; }',
    'proc t() { ax = 0; if (ax) { cli; ax = 1; sti; } }',
    'interrupt proc t() { cli; }',
    'entry t() { cli; hlt; iret; }',
    'proc t() { ax = w.w[1]; al = w.b[3]; al = byte w[1]; ax = word w[1]; bx = 0; ax = w[bx + 1]; }',
    'proc t() { ax = 1; bx = 2; ss = ax; sp = bx; }',
    'proc t() { push(ax); pop(ss); pop(sp); }' if False else 'proc t() { ax = 1; asm "movw %ax, %ss\\nmovw %ax, %sp"; }',
    'proc t() { asm "rep movsb"; }',
    'proc t() { std; int 0x10 (clobbers: ax); cld; }',
    'proc t() { ax = 1; asm "movw %ax, %bx" reads(ax) writes(bx); cx = bx; }',
    'proc t() { asm "stc" writes(flags); if (carry) { ax = 0; } }',
    'proc t() { int 0x16 (in: ax; out: ax, flags); if (zero) { ax = 0; } }' if False else
    'proc t() { ax = 0x100; int 0x16 (in: ax; out: ax, flags); if (zero) { ax = 0; } }',
    'proc t() { ax = 1; ax += 1; pushf; ax += 1; popf; if (carry) { ax = 0; } cld; }',
    'entry t() { pushf; popf; iret; }',
    'entry t() { hlt; iret; }',
    'data cs word s; interrupt proc t() stack(s, 0x400) { ds = data; w[0] += 1; }',
    'data cs word s; data cs word top; extern cs far old; interrupt proc t() stack(s, top) { goto far old; }',
    'sub s(in: si; out: ax; clobbers: bx) { bx = si; ax = bx; } proc t() { si = 1; call s; dx = ax; }',
    'sub s(in: si; out: ax, flags) { ax = si; ax += 1; } proc t() { si = 1; call s; if (carry) { ax = 0; } }',
    'extern far fp; proc t() { push(ds); call far fp; pop(ds); ax = w[0]; }',
    'extern far fp; proc t() { call far fp (in: -; out: ax; ds: any); bx = ax; ax = w[0]; }',
    'sub s(ds: any; clobbers: ax) { ax = 1; } interrupt proc t() { cld; call s; }',
    'sub s(ds: other; clobbers: al) { bx = 0; al = byte[bx]; } proc t() { push(ds); ax = 0xb800; ds = ax; call s; pop(ds); }',
    'entry t(in: ax; ds: any) { bx = ax; goto cs:word[bx]; }',
    'extern cs word vec; entry t(ds: any) { goto vec; }',
    'extern cs far old; interrupt proc t() { ds = data; w[0] += 1; goto far old; }',
    'extern cs far old; interrupt proc t() { call far old as int; }',
    'proc t() { al = 2; bl = 3; mul(bl); if (carry) { ax = 0; } }',
    'proc t() { ax = 7; dx = 0; bx = 3; div(bx); w[0] = dx; }',
    'proc t() { ax = 1; bx = 2; ax += bx; dx = 5; dx += carry; dx -= bx + carry; }',
    'proc t() { si = &tab; push(ds); pop(es); di = &tab; cx = 3; cld; if (cx == 0) { return; } repe_cmpsb; if (zero) { ax = 1; } }',
    'proc t() { push(ds); pop(es); di = &tab; cx = 3; al = 0; cld; if (cx == 0) { return; } repne_scasb; if (zero) { ax = 1; } }',
    'sub s(); proc t() { call s; } sub s() { }',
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
    for src, want in FULL:
        try:
            got = full_code(src)
        except a88.Err as e:
            got = ['error: ' + str(e)]
        if got != want:
            bad += 1
            print('FAIL', src, '\n  want', want, '\n  got ', got)
    for src, model, want in FULL_M:
        try:
            got = full_code(src, model=model)
        except a88.Err as e:
            got = ['error: ' + str(e)]
        if got != want:
            bad += 1
            print('FAIL', src, model, '\n  want', want, '\n  got ', got)
    for src, label, want in DATA:
        try:
            got = data_lines(src, label)
        except a88.Err as e:
            got = ['error: ' + str(e)]
        if got != want:
            bad += 1
            print('FAIL', src, '\n  want', want, '\n  got ', got)
    for src, model, there, absent in AUTO:
        try:
            text = auto_text(src, model)
            miss = [x for x in there if x not in text] + ['(not) ' + x for x in absent if x in text]
        except Exception as e:          # a88.Err, or a translator that breaks
            miss = ['error: %s: %s' % (type(e).__name__, e)]
        if miss:
            bad += 1
            print('FAIL (-mauto)', src, model, miss)
    for src, rows in LISTING:
        try:
            c = a88.A88(a88.lex(HEAD + src, 't'), 't', '8088')
            c.program()
            text = a88.near_jumps(a88.assemble([c], 'small'), AS)
            lst = a88.listing(text, AS, False, 't', c.srcmap)
            miss = [r for r in rows if r not in lst.split('\n')]
        except Exception as e:
            miss = ['error: %s: %s' % (type(e).__name__, e)]
            lst = ''
        if miss:
            bad += 1
            print('FAIL (listing)', src, miss, '\n' + lst)
    for lines, words in FLOW_RAW:
        try:
            flow.check(lines, [1] * len(lines), set(), {}, '.Lret', 'raw')
            msg = 'accepted'
        except flow.FlowErr as e:
            msg = str(e)
        if not all(w in msg for w in words):
            bad += 1
            print('FAIL (flow should refuse)', lines, '->', msg)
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
    n = len(SAME) + len(SAME_186) + len(ISR) + len(FULL) + len(FULL_M) + len(DATA) + len(AUTO) + len(LISTING) + len(FLOW_RAW) + len(WRONG) + len(WRONG_FLOW) + len(RIGHT_FLOW)
    print('%d of %d tests passed' % (n - bad, n))
    sys.exit(1 if bad else 0)


if __name__ == '__main__':
    main()
