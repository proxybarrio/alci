#!/usr/bin/env python3
"""a88: a small language for the 8088, translated to 8086 assembly (GNU as,
AT&T syntax) that links with gcc-ia16 programs (small model, arguments on
the stack). See README.md for the language.

    a88.py [-m8088 | -m186] in.a88 -o out.s

Every statement becomes the instructions it reads as: nothing is hidden.
What the language adds over assembly: named variables kept in registers,
named arguments, structured if / while / do / loop / forever / repeat,
conditions that compile to one compare and one jump, jump tables, macros,
the entry and exit code written for you (registers the caller expects
kept are saved only when written), checks that stop a statement from
silently overwriting a variable's register, and one source for two CPUs:
-m186 (NEC V20/V30, 80186, 80286) uses their shifts by a count and their
other instructions where they are shorter.
"""
import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import flow  # noqa: E402

R16 = ['ax', 'bx', 'cx', 'dx', 'si', 'di', 'bp', 'sp']
R8 = ['al', 'ah', 'bl', 'bh', 'cl', 'ch', 'dl', 'dh']
SEG = ['es', 'ds', 'ss', 'cs']
PARTS = {'ax': ['al', 'ah'], 'bx': ['bl', 'bh'], 'cx': ['cl', 'ch'], 'dx': ['dl', 'dh']}
FULL = {b: w for w, bs in PARTS.items() for b in bs}
KEPT = ['si', 'di', 'es', 'ds']          # registers the caller expects back


def units(r):
    """the byte-sized pieces a register is made of, for overlap checks"""
    if r in PARTS:
        return set(PARTS[r])
    return {r}


class Err(Exception):
    pass


# ---------------------------------------------------------------- lexer

TOK = re.compile(r'''
  (?P<ws>\s+|//[^\n]*|/\*.*?\*/)
 |(?P<str>"(?:[^"\\]|\\.)*")
 |(?P<chr>'(?:[^'\\]|\\.)')
 |(?P<num>0[xX][0-9a-fA-F]+|0[bB][01]+|\d+)
 |(?P<id>[A-Za-z_][A-Za-z_0-9]*)
 |(?P<op><<=|>>=|\+=|-=|&=|\|=|\^=|==|!=|<=|>=|&&|\|\||\+\+|--|<<|>>|[{}()\[\];,:=+\-&|^~!<>*.])
''', re.S | re.X)


def lex(src, fname):
    out, pos, line = [], 0, 1
    while pos < len(src):
        m = TOK.match(src, pos)
        if not m:
            raise Err('%s:%d: cannot read %r' % (fname, line, src[pos:pos + 10]))
        k = m.lastgroup
        t = m.group(k)
        if k != 'ws':
            if k == 'num':
                v = int(t, 0)
                out.append(('num', v, line))
            elif k == 'chr':
                c = t[1:-1]
                c = {'\\n': '\n', "\\'": "'", '\\\\': '\\', '\\0': '\0'}.get(c, c)
                out.append(('num', ord(c), line))
            else:
                out.append((k, t, line))
        line += t.count('\n')
        pos = m.end()
    out.append(('eof', None, line))
    return out


# ---------------------------------------------------------------- operands

class Op:
    """kind: reg, imm, mem. width: 8, 16 or None (not known yet)"""

    def __init__(self, kind, width=None, reg=None, text=None, seg=None, base=None, disp=None):
        self.kind, self.width, self.reg, self.text = kind, width, reg, text
        self.seg, self.base, self.disp = seg, base or [], disp

    def att(self):
        if self.kind == 'reg':
            return '%' + self.reg
        if self.kind == 'imm':
            return '$' + self.text
        s = ('%' + self.seg + ':') if self.seg else ''
        d = self.disp or ''
        if self.base:
            return s + d + '(' + ','.join('%' + b for b in self.base) + ')'
        return s + (d or '0')

    def regs(self):
        if self.kind == 'reg':
            return [self.reg]
        if self.kind == 'mem':
            return list(self.base) + ([self.seg] if self.seg else [])
        return []

    def same(self, o):
        return self.kind == o.kind and self.att() == o.att()


def const_text(parts):
    """join constant terms ['sym', '+', '4'] into gas syntax, folding numbers"""
    num = 0
    syms = []
    sign = 1
    for p in parts:
        if p == '+':
            sign = 1
        elif p == '-':
            sign = -1
        elif isinstance(p, int):
            num += sign * p
        else:
            syms.append(('-' if sign < 0 else '+') + p)
    t = ''.join(syms).lstrip('+')
    if num or not t:
        t = (t + ('%+d' % num)) if t else str(num)
    return t


# ---------------------------------------------------------------- compiler

class Proc:
    def __init__(self, name):
        self.name = name
        self.vars = {}          # name -> register
        self.args = {}          # name -> (offset from bp, width)
        self.body = []          # assembly lines
        self.labels = {}        # source label -> asm label
        self.written = set()    # registers written
        self.bp_written = False
        self.tables = []
        self.src = []           # the a88 line of each body line
        self.raw = set()        # body lines from asm "..."
        self.defined = set()    # labels placed
        self.flags_from = -1    # body length after a statement whose flags mislead
        self.isr = False        # an interrupt proc: everything saved, iret
        self.dsk = False        # uses ds = data (the cell kept in the code segment)
        self.kind = 'proc'      # proc, isr, sub or entry
        self.contract = None    # a sub's or an entry routine's
        self.calls = {}         # index of a call line -> the callee's contract
        self.chains = []        # an interrupt proc's goto far: (label, target)
        self.rawdecl = {}       # index of an asm line -> its declared effects, or 'cont'
        self.stack = None       # an interrupt proc's own stack: (segment word, top)


class A88:
    def __init__(self, toks, fname, cpu, model='small', suffix='', tag=''):
        self.model, self.suffix, self.tag = model, suffix, tag
        self.pieces = []        # (routine name, its lines)
        self.t = toks
        self.i = 0
        self.expanding = []             # the macros being expanded, innermost last
        self.isrs = set()               # names of the interrupt procs (built once)
        self.subs = {}                  # sub name -> flow.Contract
        self.subnames = set()           # names of subs defined here (one piece per build)
        self.srcmap = {}                # routine name -> [(body line, a88 line)], for the listing
        self.procnames = []             # names of the procs, in the order of the source
        self.extseg = {}                # extern or data name -> the segment it lives in
        self.perbuild = set()           # data holding sub addresses: one copy per build
        self.decls = []                 # data: (name, seg, lines, per build?)
        self.fname = fname
        self.cpu = cpu
        self.consts = {}
        self.carrays = {}
        self.externs = {}       # name -> width of an element (8, 16, 32 far pointer)
        self.macros = {}
        self.data = []
        self.out = []
        self.n = 0
        self.p = None
        self.loops = []         # (continue label, break label)
        self.line0 = 0          # lines added in front of the source (tests)
        self.warnings = []

    # -- token helpers
    def peek(self, k=0):
        return self.t[min(self.i + k, len(self.t) - 1)]

    def at(self, v, k=0):
        tok = self.peek(k)
        return tok[1] == v and tok[0] in ('op', 'id')

    def take(self, v=None):
        tok = self.peek()
        if tok[0] == 'eof':
            self.err('the source ends too early' + (', %r expected' % v if v is not None else ''))
        if v is not None and not (tok[1] == v and tok[0] in ('op', 'id')):
            self.err('expected %r, found %r' % (v, tok[1]))
        self.i += 1
        return tok

    def ident(self):
        tok = self.take()
        if tok[0] != 'id':
            self.err('expected a name, found %r' % (tok[1],))
        return tok[1]

    def err(self, msg):
        raise Err('%s:%d: %s' % (self.fname, self.peek()[2], msg))

    def label(self):
        self.n += 1
        return '.La%s%d' % (self.tag, self.n)

    def emit(self, s):
        self.p.body.append('\t' + s)
        self.p.src.append(self.t[max(self.i - 1, 0)][2] - self.line0)

    def put(self, lab):
        self.p.body.append(lab + ':')
        self.p.src.append(self.t[max(self.i - 1, 0)][2] - self.line0)

    # -- top level
    def program(self):
        while self.peek()[0] != 'eof':
            w = self.ident()
            if w == 'const':
                n = self.ident()
                if self.at('['):            # const NAME[] = { a, b, ... };
                    self.take('[')
                    self.take(']')
                    self.take('=')
                    self.take('{')
                    vals = []
                    while not self.at('}'):
                        vals.append(self.cexpr())
                        if self.at(','):
                            self.take(',')
                    self.take('}')
                    self.carrays[n] = vals
                else:
                    self.take('=')
                    self.consts[n] = self.cexpr()
                self.take(';')
            elif w == 'extern':
                seg = None
                if self.peek()[1] in SEG and self.peek()[0] == 'id':
                    seg = self.take()[1]
                ty = self.ident()
                width = {'byte': 8, 'word': 16, 'far': 32}.get(ty)
                if not width:
                    self.err('extern needs byte, word or far')
                while True:
                    n = self.ident()
                    if n in R16 + R8 + SEG:
                        self.err('%s is a register: give it another name' % n)
                    if n in self.subs or any(d[0] == n for d in self.decls):
                        self.err('%s is already declared' % n)
                    if n in self.externs and (self.externs[n] != width or
                                              self.extseg.get(n) != (seg if seg != 'ds' else None)):
                        self.err('%s declared before as another kind of extern' % n)
                    if self.at('['):
                        self.take('[')
                        self.take(']')
                    self.externs[n] = width
                    if seg and seg != 'ds':
                        self.extseg[n] = seg
                    if not self.at(','):
                        break
                    self.take(',')
                self.take(';')
            elif w == 'data':
                self.data_decl()
            elif w == 'sub':
                self.sub()
            elif w == 'entry':
                self.proc(kind='entry')
            elif w == 'macro':
                n = self.ident()
                self.take('{')
                depth, toks = 1, []
                while True:
                    tok = self.take()
                    if tok[1] == '{' and tok[0] == 'op':
                        depth += 1
                    elif tok[1] == '}' and tok[0] == 'op':
                        depth -= 1
                        if depth == 0:
                            break
                    toks.append(tok)
                self.macros[n] = toks
            elif w == 'proc':
                self.proc()
            elif w == 'interrupt':
                if self.ident() != 'proc':
                    self.err('interrupt is followed by proc')
                self.proc(isr=True)
            else:
                self.err('expected const, extern, data, macro, proc, interrupt proc, sub or entry, found %r' % w)
        return self.finish()

    def new_name(self, n):
        if n in R16 + R8 + SEG:
            self.err('%s is a register: give it another name' % n)
        if n in self.externs or n in self.subs:
            self.err('%s is already declared' % n)

    def data_decl(self):
        """data [cs] byte|word name[n] = { v, ... };  data [cs] word name = v;
        values: constants or &name (+ k); what is not given is zero"""
        seg = None
        if self.peek()[1] in SEG and self.peek()[0] == 'id':
            seg = self.take()[1]
            if seg != 'cs':
                self.err('data lives in the data segment, or in the code segment with cs')
        ty = self.ident()
        width = {'byte': 8, 'word': 16}.get(ty)
        if not width:
            self.err('data is byte or word')
        n = self.ident()
        self.new_name(n)
        size = None
        if self.at('['):
            self.take('[')
            size = -1 if self.at(']') else self.cexpr()
            self.take(']')
            if size is not None and size == 0:
                self.err('a table of no values')
        vals, perbuild = [], False
        if self.at('='):
            self.take('=')
            many = self.at('{')
            if many:
                if size is None:
                    self.err('{ } gives a table: write %s[]' % n)
                self.take('{')
            while True:
                if self.at('&'):
                    self.take('&')
                    m = self.ident()
                    if width != 16:
                        self.err('an address takes a word')
                    if m in self.subs or m in self.perbuild:
                        perbuild = True
                        m = m + self.suffix
                    elif m not in self.externs:
                        self.err('&%s: not declared (a sub written further on is declared first: sub %s(...);)'
                                 % (m, m))
                    parts = [m]
                    while self.at('+') or self.at('-'):
                        parts.append(self.take()[1])
                        parts.append(self.cexpr())
                    vals.append(const_text(parts))
                else:
                    v = self.cexpr()
                    if not -(1 << (width - 1)) <= v < (1 << width):
                        self.err('%d does not fit in a %s' % (v, ty))
                    vals.append(str(v & ((1 << width) - 1)))
                if not many or not self.at(','):
                    break
                self.take(',')
                if self.at('}'):
                    break
            if many:
                self.take('}')
        self.take(';')
        if size == -1:
            if not vals:
                self.err('%s[]: the size comes from the values, and there are none' % n)
            size = len(vals)
        count = size if size is not None else 1
        if len(vals) > count:
            self.err('%s: %d values for %d places' % (n, len(vals), count))
        self.externs[n] = width
        if seg:
            self.extseg[n] = seg
        if perbuild:
            self.perbuild.add(n)
        lab = n + (self.suffix if perbuild else '')
        lines = ['\t.p2align\t1'] if width == 16 else []
        lines.append('%s:' % lab)
        d = '.word' if width == 16 else '.byte'
        for k in range(0, len(vals), 16):
            lines.append('\t%s\t%s' % (d, ', '.join(vals[k:k + 16])))
        if count > len(vals):
            lines.append('\t.fill\t%d, %d, 0' % (count - len(vals), width // 8))
        self.decls.append((n, seg, lines, perbuild))

    CREGS = ['ax', 'bx', 'cx', 'dx', 'si', 'di', 'bp', 'ds', 'es'] + R8

    def contract(self, name, ds='data'):
        """( in: regs; out: regs; clobbers: regs; ds: data|other|any; es: set ),
        any part left out; regs a list, - for none, flags for the four flags"""
        c = {'in': [], 'out': [], 'clobbers': [], 'ds': ds, 'es': False}
        self.take('(')
        seen = set()
        while not self.at(')'):
            k = self.ident()
            if k not in c:
                self.err('a contract has in, out, clobbers, ds, es: not %r' % k)
            if k in seen:
                self.err('%s given twice' % k)
            seen.add(k)
            self.take(':')
            if k == 'ds':
                v = self.ident()
                if v not in ('data', 'other', 'any'):
                    self.err('ds: data, other or any')
                c['ds'] = v
            elif k == 'es':
                if self.ident() != 'set':
                    self.err('es: set (or leave es out)')
                c['es'] = True
            elif self.at('-'):
                self.take('-')
            else:
                while True:
                    r = self.ident()
                    if r not in self.CREGS and r != 'flags':
                        self.err('%s is not a register a contract can name' % r)
                    if r in c[k]:
                        self.err('%s named twice' % r)
                    c[k].append(r)
                    if not self.at(','):
                        break
                    self.take(',')
            if not self.at(';'):
                break
            self.take(';')
        self.take(')')
        both = flow.Contract(outs=c['out']).outs & flow.Contract(clobbers=c['clobbers']).clobbers
        if both or ('flags' in c['out'] and 'flags' in c['clobbers']):
            self.err('a register both an output and clobbered')
        con = flow.Contract(c['in'], c['out'], c['clobbers'], c['ds'], c['es'], name=name)
        con.names = (c['in'], c['out'], c['clobbers'])
        return con

    def sub(self):
        """sub name(contract) { ... }: a routine for call, inside this file;
        sub name(contract); declares one written further on"""
        name = self.ident()
        con = self.contract(name)
        if name in self.subs:
            old = self.subs[name]
            if name in self.subnames or (old.ins, old.outs, old.clobbers, old.ds, old.es, old.in_flags,
                                         old.out_flags) != (con.ins, con.outs, con.clobbers, con.ds, con.es,
                                                            con.in_flags, con.out_flags):
                self.err('sub %s declared twice, or not as before' % name)
        else:
            self.new_name(name)
        self.subs[name] = con
        if self.at(';'):
            self.take(';')
            return
        self.subnames.add(name)
        self.proc(kind='sub', name=name, con=con)

    def cexpr(self):
        """a constant expression: numbers, consts, + - * << >> | & ~ ( )"""
        def prim():
            tok = self.take()
            if tok[0] == 'num':
                return tok[1]
            if tok[0] == 'id' and tok[1] in self.consts:
                return self.consts[tok[1]]
            if tok[0] == 'id' and tok[1] in self.carrays:
                self.take('[')
                k = expr()
                self.take(']')
                if not 0 <= k < len(self.carrays[tok[1]]):
                    self.err('%s[%d] is outside the table (%d values)' % (tok[1], k, len(self.carrays[tok[1]])))
                return self.carrays[tok[1]][k]
            if tok[1] == '(':
                v = expr()
                self.take(')')
                return v
            if tok[1] == '-':
                return -prim()
            if tok[1] == '~':
                return ~prim()
            self.i -= 1
            self.err('not a constant: %r' % (tok[1],))

        def expr(level=0):
            ops = [['|'], ['^'], ['&'], ['<<', '>>'], ['+', '-'], ['*']]
            if level == len(ops):
                return prim()
            v = expr(level + 1)
            while self.peek()[0] == 'op' and self.peek()[1] in ops[level] and self.const_at(1):
                o = self.take()[1]
                w = expr(level + 1)
                if o in ('<<', '>>') and not 0 <= w <= 31:
                    self.err('a constant shifted by %d' % w)
                v = {'|': lambda: v | w, '^': lambda: v ^ w, '&': lambda: v & w, '<<': lambda: v << w,
                     '>>': lambda: v >> w, '+': lambda: v + w, '-': lambda: v - w, '*': lambda: v * w}[o]()
                if not -(1 << 32) < v < 1 << 32:
                    self.err('a constant out of range: %d' % v)
            return v
        return expr()

    def cprim(self):
        tok = self.take()
        if tok[0] == 'num':
            return tok[1]
        if tok[0] == 'id' and tok[1] in self.consts:
            return self.consts[tok[1]]
        if tok[0] == 'id' and tok[1] in self.carrays:
            self.take('[')
            k = self.cexpr()
            self.take(']')
            return self.carrays[tok[1]][k]
        if tok[0] == 'op' and tok[1] == '-':
            return -self.cprim()
        if tok[0] == 'op' and tok[1] == '~':
            return ~self.cprim()
        self.i -= 1
        self.err('not a constant: %r' % (tok[1],))

    def const_paren(self, k=0):
        """do the brackets starting k tokens ahead hold a constant only"""
        depth = 0
        while True:
            tok = self.peek(k)
            if tok[0] == 'eof':
                return False
            if tok[0] == 'op' and tok[1] == '(':
                depth += 1
            elif tok[0] == 'op' and tok[1] == ')':
                depth -= 1
                if depth == 0:
                    return True
            elif tok[0] == 'id' and tok[1] not in self.consts and tok[1] not in self.carrays:
                return False
            k += 1

    def const_at(self, k):
        """does a constant start k tokens ahead (so that 8 - dl stops at 8)"""
        tok = self.peek(k)
        if tok[0] == 'num' or (tok[0] == 'id' and (tok[1] in self.consts or tok[1] in self.carrays)):
            return True
        if tok[0] == 'op' and tok[1] in ('-', '~'):
            return self.const_at(k + 1)
        if tok[0] == 'op' and tok[1] == '(':
            return self.const_at(k + 1)
        return False

    def is_const_start(self):
        tok = self.peek()
        return tok[0] == 'num' or (tok[0] == 'id' and (tok[1] in self.consts or tok[1] in self.carrays)) or \
            (tok[1] in ('-', '~', '(') and tok[0] == 'op')

    # -- procedures
    def proc(self, isr=False, kind=None, name=None, con=None):
        kind = kind or ('isr' if isr else 'proc')
        if name is None:
            name = self.ident()
            if kind in ('proc', 'isr', 'entry'):
                self.new_name(name)
                self.subs.pop(name, None)
        # an interrupt proc and an entry routine are built once, from the
        # 8088 build: under -mauto a stub would have to read a88_cpu186
        # through ds, which they cannot count on
        once = kind in ('isr', 'entry')
        p = self.p = Proc(name if once else name + self.suffix)
        p.base = name
        p.isr = kind == 'isr'
        p.kind = kind
        if kind == 'entry':
            con = self.contract(name)
        p.contract = con
        if kind == 'proc' and name not in self.procnames:
            self.procnames.append(name)
        if kind in ('sub', 'entry'):
            self.block()
            self.p.end = self.label()
            self.finish_proc()
            return
        self.take('(')
        if isr and not self.at(')'):
            self.err('an interrupt proc takes no arguments')
        off = 6 if self.model in ('medium', 'flat') else 4      # a far call pushes cs too
        while not self.at(')'):
            ty = self.ident()
            width = {'byte': 8, 'word': 16}.get(ty)
            if not width:
                self.err('arguments are byte or word')
            an = self.ident()
            if an in R16 + R8 + SEG:
                self.err('%s is a register: give the argument another name' % an)
            p.args[an] = (off, width)
            off += 2
            if self.at(','):
                self.take(',')
        self.take(')')
        if self.at('stack'):
            # interrupt proc t() stack(seg, top): its own stack, taken before
            # anything is pushed and given back before iret
            if not isr:
                self.err('stack(...) is for interrupt procs')
            self.take()
            self.take('(')
            sg = self.operand()
            self.take(',')
            top = self.operand()
            self.take(')')
            if not (sg.kind == 'mem' and sg.seg == 'cs' and sg.width == 16):
                self.err('the stack segment is a word in the code segment (extern cs word or data cs word)')
            if not (top.kind == 'imm' or (top.kind == 'mem' and top.seg == 'cs' and top.width == 16)):
                self.err('the top of the stack is a constant or a word in the code segment')
            p.stack = (sg.att(), top.att())
        self.block()
        self.p.end = self.label()
        self.finish_proc()

    def block(self):
        self.take('{')
        while not self.at('}'):
            self.stmt()
        self.take('}')

    def body_or_stmt(self):
        if self.at('{'):
            self.block()
        else:
            self.stmt()

    # -- operand parsing
    def operand(self, width=None):
        """reg | var | arg | const | &sym | [seg:] [byte|word] sym[index] | [seg:] byte|word [index]"""
        p = self.p
        seg = None
        if self.peek()[0] == 'id' and self.peek()[1] in SEG and self.at(':', 1):
            seg = self.take()[1]
            self.take(':')
        tok = self.peek()
        if tok[0] == 'op' and tok[1] == '&':
            self.take('&')
            n = self.ident()
            if n in self.subs or n in self.perbuild:
                n = n + self.suffix
            if self.at('['):            # &sym[reg + k]: an address worked out by LEA
                m = self.memref(None, 16, n)
                m.kind = 'addr'
                return m
            parts = [n]
            while self.at('+') or self.at('-'):
                parts.append(self.take()[1])
                parts.append(self.cexpr())
            return Op('imm', width, text=const_text(parts))
        if self.is_const_start() and seg is None:
            # one value only: in x = y | 1 + 2 the operators apply left to
            # right, so a constant worked out from others is written in
            # brackets, (WC * 2), which cannot be read two ways
            if self.at('('):
                if not self.const_paren():
                    self.err('brackets here hold a constant only')
                v = self.cexpr()
            else:
                v = self.cprim()
            return Op('imm', width, text=str(v))
        n = self.ident()
        ty = None
        if n in ('byte', 'word'):
            ty = 8 if n == 'byte' else 16
            if self.at('['):
                return self.memref(seg, ty, None)
            n = self.ident()
        if not seg and not ty:
            if n in R16 or n in R8 or n in SEG:
                return Op('reg', 8 if n in R8 else 16, reg=n)
            if n in p.vars:
                r = p.vars[n]
                return Op('reg', 8 if r in R8 else 16, reg=r)
            if n in p.args:
                o, w = p.args[n]
                if p.bp_written:
                    self.err('argument %s read after bp was changed' % n)
                return Op('mem', w, base=['bp'], disp=str(o))
        if n in self.externs:
            w = ty or self.externs[n]
            if w == 32:
                w = 16
            home = self.extseg.get(n)
            if seg and home and seg != home and not (seg == 'ds' and home is None):
                self.err('%s lives in %s, not in %s' % (n, home, seg))
            if seg == 'ds' and home:
                self.err('%s lives in %s, not in ds' % (n, home))
            seg = seg or home
            decl = self.externs[n]
            if n in self.perbuild:
                n = n + self.suffix
            if self.at('.') and self.peek(1)[1] in ('w', 'b') and self.at('[', 2):
                # name.w[k]: the k-th word (offset 2k); name.b[k]: the k-th byte
                self.take('.')
                unit = self.take()[1]
                self.take('[')
                k = self.cexpr()
                self.take(']')
                off = 2 * k if unit == 'w' else k
                return Op('mem', ty or (16 if unit == 'w' else 8), seg=seg, disp=const_text([n, '+', off]))
            if self.at('['):
                m = self.memref(seg, w, n)
                # w[1] on a table of words reads across two of them: the index
                # counts bytes, so this is refused unless byte or word is written
                if not ty and decl in (16, 32) and not m.base:
                    tail = m.disp[len(n):]
                    try:
                        odd = int(tail or '0', 0) & 1
                    except ValueError:
                        odd = 0
                    if odd:
                        self.err('%s%s: an odd offset in a table of words (the index counts bytes: write %s.w[k] '
                                 'for the k-th word, or byte or word in front to mean this offset)' %
                                 (n, '[' + tail.lstrip('+') + ']', n))
                return m
            return Op('mem', w, seg=seg, disp=n)
        self.err('unknown name %r' % n)

    def memref(self, seg, width, sym):
        self.take('[')
        base, parts = [], ([sym] if sym else [])
        sign = '+'
        while True:
            if self.peek()[0] == 'id' and self.peek()[1] in R16 + R8 + SEG and self.peek()[1] not in ('bx', 'bp', 'si', 'di'):
                self.err('%s cannot address memory: bx, bp, si, di can' % self.peek()[1])
            if self.peek()[0] == 'id' and self.peek()[1] in ('bx', 'bp', 'si', 'di') + tuple(self.p.vars):
                n = self.take()[1]
                r = self.p.vars.get(n, n)
                if r not in ('bx', 'bp', 'si', 'di'):
                    self.err('%s (%s) cannot address memory: bx, bp, si, di can' % (n, r))
                if sign == '-':
                    self.err('a register cannot be subtracted in an address')
                base.append(r)
            else:
                parts += [sign, self.cexpr()]
            if self.at('+') or self.at('-'):
                sign = self.take()[1]
                continue
            break
        self.take(']')
        if len(base) > 2 or (len(base) == 2 and not ({base[0], base[1]} & {'bx', 'bp'} and {base[0], base[1]} & {'si', 'di'})):
            self.err('an address takes at most one of bx, bp and one of si, di')
        base.sort(key=lambda r: r not in ('bx', 'bp'))
        disp = const_text(parts) if parts else ''
        if disp == '0':
            disp = ''
        return Op('mem', width, seg=seg, base=base, disp=disp)

    # -- checks and emission
    def wrote(self, regs, implicit=False, stmt=''):
        for r in regs:
            if r == 'bp':
                self.p.bp_written = True
            self.p.written.add(FULL.get(r, r))
            if implicit and (r not in ('si', 'di', 'cx') or stmt == 'the call'):    # pointers and counts move on purpose
                for v, vr in self.p.vars.items():
                    if units(vr) & units(r):
                        self.err('%s also writes %s, where variable %s lives' % (stmt, r, v))

    def ins(self, mnem, *ops, width=None):
        w = width
        for o in ops:
            if o.kind == 'reg' and o.reg not in SEG:
                w = o.width
        if w is None:
            for o in ops:
                if o.width:
                    w = o.width
        suffix = ''
        if mnem in ('mov', 'add', 'sub', 'and', 'or', 'xor', 'cmp', 'test', 'adc', 'sbb', 'mul', 'imul', 'div',
                    'idiv', 'inc', 'dec', 'neg', 'not', 'shl', 'shr', 'sar', 'rol', 'ror', 'rcl', 'rcr', 'xchg'):
            if w is None:
                self.err('size not known: write byte or word')
            if not any(o.kind == 'reg' and o.reg in SEG for o in ops):
                suffix = 'b' if w == 8 else 'w'
        self.emit('%s%s\t%s' % (mnem, suffix, ',\t'.join(o.att() for o in ops)))

    # -- statements
    def stmt(self):
        tok = self.peek()
        if tok[0] != 'id' and not (tok[0] == 'op' and tok[1] in ('++', '--')):
            if tok[0] == 'op' and tok[1] == '{':
                self.block()
                return
            self.err('unexpected %r' % (tok[1],))
        w = tok[1]
        p = self.p
        if w == 'var':
            self.take()
            while True:
                n = self.ident()
                if n in R16 + R8 + SEG:
                    self.err('%s is a register: give the variable another name' % n)
                self.take(':')
                r = self.ident()
                if r not in R16 + R8 + SEG or r == 'sp':
                    self.err('%s is not a register a variable can use' % r)
                for v, vr in p.vars.items():
                    if units(vr) & units(r):
                        self.err('%s and %s would share %s' % (n, v, r))
                p.vars[n] = r
                if not self.at(','):
                    break
                self.take(',')
            self.take(';')
            return
        if w == 'free':                 # free a, b; : the registers can be used again
            self.take()
            while True:
                n = self.ident()
                if n not in p.vars:
                    self.err('%s is not a variable' % n)
                del p.vars[n]
                if not self.at(','):
                    break
                self.take(',')
            self.take(';')
            return
        if w in self.macros and self.at(';', 1):
            if w in self.expanding:
                self.err('macro %s uses itself' % w)
            self.take()
            self.take(';')
            save = self.t, self.i
            self.t = self.macros[w] + [('eof', None, tok[2])]
            self.i = 0
            self.expanding.append(w)
            while self.peek()[0] != 'eof':
                self.stmt()
            self.expanding.pop()
            self.t, self.i = save
            return
        if w == 'if':
            self.take()
            self.take('(')
            no, end = self.label(), None
            start = self.i
            self.skip_paren()
            if self.at('goto') and self.peek(1)[0] == 'id' and self.at(';', 2) and not self.at('else', 3):
                self.take()
                target = self.plabel(self.ident())
                self.take(';')
                after = self.i
                self.i = start
                self.cond_jump(True, target)
                self.i = after
                return
            self.i = start
            self.cond_jump(False, no)
            self.take(')')
            self.body_or_stmt()
            if self.at('else'):
                self.take()
                end = self.label()
                self.emit('jmp\t' + end)
                self.put(no)
                self.body_or_stmt()
                self.put(end)
            else:
                self.put(no)
            return
        if w == 'while':
            self.take()
            top, test, out = self.label(), self.label(), self.label()
            self.take('(')
            save = self.i
            self.skip_paren()
            self.emit('jmp\t' + test)
            self.put(top)
            self.loops.append((test, out))
            self.body_or_stmt()
            self.loops.pop()
            after = self.i
            self.i = save
            self.put(test)
            self.cond_jump(True, top)
            self.i = after
            self.put(out)
            return
        if w == 'do':
            self.take()
            top, test, out = self.label(), self.label(), self.label()
            self.put(top)
            self.loops.append((test, out))
            self.body_or_stmt()
            self.loops.pop()
            self.take('while')
            self.take('(')
            self.put(test)
            self.cond_jump(True, top)
            self.take(')')
            self.take(';')
            self.put(out)
            return
        if w == 'forever':
            self.take()
            top, out = self.label(), self.label()
            self.put(top)
            self.loops.append((top, out))
            self.body_or_stmt()
            self.loops.pop()
            self.emit('jmp\t' + top)
            self.put(out)
            return
        if w == 'loop':                 # loop { } : cx times, with LOOP
            self.take()
            top, test, out = self.label(), self.label(), self.label()
            for v, vr in p.vars.items():
                if units(vr) & units('cx') and vr != 'cx':
                    self.err('loop counts in cx, where variable %s lives' % v)
            self.emit('testw\t%cx,\t%cx')      # cx = 0: no turn at all, not 65536
            self.emit('jz\t' + out)
            self.put(top)
            self.loops.append((test, out))
            self.body_or_stmt()
            self.loops.pop()
            self.put(test)
            self.emit('loop\t' + top)
            self.put(out)
            self.wrote(['cx'])
            return
        if w == 'repeat':               # repeat N [as i] { } : unrolled
            self.take()
            n = self.cexpr()
            var = None
            if self.at('as'):
                self.take()
                var = self.ident()
            start = self.i
            for k in range(n):
                self.i = start
                old = self.consts.get(var) if var else None
                if var:
                    self.consts[var] = k
                self.body_or_stmt()
                if var:
                    if old is None:
                        del self.consts[var]
                    else:
                        self.consts[var] = old
            return
        if w in ('break', 'continue'):
            self.take()
            self.take(';')
            if not self.loops:
                self.err(w + ' outside a loop')
            self.emit('jmp\t' + self.loops[-1][0 if w == 'continue' else 1])
            return
        if w == 'call':
            self.take()
            self.call()
            return
        if w == 'goto' and (self.at('far', 1) or self.goto_indirect()):
            self.take()
            self.goto_far_or_indirect()
            return
        if w == 'goto':
            self.take()
            n = self.ident()
            if self.at('['):            # goto table[reg]
                self.take('[')
                r = self.ident()
                r = p.vars.get(r, r)
                self.take(']')
                if r not in ('bx', 'si', 'di'):
                    self.err('a jump table is indexed by bx, si or di')
                # medium model: the table sits in the routine's own code segment
                self.emit('jmp\t*%s%s(%%%s)' % ('%cs:' if self.model in ('medium', 'flat') else '', self.tlabel(n), r))
            else:
                self.emit('jmp\t' + self.plabel(n))
            self.take(';')
            return
        if w == 'return':
            self.take()
            self.take(';')
            if p.kind == 'entry':
                self.err('an entry routine does not return: it leaves with goto far or an indirect goto')
            self.emit('jmp\t.Lret_' + p.name)
            return
        if w == 'table':                # table name default L { n: L, ... }
            self.take()
            n = self.ident()
            self.take('default')
            d = self.ident()
            ent = {}
            self.take('{')
            while not self.at('}'):
                k = self.cexpr()
                self.take(':')
                ent[k] = self.ident()
                if self.at(','):
                    self.take(',')
            self.take('}')
            p.tables.append((n, d, ent))
            return
        if w == 'asm':
            self.take()
            s = self.take()
            if s[0] != 'str':
                self.err('asm takes a string')
            decl = None
            # asm "..." reads(...) writes(...): what the lines read and write;
            # then the flow checks go on after them, and an interrupt proc
            # saves only what they write
            while self.at('reads') or self.at('writes'):
                k = self.take()[1]
                if decl is None:
                    decl = {'reads': [], 'writes': []}
                if decl[k]:
                    self.err('%s given twice' % k)
                self.take('(')
                while not self.at(')'):
                    r = self.ident()
                    if r not in self.CREGS and r != 'flags':
                        self.err('%s is not a register asm can declare' % r)
                    decl[k].append(r)
                    if self.at(','):
                        self.take(',')
                self.take(')')
            self.take(';')
            lines = s[1][1:-1].split('\\n')
            for k, line in enumerate(lines):
                prev = lines[k - 1] if k else ''
                if re.search(r'\brep(n?e|n?z)?\b', line) and \
                        (re.search(r'%?\b[cdes]s\b\s*:?', line.split(None, 1)[-1] if len(line.split()) > 1 else '') or
                         re.fullmatch(r'\s*(%?[cdes]s:?|seg\s+%?[cdes]s|\.byte\s+0x(2e|26|36|3e))\s*', prev)):
                    self.err('asm: rep with a segment prefix: on the 8086 and 8088 an interrupt during the '
                             'repetition loses the prefix; set the segment register instead')
            first = True
            for line in lines:
                self.emit(line.replace('\\t', '\t'))
                k = len(self.p.body) - 1
                self.p.raw.add(k)
                if decl is not None:
                    if first:
                        c = flow.Contract(decl['reads'], decl['writes'], name='asm')
                        c.names = (decl['reads'], decl['writes'], [])
                        self.p.rawdecl[k] = c
                        self.wrote([r for r in decl['writes'] if r != 'flags'])
                    else:
                        self.p.rawdecl[k] = 'cont'
                first = False
            return
        if w == 'int' and not self.at('=', 1) and self.peek(1)[0] in ('num', 'id', 'op'):
            # int n [contract]: a software interrupt, its registers declared
            # as for a call; with none, it may change every register
            self.take()
            n = self.cexpr()
            if not 0 <= n <= 255:
                self.err('int takes 0 to 255')
            if self.at('('):
                con = self.contract('int 0x%x' % n, ds='any')
            elif self.at('like'):
                self.take()
                m = self.ident()
                if m not in self.subs:
                    self.err('like %s: no sub of that name' % m)
                con = self.subs[m]
            else:
                con = flow.unknown_contract()
                con.names = ([], [], [r for r in self.CREGS if r not in R8])
            self.take(';')
            c2 = flow.Contract()
            c2.__dict__.update(con.__dict__)
            c2.nodf = True
            self.emit('int\t$%d' % n)
            p.calls[len(p.body) - 1] = c2
            self.called(c2)
            return
        if w == 'iret' and self.at(';', 1) and p.kind != 'entry':
            self.err('iret ends an entry routine; an interrupt proc ends with its own')
        if self.peek(1)[0] == 'op' and self.peek(1)[1] == ':' and w not in SEG:
            self.take()
            self.take(':')
            if w in self.p.defined:
                self.err('label %s placed twice' % w)
            self.p.defined.add(w)
            self.put(self.plabel(w))
            return
        if self.intrinsic():
            return
        self.assign()
        self.take(';')

    def goto_indirect(self):
        """does goto go through a register or memory word (not to a label)"""
        t1, t2 = self.peek(1), self.peek(2)
        if t1[0] != 'id':
            return False
        if t1[1] in SEG and t2[1] == ':':
            return True
        if t1[1] == 'word' or t1[1] in R16 or t1[1] in self.p.vars:
            return True
        return t1[1] in self.externs

    def goto_far_or_indirect(self):
        p = self.p
        far = self.at('far')
        if far:
            self.take()
        x = self.operand()
        self.take(';')
        if far:
            if x.kind != 'mem':
                self.err('goto far goes through a far pointer in memory')
            if p.kind == 'isr':
                # leave through the old handler: every saved register back
                # first, then the far jump; ds is the interrupted code's by
                # then, so the pointer must be reached through cs
                if x.seg != 'cs':
                    self.err('goto far in an interrupt proc reads its pointer through cs (extern cs far ...)')
                lab = '.Lchain_%s_%d' % (p.name, len(p.chains))
                p.chains.append((lab, x.att()))
                self.emit('jmp\t' + lab)
                return
            if p.kind != 'entry':
                self.err('goto far leaves the routine without its return: only in an entry routine or an '
                         'interrupt proc')
            self.emit('ljmp\t*' + x.att())
            return
        if p.kind != 'entry':
            self.err('an indirect goto leaves the routine: only in an entry routine (a jump table is goto table[reg])')
        if x.kind == 'reg' and (x.reg not in R16 or x.reg == 'sp'):
            self.err('goto through a 16-bit register')
        if x.kind == 'imm' or (x.kind == 'mem' and x.width != 16):
            self.err('goto through a register or a word in memory')
        self.emit('jmp\t*' + x.att())

    def call(self):
        """call sub;  call far ptr [as int] [contract];  call reg-or-word [contract]
        contract: ( in: ...; out: ...; clobbers: ... ) or like sub; none: the
        callee may change every register"""
        p = self.p
        if self.peek()[0] == 'id' and self.peek()[1] in self.subs and self.at(';', 1):
            n = self.take()[1]
            self.take(';')
            if p.kind == 'isr' and False:
                pass
            con = self.subs[n]
            self.emit('call\t%s%s' % (n, self.suffix))
            p.calls[len(p.body) - 1] = con
            self.called(con)
            return
        far = self.at('far')
        if far:
            self.take()
        x = self.operand()
        as_int = False
        if self.at('as'):
            self.take()
            if self.ident() != 'int' or not far:
                self.err('call far ... as int: a call to an interrupt handler')
            as_int = True
        if self.at('('):
            con = self.contract('the routine called')
        elif self.at('like'):
            self.take()
            n = self.ident()
            if n not in self.subs:
                self.err('like %s: no sub of that name' % n)
            con = self.subs[n]
        else:
            con = flow.unknown_contract()
            con.names = ([], [], [r for r in self.CREGS if r not in R8])
        self.take(';')
        if far:
            if x.kind != 'mem':
                self.err('call far goes through a far pointer in memory')
            if as_int:
                self.emit('pushfw')
                c2 = flow.Contract()
                c2.__dict__.update(con.__dict__)
                c2.pops = 1
                con = c2
            self.emit('lcall\t*' + x.att())
        else:
            if x.kind == 'reg' and (x.reg not in R16 or x.reg == 'sp'):
                self.err('call through a 16-bit register')
            if x.kind == 'imm' or (x.kind == 'mem' and x.width != 16):
                self.err('call through a register, a word in memory, or a sub by name')
            self.emit('call\t*' + x.att())
        p.calls[len(p.body) - 1] = con
        self.called(con)

    def called(self, con):
        """a call changes the callee's outputs and clobbers: a variable in
        one of them is refused, as for any instruction writing a register"""
        ins, outs, clob = con.names
        self.wrote([r for r in clob if r != 'flags'], implicit=True, stmt='the call')
        self.wrote([r for r in outs if r != 'flags'])

    def skip_paren(self):
        depth = 1
        while depth:
            tok = self.take()
            if tok[0] == 'op' and tok[1] == '(':
                depth += 1
            elif tok[0] == 'op' and tok[1] == ')':
                depth -= 1

    def plabel(self, n):
        if n not in self.p.labels:
            self.p.labels[n] = '.L%s_%s' % (self.p.name, n)
        return self.p.labels[n]

    def tlabel(self, n):
        return '%s_%s' % (self.p.name, n)

    INTR = {
        # name: (instruction, registers written, registers read)
        'lodsb': ('lodsb', ['al', 'si'], ['si', 'ds']), 'lodsw': ('lodsw', ['ax', 'si'], ['si', 'ds']),
        'stosb': ('stosb', ['di'], ['al', 'di', 'es']), 'stosw': ('stosw', ['di'], ['ax', 'di', 'es']),
        'movsb': ('movsb', ['si', 'di'], ['si', 'di', 'ds', 'es']), 'movsw': ('movsw', ['si', 'di'], ['si', 'di', 'ds', 'es']),
        'rep_movsb': ('rep movsb', ['si', 'di', 'cx'], []), 'rep_movsw': ('rep movsw', ['si', 'di', 'cx'], []),
        'rep_stosb': ('rep stosb', ['di', 'cx'], []), 'rep_stosw': ('rep stosw', ['di', 'cx'], []),
        'cld': ('cld', [], []), 'std': ('std', [], []), 'clc': ('clc', [], []), 'stc': ('stc', [], []),
        'cmc': ('cmc', [], []), 'cbw': ('cbw', ['ah'], ['al']), 'cwd': ('cwd', ['dx'], ['ax']),
        'lahf': ('lahf', ['ah'], []), 'sahf': ('sahf', [], ['ah']), 'nop': ('nop', [], []),
        'cli': ('cli', [], []), 'sti': ('sti', [], []),
        'pushf': ('pushfw', [], []), 'popf': ('popfw', [], []), 'hlt': ('hlt', [], []), 'iret': ('iret', [], []),
        'cmpsb': ('cmpsb', ['si', 'di'], []), 'cmpsw': ('cmpsw', ['si', 'di'], []),
        'scasb': ('scasb', ['di'], []), 'scasw': ('scasw', ['di'], []),
        'repe_cmpsb': ('repe cmpsb', ['si', 'di', 'cx'], []), 'repe_cmpsw': ('repe cmpsw', ['si', 'di', 'cx'], []),
        'repne_cmpsb': ('repne cmpsb', ['si', 'di', 'cx'], []), 'repne_cmpsw': ('repne cmpsw', ['si', 'di', 'cx'], []),
        'repe_scasb': ('repe scasb', ['di', 'cx'], []), 'repe_scasw': ('repe scasw', ['di', 'cx'], []),
        'repne_scasb': ('repne scasb', ['di', 'cx'], []), 'repne_scasw': ('repne scasw', ['di', 'cx'], []),
    }

    def intrinsic(self):
        w = self.peek()[1]
        if self.peek()[0] != 'id':
            return False
        if w == 'ds' and self.at('=', 1) and self.peek(2)[0] == 'id' and self.peek(2)[1] == 'data' \
                and self.at(';', 3):
            if not self.p.isr:
                self.err('ds = data is for interrupt procs (in a proc, ds already holds the data)')
            for _ in range(4):
                self.take()
            self.wrote(['ds'])
            if self.model == 'flat':        # the data is the code segment
                self.emit('push\t%cs')
                self.emit('pop\t%ds')
                return True
            self.p.dsk = True
            self.emit('movw\t%%cs:%s__dsk,\t%%ds' % self.p.name)
            return True
        if w in ('in', 'out') and self.at('(', 1):
            self.take()
            self.take('(')
            ops = [self.operand()]
            while self.at(','):
                self.take(',')
                ops.append(self.operand())
            self.take(')')
            self.take(';')
            if len(ops) != 2:
                self.err('%s takes two operands' % w)
            data, port = (ops[0], ops[1]) if w == 'in' else (ops[1], ops[0])
            if not (data.kind == 'reg' and data.reg in ('al', 'ax')):
                self.err('%s moves al or ax' % w)
            if port.kind == 'reg':
                if port.reg != 'dx':
                    self.err('a port is a number from 0 to 255 or dx')
                pt = '%dx'
            else:
                try:
                    k = int(port.text, 0) if port.kind == 'imm' else -1
                except ValueError:
                    k = -1
                if not 0 <= k <= 255:
                    self.err('a port is a number from 0 to 255 or dx')
                pt = '$%d' % k
            sz = 'b' if data.reg == 'al' else 'w'
            if w == 'in':
                self.wrote([data.reg])
                self.emit('in%s\t%s,\t%%%s' % (sz, pt, data.reg))
            else:
                self.emit('out%s\t%%%s,\t%s' % (sz, data.reg, pt))
            return True
        if w in self.INTR and self.at(';', 1):
            self.take()
            self.take(';')
            ins, wr, rd = self.INTR[w]
            self.wrote(wr, implicit=True, stmt=w)
            self.emit(ins)
            return True
        if w in ('mul', 'imul', 'div', 'idiv') and self.at('(', 1):
            self.take()
            self.take('(')
            x = self.operand()
            self.take(')')
            self.take(';')
            if x.kind == 'imm' or (x.kind == 'reg' and x.reg in SEG):
                self.err('%s takes a register or memory (no constant on the 8088)' % w)
            if x.width is None:
                self.err('size not known: write byte or word')
            self.wrote(['ax'] + (['dx'] if x.width == 16 else []), implicit=True, stmt=w)
            self.ins(w, x)
            return True
        if w in ('push', 'pop', 'les', 'lds', 'swap', 'neg', 'not', 'rcl', 'rcr', 'rol', 'ror', 'sar') \
                and self.at('(', 1):
            self.take()
            self.take('(')
            ops = [self.operand()]
            while self.at(','):
                self.take(',')
                ops.append(self.operand())
            self.take(')')
            self.take(';')
            self.intrinsic_args(w, ops)
            if w == 'push':
                if ops[0].kind == 'imm' and self.cpu != '186':
                    self.err('push of a constant needs -m186')
                self.emit('push%s\t%s' % ('' if ops[0].kind == 'reg' else 'w', ops[0].att()))
            elif w == 'pop':
                self.wrote(ops[0].regs() if ops[0].kind == 'reg' else [])
                self.emit('pop%s\t%s' % ('' if ops[0].kind == 'reg' else 'w', ops[0].att()))
            elif w in ('les', 'lds'):
                r, m = ops
                self.wrote([r.reg, 'es' if w == 'les' else 'ds'], implicit=False)
                if w == 'les' and any(units(vr) & {'es'} for vr in self.p.vars.values()):
                    self.err('les writes es, where a variable lives')
                self.emit('%s\t%s,\t%%%s' % (w, m.att(), r.reg))
            elif w == 'swap':
                a, b = ops
                self.wrote(a.regs() if a.kind == 'reg' else [])
                self.wrote(b.regs() if b.kind == 'reg' else [])
                self.ins('xchg', a, b)
            elif w in ('neg', 'not'):
                self.wrote(ops[0].regs() if ops[0].kind == 'reg' else [])
                self.ins(w, ops[0])
            else:                       # rcl(x[, n]) and the other rotations
                x = ops[0]
                n = ops[1] if len(ops) > 1 else Op('imm', text='1')
                self.shift(w, x, n)
            return True
        return False

    def intrinsic_args(self, w, ops):
        """the operands an instruction takes: refused here with a88's own
        message, before the assembler would refuse them or (worse) take
        them in another sense"""
        want = {'push': (1, 1), 'pop': (1, 1), 'les': (2, 2), 'lds': (2, 2), 'swap': (2, 2),
                'neg': (1, 1), 'not': (1, 1)}.get(w, (1, 2))
        if not want[0] <= len(ops) <= want[1]:
            self.err('%s takes %s' % (w, {(1, 1): 'one operand', (2, 2): 'two operands'}.get(want, 'one or two operands')))

        def reg16(o):
            return o.kind == 'reg' and o.reg in R16
        x = ops[0]
        if w == 'push':
            if x.kind == 'reg' and x.reg in R8:
                self.err('push takes a 16-bit register')
        elif w == 'pop':
            if x.kind == 'imm' or (x.kind == 'reg' and x.reg in R8) or (x.kind == 'reg' and x.reg == 'cs'):
                self.err('pop takes a 16-bit register (not cs) or a memory word')
        elif w in ('les', 'lds'):
            if not reg16(x) or x.reg == 'sp' or ops[1].kind != 'mem':
                self.err('%s takes a 16-bit register and a far pointer in memory' % w)
        elif w == 'swap':
            a, b = ops
            if 'imm' in (a.kind, b.kind) or any(o.kind == 'reg' and o.reg in SEG for o in ops):
                self.err('swap takes registers or memory, not constants or segment registers')
            if a.kind == 'mem' and b.kind == 'mem':
                self.err('swap of two memory operands')
            ra = [o for o in ops if o.kind == 'reg']
            if len(ra) == 2 and (a.reg in R8) != (b.reg in R8):
                self.err('swap of an 8-bit and a 16-bit register')
        else:                           # neg, not, the rotations
            if x.kind == 'imm' or (x.kind == 'reg' and x.reg in SEG):
                self.err('%s takes a register or memory' % w)

    def shift(self, m, x, n):
        if x.kind == 'reg':
            self.wrote([x.reg])
        if n.kind == 'reg':
            if n.reg != 'cl':
                self.err('a shift by a register counts in cl')
            self.ins(m, n, x, width=x.width)
            return
        if n.kind != 'imm':
            self.err('a shift counts by a constant or by cl')
        try:
            k = int(n.text, 0)
        except ValueError:
            self.err('a shift counts by a number, not by %s' % n.text)
        if not 0 <= k <= 31:
            self.err('a shift by %d' % k)
        if k == 0:
            return
        if self.cpu == '186' and k > 1:
            self.ins(m, n, x)
            return
        for _ in range(k):
            self.ins(m, Op('imm', text='1'), x)

    def assign(self):
        if self.at('++') or self.at('--'):
            o = self.take()[1]
            x = self.operand()
            self.wrote(x.regs() if x.kind == 'reg' else [])
            self.ins('inc' if o == '++' else 'dec', x)
            return
        if self.at('flags') and self.at('=', 1):    # flags = ah: SAHF
            self.take()
            self.take('=')
            y = self.operand()
            if not (y.kind == 'reg' and y.reg == 'ah'):
                self.err('the flags are set from ah')
            self.emit('sahf')
            return
        x = self.operand()
        tok = self.take()
        o = tok[1]
        if x.kind == 'imm':
            self.err('cannot assign to a constant')
        if x.kind == 'reg':
            self.wrote([x.reg])
        if o in ('++', '--'):
            self.ins('inc' if o == '++' else 'dec', x)
            return
        ops = {'+=': 'add', '-=': 'sub', '&=': 'and', '|=': 'or', '^=': 'xor', '<<=': 'shl', '>>=': 'shr',
               '+': 'add', '-': 'sub', '&': 'and', '|': 'or', '^': 'xor', '<<': 'shl', '>>': 'shr'}
        if o in ('+=', '-=') and self.at('carry'):          # x += carry: ADC x, 0
            self.take()
            self.ins('adc' if o == '+=' else 'sbb', Op('imm', text='0'), x)
            return
        if o in ops and o.endswith('='):
            y = self.operand(x.width)
            if o in ('+=', '-=') and self.at('+') and self.at('carry', 1):     # x += y + carry: ADC
                self.take()
                self.take()
                self.check2(x, y)
                self.ins('adc' if o == '+=' else 'sbb', y, x)
                return
            self.binop(o[:-1], x, y)
            return
        if o != '=':
            self.err('expected =, found %r' % o)
        # a = b = ...: the right side into b, then b into a
        save = self.i
        try:
            y = self.operand()
            chained = self.at('=') and y.kind != 'imm'
        except Err:
            chained = False
        if chained:
            self.take('=')
            if y.kind == 'reg':
                self.wrote([y.reg])
            self.rhs(y)
            self.move(x, y)
            return
        self.i = save
        self.rhs(x)

    BIN = {'+': 'add', '-': 'sub', '&': 'and', '|': 'or', '^': 'xor', '<<': 'shl', '>>': 'shr'}

    def rhs(self, x):
        """the right side of x = ...: unary ~ and - in front, a first value
        (or a chain in brackets), then operators applied left to right; x
        is the only register used, each operator one instruction"""
        if self.at('flags'):            # ah = flags: LAHF (S, Z, A, P, C in the Z80's places)
            self.take()
            if not (x.kind == 'reg' and x.reg == 'ah'):
                self.err('the flags are read into ah')
            self.emit('lahf')
            return
        if self.at('sext'):             # ax = sext(al): CBW
            self.take()
            self.take('(')
            y = self.operand()
            self.take(')')
            if not (x.kind == 'reg' and x.reg == 'ax' and y.kind == 'reg' and y.reg == 'al'):
                self.err('sext extends al into ax')
            self.emit('cbw')
            return
        un = []
        while self.at('~') or (self.at('-') and not (self.peek(1)[0] == 'num' or
                                                     self.peek(1)[1] in self.consts or
                                                     self.peek(1)[1] in self.carrays)):
            un.append(self.take()[1])
        if self.at('(') and not self.const_paren():
            self.take('(')
            self.rhs(x)
            self.take(')')
            first_is_x = True
        else:
            y = self.operand(x.width)
            first_is_x = y.same(x)
            if self.peek()[0] == 'op' and self.peek()[1] in self.BIN:
                # x = y op x: when op is commutative, start from x
                k = self.i
                o2 = self.take()[1]
                z = self.operand(x.width)
                rest = self.peek()[0] == 'op' and self.peek()[1] in self.BIN
                if z.same(x) and not first_is_x and o2 in ('+', '&', '|', '^') and not rest and not un:
                    self.binop(o2, x, y)
                    return
                self.i = k
            if not first_is_x:
                self.move(x, y)
        for u in reversed(un):          # ~ and - apply to the first value
            self.ins('not' if u == '~' else 'neg', x)
        while self.peek()[0] == 'op' and self.peek()[1] in self.BIN:
            o2 = self.take()[1]
            z = self.operand(x.width)
            if x.kind == 'reg' and any(units(r) & units(x.reg) for r in z.regs()) and not first_is_x:
                self.err('%s is overwritten before it is used on the right' % x.reg)
            self.binop(o2, x, z)

    def binop(self, o, x, z):
        m = self.BIN[o]
        if m in ('shl', 'shr'):
            self.shift_word(m, x, z)
            return
        self.check2(x, z)
        self.ins(m, z, x)

    def check2(self, x, y):
        if x.kind == 'mem' and y.kind == 'mem':
            self.err('two memory operands in one instruction: use a register')
        if x.width and y.width and x.width != y.width:
            self.err('a %d-bit and a %d-bit operand' % (x.width, y.width))

    def shift_word(self, m, x, y):
        # a word register shifted by 8: move the byte instead
        if x.kind == 'reg' and x.reg in PARTS and y.kind == 'imm' and int(y.text, 0) == 8:
            lo, hi = PARTS[x.reg]
            if m == 'shl':
                self.emit('movb\t%%%s,\t%%%s' % (lo, hi))
                self.emit('xorb\t%%%s,\t%%%s' % (lo, lo))
            else:
                self.emit('movb\t%%%s,\t%%%s' % (hi, lo))
                self.emit('xorb\t%%%s,\t%%%s' % (hi, hi))
            self.p.flags_from = len(self.p.body)     # these flags are not the shift's
            return
        self.shift(m, x, y)

    def move(self, x, y):
        if y.kind == 'addr':
            if x.kind != 'reg' or x.width != 16 or x.reg in SEG:
                self.err('an address goes into a word register')
            if not y.base:
                self.ins('mov', Op('imm', 16, text=y.disp or '0'), x)
            else:
                y.kind = 'mem'
                self.emit('lea\t%s,\t%%%s' % (y.att(), x.reg))
            return
        if y.kind == 'imm' and x.kind == 'reg' and x.reg in SEG:
            self.err('a segment register is loaded from a register or from memory')
        if x.kind == 'reg' and x.reg in SEG and y.kind == 'mem' and y.width == 8:
            self.err('a segment register takes a word')
        self.check2(x, y)
        if x.kind == 'reg' and y.kind == 'imm' and y.text == '0' and x.reg not in SEG:
            self.ins('xor', x, x)       # shorter and faster; changes the flags
            return
        self.ins('mov', y, x)

    # -- conditions: jump to target when the condition is `when`
    JCC = {'==': ('je', 'jne'), '!=': ('jne', 'je'), '<': ('jb', 'jae'), '>': ('ja', 'jbe'),
           '<=': ('jbe', 'ja'), '>=': ('jae', 'jb'), 's<': ('jl', 'jge'), 's>': ('jg', 'jle'),
           's<=': ('jle', 'jg'), 's>=': ('jge', 'jl')}
    SWAP = {'==': '==', '!=': '!=', '<': '>', '>': '<', '<=': '>=', '>=': '<=',
            's<': 's>', 's>': 's<', 's<=': 's>=', 's>=': 's<='}
    FLAG = {'carry': ('jc', 'jnc'), 'zero': ('jz', 'jnz'), 'sign': ('js', 'jns'), 'overflow': ('jo', 'jno')}

    def cond_jump(self, when, target):
        self.cond_or(when, target)

    def cond_or(self, when, target):
        parts = [self.i]
        self.cond_and_skip()
        while self.at('||'):
            self.take()
            parts.append(self.i)
            self.cond_and_skip()
        end = self.i
        if len(parts) == 1:
            self.i = parts[0]
            self.cond_and(when, target)
        elif when:
            for s in parts:
                self.i = s
                self.cond_and(True, target)
        else:
            ok = self.label()
            for s in parts[:-1]:
                self.i = s
                self.cond_and(True, ok)
            self.i = parts[-1]
            self.cond_and(False, target)
            self.put(ok)
        self.i = end

    def cond_and_skip(self):
        depth = 0
        while True:
            tok = self.peek()
            if tok[0] == 'op' and tok[1] == '(':
                depth += 1
            elif tok[0] == 'op' and tok[1] == ')':
                if depth == 0:
                    return
                depth -= 1
            elif tok[0] == 'op' and tok[1] == '||' and depth == 0:
                return
            self.take()

    def cond_and(self, when, target):
        parts = [self.i]
        self.cond_term_skip()
        while self.at('&&'):
            self.take()
            parts.append(self.i)
            self.cond_term_skip()
        end = self.i
        if len(parts) == 1:
            self.i = parts[0]
            self.cond_term(when, target)
        elif not when:
            for s in parts:
                self.i = s
                self.cond_term(False, target)
        else:
            no = self.label()
            for s in parts[:-1]:
                self.i = s
                self.cond_term(False, no)
            self.i = parts[-1]
            self.cond_term(True, target)
            self.put(no)
        self.i = end

    def cond_term_skip(self):
        depth = 0
        while True:
            tok = self.peek()
            if tok[0] == 'op' and tok[1] == '(':
                depth += 1
            elif tok[0] == 'op' and tok[1] == ')':
                if depth == 0:
                    return
                depth -= 1
            elif tok[0] == 'op' and tok[1] in ('||', '&&') and depth == 0:
                return
            self.take()

    SETS = {'add', 'sub', 'and', 'or', 'xor', 'cmp', 'test', 'neg', 'shl', 'shr', 'sar', 'sal',
            'rol', 'ror', 'rcl', 'rcr', 'inc', 'dec', 'adc', 'sbb', 'sahf', 'cmps', 'scas', 'repe', 'repne',
            'mul', 'imul', 'popf'}

    def flag_source(self, w):
        """carry, zero, sign, overflow read the flags the statement just
        before left: refuse when that statement does not set them as its
        meaning says"""
        body = self.p.body
        last = body[-1] if body else ''
        if not last.startswith('\t'):
            self.err('%s: the flags come from several places here (a label is just before)' % w)
        d = self.p.rawdecl.get(len(body) - 1)
        if d is not None and d != 'cont':
            if not d.out_flags:
                self.err('%s: the asm just before does not declare writes(flags)' % w)
            return
        c = self.p.calls.get(len(body) - 1)
        if c is not None and last.split()[0] in ('call', 'lcall', 'int'):
            if not c.out_flags:
                self.err('%s: the routine called does not give back the flags (out: flags)' % w)
            return
        m = last.split()[0]
        m = m if m in ('sahf',) else re.sub(r'[bw]$', '', m) if m not in ('sub', 'sbb') else m
        if m not in self.SETS:
            self.err('%s: the statement just before (%s) does not set the flags' % (w, last.strip()))
        if self.p.flags_from == len(body):
            self.err('%s: a shift by 8 is a byte move here, its flags do not tell about the shift' % w)
        if w == 'carry' and m in ('inc', 'dec'):
            self.err('carry: ++ and -- (INC, DEC) leave the carry as it was; write += 1 or -= 1')
        if w == 'overflow' and m in ('and', 'or', 'xor', 'test'):
            self.err('overflow: a logic operation always clears it')
        if m in ('mul', 'imul') and w not in ('carry', 'overflow'):
            self.err('%s: after %s only carry and overflow mean something' % (w, m))

    def cond_term(self, when, target):
        neg = False
        while self.at('!'):
            self.take()
            neg = not neg
        if neg:
            when = not when
        w = self.peek()[1]
        if self.peek()[0] == 'id' and w in self.FLAG:
            self.take()
            self.flag_source(w)
            self.emit('%s\t%s' % (self.FLAG[w][0 if when else 1], target))
            return
        if self.at('('):
            self.take()
            self.cond_or(when, target)
            self.take(')')
            return
        if self.at('++') or self.at('--'):      # (--x): the step, then is it not zero
            o = self.take()[1]
            x = self.operand()
            self.wrote(x.regs() if x.kind == 'reg' else [])
            self.ins('inc' if o == '++' else 'dec', x)
            self.emit('%s\t%s' % ('jnz' if when else 'jz', target))
            return
        a = self.operand()
        rel = self.peek()[1] if self.peek()[0] == 'op' else None
        signed = self.peek()[0] == 'id' and self.peek()[1] == 's' and self.peek(1)[1] in ('<', '>', '<=', '>=')
        if signed:
            self.take()
            rel = 's' + self.peek()[1]
        if rel in self.JCC:
            self.take()
            b = self.operand(a.width)
            if a.kind == 'imm':
                a, b = b, a
                rel = self.SWAP[rel]
            self.check2(a, b)
            if b.kind == 'imm' and b.text == '0' and a.kind == 'reg' and rel in ('==', '!='):
                self.ins('test', a, a)
            else:
                self.ins('cmp', b, a)
            self.emit('%s\t%s' % (self.JCC[rel][0 if when else 1], target))
            return
        if rel == '&':
            self.take()
            b = self.operand(a.width)
            if a.kind == 'imm':
                a, b = b, a
            self.check2(a, b)
            self.ins('test', b, a)
            self.emit('%s\t%s' % ('jnz' if when else 'jz', target))
            return
        # a alone: is it not zero
        if a.kind == 'reg':
            self.ins('test', a, a)
        else:
            self.ins('cmp', Op('imm', text='0'), a)
        self.emit('%s\t%s' % ('jnz' if when else 'jz', target))

    # -- output
    def finish_proc(self):
        p = self.p
        for lab in p.labels:
            if lab not in p.defined:
                raise Err('%s: %s: goto %s, a label that is never placed' % (self.fname, p.name, lab))
        tabs = {self.tlabel(n): [p.labels[ent.get(k, d)] for k in range(256) if ent.get(k, d) in p.labels]
                for n, d, ent in p.tables}
        for n, d, ent in p.tables:
            for lab in set(ent.values()) | {d}:
                if lab not in p.labels:
                    raise Err('%s: table %s names label %s, which %s does not have' % (self.fname, n, lab, p.name))
        try:
            self.warnings += ['%s: %s' % (self.fname, w) for w in
                              flow.check(p.body, p.src, p.raw, tabs, '.Lret_' + p.name, p.name, kind=p.kind,
                                         contract=p.contract, calls=p.calls, exits=[c[0] for c in p.chains],
                                         rawdecl=p.rawdecl, flat=self.model == 'flat')]
        except flow.FlowErr as e:
            raise Err('%s: %s: %s' % (self.fname, p.name, e))
        if p.kind in ('isr', 'entry') and self.suffix == '__186':
            return                      # built once, from the 8088 build (see proc)
        self.srcmap[p.name] = list(zip(p.body, p.src))
        if p.isr:
            return self.finish_isr(p)
        if p.kind == 'sub':
            return self.finish_sub(p)
        if p.kind == 'entry':
            return self.finish_entry(p)
        o = []
        o.append('\t.arch\t%s' % ('i8086,nojumps' if self.cpu == '8088' else 'i186,nojumps'))
        o.append('\t.global\t%s' % p.name)
        o.append('\t.type\t%s, @function' % p.name)
        o.append('%s:' % p.name)
        # a frame on bp only to reach arguments; without arguments bp is
        # saved like si and di, and only when written
        frame = bool(p.args)
        flat = self.model == 'flat'
        save = [r for r in KEPT + ([] if frame else ['bp']) if r in self.written_regs(p) and
                not (flat and r == 'ds')]
        if frame:
            o.append('\tpushw\t%bp')
            o.append('\tmovw\t%sp,\t%bp')
        if flat:                        # a far call from outside: ds becomes the module's
            o += ['\tpushw\t%ds', '\tpushw\t%cs', '\tpopw\t%ds']
        for r in save:
            o.append('\tpushw\t%%%s' % r)
        o += p.body
        o.append('.Lret_%s:' % p.name)
        for r in reversed(save):
            o.append('\tpopw\t%%%s' % r)
        if flat:
            o.append('\tpopw\t%ds')
        if frame:
            o.append('\tpopw\t%bp')
        o.append('\tlret' if self.model in ('medium', 'flat') else '\tret')
        o.append('\t.size\t%s, .-%s' % (p.name, p.name))
        self.check_ss(p, o)
        self.put_tables(p, o)
        self.pieces.append((p.base, o))

    def put_tables(self, p, o):
        """the jump tables of p: in the medium model after the routine (read
        through cs, in the routine's segment), otherwise in .data"""
        tab = []
        for n, d, ent in p.tables:
            tab.append('\t.p2align\t1')
            tab.append('%s:' % self.tlabel(n))
            for k in range(256):
                tab.append('\t.word\t%s' % p.labels[ent.get(k, d)])
        if self.model in ('medium', 'flat'):
            o += tab
        else:
            self.data += tab

    ALLREGS = ['ax', 'bx', 'cx', 'dx', 'si', 'di', 'bp', 'ds', 'es']

    def check_ss(self, p, lines):
        """a write of ss must be followed right away by a write of sp: the
        8086 holds interrupts back for one instruction only"""
        ins = [l for l in lines if l.startswith('\t') and not l.strip().startswith('.')]
        for k, l in enumerate(ins):
            t = l.split()
            if t and ((t[0].startswith('mov') and l.rstrip().endswith('%ss')) or (t[0] in ('pop', 'popw') and
                                                                                 t[-1] == '%ss')):
                nxt = ins[k + 1].split() if k + 1 < len(ins) else []
                if not (nxt and ((nxt[0].startswith('mov') and ins[k + 1].rstrip().endswith('%sp')) or
                                 (nxt[0] in ('pop', 'popw') and nxt[-1] == '%sp'))):
                    raise Err('%s: %s: ss is written and the next instruction does not write sp (%s): an '
                              'interrupt between them would use a stack that is not there' %
                              (self.fname, p.base, l.strip()))

    def written_regs(self, p):
        """the registers p may change: those its statements write, those the
        flow checks see written by the instructions, the outputs and
        clobbers of what it calls; an asm line may change anything"""
        wr = set(p.written)
        for i, l in enumerate(p.body):
            if l.endswith(':') and not l.startswith('\t'):
                continue
            if i in p.raw:
                d = p.rawdecl.get(i)
                if d == 'cont':
                    continue
                if d is not None:
                    for r in self.ALLREGS:
                        if flow.units(r) & d.outs:
                            wr.add(r)
                    continue
                wr |= set(self.ALLREGS)
                continue
            Wr = set(flow.effects(l)[1])
            if i in p.calls:
                Wr |= p.calls[i].changes()
            for r in self.ALLREGS:
                if flow.units(r) & Wr:
                    wr.add(r)
        return wr

    def finish_sub(self, p):
        """a sub: CALL and RET, no frame; every register it changes that
        its contract does not name as output or clobbered is pushed on
        entry and popped before RET"""
        c = p.contract
        declared = c.changes()
        wunits = set()
        for i, l in enumerate(p.body):
            if l.endswith(':') and not l.startswith('\t'):
                continue
            if i in p.raw:
                d = p.rawdecl.get(i)
                if d == 'cont':
                    continue
                wunits |= d.outs if d is not None else set().union(*(flow.units(r) for r in self.ALLREGS))
                continue
            wunits |= set(flow.effects(l)[1])
            if i in p.calls:
                wunits |= p.calls[i].changes()
        for r in p.written:             # what statements say they write, whole registers
            if r not in PARTS:
                wunits |= flow.units(r)
        save = []
        for r in self.ALLREGS:
            undeclared = (wunits & flow.units(r)) - declared
            if undeclared:
                if flow.units(r) & declared:
                    raise Err('%s: sub %s changes %s, of which its contract names only a part' %
                              (self.fname, p.base, r))
                save.append(r)
        o = ['\t.arch\t%s' % ('i8086,nojumps' if self.cpu == '8088' else 'i186,nojumps'),
             '\t.type\t%s, @function' % p.name, '%s:' % p.name]
        o += ['\tpushw\t%%%s' % r for r in save]
        o += p.body
        o.append('.Lret_%s:' % p.name)
        o += ['\tpopw\t%%%s' % r for r in reversed(save)]
        o.append('\tret')
        o.append('\t.size\t%s, .-%s' % (p.name, p.name))
        self.check_ss(p, o)
        self.put_tables(p, o)
        self.pieces.append((p.base, o))

    def finish_entry(self, p):
        """an entry routine: a global label and its body, nothing added"""
        o = ['\t.arch\ti8086,nojumps', '\t.global\t%s' % p.name, '\t.type\t%s, @function' % p.name,
             '%s:' % p.name]
        o += p.body
        o.append('\t.size\t%s, .-%s' % (p.name, p.name))
        self.check_ss(p, o)
        self.put_tables(p, o)
        self.isrs.add(p.base)
        self.pieces.append((p.base, o))

    def finish_isr(self, p):
        """an interrupt proc: every register it may change is pushed on
        entry and popped before iret (the flags come back with iret). What
        it may change: see written_regs; asm lines may change anything, so
        with one everything is saved. goto far leaves the same way, with a
        far jump to the other handler in place of iret"""
        wr = self.written_regs(p)
        save = [r for r in self.ALLREGS if r in wr]
        o = ['\t.arch\t%s' % ('i8086,nojumps' if self.cpu == '8088' else 'i186,nojumps'),
             '\t.global\t%s' % p.name, '\t.type\t%s, @function' % p.name,
             '%s:' % p.name]
        back = []
        if p.stack:
            # its own stack: the interrupted one kept in two words of the
            # code segment; ss and sp loaded one right after the other (an
            # interrupt cannot come between them), and given back the same way
            sg, top = p.stack
            o += ['\tmovw\t%%ss,\t%%cs:%s__oss' % p.name, '\tmovw\t%%sp,\t%%cs:%s__osp' % p.name,
                  '\tmovw\t%s,\t%%ss' % sg, '\tmovw\t%s,\t%%sp' % top]
            back = ['\tmovw\t%%cs:%s__oss,\t%%ss' % p.name, '\tmovw\t%%cs:%s__osp,\t%%sp' % p.name]
        o += ['\tpushw\t%%%s' % r for r in save]
        o += p.body
        o.append('.Lret_%s:' % p.name)
        o += ['\tpopw\t%%%s' % r for r in reversed(save)]
        o += back
        o.append('\tiret')
        for lab, target in p.chains:
            o.append('%s:' % lab)
            o += ['\tpopw\t%%%s' % r for r in reversed(save)]
            o += back
            o.append('\tljmp\t*%s' % target)
        if p.stack:
            o += ['\t.p2align\t1', '%s__oss:' % p.name, '\t.word\t0', '%s__osp:' % p.name, '\t.word\t0']
        o.append('\t.size\t%s, .-%s' % (p.name, p.name))
        if p.dsk:
            # the data segment, kept in the code segment where the interrupt
            # can reach it; <name>_keepds(), called from C, stores it there
            ret = 'lret' if self.model == 'medium' else 'ret'
            o += ['\t.p2align\t1', '%s__dsk:' % p.name, '\t.word\t0',
                  '\t.global\t%s_keepds' % p.base, '\t.type\t%s_keepds, @function' % p.base,
                  '%s_keepds:' % p.base, '\tmovw\t%%ds,\t%%cs:%s__dsk' % p.name, '\t%s' % ret,
                  '\t.size\t%s_keepds, .-%s_keepds' % (p.base, p.base)]
        self.check_ss(p, o)
        self.put_tables(p, o)
        self.isrs.add(p.base)
        self.pieces.append((p.base, o))

    def finish(self):
        for n in self.subs:
            if n not in self.subnames:
                raise Err('%s: sub %s is declared but never written' % (self.fname, n))
        return assemble([self], self.model)


def section(model, name):
    if model == 'flat':
        return '\t.text'
    if model == 'medium':
        return '\t.section\t.fartext.a88.%s$,"ax",@progbits' % name
    return '\t.text'


def one_section(b):
    """in the medium model a file with subs (reached by a near CALL) or data
    in the code segment puts all its routines in one segment"""
    if b.subnames or any(d[1] == 'cs' for d in b.decls):
        return re.sub(r'\W', '_', os.path.splitext(os.path.basename(b.fname))[0]) + '_all'
    return None


def assemble(builds, model):
    """the routines of one or two builds of the same source; with two
    (-mauto), each name leads to a stub choosing the 8088 or the 186 build
    by a88_cpu186, set by a88_init (see runtime()); without a88_init the
    8088 build runs, which works on every CPU"""
    out = ['\t.code16']
    data = []
    other = dict(builds[1].pieces) if len(builds) == 2 else {}
    one = one_section(builds[0])
    flat = model == 'flat'
    if flat:
        # the table of entries at the start of the module: proc number k
        # (in the order of the source) at offset 3 * k, a near jump; with
        # -mauto a88_init follows the procs
        names = [n for n, l in builds[0].pieces if n in builds[0].procnames]
        if len(builds) == 2:
            names.append('a88_init')
        out += ['\t.text', '\t.arch\ti8086,nojumps', 'a88_entries:']
        for n in names:
            out += ['\t.byte\t0xe9', '\t.word\t%s-(.+2)' % n]
    for name, lines in builds[0].pieces:
        out.append(section(model, one or name))
        if len(builds) == 2 and name in builds[0].subnames:
            out += lines                # a sub: each build has its own, no stub
            out += other[name]
        elif len(builds) == 2 and name not in builds[0].isrs:
            out += ['\t.arch\ti8086,nojumps', '\t.global\t%s' % name, '\t.type\t%s, @function' % name,
                    '%s:' % name, '\tcmpb\t$0,\t%sa88_cpu186' % ('%cs:' if flat else ''),
                    '\tje\t%s%s' % (name, builds[0].suffix),
                    '\tjmp\t%s%s' % (name, builds[1].suffix), '\t.size\t%s, .-%s' % (name, name)]
            out += lines
            out += other[name]
        else:
            out += lines
    for b in builds:
        data += b.data
    # declared data: once, from the first build, except what holds the
    # addresses of subs, which each build has with its own
    cs = []
    for k, b in enumerate(builds):
        for name, seg, lines, perbuild in b.decls:
            if k == 0 or perbuild:
                (cs if seg == 'cs' else data).extend(lines)
    if flat:                            # one segment: the data with the code
        cs += data
        data = []
        if len(builds) == 2:
            cs += flat_runtime()
    if cs:
        out += [section(model, one or 'data')] + cs
    if data:
        out += ['\t.data'] + data
    return '\n'.join(out) + '\n'


def runtime(model):
    """a88_init: finds whether the CPU runs the 186 instructions (NEC V20,
    V30, 80186, 80188, 80286 and later) as Alci's kernel does
    (arch/i86/boot/cputype.S), keeps the answer in a88_cpu186 and returns
    it in ax. Safe on every CPU."""
    ret = 'lret' if model == 'medium' else 'ret'
    return '''\t.arch\ti8086,nojumps
\t.code16
%s
\t.global\ta88_init
\t.type\ta88_init, @function
a88_init:
\tpushf
\txorw\t%%ax,\t%%ax
\tpushw\t%%ax
\tpopf
\tpushf
\tpopw\t%%ax
\tpopf
\tandw\t$0xf000,\t%%ax
\tcmpw\t$0xf000,\t%%ax
\tjne\t1f\t\t\t// 80286 and later: flags 12-15 not stuck at 1
\tmovw\t$0x0102,\t%%ax
\t.byte\t0xd5,0x10\t\t// AAD 16: Intel 1 * 16 + 2, NEC always 1 * 10 + 2
\tcmpb\t$0x12,\t%%al
\tjne\t1f\t\t\t// NEC V20, V30
\tmovb\t$1,\t%%al
\tmovb\t$32,\t%%cl
\tshlb\t%%cl,\t%%al\t\t// 80186 and 80188 count shifts modulo 32: 1 stays
\ttestb\t%%al,\t%%al
\tjnz\t1f
\txorw\t%%ax,\t%%ax\t\t// 8086, 8088
\tjmp\t2f
1:\tmovw\t$1,\t%%ax
2:\tmovb\t%%al,\ta88_cpu186
\t%s
\t.size\ta88_init, .-a88_init
\t.data
\t.global\ta88_cpu186
a88_cpu186:
\t.byte\t0
''' % (section(model, 'a88_init'), ret)


def flat_runtime():
    """a88_init for a flat module: a far entry like the procs, its answer
    kept in the module, where the stubs read it through cs"""
    body = runtime('small').split('\n')
    out = []
    for l in body:
        if l.startswith(('\t.code16', '\t.text', '\t.data', '\t.global\ta88_cpu186')) or l == '\t.arch\ti8086,nojumps':
            continue
        l = l.replace('movb\t%al,\ta88_cpu186', 'movb\t%al,\t%cs:a88_cpu186')
        if l == '\tret':
            l = '\tlret'
        out.append(l)
    return [x for x in out if x != '']


# -- the listing (-l): bytes and 8088 cycles, estimated

def ea_cycles(op):
    """the 8086 effective address time of a memory operand (AT&T text)"""
    m = re.match(r'(%[cdes]s:)?([^(]*)(\(([^)]*)\))?$', op)
    if not m:
        return 6
    seg, disp, regs = m.group(1), m.group(2).strip(), m.group(4) or ''
    regs = [r.strip('% ') for r in regs.split(',') if r.strip()]
    if not regs:
        t = 6
    elif len(regs) == 1:
        t = 9 if disp else 5
    else:
        slow = set(regs) in ({'bp', 'si'}, {'bx', 'di'})
        t = (12 if slow else 11) if disp else (8 if slow else 7)
    return t + (2 if seg else 0)


def est_cycles(line, nbytes):
    """an estimate of the 8088 cycles of one instruction: the execution
    time of Intel's tables with the 8088's 4 cycles for each word moved
    over its 8-bit bus, and at least 4 cycles a byte to fetch it; a jump
    gives taken/not taken. The prefetch queue makes the real time vary."""
    t = line.strip()
    if not t or t.endswith(':') or t.startswith('.'):
        return None
    parts = t.split(None, 1)
    m = parts[0]
    ops = [o.strip() for o in re.split(r',(?![^(]*\))', parts[1])] if len(parts) > 1 else []
    if m in ('rep', 'repe', 'repne', 'repz', 'repnz'):
        s2 = ops[0] if ops else (parts[1] if len(parts) > 1 else '')
        base = re.sub(r'[bw]$', '', s2.split()[0]) if s2 else ''
        per = {'movs': 17, 'stos': 10, 'cmps': 22, 'scas': 15, 'lods': 13}.get(base, 17)
        w = s2.split()[0].endswith('w') if s2 else False
        per += (8 if base in ('movs', 'cmps') else 4) if w else 0
        return '9+%dn' % per
    word = m.endswith('w') and m not in ('xchgw',) or m in ('xchgw',)
    b = m if m in ('sub', 'sbb', 'lodsb', 'lodsw', 'stosb', 'stosw', 'movsb', 'movsw', 'cmpsb', 'cmpsw', 'scasb',
                   'scasw', 'cbw', 'cwd', 'jmp', 'jb', 'jnb', 'popfw', 'pushfw') else re.sub(r'[bw]$', '', m)
    mem = [o for o in ops if not o.startswith(('%', '$', '*%'))]
    memop = mem[0].lstrip('*') if mem else None
    ea = ea_cycles(memop) if memop else 0
    wpen = 4 if word else 0                     # each word over the 8-bit bus
    dst_mem = len(ops) == 2 and not ops[1].startswith(('%', '$'))
    regsrc = ops and ops[0].startswith('%')
    imm = ops and ops[0].startswith('$')
    eu = None
    if b == 'mov':
        if ops and ops[-1] in ('%ds', '%es', '%ss', '%cs') or (ops and ops[0] in ('%ds', '%es', '%ss', '%cs')):
            eu = (8 + ea + 4) if memop else 2
        elif not memop:
            eu = 4 if imm else 2
        elif dst_mem:
            eu = (10 if imm else 9) + ea + wpen
        else:
            eu = 8 + ea + wpen
    elif b in ('add', 'sub', 'and', 'or', 'xor', 'adc', 'sbb'):
        eu = (17 if imm else 16) + ea + 2 * wpen if dst_mem else (9 + ea + wpen if memop else (4 if imm else 3))
    elif b in ('cmp', 'test'):
        eu = (10 if imm else 9) + ea + wpen if memop else (4 if imm else 3)
    elif b in ('inc', 'dec'):
        eu = 15 + ea + 2 * wpen if memop else (2 if word else 3)
    elif b in ('neg', 'not'):
        eu = 16 + ea + 2 * wpen if memop else 3
    elif b in ('shl', 'shr', 'sar', 'sal', 'rol', 'ror', 'rcl', 'rcr'):
        bycl = ops and ops[0] == '%cl'
        k = 1
        if ops and ops[0].startswith('$'):
            try:
                k = int(ops[0][1:], 0)
            except ValueError:
                k = 1
        if bycl:
            return ('%d+4n' % (20 + ea + 2 * wpen)) if memop else '8+4n'
        eu = (15 + ea + 2 * wpen if memop else 2) if k == 1 else ((5 + 4 * k) if not memop else 17 + ea + 4 * k)
    elif b in ('push', 'pushw'):
        eu = 24 + ea if memop else 15
    elif b in ('pop', 'popw'):
        eu = 25 + ea if memop else 12
    elif m in ('pushfw', 'pushf'):
        eu = 14
    elif m in ('popfw', 'popf'):
        eu = 12
    elif b == 'xchg':
        eu = 17 + ea + 2 * wpen if memop else 4
    elif m == 'lea':
        eu = 2 + ea
    elif m in ('les', 'lds'):
        eu = 24 + ea
    elif m == 'jmp':
        eu = (18 + ea + 4 if memop else 11) if ops and ops[0].startswith('*') else 15
    elif m == 'ljmp':
        eu = 24 + ea + 8
    elif m in ('call',):
        eu = (29 + ea if memop else 20) if ops and ops[0].startswith('*') else 23
    elif m == 'lcall':
        eu = 53 + ea
    elif m == 'ret':
        eu = 20
    elif m == 'lret':
        eu = 34
    elif m == 'iret':
        eu = 44
    elif m == 'int':
        eu = 71
    elif m.startswith('j') and m != 'jmp':
        return '16/4' if m != 'jcxz' else '18/6'
    elif m == 'loop':
        return '17/5'
    elif b in ('mul', 'imul', 'div', 'idiv'):
        tab = {('mul', 0): 74, ('mul', 1): 126, ('imul', 0): 89, ('imul', 1): 141,
               ('div', 0): 85, ('div', 1): 153, ('idiv', 0): 107, ('idiv', 1): 175}
        eu = tab[(b, int(word))] + (ea + wpen if memop else 0)
    elif m in ('lodsb', 'lodsw'):
        eu = 12 + (4 if m.endswith('w') else 0)
    elif m in ('stosb', 'stosw'):
        eu = 11 + (4 if m.endswith('w') else 0)
    elif m in ('movsb', 'movsw'):
        eu = 18 + (8 if m.endswith('w') else 0)
    elif m in ('cmpsb', 'cmpsw'):
        eu = 22 + (8 if m.endswith('w') else 0)
    elif m in ('scasb', 'scasw'):
        eu = 15 + (4 if m.endswith('w') else 0)
    elif m in ('inb', 'inw', 'outb', 'outw'):
        eu = (10 if ops and ops[0].startswith('$') or (len(ops) > 1 and ops[1].startswith('$')) else 8) + \
            (4 if m.endswith('w') else 0)
    elif m in ('cbw', 'clc', 'stc', 'cmc', 'cld', 'std', 'cli', 'sti', 'hlt'):
        eu = 2
    elif m == 'cwd':
        eu = 5
    elif m in ('lahf', 'sahf'):
        eu = 4
    elif m == 'nop':
        eu = 3
    if eu is None:
        return '?'
    return str(max(eu, 4 * nbytes))


def listing(text, assembler, flat, fname, srcmap):
    """the listing: for each instruction its offset, bytes, size, the
    estimated 8088 cycles and the a88 line it came from; per routine the
    size and the cycles of a pass straight through (jumps not taken)"""
    import os
    import subprocess
    import tempfile
    with tempfile.TemporaryDirectory() as d:
        sp = os.path.join(d, 'a.s')
        open(sp, 'w').write(text)
        lp = os.path.join(d, 'a.lst')
        r = subprocess.run([assembler] + ([] if flat else ['--32-segelf']) + ['-al=' + lp, '-o', os.path.join(d, 'a.o'),
                           sp], capture_output=True, text=True)
        if r.returncode:
            raise Err('assembler: ' + r.stderr)
        info = {}
        for l in open(lp):
            mm = re.match(r'^\s*(\d+) ([0-9a-f]{4}) ([0-9A-F]+)\s', l)
            if mm:
                info[int(mm.group(1)) - 1] = (int(mm.group(2), 16), mm.group(3))
                continue
            mm = re.match(r'^\s*(\d+)\s+([0-9A-F]+)\s*$', l)      # the rest of a long instruction's bytes
            if mm and int(mm.group(1)) - 1 in info:
                a, hx = info[int(mm.group(1)) - 1]
                info[int(mm.group(1)) - 1] = (a, hx + mm.group(2))
    out = ['; a88 listing of %s: offset, bytes, size, 8088 cycles (an estimate: Intel\'s execution times, 4 more '
           'for each word over the 8-bit bus, at least 4 a byte to fetch; a/b: a jump taken/not taken; n: repeats), '
           'a88 line' % fname, '']
    lines = text.split('\n')
    cur, ptr, body = None, 0, []
    tot_b = tot_c = 0

    def close():
        if cur:
            out.append('; %s: %d bytes, %d cycles straight through' % (cur, tot_b, tot_c))
            out.append('')
    for k, l in enumerate(lines):
        t = l.strip()
        if re.match(r'^[A-Za-z_]\w*:$', l) and l[:-1] in srcmap:
            close()
            cur, ptr, body = l[:-1], 0, srcmap[l[:-1]]
            tot_b = tot_c = 0
            out.append('%s:' % cur)
            continue
        if t.startswith('.size') and cur:
            close()
            cur = None
            continue
        if not l.startswith('\t') or t.startswith('.'):
            if t.endswith(':') and cur:
                out.append('%s' % t)
            continue
        addr, hx = info.get(k, (None, ''))
        n = len(hx) // 2
        c = est_cycles(t.replace('\t# far', ''), n)
        src = ''
        clean = l.replace('\t# far', '')
        while ptr < len(body) and body[ptr][0].endswith(':') and not body[ptr][0].startswith('\t'):
            ptr += 1
        # the routine's own line, or one a few further on (a stepping stone
        # or a LOOP made DEC and JNZ comes in between), or the same jump
        # aimed at a stepping stone
        for look in range(ptr, min(ptr + 4, len(body))):
            bl = body[look][0]
            if bl == clean or (bl.split()[:1] == clean.split()[:1] and clean.split()[:1] and
                               clean.split()[0].startswith('j') and look == ptr):
                src = str(body[look][1])
                ptr = look + 1
                break
        if cur:
            tot_b += n
            try:
                tot_c += int(str(c).split('/')[-1].split('+')[0])
            except ValueError:
                pass
        out.append('%-5s %-14s %2s %7s %5s   %s' % ('%04x' % addr if addr is not None else '', hx, n or '',
                                                c if c is not None else '', src, ' '.join(t.split())))
    close()
    return '\n'.join(out) + '\n'


def near_jumps(text, assembler, flat=False):
    """A conditional jump of the 8086 reaches 127 bytes. The assembler turns
    a farther one into the opposite jump over a JMP, which costs a taken
    jump every time the condition is false. Instead: put a JMP to the far
    target in a place nearby that is never run into (after a JMP or a RET)
    and aim the conditional jump at it. Repeated until nothing is far."""
    import os
    import subprocess
    import tempfile
    lines = text.split('\n')
    n = 0
    for _ in range(2000):
        with tempfile.TemporaryDirectory() as d:
            s = os.path.join(d, 'a.s')
            open(s, 'w').write('\n'.join(lines))
            # a flat module is assembled without --32-segelf (see README)
            r = subprocess.run([assembler] + ([] if flat else ['--32-segelf']) + ['-al=' + os.path.join(d, 'a.lst'),
                                '-o', os.path.join(d, 'a.o'), s], capture_output=True, text=True)
            if r.returncode:
                fixed = False
                for mm in re.finditer(r'a\.s:(\d+): Error: (.*)', r.stderr):
                    k = int(mm.group(1)) - 1
                    p = lines[k].split()
                    if p and p[0] == 'loop':        # a LOOP out of reach: DEC and JNZ instead
                        lines[k:k + 1] = ['\tdecw\t%cx', '\tjnz\t' + p[1]]
                        fixed = True
                        break
                if fixed:
                    continue
                raise Err('assembler: ' + r.stderr)
            # a jump with no stone in reach keeps the assembler's long form;
            # it is marked '# far' and the others are still tried
            far = [int(m.group(1)) - 1 for m in re.finditer(r'a\.s:(\d+): Warning: long jump required', r.stderr)]
            far = [k for k in far if not lines[k].endswith('# far')]
            if not far:
                return '\n'.join(lines)
            addr = {}
            for l in open(os.path.join(d, 'a.lst')):
                m = re.match(r'^\s*(\d+)\s([0-9a-fA-F]{4})\s', l)
                if m:
                    addr.setdefault(int(m.group(1)) - 1, int(m.group(2), 16))
        # the section of each line: stepping stones stay in the jump's own
        # section (in the medium model each routine has a segment of its own)
        sect, cur, sid = [], 0, 0
        for l in lines:
            t = l.strip()
            if t.startswith(('.section', '.text', '.data')):
                sid += 1
                cur = -1 if t.startswith('.data') else sid
            sect.append(cur)
        end_text = len(lines)
        j = far[0]
        m = re.match(r'\s*(j\w+)\s+(\S+)\s*$', lines[j])
        if not m or m.group(1) == 'jmp':
            lines[j] += '\t# far'
            continue
        target = m.group(2)
        here = addr.get(j)
        # a stepping stone to the same target already within reach
        reuse = None
        for k in range(end_text - 1):
            if sect[k] != sect[j]:
                continue
            if re.match(r'\.Lnear\d+:$', lines[k]) and lines[k + 1].split() == ['jmp', target]:
                a = addr.get(k + 1)
                if a is not None and here is not None and -120 <= a - (here + 2) <= 120:
                    reuse = lines[k][:-1]
                    break
        if reuse:
            lines[j] = '\t%s\t%s' % (m.group(1), reuse)
            continue
        # places never run into: the line after an unconditional jump
        best = None
        for k in range(1, end_text):
            if sect[k] != sect[j] or sect[k - 1] != sect[j]:
                continue
            prev = lines[k - 1].strip().split()
            if not prev or prev[0] not in ('jmp', 'ljmp', 'ret', 'lret', 'iret'):
                continue
            a = addr.get(k)
            if a is None:
                for kk in range(k, end_text):
                    if sect[kk] != sect[j]:
                        break
                    if kk in addr:
                        a = addr[kk]
                        break
            if a is None or here is None:
                continue
            dist = a - (here + 2)
            if -120 <= dist <= 120 and (best is None or abs(dist) < abs(best[1])):
                best = (k, dist)
        if best is None:
            lines[j] += '\t# far'
            continue
        n += 1
        lab = '.Lnear%d' % n
        lines[j] = '\t%s\t%s' % (m.group(1), lab)
        lines[best[0]:best[0]] = [lab + ':', '\tjmp\t' + target]
    return '\n'.join(lines)


def main():
    cpu = '8088'
    args = sys.argv[1:]
    out = None
    src = None
    assembler = None
    defs = {}
    model = 'small'
    want_runtime = False
    lst = None
    while args:
        a = args.pop(0)
        if a in ('-m8088', '-m8086'):
            cpu = '8088'
        elif a in ('-m186', '-mv20', '-m286'):
            cpu = '186'
        elif a == '-mauto':
            cpu = 'auto'
        elif a == '-mmedium':
            model = 'medium'
        elif a == '-mflat':
            model = 'flat'
        elif a == '-msmall':
            model = 'small'
        elif a == '--runtime':
            want_runtime = True
        elif a == '-o':
            out = args.pop(0)
        elif a == '-l':
            lst = args.pop(0)
        elif a == '--as':
            assembler = args.pop(0)
        elif a.startswith('-D'):            # -DNAME=value: a constant
            n, _, v = a[2:].partition('=')
            defs[n] = int(v or '1', 0)
        else:
            src = a
    if want_runtime and out:
        open(out, 'w').write(runtime(model))
        return
    if not src or not out:
        sys.exit('usage: a88.py [-m8088 | -m186 | -mauto] [-msmall | -mmedium | -mflat] [-DNAME=value] [-l out.lst] '
                 '[--as ia16-elf-as] in.a88 -o out.s\n       a88.py --runtime [-mmedium] -o a88rt.s')
    sys.setrecursionlimit(4000)
    try:
        text = open(src).read()
        builds = []
        for c, suffix, tag in ((('8088', '__8088', 'e'), ('186', '__186', 'v')) if cpu == 'auto'
                               else ((cpu, '', ''),)):
            b = A88(lex(text, src), src, c, model, suffix, tag)
            b.consts.update(defs)
            b.program()
            builds.append(b)
        for w in builds[0].warnings:
            print('warning: ' + w, file=sys.stderr)
        text = assemble(builds, model)
        if assembler:
            text = near_jumps(text, assembler, flat=model == 'flat')
        if lst:
            if not assembler:
                raise Err('-l needs --as (the bytes come from the assembler)')
            srcmap = {}
            for b in builds:
                srcmap.update(b.srcmap)
            open(lst, 'w').write(listing(text, assembler, model == 'flat', src, srcmap))
    except Err as e:
        sys.exit(str(e))
    except RecursionError:
        sys.exit('%s: nested too deeply for a88 (blocks, parentheses or macros)' % src)
    open(out, 'w').write(text)


if __name__ == '__main__':
    main()
