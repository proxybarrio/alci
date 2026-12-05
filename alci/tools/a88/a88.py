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


class A88:
    def __init__(self, toks, fname, cpu, model='small', suffix='', tag=''):
        self.model, self.suffix, self.tag = model, suffix, tag
        self.pieces = []        # (routine name, its lines)
        self.t = toks
        self.i = 0
        self.expanding = []             # the macros being expanded, innermost last
        self.isrs = set()               # names of the interrupt procs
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
                ty = self.ident()
                width = {'byte': 8, 'word': 16, 'far': 32}.get(ty)
                if not width:
                    self.err('extern needs byte, word or far')
                while True:
                    n = self.ident()
                    if self.at('['):
                        self.take('[')
                        self.take(']')
                    self.externs[n] = width
                    if not self.at(','):
                        break
                    self.take(',')
                self.take(';')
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
                self.err('expected const, extern, macro, proc or interrupt proc, found %r' % w)
        return self.finish()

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
    def proc(self, isr=False):
        name = self.ident()
        # an interrupt proc is built once, from the 8088 build: under -mauto
        # a stub would have to read a88_cpu186 through ds, which an
        # interrupt does not set
        p = self.p = Proc(name if isr else name + self.suffix)
        p.base = name
        p.isr = isr
        self.take('(')
        if isr and not self.at(')'):
            self.err('an interrupt proc takes no arguments')
        off = 6 if self.model == 'medium' else 4      # a far call pushes cs too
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
            if self.at('['):
                return self.memref(seg, w, n)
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
            if implicit and r not in ('si', 'di', 'cx'):    # pointers and counts move on purpose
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
        if mnem in ('mov', 'add', 'sub', 'and', 'or', 'xor', 'cmp', 'test', 'adc', 'sbb',
                    'inc', 'dec', 'neg', 'not', 'shl', 'shr', 'sar', 'rol', 'ror', 'rcl', 'rcr', 'xchg'):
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
                self.emit('jmp\t*%s%s(%%%s)' % ('%cs:' if self.model == 'medium' else '', self.tlabel(n), r))
            else:
                self.emit('jmp\t' + self.plabel(n))
            self.take(';')
            return
        if w == 'return':
            self.take()
            self.take(';')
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
            self.take(';')
            for line in s[1][1:-1].split('\\n'):
                self.emit(line.replace('\\t', '\t'))
                self.p.raw.add(len(self.p.body) - 1)
            return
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
            self.p.dsk = True
            self.wrote(['ds'])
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
        if o in ops and o.endswith('='):
            y = self.operand(x.width)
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
            'rol', 'ror', 'rcl', 'rcr', 'inc', 'dec', 'adc', 'sbb', 'sahf'}

    def flag_source(self, w):
        """carry, zero, sign, overflow read the flags the statement just
        before left: refuse when that statement does not set them as its
        meaning says"""
        body = self.p.body
        last = body[-1] if body else ''
        if not last.startswith('\t'):
            self.err('%s: the flags come from several places here (a label is just before)' % w)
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
                              flow.check(p.body, p.src, p.raw, tabs, '.Lret_' + p.name, p.name, isr=p.isr)]
        except flow.FlowErr as e:
            raise Err('%s: %s: %s' % (self.fname, p.name, e))
        if p.isr:
            if self.suffix == '__186':
                return                  # built once, from the 8088 build (see proc)
            return self.finish_isr(p)
        save = [r for r in KEPT if r in p.written]
        o = []
        o.append('\t.arch\t%s' % ('i8086,nojumps' if self.cpu == '8088' else 'i186,nojumps'))
        o.append('\t.global\t%s' % p.name)
        o.append('\t.type\t%s, @function' % p.name)
        o.append('%s:' % p.name)
        o.append('\tpushw\t%bp')
        o.append('\tmovw\t%sp,\t%bp')
        for r in save:
            o.append('\tpushw\t%%%s' % r)
        o += p.body
        o.append('.Lret_%s:' % p.name)
        for r in reversed(save):
            o.append('\tpopw\t%%%s' % r)
        o.append('\tpopw\t%bp')
        o.append('\tlret' if self.model == 'medium' else '\tret')
        o.append('\t.size\t%s, .-%s' % (p.name, p.name))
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
        if self.model == 'medium':
            o += tab
        else:
            self.data += tab

    def finish_isr(self, p):
        """an interrupt proc: every register it may change is pushed on
        entry and popped before iret (the flags come back with iret). What
        it may change: the registers its statements write, and those the
        flow checks see written by the instructions; asm lines may change
        anything, so with one everything is saved"""
        wr = set(p.written)
        allregs = ['ax', 'bx', 'cx', 'dx', 'si', 'di', 'bp', 'ds', 'es']
        for i, l in enumerate(p.body):
            if l.endswith(':') and not l.startswith('\t'):
                continue
            if i in p.raw:
                wr |= set(allregs)
                continue
            Wr = flow.effects(l)[1]
            for r in allregs:
                if flow.units(r) & Wr:
                    wr.add(r)
        save = [r for r in allregs if r in wr]
        o = ['\t.arch\t%s' % ('i8086,nojumps' if self.cpu == '8088' else 'i186,nojumps'),
             '\t.global\t%s' % p.name, '\t.type\t%s, @function' % p.name,
             '%s:' % p.name]
        o += ['\tpushw\t%%%s' % r for r in save]
        o += p.body
        o.append('.Lret_%s:' % p.name)
        o += ['\tpopw\t%%%s' % r for r in reversed(save)]
        o.append('\tiret')
        o.append('\t.size\t%s, .-%s' % (p.name, p.name))
        if p.dsk:
            # the data segment, kept in the code segment where the interrupt
            # can reach it; <name>_keepds(), called from C, stores it there
            ret = 'lret' if self.model == 'medium' else 'ret'
            o += ['\t.p2align\t1', '%s__dsk:' % p.name, '\t.word\t0',
                  '\t.global\t%s_keepds' % p.base, '\t.type\t%s_keepds, @function' % p.base,
                  '%s_keepds:' % p.base, '\tmovw\t%%ds,\t%%cs:%s__dsk' % p.name, '\t%s' % ret,
                  '\t.size\t%s_keepds, .-%s_keepds' % (p.base, p.base)]
        self.put_tables(p, o)
        self.isrs.add(p.base)
        self.pieces.append((p.base, o))

    def finish(self):
        return assemble([self], self.model)


def section(model, name):
    if model == 'medium':
        return '\t.section\t.fartext.a88.%s$,"ax",@progbits' % name
    return '\t.text'


def assemble(builds, model):
    """the routines of one or two builds of the same source; with two
    (-mauto), each name leads to a stub choosing the 8088 or the 186 build
    by a88_cpu186, set by a88_init (see runtime()); without a88_init the
    8088 build runs, which works on every CPU"""
    out = ['\t.code16']
    data = []
    other = dict(builds[1].pieces) if len(builds) == 2 else {}
    for name, lines in builds[0].pieces:
        out.append(section(model, name))
        if len(builds) == 2 and name not in builds[0].isrs:
            out += ['\t.arch\ti8086,nojumps', '\t.global\t%s' % name, '\t.type\t%s, @function' % name,
                    '%s:' % name, '\tcmpb\t$0,\ta88_cpu186', '\tje\t%s%s' % (name, builds[0].suffix),
                    '\tjmp\t%s%s' % (name, builds[1].suffix), '\t.size\t%s, .-%s' % (name, name)]
            out += lines
            out += other[name]
        else:
            out += lines
    for b in builds:
        data += b.data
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


def near_jumps(text, assembler):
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
            r = subprocess.run([assembler, '--32-segelf', '-al=' + os.path.join(d, 'a.lst'),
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
            if not prev or prev[0] not in ('jmp', 'ret', 'lret', 'iret'):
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
        elif a == '-msmall':
            model = 'small'
        elif a == '--runtime':
            want_runtime = True
        elif a == '-o':
            out = args.pop(0)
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
        sys.exit('usage: a88.py [-m8088 | -m186 | -mauto] [-msmall | -mmedium] [-DNAME=value] '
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
            text = near_jumps(text, assembler)
    except Err as e:
        sys.exit(str(e))
    except RecursionError:
        sys.exit('%s: nested too deeply for a88 (blocks, parentheses or macros)' % src)
    open(out, 'w').write(text)


if __name__ == '__main__':
    main()
