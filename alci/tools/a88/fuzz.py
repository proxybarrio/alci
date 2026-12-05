#!/usr/bin/env python3
"""fuzz.py: random a88 routines, run on an emulated 8088 (MartyPC), checked
against what they must compute.

    fuzz.py SEED NPROCS CASES OUTDIR [-m186]

writes OUTDIR/fz.a88 (the routines) and OUTDIR/fzmain.c (a C program that
calls each routine CASES times with random arguments and memory, hashes
the registers and memory it leaves, and compares with the hashes this
script computed). The expected results come from this script's own model
of each statement, written apart from a88.py, so that a mistake in the
translator shows as a difference.

What the routines use: the six general registers and their bytes, a
64-byte array in memory read and written by constant and register
indexes, constants and arguments; = += -= &= |= ^= <<= >>= (by constants
and by cl), chains, ~ and -, ++ and --, swap, push and pop; if / else
with every kind of comparison, && and ||; carry, zero and sign after an
operation; loop (with cx 0 too), do ... while(--r), while, repeat;
lodsb, stosb, movsb and rep movsb with si and di pointing into the array.
"""
import os
import random
import sys

W16 = ['ax', 'bx', 'cx', 'dx', 'si', 'di']
W8 = ['al', 'ah', 'bl', 'bh', 'cl', 'ch', 'dl', 'dh']
UNITS = {'ax': {'al', 'ah'}, 'bx': {'bl', 'bh'}, 'cx': {'cl', 'ch'}, 'dx': {'dl', 'dh'},
         'si': {'si'}, 'di': {'di'}}
for _b in W8:
    UNITS[_b] = {_b}
FULL = {'al': 'ax', 'ah': 'ax', 'bl': 'bx', 'bh': 'bx', 'cl': 'cx', 'ch': 'cx', 'dl': 'dx', 'dh': 'dx'}
BUF = 64


class M:
    """the machine as the routines see it"""

    def __init__(self, a, b, buf, buf2=bytes(64)):
        self.r = {k: 0 for k in W16}
        self.buf = bytearray(buf)
        self.buf2 = bytearray(buf2)     # far memory, reached through fp
        self.af = self.pf = None
        self.a, self.b = a, b
        self.cf = self.zf = self.sf = 0
        self.stack = []

    def get(self, r):
        if r in FULL:
            v = self.r[FULL[r]]
            return v >> 8 if r[1] == 'h' else v & 0xff
        return self.r[r]

    def set(self, r, v):
        if r in FULL:
            w = FULL[r]
            if r[1] == 'h':
                self.r[w] = (self.r[w] & 0xff) | ((v & 0xff) << 8)
            else:
                self.r[w] = (self.r[w] & 0xff00) | (v & 0xff)
        else:
            self.r[r] = v & 0xffff


def width(r):
    return 8 if r in W8 else 16


class Gen:
    def __init__(self, rng, subs=()):
        self.g = rng
        self.lines = []
        self.depth = 0
        self.subs = list(subs)          # (name, outs, clobbers, run) of the subs written before
        self.args = True                # a sub has no arguments to read

    # operands: (text, reader(m), width)
    def const(self, w):
        g = self.g
        v = g.choice([0, 1, 2, 7, 0x7f, 0x80, 0xff, 0xffff, 0x8000, 0x7fff, g.randrange(1 << w)]) & ((1 << w) - 1)
        return ('0x%x' % v, lambda m, v=v: v, w)

    def src(self, w, locked, avoid=()):
        g = self.g
        k = g.randrange(10)
        regs = [r for r in (W8 if w == 8 else W16) if r not in avoid]
        if k < 4 and regs:
            r = g.choice(regs)
            return (r, lambda m, r=r: m.get(r), w)
        if k < 6:
            return self.const(w)
        if k < 7 and w == 16 and (self.args or ISR):
            n = g.choice(['a', 'b'])
            return (ARGN[n], lambda m, n=n: getattr(m, n), w)
        if k < 9:
            off = g.randrange(BUF - 1)
            if w == 8:
                return ('buf[%d]' % off, lambda m, o=off: m.buf[o], w)
            return ('word buf[%d]' % off, lambda m, o=off: m.buf[o] | m.buf[o + 1] << 8, w)
        return self.const(w)

    def dst(self, w, locked):
        regs = [r for r in (W8 if w == 8 else W16) if not (UNITS[r] & locked)]
        return self.g.choice(regs) if regs else None

    def emit(self, text):
        self.lines.append('  ' * (self.depth + 1) + text)

    # statements: each returns a function that runs it on the model
    def stmt(self, locked, budget):
        g = self.g
        kinds = ['assign', 'assign', 'op', 'op', 'op', 'chain', 'unary', 'incdec', 'shift', 'shiftcl',
                 'store', 'storeop', 'index', 'swap', 'pushpop', 'flagif',
                 'lahf', 'sext', 'far', 'far', 'macro', 'repeat2', 'table',
                 'adc', 'adc', 'mul', 'mul', 'div', 'div', 'datas', 'flagsave', 'asm', 'asm', 'cli']
        if not ISR:                     # a handler of ours on FZVEC (in ISR mode that is the routines)
            kinds += ['int']
        if self.subs:
            kinds += ['call', 'call']
        if budget > 1 and self.depth < DEPTH:
            kinds += ['if', 'if', 'loop', 'dowhile', 'while', 'repeat', 'strings', 'edge', 'edge', 'edge',
                      'cmps', 'cmps']
        k = g.choice(kinds)
        return getattr(self, 's_' + k)(locked, budget)

    def block(self, locked, budget):
        n = self.g.randint(1, BLOCK)
        fs = []
        for _ in range(n):
            fs.append(self.stmt(locked, budget // n))
        return lambda m: [f(m) for f in fs] and None

    def s_assign(self, locked, budget):
        w = self.g.choice([8, 16])
        d = self.dst(w, locked)
        if not d:
            return lambda m: None
        s = self.src(w, locked)
        self.emit('%s = %s;' % (d, s[0]))

        def run(m, d=d, s=s):
            m.set(d, s[1](m))
            if s[0] == '0x0':           # x = 0 is XOR: flags change, a88 says so; not used after
                pass
        return run

    def arith(self, m, op, x, y, w):
        mask = (1 << w) - 1
        if op == '+':
            r = x + y
            m.cf = int(r > mask)
        elif op == '-':
            r = x - y
            m.cf = int(x < y)
        elif op == '&':
            r = x & y
            m.cf = 0
        elif op == '|':
            r = x | y
            m.cf = 0
        else:
            r = x ^ y
            m.cf = 0
        r &= mask
        m.zf = int(r == 0)
        m.sf = r >> (w - 1)
        m.pf = int(bin(r & 0xff).count('1') % 2 == 0)
        m.af = ((x ^ y ^ r) >> 4) & 1 if op in '+-' else None   # undefined after a logic operation
        return r

    def s_op(self, locked, budget):
        w = self.g.choice([8, 16])
        d = self.dst(w, locked)
        if not d:
            return lambda m: None
        op = self.g.choice(['+', '-', '&', '|', '^'])
        s = self.src(w, locked)
        self.emit('%s %s= %s;' % (d, op, s[0]))

        def run(m, d=d, s=s, op=op, w=w):
            m.set(d, self.arith(m, op, m.get(d), s[1](m), w))
        return run

    def s_flagif(self, locked, budget):
        w = self.g.choice([8, 16])
        d = self.dst(w, locked)
        if not d:
            return lambda m: None
        op = self.g.choice(['+', '-', '&', '|', '^'])
        s = self.src(w, locked)
        flag = self.g.choice(['carry', 'zero', 'sign'])
        neg = self.g.random() < 0.3
        self.emit('%s %s= %s;' % (d, op, s[0]))
        self.emit('if(%s%s) {' % ('!' if neg else '', flag))
        self.depth += 1
        body = self.stmt(locked, 1)
        self.depth -= 1
        self.emit('}')

        def run(m, d=d, s=s, op=op, w=w):
            m.set(d, self.arith(m, op, m.get(d), s[1](m), w))
            f = {'carry': m.cf, 'zero': m.zf, 'sign': m.sf}[flag]
            if bool(f) != neg:
                body(m)
        return run

    def s_chain(self, locked, budget):
        w = self.g.choice([8, 16])
        d = self.dst(w, locked)
        if not d:
            return lambda m: None
        first = self.src(w, locked, avoid=[d] + ([FULL[d]] if d in FULL else []) + [r for r in W8 if FULL.get(r) == d])
        rest = []
        for _ in range(self.g.randint(1, 3)):
            op = self.g.choice(['+', '-', '&', '|', '^'])
            av = [d] + ([FULL[d]] if d in FULL else []) + [r for r in W8 if FULL.get(r) == d]
            rest.append((op, self.src(w, locked, avoid=av)))
        self.emit('%s = %s %s;' % (d, first[0], ' '.join('%s %s' % (o, s[0]) for o, s in rest)))

        def run(m, d=d, first=first, rest=rest, w=w):
            v = first[1](m)
            for o, s in rest:
                v = self.arith(m, o, v, s[1](m), w)
            m.set(d, v)
        return run

    def s_unary(self, locked, budget):
        w = self.g.choice([8, 16])
        d = self.dst(w, locked)
        if not d:
            return lambda m: None
        u = self.g.choice(['~', '-', '~-', '-~'])
        s = self.src(w, locked)
        if s[0].startswith('0x') or s[0] in ARGN.values():
            s = (d, lambda m, d=d: m.get(d), w)
        self.emit('%s = %s%s;' % (d, u, s[0]))
        mask = (1 << w) - 1

        def run(m, d=d, s=s, u=u):
            v = s[1](m)
            for c in reversed(u):
                v = (~v if c == '~' else -v) & mask
            m.set(d, v)
        return run

    def s_incdec(self, locked, budget):
        w = self.g.choice([8, 16])
        d = self.dst(w, locked)
        if not d:
            return lambda m: None
        up = self.g.random() < 0.5
        self.emit('%s%s;' % ('++' if up else '--', d))
        return lambda m, d=d, up=up, w=w: m.set(d, (m.get(d) + (1 if up else -1)) & ((1 << w) - 1))

    def s_shift(self, locked, budget):
        w = self.g.choice([8, 16])
        d = self.dst(w, locked)
        if not d:
            return lambda m: None
        n = self.g.choice([1, 2, 3, 4, 7] + ([8] if w == 16 else []))
        left = self.g.random() < 0.5
        self.emit('%s %s= %d;' % (d, '<<' if left else '>>', n))
        mask = (1 << w) - 1
        return lambda m, d=d, n=n, left=left: m.set(d, ((m.get(d) << n) if left else (m.get(d) >> n)) & mask)

    def s_shiftcl(self, locked, budget):
        if {'cl'} & locked:
            return lambda m: None
        w = self.g.choice([8, 16])
        d = self.dst(w, locked | {'cl'})
        if not d:
            return lambda m: None
        n = self.g.randint(0, w - 1)
        left = self.g.random() < 0.5
        self.emit('cl = %d;' % n)
        self.emit('%s %s= cl;' % (d, '<<' if left else '>>'))
        mask = (1 << w) - 1

        def run(m, d=d, n=n, left=left):
            m.set('cl', n)
            m.set(d, ((m.get(d) << n) if left else (m.get(d) >> n)) & mask)
        return run

    def s_store(self, locked, budget):
        w = self.g.choice([8, 16])
        regs = W8 if w == 8 else W16
        s = self.g.choice(regs)
        off = self.g.randrange(BUF - 1)
        self.emit('%sbuf[%d] = %s;' % ('word ' if w == 16 else '', off, s))

        def run(m, s=s, off=off, w=w):
            v = m.get(s)
            m.buf[off] = v & 0xff
            if w == 16:
                m.buf[off + 1] = v >> 8
        return run

    def s_storeop(self, locked, budget):
        w = self.g.choice([8, 16])
        s = self.g.choice(W8 if w == 8 else W16)
        off = self.g.randrange(BUF - 1)
        op = self.g.choice(['+', '-', '&', '|', '^'])
        self.emit('%sbuf[%d] %s= %s;' % ('word ' if w == 16 else '', off, op, s))

        def run(m, s=s, off=off, w=w, op=op):
            old = m.buf[off] | ((m.buf[off + 1] << 8) if w == 16 else 0)
            v = self.arith(m, op, old, m.get(s), w)
            m.buf[off] = v & 0xff
            if w == 16:
                m.buf[off + 1] = v >> 8
        return run

    def s_index(self, locked, budget):
        ix = self.g.choice([r for r in ('bx', 'si', 'di') if not (UNITS[r] & locked)] or [None])
        if not ix:
            return lambda m: None
        w = self.g.choice([8, 16])
        d = self.dst(w, locked | UNITS[ix])
        if not d:
            return lambda m: None
        k = self.g.randrange(BUF - 33)
        store = self.g.random() < 0.4
        self.emit('%s &= 31;' % ix)
        if store:
            self.emit('%sbuf[%s + %d] = %s;' % ('word ' if w == 16 else '', ix, k, d))
        else:
            self.emit('%s = %sbuf[%s + %d];' % (d, 'word ' if w == 16 else '', ix, k))

        def run(m, ix=ix, d=d, k=k, w=w, store=store):
            m.set(ix, m.get(ix) & 31)
            o = m.get(ix) + k
            if store:
                v = m.get(d)
                m.buf[o] = v & 0xff
                if w == 16:
                    m.buf[o + 1] = v >> 8
            else:
                m.set(d, m.buf[o] | ((m.buf[o + 1] << 8) if w == 16 else 0))
        return run

    def s_swap(self, locked, budget):
        w = self.g.choice([8, 16])
        cands = [r for r in (W8 if w == 8 else W16) if not (UNITS[r] & locked)]
        if len(cands) < 2:
            return lambda m: None
        a, b = self.g.sample(cands, 2)
        if w == 8 and FULL[a] == FULL[b] and False:
            pass
        self.emit('swap(%s, %s);' % (a, b))

        def run(m, a=a, b=b):
            x, y = m.get(a), m.get(b)
            m.set(a, y)
            m.set(b, x)
        return run

    def s_pushpop(self, locked, budget):
        a = self.g.choice(W16)
        b = self.dst(16, locked)
        if not b:
            return lambda m: None
        self.emit('push(%s);' % a)
        self.emit('pop(%s);' % b)
        return lambda m, a=a, b=b: m.set(b, m.get(a))

    def cond(self, locked):
        """(text, test(m)) for a random condition"""
        g = self.g
        k = g.randrange(10)
        if k < 6:
            w = g.choice([8, 16])
            a = self.src(w, locked)
            while a[0].startswith('0x'):
                a = self.src(w, locked)
            b = self.src(w, locked)
            mem = lambda t: t in ARGN.values() or t.startswith(('buf', 'word buf'))  # noqa: E731
            if mem(a[0]) and mem(b[0]):
                b = self.const(w)
            rel = g.choice(['==', '!=', '<', '>', '<=', '>=', 's<', 's>', 's<=', 's>='])
            sg = lambda v, w=w: v - (1 << w) if v >> (w - 1) else v  # noqa: E731
            fn = {'==': lambda x, y: x == y, '!=': lambda x, y: x != y, '<': lambda x, y: x < y,
                  '>': lambda x, y: x > y, '<=': lambda x, y: x <= y, '>=': lambda x, y: x >= y,
                  's<': lambda x, y: sg(x) < sg(y), 's>': lambda x, y: sg(x) > sg(y),
                  's<=': lambda x, y: sg(x) <= sg(y), 's>=': lambda x, y: sg(x) >= sg(y)}[rel]
            text = '%s %s %s' % (a[0], rel.replace('s', 's ') if rel.startswith('s') else rel, b[0])
            return text, lambda m, a=a, b=b, fn=fn: fn(a[1](m), b[1](m))
        if k < 7:
            w = g.choice([8, 16])
            r = g.choice(W8 if w == 8 else W16)
            c = self.const(w)
            return '%s & %s' % (r, c[0]), lambda m, r=r, c=c: (m.get(r) & c[1](m)) != 0
        if k < 8:
            r = g.choice(W8 + W16)
            return r, lambda m, r=r: m.get(r) != 0
        if k < 9:
            t1, f1 = self.cond(locked)
            t2, f2 = self.cond(locked)
            if g.random() < 0.5:
                return '(%s) && (%s)' % (t1, t2), lambda m, f1=f1, f2=f2: f1(m) and f2(m)
            return '(%s) || (%s)' % (t1, t2), lambda m, f1=f1, f2=f2: f1(m) or f2(m)
        t1, f1 = self.cond(locked)
        return '!(%s)' % t1, lambda m, f1=f1: not f1(m)

    def s_if(self, locked, budget):
        t, test = self.cond(locked)
        self.emit('if(%s) {' % t)
        self.depth += 1
        yes = self.block(locked, budget - 1)
        self.depth -= 1
        no = None
        if self.g.random() < 0.5:
            self.emit('} else {')
            self.depth += 1
            no = self.block(locked, budget - 1)
            self.depth -= 1
        self.emit('}')

        def run(m, test=test, yes=yes, no=no):
            if test(m):
                yes(m)
            elif no:
                no(m)
        return run

    REL = {'==': lambda x, y: x == y, '!=': lambda x, y: x != y, '<': lambda x, y: x < y,
           '>': lambda x, y: x > y, '<=': lambda x, y: x <= y, '>=': lambda x, y: x >= y}

    def s_edge(self, locked, budget):
        """a comparison at its edge: a register set to c, compared with c - 1,
        c or c + 1, signed or not, register against constant or register"""
        g = self.g
        w = g.choice([8, 16])
        r = self.dst(w, locked)
        if not r:
            return lambda m: None
        mask = (1 << w) - 1
        c = g.choice([0, 1, 0x7f, 0x80, 0xff, 0x7fff, 0x8000, 0xffff, g.randrange(1 << w)]) & mask
        d = (c + g.choice([-1, 0, 1])) & mask
        rel = g.choice(['==', '!=', '<', '>', '<=', '>=', 's<', 's>', 's<=', 's>='])
        other = None
        if g.random() < 0.4:
            other = self.dst(w, locked | UNITS[r] | ({'al', 'ah', 'bl', 'bh', 'cl', 'ch', 'dl', 'dh'} & set()) )
            if other and (UNITS[other] & UNITS[r] or (other in FULL and FULL.get(other) == FULL.get(r))):
                other = None
        self.emit('%s = 0x%x;' % (r, c))
        if other:
            self.emit('%s = 0x%x;' % (other, d))
        rt = rel.replace('s', 's ') if rel.startswith('s') else rel
        flip = g.random() < 0.3        # the constant on the left
        if other:
            self.emit('if(%s %s %s) {' % (r, rt, other))
        elif flip:
            self.emit('if(0x%x %s %s) {' % (d, rt, r))
        else:
            self.emit('if(%s %s 0x%x) {' % (r, rt, d))
        self.depth += 1
        yes = self.block(locked | UNITS[r] | (UNITS[other] if other else set()), budget - 1)
        self.depth -= 1
        no = None
        if g.random() < 0.5:
            self.emit('} else {')
            self.depth += 1
            no = self.block(locked, budget - 1)
            self.depth -= 1
        self.emit('}')
        sg = lambda v: v - (1 << w) if v >> (w - 1) else v  # noqa: E731
        base = rel.lstrip('s')
        signed = rel.startswith('s')

        def run(m, r=r, c=c, d=d, other=other, yes=yes, no=no):
            m.set(r, c)
            if other:
                m.set(other, d)
            x, y = (d, c) if (flip and not other) else (c, d)
            if signed:
                x, y = sg(x), sg(y)
            if self.REL[base](x, y):
                yes(m)
            elif no:
                no(m)
        return run

    def s_lahf(self, locked, budget):
        """an addition or subtraction, then ah = flags (LAHF): S, Z, A, P, C"""
        if UNITS['ah'] & locked:
            return lambda m: None
        w = self.g.choice([8, 16])
        d = self.dst(w, locked | {'ah', 'al'})
        if not d:
            return lambda m: None
        op = self.g.choice(['+', '-'])
        s = self.src(w, locked)
        self.emit('%s %s= %s;' % (d, op, s[0]))
        self.emit('ah = flags;')

        def run(m, d=d, s=s, op=op, w=w):
            m.set(d, self.arith(m, op, m.get(d), s[1](m), w))
            m.set('ah', m.sf << 7 | m.zf << 6 | m.af << 4 | m.pf << 2 | 2 | m.cf)
        return run

    def s_sext(self, locked, budget):
        if UNITS['ax'] & locked:
            return lambda m: None
        self.emit('ax = sext(al);')
        return lambda m: m.set('ah', 0xff if m.get('al') & 0x80 else 0)

    def s_far(self, locked, budget):
        """the far memory through fp: les and es:, or lds with ds kept"""
        g = self.g
        w = g.choice([8, 16])
        k = g.randrange(BUF - 1)
        if g.random() < 0.6:
            d = self.dst(w, locked | UNITS['di'])
            if not d or UNITS['di'] & locked:
                return lambda m: None
            store = g.random() < 0.5
            self.emit('push(di);')
            self.emit('les(di, fp);')
            if store:
                self.emit('es:%sbyte[di + %d] = %s;' % ('', k, d) if w == 8 else 'es:word[di + %d] = %s;' % (k, d))
            else:
                self.emit('%s = es:%s[di + %d];' % (d, 'byte' if w == 8 else 'word', k))
            self.emit('pop(di);')

            def run(m, d=d, k=k, w=w, store=store):
                if store:
                    v = m.get(d)
                    m.buf2[k] = v & 0xff
                    if w == 16:
                        m.buf2[k + 1] = v >> 8
                else:
                    m.set(d, m.buf2[k] | ((m.buf2[k + 1] << 8) if w == 16 else 0))
            return run
        d = self.dst(w, locked | UNITS['si'])
        if not d or UNITS['si'] & locked:
            return lambda m: None
        self.emit('push(ds);')
        self.emit('push(si);')
        self.emit('lds(si, fp);')
        self.emit('%s = %s[si + %d];' % (d, 'byte' if w == 8 else 'word', k))
        self.emit('pop(si);')
        self.emit('pop(ds);')
        return lambda m, d=d, k=k, w=w: m.set(d, m.buf2[k] | ((m.buf2[k + 1] << 8) if w == 16 else 0))

    def s_table(self, locked, budget):
        """four ways through a jump table, chosen by two bits of a register"""
        if UNITS['bx'] & locked or self.depth > 1:
            return lambda m: None
        g = self.g
        self.n = getattr(self, 'n', 0) + 1
        t = 'T%d' % self.n
        r = g.choice(W16)
        self.emit('bx = %s & 3;' % r)
        self.emit('bx <<= 1;')
        self.emit('goto %s[bx];' % t)
        ways = []
        for k in 'abcd':
            self.emit('%s%s:' % (t, k))
            self.depth += 1
            ways.append(self.stmt(locked | UNITS['bx'], 1))
            self.emit('goto %sj;' % t)
            self.depth -= 1
        self.emit('%sj:' % t)
        self.emit('table %s default %sa { 0: %sa, 1: %sb, 2: %sc, 3: %sd }' % (t, t, t, t, t, t))

        def run(m, r=r, ways=ways):
            m.set('bx', (m.get(r) & 3) << 1)
            ways[m.get('bx') >> 1](m)
        return run

    MACROS = {'MA': ('al += 3;', {'al'}), 'MB': ('bx ^= 0x5a5a;', {'bl', 'bh'}), 'MC': ('swap(cl, ch);', {'cl', 'ch'})}

    def s_macro(self, locked, budget):
        n = self.g.choice(sorted(self.MACROS))
        text, units = self.MACROS[n]
        if units & locked:
            return lambda m: None
        self.emit('%s;' % n)

        def run(m, n=n):
            if n == 'MA':
                m.set('al', self.arith(m, '+', m.get('al'), 3, 8))
            elif n == 'MB':
                m.set('bx', self.arith(m, '^', m.get('bx'), 0x5a5a, 16))
            else:
                c, h = m.get('cl'), m.get('ch')
                m.set('cl', h)
                m.set('ch', c)
        return run

    def s_repeat2(self, locked, budget):
        d = self.dst(8, locked)
        if not d:
            return lambda m: None
        a, b = self.g.randint(1, 3), self.g.randint(1, 3)
        k = self.g.randrange(BUF - 30)
        self.emit('repeat %d as i { repeat %d as j { %s += buf[i * 8 + j + %d]; } }' % (a, b, d, k))

        def run(m, d=d, a=a, b=b, k=k):
            for i in range(a):
                for j in range(b):
                    m.set(d, self.arith(m, '+', m.get(d), m.buf[i * 8 + j + k], 8))
        return run

    def s_loop(self, locked, budget):
        if UNITS['cx'] & locked:
            return lambda m: None
        n = self.g.choice([0, 1, 2, 3, 5])
        self.emit('cx = %d;' % n)
        self.emit('loop {')
        self.depth += 1
        body = self.block(locked | UNITS['cx'], budget - 1)
        self.depth -= 1
        self.emit('}')

        def run(m, n=n, body=body):
            for j in range(n):              # cx counts down while the body runs
                m.set('cx', n - j)
                body(m)
            m.set('cx', 0)
        return run

    def s_dowhile(self, locked, budget):
        r = self.g.choice([x for x in ('dh', 'bh') if not (UNITS[x] & locked)] or [None])
        if not r:
            return lambda m: None
        n = self.g.choice([1, 2, 3])
        self.emit('%s = %d;' % (r, n))
        self.emit('do {')
        self.depth += 1
        body = self.block(locked | UNITS[r] | UNITS[FULL[r]], budget - 1)
        self.depth -= 1
        self.emit('} while(--%s);' % r)

        def run(m, r=r, n=n, body=body):
            m.set(r, n)
            while True:
                body(m)
                m.set(r, m.get(r) - 1)
                if m.get(r) == 0:
                    break
        return run

    def s_while(self, locked, budget):
        r = self.g.choice([x for x in ('dl', 'bl') if not (UNITS[x] & locked)] or [None])
        if not r:
            return lambda m: None
        n = self.g.choice([0, 1, 2, 3])
        self.emit('%s = %d;' % (r, n))
        self.emit('while(%s != 0) {' % r)
        self.depth += 1
        body = self.block(locked | UNITS[r] | UNITS[FULL[r]], budget - 1)
        self.emit('--%s;' % r)
        self.depth -= 1
        self.emit('}')

        def run(m, r=r, n=n, body=body):
            m.set(r, n)
            while m.get(r) != 0:
                body(m)
                m.set(r, m.get(r) - 1)
        return run

    def s_repeat(self, locked, budget):
        n = self.g.randint(1, BLOCK)
        self.emit('repeat %d as i {' % n)
        self.depth += 1
        w = self.g.choice([8, 16])
        d = self.dst(w, locked)
        k = self.g.randrange(BUF - 8)
        if d:
            self.emit('%s += %sbuf[i + %d];' % (d, 'word ' if w == 16 else '', k))
        self.depth -= 1
        self.emit('}')

        def run(m, n=n, d=d, k=k, w=w):
            for i in range(n):
                if d:
                    o = i + k
                    v = m.buf[o] | ((m.buf[o + 1] << 8) if w == 16 else 0)
                    m.set(d, self.arith(m, '+', m.get(d), v, w))
        return run

    def s_strings(self, locked, budget):
        if (UNITS['si'] | UNITS['di'] | UNITS['cx'] | UNITS['al']) & locked:
            return lambda m: None
        g = self.g
        k1, k2 = g.randrange(BUF - 8), g.randrange(BUF - 8)
        what = g.choice(['lodsb', 'stosb', 'movsb', 'rep_movsb'])
        n = g.randint(0, 6)
        self.emit('push(si);')
        self.emit('push(di);')
        self.emit('si = &buf[%d];' % k1)
        self.emit('di = &buf[%d];' % k2)
        if what == 'rep_movsb':
            self.emit('cx = %d;' % n)
        self.emit('%s;' % what)
        self.emit('pop(di);')
        self.emit('pop(si);')

        def run(m, k1=k1, k2=k2, what=what, n=n):
            if what == 'lodsb':
                m.set('al', m.buf[k1])
            elif what == 'stosb':
                m.buf[k2] = m.get('al')
            elif what == 'movsb':
                m.buf[k2] = m.buf[k1]
            else:
                for j in range(n):
                    m.buf[k2 + j] = m.buf[k1 + j]
                m.set('cx', 0)
        return run


    # -- group A: adc and sbb, mul and div, cmps and scas, calls, data

    def s_adc(self, locked, budget):
        """x += y; z += w + carry (or -=, or + carry alone): ADC and SBB"""
        g = self.g
        w = g.choice([8, 16])
        d1, d2 = self.dst(w, locked), self.dst(w, locked)
        if not d1 or not d2:
            return lambda m: None
        op1, op2 = g.choice('+-'), g.choice('+-')
        s1 = self.src(w, locked)
        alone = g.random() < 0.25
        s2 = None if alone else self.src(w, locked)
        self.emit('%s %s= %s;' % (d1, op1, s1[0]))
        self.emit('%s %s= %s;' % (d2, op2, 'carry' if alone else '%s + carry' % s2[0]))

        def run(m, d1=d1, d2=d2, op1=op1, op2=op2, s1=s1, s2=s2, w=w):
            m.set(d1, self.arith(m, op1, m.get(d1), s1[1](m), w))
            x, y, c = m.get(d2), (s2[1](m) if s2 else 0), m.cf
            mask = (1 << w) - 1
            if op2 == '+':
                r = x + y + c
                m.cf = int(r > mask)
            else:
                r = x - y - c
                m.cf = int(x < y + c)
            r &= mask
            m.zf, m.sf = int(r == 0), r >> (w - 1)
            m.pf = int(bin(r & 0xff).count('1') % 2 == 0)
            m.af = ((x ^ y ^ r) >> 4) & 1
            m.set(d2, r)
        return run

    def s_mul(self, locked, budget):
        """mul(x) or imul(x), sometimes followed by if(carry)"""
        g = self.g
        w = g.choice([8, 16])
        if (UNITS['ax'] | (UNITS['dx'] if w == 16 else set())) & locked:
            return lambda m: None
        kind = g.choice(['mul', 'imul'])
        for _ in range(10):
            x = self.src(w, locked)
            if not x[0].startswith('0x'):
                break
        else:
            return lambda m: None
        self.emit('%s(%s);' % (kind, x[0]))
        body = None
        if g.random() < 0.4:
            self.emit('if(carry) {')
            self.depth += 1
            body = self.stmt(locked, 1)
            self.depth -= 1
            self.emit('}')

        def run(m, x=x, w=w, kind=kind, body=body):
            v = x[1](m)
            a = m.get('al' if w == 8 else 'ax')
            if kind == 'imul':
                sx = lambda t: t - (1 << w) if t >> (w - 1) else t    # noqa: E731
                p = sx(a) * sx(v)
                m.cf = int(not -(1 << (w - 1)) <= p < (1 << (w - 1)))
            else:
                p = a * v
                m.cf = int(p >> w != 0)
            p &= (1 << (2 * w)) - 1
            if w == 8:
                m.set('ax', p)
            else:
                m.set('ax', p & 0xffff)
                m.set('dx', p >> 16)
            m.zf = m.sf = m.pf = m.af = None
            if body and m.cf:
                body(m)
        return run

    def s_div(self, locked, budget):
        """a division whose quotient fits: the dividend and the divisor
        are set just before, from a quotient and a remainder chosen here"""
        g = self.g
        w = g.choice([8, 16])
        if (UNITS['ax'] | (UNITS['dx'] if w == 16 else set())) & locked:
            return lambda m: None
        kind = g.choice(['div', 'idiv'])
        regs = [r for r in (W8 if w == 8 else W16) if r not in ('al', 'ah', 'ax', 'dx') and not (UNITS[r] & locked)]
        mem = g.random() < 0.3 or not regs
        top = 1 << (w - 1)
        if kind == 'div':
            d = g.randint(1, (1 << w) - 1)
            q = g.choice([0, 1, g.randrange(1 << w), (1 << w) - 1])
            r = g.randrange(d)
            n = q * d + r
        else:
            while True:
                d = g.choice([g.randint(-top, top - 1), 1, -1, -top, top - 1])
                if d:
                    break
            q = g.choice([0, 1, -1, g.randint(-(top - 1), top - 1), top - 1, -(top - 1)])
            rr = g.randrange(abs(d))
            r = rr if q * d > 0 else -rr if q * d < 0 else g.choice([rr, -rr])
            n = q * d + r
            assert int(n / d) == q or abs(n) > 2 ** 40
        dm = (1 << w) - 1
        if w == 8:
            self.emit('ax = 0x%x;' % (n & 0xffff))
        else:
            self.emit('ax = 0x%x;' % (n & 0xffff))
            self.emit('dx = 0x%x;' % ((n >> 16) & 0xffff))
        if mem:
            off = g.randrange(BUF - 1)
            if w == 8:
                self.emit('buf[%d] = 0x%x;' % (off, d & dm))
                self.emit('%s(buf[%d]);' % (kind, off))
            else:
                self.emit('word buf[%d] = 0x%x;' % (off, d & dm))
                self.emit('%s(word buf[%d]);' % (kind, off))
            dr = None
        else:
            dr = g.choice(regs)
            off = None
            self.emit('%s = 0x%x;' % (dr, d & dm))
            self.emit('%s(%s);' % (kind, dr))

        def run(m, n=n, d=d, q=q, r=r, w=w, dr=dr, off=off):
            m.set('ax', n & 0xffff)
            if w == 16:
                m.set('dx', (n >> 16) & 0xffff)
            if dr:
                m.set(dr, d & dm)
            elif w == 8:
                m.buf[off] = d & 0xff
            else:
                m.buf[off] = d & 0xff
                m.buf[off + 1] = (d >> 8) & 0xff
            if w == 8:
                m.set('al', q & 0xff)
                m.set('ah', r & 0xff)
            else:
                m.set('ax', q & 0xffff)
                m.set('dx', r & 0xffff)
            m.cf = m.zf = m.sf = m.pf = m.af = None
        return run

    def s_cmps(self, locked, budget):
        """cmpsb/w and scasb/w, alone or with repe and repne (cx 0 too),
        then a test of zero or carry; si and di are left as offsets into
        buf, so that the hash checks how far they moved"""
        g = self.g
        if (UNITS['si'] | UNITS['di'] | UNITS['cx'] | UNITS['ax']) & locked:
            return lambda m: None
        what = g.choice(['cmpsb', 'cmpsw', 'scasb', 'scasw'])
        rep = g.choice(['', 'repe_', 'repne_'])
        step = 2 if what.endswith('w') else 1
        n = g.randint(0, 5)
        k1 = g.randrange(BUF - 6 * step)
        k2 = k1 if g.random() < 0.3 else g.randrange(BUF - 6 * step)
        acc = g.randrange(1 << (8 * step)) if what.startswith('scas') else None
        if what.startswith('cmps'):
            self.emit('si = &buf[%d];' % k1)
        self.emit('di = &buf[%d];' % k2)
        if acc is not None:
            self.emit('%s = 0x%x;' % ('al' if step == 1 else 'ax', acc))
        if rep:
            self.emit('cx = %d;' % n)
            self.emit('cx |= cx;')
        self.emit(rep + what + ';')
        flag = g.choice(['zero', 'carry'])
        # the body neither writes nor reads si and di: they hold addresses
        # here, which the model does not know (it counts offsets in buf)
        w = g.choice([8, 16])
        d = self.dst(w, locked | UNITS['si'] | UNITS['di'])
        if not d:
            d = 'al' if w == 8 else 'ax'
        op = g.choice(['+', '-', '&', '|', '^'])
        sv = self.src(w, locked, avoid=('si', 'di'))
        self.emit('if(%s) {' % flag)
        self.emit('  %s %s= %s;' % (d, op, sv[0]))
        self.emit('}')

        def body(m, d=d, op=op, sv=sv, w=w):
            m.set(d, self.arith(m, op, m.get(d), sv[1](m), w))
        if what.startswith('cmps'):
            self.emit('si -= &buf;')
        self.emit('di -= &buf;')

        def run(m, what=what, rep=rep, n=n, k1=k1, k2=k2, acc=acc, step=step, flag=flag, body=body):
            def rd(o):
                return m.buf[o] | (m.buf[o + 1] << 8 if step == 2 else 0)
            si, di = k1, k2
            if acc is not None:
                m.set('al' if step == 1 else 'ax', acc)
            mask = (1 << (8 * step)) - 1

            def one():
                nonlocal si, di
                x = rd(si) if what.startswith('cmps') else m.get('al' if step == 1 else 'ax')
                y = rd(di)
                if what.startswith('cmps'):
                    si += step
                di += step
                r = (x - y) & mask
                m.cf, m.zf, m.sf = int(x < y), int(r == 0), r >> (8 * step - 1)
            if rep:
                cx = n
                m.zf, m.cf = int(n == 0), 0
                while cx:
                    cx -= 1
                    one()
                    if rep == 'repe_' and not m.zf:
                        break
                    if rep == 'repne_' and m.zf:
                        break
                m.set('cx', cx)
            else:
                one()
            if (m.zf if flag == 'zero' else m.cf):
                body(m)
            if what.startswith('cmps'):
                m.set('si', si)
            m.set('di', di)
            m.pf = m.af = None
        return run

    def s_call(self, locked, budget):
        """call a sub, by name or through the table of their addresses; the
        registers it may clobber are set again after it"""
        g = self.g
        ok = [s for s in self.subs if not ((s[1] | s[2]) & locked)]
        indirect = g.random() < 0.3
        if indirect:
            ok = [s for s in ok if not (UNITS['bx'] & locked)]
        if not ok:
            return lambda m: None
        k = self.subs.index(g.choice(ok))
        name, outs, clob, srun = self.subs[k]
        if indirect:
            self.emit('bx = %d;' % (2 * k))
            self.emit('call fz_subs[bx] like %s;' % name)
        else:
            self.emit('call %s;' % name)
        consts = {}
        for r in W16:
            if UNITS[r] & clob:
                consts[r] = g.randrange(1 << 16)
                self.emit('%s = 0x%x;' % (r, consts[r]))

        def run(m, k=k, srun=srun, consts=consts, indirect=indirect):
            if indirect:
                m.set('bx', 2 * k)
            srun(m)
            for r, v in consts.items():
                m.set(r, v)
            m.cf = m.zf = m.sf = m.pf = m.af = None
        return run

    def s_datas(self, locked, budget):
        """read the constant tables (fz_cw in cs, fz_db in ds), or write a
        word of fz_cv in cs and read it back"""
        g = self.g
        k = g.randrange(3)
        if k == 2:
            w = 16
            d = self.dst(16, locked)
            if not d:
                return lambda m: None
            for _ in range(10):         # a register or a constant: no memory to memory
                s = self.src(16, locked)
                if s[0] in W16 or s[0].startswith('0x'):
                    break
            else:
                return lambda m: None
            o = 2 * g.randrange(4)
            self.emit('fz_cv[%d] = %s;' % (o, s[0]))
            self.emit('%s = fz_cv[%d];' % (d, o))
        else:
            w = g.choice([8, 16]) if k == 0 else 8
            d = self.dst(w, locked)
            if not d:
                return lambda m: None
            if k == 0:
                o = g.randrange(8) * (2 if w == 16 else 1)
                if w == 8:
                    self.emit('%s = byte fz_cw[%d];' % (d, o))
                elif g.random() < 0.5:
                    self.emit('%s = fz_cw.w[%d];' % (d, o // 2))     # the same word, by its number
                else:
                    self.emit('%s = fz_cw[%d];' % (d, o))
            else:
                o = g.randrange(16)
                self.emit('%s = fz_db[%d];' % (d, o))

        def run(m, k=k, d=d, o=o, w=w, s=(s if k == 2 else None)):
            if k == 2:
                m.set(d, s[1](m))
            elif k == 0:
                v = FZ_CW[o // 2] if w == 16 else (FZ_CW[o // 2] >> (8 * (o & 1))) & 0xff
                m.set(d, v)
            else:
                m.set(d, FZ_DB[o])
        return run


    # -- group B: int, pushf and popf, asm with its effects

    def s_int(self, locked, budget):
        """int FZVEC: fz_h, an interrupt proc of the same file, adds one to
        buf[60]; nothing else changes, the flags are taken as lost"""
        self.emit('int 0x%x ();' % FZVEC)

        def run(m):
            m.buf[60] = (m.buf[60] + 1) & 0xff
            m.cf = m.zf = m.sf = m.pf = m.af = None
        return run

    def s_flagsave(self, locked, budget):
        """x op= y; pushf; z op= w; popf; if(flag) {...}; cld: the flags of
        the first operation, kept across the second"""
        g = self.g
        w = g.choice([8, 16])
        d1, d2 = self.dst(w, locked), self.dst(w, locked)
        if not d1 or not d2:
            return lambda m: None
        op1, op2 = g.choice('+-&|^'), g.choice('+-&|^')
        s1, s2 = self.src(w, locked), self.src(w, locked)
        flag = g.choice(['carry', 'zero', 'sign'])
        bw = g.choice([8, 16])
        bd = self.dst(bw, locked) or ('al' if bw == 8 else 'ax')
        bop = g.choice('+-&|^')
        bs = self.src(bw, locked)
        self.emit('%s %s= %s;' % (d1, op1, s1[0]))
        self.emit('pushf;')
        self.emit('%s %s= %s;' % (d2, op2, s2[0]))
        self.emit('popf;')
        self.emit('if(%s) {' % flag)
        self.emit('  %s %s= %s;' % (bd, bop, bs[0]))       # no strings: the direction flag is not known here
        self.emit('}')
        self.emit('cld;')

        def run(m, d1=d1, d2=d2, op1=op1, op2=op2, s1=s1, s2=s2, w=w):
            m.set(d1, self.arith(m, op1, m.get(d1), s1[1](m), w))
            kept = (m.cf, m.zf, m.sf, m.pf, m.af)
            m.set(d2, self.arith(m, op2, m.get(d2), s2[1](m), w))
            m.cf, m.zf, m.sf, m.pf, m.af = kept
            if {'carry': m.cf, 'zero': m.zf, 'sign': m.sf}[flag]:
                m.set(bd, self.arith(m, bop, m.get(bd), bs[1](m), bw))
        return run

    def s_cli(self, locked, budget):
        """cli; a statement; sti: the timer's interrupt held back meanwhile"""
        self.emit('cli;')
        f = self.s_op(locked, budget)
        self.emit('sti;')
        return f

    ASMS = [
        # (text, reads, writes, model): a and b two different registers
        ('movw %%%(a)s, %%%(b)s', 'a', 'b', lambda m, a, b: m.set(b, m.get(a))),
        ('xchgw %%%(a)s, %%%(b)s', 'ab', 'ab', lambda m, a, b: (lambda x, y: (m.set(a, y), m.set(b, x)))(m.get(a), m.get(b))),
        ('addw %%%(a)s, %%%(b)s', 'ab', 'bf', None),
        ('notw %%%(b)s\\nnegw %%%(b)s', 'b', 'bf', None),
    ]

    def s_asm(self, locked, budget):
        """a line or two of assembly with its effects declared"""
        g = self.g
        regs = [r for r in W16 if not (UNITS[r] & locked)]
        if len(regs) < 2:
            return lambda m: None
        k = g.randrange(len(self.ASMS))
        text, rd, wr, model = self.ASMS[k]
        a = g.choice(W16)
        b = g.choice([r for r in regs if r != a])
        if 'a' in wr and a not in regs:
            a = g.choice([r for r in regs if r != b])
        names = {'a': a, 'b': b, 'f': 'flags'}
        reads = ', '.join(names[c] for c in rd)
        writes = ', '.join(names[c] for c in wr)
        self.emit('asm "%s" reads(%s) writes(%s);' % (text % {'a': a, 'b': b}, reads, writes))
        flag = None
        if 'f' in wr and g.random() < 0.5:
            flag = g.choice(['carry', 'zero', 'sign'])
            bd = self.dst(16, locked | UNITS[b]) or None
            if bd:
                self.emit('if(%s) {' % flag)
                self.emit('  %s += 1;' % bd)
                self.emit('}')
            else:
                flag = None

        def run(m, k=k, a=a, b=b, flag=flag, bd=(bd if flag else None)):
            if k in (0, 1):
                self.ASMS[k][3](m, a, b)
            elif k == 2:
                m.set(b, self.arith(m, '+', m.get(b), m.get(a), 16))
            else:
                x = (~m.get(b)) & 0xffff
                r = (-x) & 0xffff
                m.cf, m.zf, m.sf = int(x != 0), int(r == 0), r >> 15
                m.pf, m.af = int(bin(r & 0xff).count('1') % 2 == 0), None
                m.set(b, r)
            if flag and {'carry': m.cf, 'zero': m.zf, 'sign': m.sf}[flag]:
                m.set(bd, (m.get(bd) + 1) & 0xffff)
        return run


FZVEC = int(os.environ.get('FZVEC', '0xf0'), 0)
FZ_CW = [0x1234, 0x8000, 0xffff, 0, 0x7f80, 0x00ff, 0xa55a, 0x0001]
FZ_DB = [0, 1, 0x7f, 0x80, 0xff, 0x55, 0xaa, 3, 9, 0x10, 0x20, 0x40, 0xfe, 0x81, 0x33, 0xcc]


def rnd_stream(seed):
    while True:
        seed = (seed * 25173 + 13849) & 0xffff
        yield seed


def make(seed, nprocs, cases, out, cpu):
    rng = random.Random(seed)
    if FLAT:                    # the module holds its own memory
        head = ['data byte buf[%d];' % BUF, 'data byte buf2[%d];' % BUF, 'data word res[6];', 'data word fp[2];']
    else:
        head = ['extern byte buf[];', 'extern word res[];', 'extern far fp;']
    src = ['// generated by fuzz.py, seed %d' % seed] + head + \
        (['extern word arg[];'] if ISR else []) + ['']
    src += ['macro %s { %s }' % (n, t) for n, (t, u) in sorted(Gen.MACROS.items())] + ['']
    src += ['data cs word fz_cw[8] = {%s};' % ', '.join('0x%x' % v for v in FZ_CW),
            'data byte fz_db[16] = {%s};' % ', '.join('0x%x' % v for v in FZ_DB),
            'data cs word fz_cv[4];', '']
    if not ISR:     # the handler that int FZVEC reaches (the driver puts it on the vector)
        src += ['interrupt proc fz_h()\n{\n  ds = data;\n  buf[60] += 1;\n}\n']
    else:           # an own stack for half the routines, in the program's data
        src += ['data cs word fz_ss;', 'data word fz_stk[256];', 'proc fz_setss()\n{\n  fz_ss = ds;\n}\n']
    # subs: every register an input; some outputs, some clobbered, the
    # rest kept (a88 saves what they write)
    subs = []
    heads = []
    for k in range(rng.randint(2, 4)):
        outs = [r for r in W16 if rng.random() < 0.3]
        clob = [r for r in W16 if r not in outs and rng.random() < 0.3]
        heads.append((outs, clob, 'sub s%d(in: %s; out: %s; clobbers: %s; es: set)' %
                      (k, ', '.join(W16), ', '.join(outs) or '-', ', '.join(clob) or '-')))
    src += [h + ';' for o, c, h in heads]           # declared first, for the table
    src.append('data word fz_subs[] = {%s};\n' % ', '.join('&s%d' % k for k in range(len(heads))))
    for k, (outs, clob, head) in enumerate(heads):
        g = Gen(rng, subs)              # a sub calls only those written before it
        g.args = False
        fs = [g.stmt(set(), max(2, BUDGET // 2)) for _ in range(rng.randint(2, 5))]
        su = set().union(*(UNITS[r] for r in outs)) if outs else set()
        cu = set().union(*(UNITS[r] for r in clob)) if clob else set()
        src.append(head + '\n{')
        src += g.lines
        src.append('}\n')

        def srun(m, fs=fs, changed=su | cu):
            saved = dict(m.r)
            for f in fs:
                f(m)
            for r in W16:
                if not (UNITS[r] & changed):
                    m.r[r] = saved[r]
        subs.append(('s%d' % k, su, cu, srun))
    procs = []
    for i in range(nprocs):
        g = Gen(rng, subs)
        consts = [rng.randrange(1 << 16) for _ in range(4)]
        if ISR:                 # called through int 0xf0, the arguments in arg[]
            g.emit('ds = data;')
            g.emit('cld;')
            g.emit('ax = word arg[0];')
            g.emit('bx = word arg[2];')
        else:
            g.emit('ax = a;')
            g.emit('bx = b;')
        g.emit('cx = 0x%x;' % consts[0])
        g.emit('dx = 0x%x;' % consts[1])
        g.emit('si = 0x%x;' % consts[2])
        g.emit('di = 0x%x;' % consts[3])
        g.emit('push(ds);')
        g.emit('pop(es);')
        fs = [g.stmt(set(), BUDGET) for _ in range(rng.randint(*STMTS))]
        for k, r in enumerate(W16):
            g.emit('word res[%d] = %s;' % (2 * k, r))
        if ISR and rng.random() < 0.5:
            src.append('interrupt proc f%d() stack(fz_ss, &fz_stk + 512)\n{' % i)
        else:
            src.append(('interrupt proc f%d()\n{' if ISR else 'proc f%d(word a, word b)\n{') % i)
        src += g.lines
        src.append('}\n')

        def run(a, b, buf, buf2, fs=fs, consts=consts):
            m = M(a, b, buf, buf2)
            m.r.update(ax=a, bx=b, cx=consts[0], dx=consts[1], si=consts[2], di=consts[3])
            for f in fs:
                f(m)
            return [m.r[r] for r in W16], m.buf + m.buf2
        procs.append(run)
    # expected hashes, as fzmain.c computes them
    want = []
    for i, run in enumerate(procs):
        r = rnd_stream(i * 7 + 1)
        h = 0
        for _ in range(cases):
            a = next(r)
            b = next(r)
            buf = bytes(next(r) >> 8 for _ in range(BUF))
            buf2 = bytes(next(r) >> 8 for _ in range(BUF))
            regs, mem = run(a, b, buf, buf2)
            for v in regs:
                h = ((h << 1 | h >> 15) & 0xffff) ^ v
            for v in mem:
                h = ((h << 1 | h >> 15) & 0xffff) ^ v
        want.append(h)
    open(out + '/fz.a88', 'w').write('\n'.join(src) + '\n')
    c = ['/* generated by fuzz.py, seed %d */' % seed, '#include <stdio.h>',
         '#ifdef A88_AUTO', 'extern unsigned char a88_cpu186;', 'unsigned a88_init(void);', '#endif',
         'unsigned char buf[%d];' % BUF, 'unsigned char buf2[%d];' % BUF,
         'unsigned char __far *fp;', 'unsigned short res[6];']
    c += ['#ifndef VEC', '#define VEC 0xf0', '#endif', 'void fz_h(void);', 'void fz_h_keepds(void);']
    c += ['void f%d(unsigned short, unsigned short);' % i for i in range(nprocs)]
    c.append('static void (*const fs[])(unsigned short, unsigned short) = {%s};' %
             ', '.join('f%d' % i for i in range(nprocs)))
    c.append('static const unsigned short want[] = {%s};' % ', '.join('0x%04x' % w for w in want))
    c.append('''static unsigned short seed;
static unsigned short rnd(void) { seed = seed * 25173 + 13849; return seed; }
int main(void)
{
  unsigned i, k, j, bad = 0, kept = 0;
  unsigned short h, s1, d1, e1, s2, d2, e2;
  unsigned cpu = 0;
  unsigned short ds;
  __asm__ ("mov %%%%ds,%%0" : "=r" (ds));
  fp = (unsigned char __far *)(((unsigned long)ds << 16) | (unsigned short)buf2);
  {     /* fz_h on VEC, for int VEC in the routines */
    unsigned short __far *vec = (unsigned short __far *)(VEC * 4UL);
#ifdef __IA16_CMODEL_MEDIUM__
    unsigned long fa = (unsigned long)fz_h;
    vec[0] = (unsigned short)fa; vec[1] = (unsigned short)(fa >> 16);
#else
    unsigned short cs;
    __asm__ ("mov %%%%cs,%%0" : "=r" (cs));
    vec[0] = (unsigned short)fz_h; vec[1] = cs;
#endif
    fz_h_keepds();
  }
#ifdef A88_AUTO
  cpu = a88_init() ? 186 : 8088;
#endif
  for(i = 0; i < %d; ++i) {
    h = 0;
    seed = i * 7 + 1;
    for(k = 0; k < %d; ++k) {
      unsigned short a = rnd(), b = rnd();
      for(j = 0; j < %d; ++j) buf[j] = rnd() >> 8;
      for(j = 0; j < %d; ++j) buf2[j] = rnd() >> 8;
      for(j = 0; j < 6; ++j) res[j] = 0;
      __asm__ volatile ("mov %%%%si,%%0\\n\\tmov %%%%di,%%1\\n\\tmov %%%%es,%%2" : "=m" (s1), "=m" (d1), "=m" (e1));
      fs[i](a, b);
      __asm__ volatile ("mov %%%%si,%%0\\n\\tmov %%%%di,%%1\\n\\tmov %%%%es,%%2" : "=m" (s2), "=m" (d2), "=m" (e2));
      if(s1 != s2 || d1 != d2 || e1 != e2) ++kept;
      for(j = 0; j < 6; ++j) h = (h << 1 | h >> 15) ^ res[j];
      for(j = 0; j < %d; ++j) h = (h << 1 | h >> 15) ^ buf[j];
      for(j = 0; j < %d; ++j) h = (h << 1 | h >> 15) ^ buf2[j];
    }
    if(h != want[i]) {
      printf("FAIL f%%u %%04x want %%04x\\n", i, h, want[i]);
      ++bad;
    }
  }
  printf("fuzz %s seed %d: %%u x %d, %%u wrong, %%u kept faults, chose %%u\\n", %d, bad, kept, cpu);
  return 0;
}''' % (nprocs, cases, BUF, BUF, BUF, BUF, cpu, seed, cases, nprocs))
    if ISR:
        c = isr_driver(c, nprocs, cases, cpu, seed)
    if FLAT:
        c = flat_driver(c, nprocs, cases, cpu, seed)
    open(out + '/fzmain.c', 'w').write('\n'.join(c) + '\n')


def flat_driver(c, nprocs, cases, cpu, seed):
    """the driver for a flat module (a88 -mflat): fuzzrun.sh links the
    module and includes its bytes and offsets (flatmod.py) before this
    file; it runs where it is, on a paragraph of the program's data; its entries
    are called far (proc k at 3 * k, a88_init after them under -mauto),
    and its own memory is filled and hashed through a far pointer"""
    head = ['/* generated by fuzz.py, seed %d: flat module */' % seed, '#include <stdio.h>', '#include <string.h>',
            '#ifndef VEC', '#define VEC 0xf0', '#endif']
    head.append([l for l in c if l.startswith('static const unsigned short want[]')][0])
    head.append('''static unsigned short fptr[2] __attribute__((used));
static unsigned short ga __attribute__((used)), gb __attribute__((used)), sv[8] __attribute__((used));
static unsigned short seed;
static unsigned short rnd(void) { seed = seed * 25173 + 13849; return seed; }
/* the call and the registers around it in one piece of assembly, so
   that nothing the compiler adds comes between them; everything through
   ss, which is the program's data: ds may hold the module's segment here,
   as the compiler loads it to reach the module's memory; for the call ds
   is set to the program's data, as a C caller has it, so that the module
   must set its own, and the compiler's ds comes back after */
static unsigned short callf(unsigned k, unsigned short a, unsigned short b)
{
  unsigned short r;
  fptr[0] = 3 * k;
  ga = a;
  gb = b;
  __asm__ volatile ("mov %%%%si,%%%%ss:sv\\n\\tmov %%%%di,%%%%ss:sv+2\\n\\tmov %%%%es,%%%%ss:sv+4\\n\\t"
                    "push %%%%ds\\n\\tpush %%%%ss\\n\\tpop %%%%ds\\n\\t"
                    "mov %%%%ds,%%%%ss:sv+6\\n\\tpushw %%%%ss:gb\\n\\tpushw %%%%ss:ga\\n\\tlcall *%%%%ss:fptr\\n\\taddw $4,%%%%sp\\n\\t"
                    "mov %%%%si,%%%%ss:sv+8\\n\\tmov %%%%di,%%%%ss:sv+10\\n\\tmov %%%%es,%%%%ss:sv+12\\n\\t"
                    "mov %%%%ds,%%%%ss:sv+14\\n\\tpop %%%%ds\\n\\tmov %%%%ax,%%0"
                    : "=m" (r) : : "ax", "bx", "cx", "dx", "memory");
  return r;
}
int main(void)
{
  unsigned i, k, j, bad = 0, kept = 0;
  unsigned short h, ds, seg, loc;
  unsigned cpu = 0;
  unsigned char __far *m;
  __asm__ ("mov %%%%ds,%%0" : "=r" (ds));
  loc = (unsigned short)fzmod;          /* on a paragraph: the module runs where it is */
  if(loc & 15) { printf("fuzz: module not on a paragraph\\n"); return 1; }
  seg = ds + (loc >> 4);
  fptr[1] = seg;
  m = (unsigned char __far *)((unsigned long)seg << 16);
  *(unsigned short __far *)(m + FZMOD_OFF_fp) = FZMOD_OFF_buf2;
  *(unsigned short __far *)(m + FZMOD_OFF_fp + 2) = seg;
  {     /* fz_h, in the module, on VEC */
    unsigned short __far *vec = (unsigned short __far *)(VEC * 4UL);
    vec[0] = FZMOD_OFF_fz_h; vec[1] = seg;
  }
#ifdef A88_AUTO
  cpu = callf(%d, 0, 0) ? 186 : 8088;
#endif
  for(i = 0; i < %d; ++i) {
    h = 0;
    seed = i * 7 + 1;
    for(k = 0; k < %d; ++k) {
      unsigned short a = rnd(), b = rnd();
      for(j = 0; j < %d; ++j) m[FZMOD_OFF_buf + j] = rnd() >> 8;
      for(j = 0; j < %d; ++j) m[FZMOD_OFF_buf2 + j] = rnd() >> 8;
      for(j = 0; j < 12; ++j) m[FZMOD_OFF_res + j] = 0;
      callf(i, a, b);
      if(sv[0] != sv[4] || sv[1] != sv[5] || sv[2] != sv[6] || sv[3] != sv[7]) ++kept;
      for(j = 0; j < 6; ++j) h = (h << 1 | h >> 15) ^ *(unsigned short __far *)(m + FZMOD_OFF_res + 2 * j);
      for(j = 0; j < %d; ++j) h = (h << 1 | h >> 15) ^ m[FZMOD_OFF_buf + j];
      for(j = 0; j < %d; ++j) h = (h << 1 | h >> 15) ^ m[FZMOD_OFF_buf2 + j];
    }
    if(h != want[i]) {
      printf("FAIL f%%u %%04x want %%04x\\n", i, h, want[i]);
      ++bad;
    }
  }
  printf("fuzz %s seed %d: %%u x %d, %%u wrong, %%u kept faults, chose %%u\\n", %d, bad, kept, cpu);
  return 0;
}''' % (nprocs, nprocs, cases, BUF, BUF, BUF, BUF, cpu + '-flat', seed, cases, nprocs))
    return head


def isr_driver(c, nprocs, cases, cpu, seed):
    """the driver for interrupt procs: each routine is put on int 0xf0 and
    raised by isr_call (isrcall.S) with every register, ds, bp and the
    flags random; all of them must come back unchanged (a difference
    counts as a kept fault), and the memories hash as the model says"""
    head = c[:c.index('unsigned short res[6];') + 1]
    head += ['#ifndef VEC', '#define VEC 0xf0', '#endif',     # fuzzrun.sh gives each build its own
             'unsigned short arg[2];', 'void isr_call(unsigned short *, unsigned short *);']
    head += ['void fz_setss(void);']
    head += ['void f%d(void); void f%d_keepds(void);' % (i, i) for i in range(nprocs)]
    head.append('static void (*const fs[])(void) = {%s};' % ', '.join('f%d' % i for i in range(nprocs)))
    head.append('static void (*const keep[])(void) = {%s};' % ', '.join('f%d_keepds' % i for i in range(nprocs)))
    head.append([l for l in c if l.startswith('static const unsigned short want[]')][0])
    head.append('''static unsigned short seed;
static unsigned short rnd(void) { seed = seed * 25173 + 13849; return seed; }
static unsigned short noise = 1;    /* the registers' values: a sequence of their own */
static unsigned short rnd2(void) { noise = noise * 31421 + 6927; return noise; }
int main(void)
{
  unsigned i, k, j, bad = 0, kept = 0;
  unsigned short h, in[11], out[11];
  unsigned cpu = 0;
  unsigned short ds, cs;
  unsigned short __far *vec = (unsigned short __far *)(VEC * 4UL);   /* int VEC */
  __asm__ ("mov %%%%ds,%%0" : "=r" (ds));
  __asm__ ("mov %%%%cs,%%0" : "=r" (cs));
  fp = (unsigned char __far *)(((unsigned long)ds << 16) | (unsigned short)buf2);
#ifdef A88_AUTO
  cpu = a88_init() ? 186 : 8088;
#endif
  fz_setss();               /* the own stack's segment: the program's data */
  for(i = 0; i < %d; ++i) keep[i]();
  for(i = 0; i < %d; ++i) {
#ifdef __IA16_CMODEL_MEDIUM__
    unsigned long fa = (unsigned long)fs[i];
    vec[0] = (unsigned short)fa; vec[1] = (unsigned short)(fa >> 16);
#else
    vec[0] = (unsigned short)fs[i]; vec[1] = cs;
#endif
    h = 0;
    seed = i * 7 + 1;
    for(k = 0; k < %d; ++k) {
      arg[0] = rnd(); arg[1] = rnd();
      for(j = 0; j < %d; ++j) buf[j] = rnd() >> 8;
      for(j = 0; j < %d; ++j) buf2[j] = rnd() >> 8;
      for(j = 0; j < 6; ++j) res[j] = 0;
      for(j = 0; j < 9; ++j) in[j] = rnd2();
      in[9] = (rnd2() & 0x0ed5) | 0xf002;     /* CF PF AF ZF SF IF DF OF, never TF */
      isr_call(in, out);
      for(j = 0; j < 9; ++j) if(in[j] != out[j]) ++kept;
      if((in[9] ^ out[9]) & 0x0ed5) ++kept;
      if(in[10] != out[10]) ++kept;
      for(j = 0; j < 6; ++j) h = (h << 1 | h >> 15) ^ res[j];
      for(j = 0; j < %d; ++j) h = (h << 1 | h >> 15) ^ buf[j];
      for(j = 0; j < %d; ++j) h = (h << 1 | h >> 15) ^ buf2[j];
    }
    if(h != want[i]) {
      printf("FAIL f%%u %%04x want %%04x\\n", i, h, want[i]);
      ++bad;
    }
  }
  printf("fuzz %s seed %d: %%u x %d, %%u wrong, %%u kept faults, chose %%u\\n", %d, bad, kept, cpu);
  return 0;
}''' % (nprocs, nprocs, cases, BUF, BUF, BUF, BUF, cpu + '-isr', seed, cases, nprocs))
    return head


# FZISR=1: the routines are interrupt procs (see isr_driver)
ISR = bool(os.environ.get('FZISR'))
# FZFLAT=1: the routines in a flat module (a88 -mflat), see flat_driver
FLAT = bool(os.environ.get('FZFLAT'))
ARGN = {'a': 'word arg[0]', 'b': 'word arg[2]'} if ISR else {'a': 'a', 'b': 'b'}
# the size knobs, for the extreme runs (fuzzrun.sh passes them through)
DEPTH = int(os.environ.get('FZDEPTH', 3))
BLOCK = int(os.environ.get('FZBLOCK', 3))
BUDGET = int(os.environ.get('FZBUDGET', 6))
STMTS = tuple(int(x) for x in os.environ.get('FZSTMTS', '3,8').split(','))

if __name__ == '__main__':
    seed, n, cases, out = int(sys.argv[1]), int(sys.argv[2]), int(sys.argv[3]), sys.argv[4]
    cpu = '8088'
    for a in sys.argv[5:]:
        if a.startswith('-m') and a[2:] in ('8088', '186', 'auto'):
            cpu = a[2:]
    make(seed, n, cases, out, cpu)
