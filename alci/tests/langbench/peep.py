#!/usr/bin/env python3
"""peep.py: a peephole pass over ia16-elf-gcc assembly (AT&T syntax), tuned
for the 8088, where every byte of code costs about 4 cycles to fetch and a
shift by CL costs 8 + 4 cycles a bit.

    peep.py in.s out.s        (prints what it changed on stderr)

It works one function at a time with a register liveness analysis over the
function's jumps (sub-registers al, ah, ... apart, flags as a register). An
instruction it does not know is taken to read every register and write
none, so it never makes a change it cannot prove. The rewrites:

  shift8   movb $8,%cl ; shlw %cl,%ax   ->  movb %al,%ah ; xorb %al,%al
           (and shrw: movb %ah,%al ; xorb %ah,%ah), 44 cycles -> about 13;
           the movb $8,%cl goes too when CL is not read afterwards
  fold     movw $sym,%si ; op ...(%bx,%si)  ->  op ...sym(%bx)  (SI dead)
  copy     movb x,%dl ; movb %dl,%cl        ->  movb x,%cl      (DL dead)
  deadreg  a move into a register that nothing reads afterwards
  deadslot a store into a stack slot (n(%bp)) that the function never reads
  constreg a register set once to a constant on entry: its reads become the
           constant, and the register is free again
  constslot the same for a stack slot stored once on entry
  promote  a stack slot moved into a register the function leaves free
"""
import re
import sys

R8 = ['al', 'ah', 'bl', 'bh', 'cl', 'ch', 'dl', 'dh']
W = {'ax': ['al', 'ah'], 'bx': ['bl', 'bh'], 'cx': ['cl', 'ch'], 'dx': ['dl', 'dh'],
     'si': ['si'], 'di': ['di'], 'bp': ['bp'], 'sp': ['sp'],
     'ds': ['ds'], 'es': ['es'], 'ss': ['ss'], 'cs': ['cs']}
for r in R8:
    W[r] = [r]
ALL = set(sum(W.values(), [])) | {'flags'}
# what a call is taken to change: nothing but the flags, the safe side
# for liveness (a register thought kept is never thought free)
SCRATCH = {'flags'}
# what the caller may read when the function returns: the registers a
# function must keep (si, di, bp, the segments) and ax, dx (the result);
# bx and cx are free for the callee in gcc-ia16's conventions
AT_RET = ALL - {'flags', 'bl', 'bh', 'cl', 'ch'}

JCC = re.compile(r'^j(n?[abcegloszp]|n?[abgl]e|cxz|n?[op]e?|ae|nae|be|nbe|ge|nge|le|nle|c|nc)$')
FLAGW = {'add', 'sub', 'and', 'or', 'xor', 'cmp', 'test', 'inc', 'dec', 'neg',
         'shl', 'shr', 'sar', 'sal', 'rol', 'ror', 'mul', 'imul', 'div', 'idiv'}


def split_ops(s):
    out, depth, cur = [], 0, ''
    for ch in s:
        if ch == '(':
            depth += 1
        elif ch == ')':
            depth -= 1
        if ch == ',' and depth == 0:
            out.append(cur.strip())
            cur = ''
        else:
            cur += ch
    if cur.strip():
        out.append(cur.strip())
    return out


def regs_in(op):
    return [x for x in re.findall(r'%([a-z]{2})', op)]


def units(rs):
    s = set()
    for r in rs:
        s |= set(W.get(r, []))
    return s


def is_reg(op):
    return re.fullmatch(r'%[a-z]{2}', op) is not None


def is_mem(op):
    return not op.startswith('$') and not is_reg(op)


def mem_uses(op):
    """registers a memory operand reads: its address and its segment"""
    u = units(regs_in(op))
    m = re.match(r'%([a-z]s):', op)
    if not m:
        u.add('ds' if 'bp' not in regs_in(op) else 'ss')
    return u


class Ins:
    def __init__(self, text):
        self.text = text
        t = text.strip()
        parts = t.split(None, 1)
        self.op = parts[0]
        self.args = split_ops(parts[1]) if len(parts) > 1 else []
        self.label = None

    def base(self):
        o = self.op
        if o in ('rep', 'repe', 'repz', 'repne', 'repnz'):
            return o
        if o[-1] in 'bw' and o[:-1] in ('mov', 'add', 'sub', 'and', 'or', 'xor', 'cmp',
                                        'test', 'inc', 'dec', 'neg', 'not', 'shl', 'shr',
                                        'sar', 'sal', 'rol', 'ror', 'rcl', 'rcr', 'adc',
                                        'sbb', 'push', 'pop', 'lea', 'xchg', 'mul',
                                        'imul', 'div', 'idiv', 'lods', 'stos', 'movs',
                                        'cmps', 'scas'):
            return o[:-1]
        return o

    def width(self):
        if self.op.endswith('b') and self.base() != self.op:
            return 8
        return 16

    def use_def(self):
        """(uses, defs) as sets of register units; None: unknown"""
        b, a = self.base(), self.args
        U, D = set(), set()

        def src(op):
            if is_reg(op):
                U.update(units(regs_in(op)))
            elif not op.startswith('$'):
                U.update(mem_uses(op))

        def dst(op, read):
            if is_reg(op):
                if read:
                    U.update(units(regs_in(op)))
                D.update(units(regs_in(op)))
            else:
                U.update(mem_uses(op))

        if b == 'mov' and len(a) == 2:
            src(a[0]); dst(a[1], False)
        elif b in ('add', 'sub', 'and', 'or', 'xor', 'adc', 'sbb') and len(a) == 2:
            src(a[0]); dst(a[1], True); D.add('flags')
            if b in ('adc', 'sbb'):
                U.add('flags')
        elif b in ('cmp', 'test') and len(a) == 2:
            src(a[0]); src(a[1]); D.add('flags')
        elif b in ('inc', 'dec', 'neg', 'not') and len(a) == 1:
            dst(a[0], True)
            if b != 'not':
                D.add('flags')
        elif b in ('shl', 'shr', 'sar', 'sal', 'rol', 'ror', 'rcl', 'rcr'):
            if len(a) == 2:
                src(a[0]); dst(a[1], True)
            elif len(a) == 1:
                dst(a[0], True)
            else:
                return None
            D.add('flags')
            if b in ('rcl', 'rcr'):
                U.add('flags')
        elif b == 'lea' and len(a) == 2:
            U.update(units(regs_in(a[0]))); dst(a[1], False)
        elif b == 'xchg' and len(a) == 2:
            dst(a[0], True); dst(a[1], True)
        elif b == 'push' and len(a) == 1:
            src(a[0]); U.add('sp'); D.add('sp')
        elif b == 'pop' and len(a) == 1:
            dst(a[0], False); U.update({'sp', 'ss'}); D.add('sp')
        elif b in ('mul', 'imul', 'div', 'idiv') and len(a) == 1:
            src(a[0])
            if self.width() == 8:
                U.add('al'); D.update({'al', 'ah'})
                if b in ('div', 'idiv'):
                    U.add('ah')
            else:
                U.update({'al', 'ah'}); D.update({'al', 'ah', 'dl', 'dh'})
                if b in ('div', 'idiv'):
                    U.update({'dl', 'dh'})
            D.add('flags')
        elif self.op == 'cbtw':
            U.add('al'); D.add('ah')
        elif self.op == 'cwtd':
            U.update({'al', 'ah'}); D.update({'dl', 'dh'})
        elif self.op == 'lahf':
            U.add('flags'); D.add('ah')
        elif self.op == 'sahf':
            U.add('ah'); D.add('flags')
        elif self.op in ('cld', 'std', 'clc', 'stc', 'cmc'):
            D.add('flags')
            if self.op == 'cmc':
                U.add('flags')
        elif JCC.match(self.op):
            U.add('flags')
        elif self.op in ('jmp', 'nop'):
            pass
        elif self.op == 'call':
            U.update(ALL); D.update(SCRATCH)
        else:
            return None
        return U, D


def parse(lines):
    """split into functions: lists of entries, an entry a label or an Ins"""
    items = []
    for ln in lines:
        s = ln.split('#')[0].rstrip()
        m = re.match(r'^([.A-Za-z_][\w.$]*):\s*$', s)
        if m:
            items.append(('label', m.group(1), ln))
        elif s.strip() == '' or s.strip().startswith('.'):
            items.append(('dir', None, ln))
        else:
            items.append(('ins', Ins(s), ln))
    return items


def liveness(body):
    """body: list of ('label', name) / ('ins', Ins). Returns live-after sets
    for each index (None for labels); unknown ins: everything live"""
    n = len(body)
    lab = {body[i][1]: i for i in range(n) if body[i][0] == 'label'}
    ud = [None] * n
    succ = [[] for _ in range(n)]
    for i, (k, x) in enumerate(body):
        if k == 'label':
            succ[i] = [i + 1] if i + 1 < n else []
            continue
        r = x.use_def()
        ud[i] = r if r is not None else (set(ALL), set())
        if x.op == 'ret' or x.op == 'lret':
            ud[i] = (set(AT_RET), set())
            succ[i] = []
        elif x.op == 'jmp':
            t = x.args[0] if x.args else ''
            succ[i] = [lab[t]] if t in lab else []
            if t not in lab:
                ud[i] = (set(ALL), set())
        elif JCC.match(x.op) or x.op.startswith('loop'):
            t = x.args[0] if x.args else ''
            succ[i] = ([lab[t]] if t in lab else []) + ([i + 1] if i + 1 < n else [])
            if t not in lab:
                ud[i] = (set(ALL), set())
        else:
            succ[i] = [i + 1] if i + 1 < n else []
    live_in = [set() for _ in range(n)]
    live_out = [set() for _ in range(n)]
    changed = True
    while changed:
        changed = False
        for i in range(n - 1, -1, -1):
            out = set()
            for s in succ[i]:
                out |= live_in[s]
            if not succ[i] and body[i][0] == 'label':
                out = set(ALL)
            if ud[i] is None:
                inn = out
            else:
                u, d = ud[i]
                inn = u | (out - d)
            if out != live_out[i] or inn != live_in[i]:
                live_out[i], live_in[i] = out, inn
                changed = True
    return live_out


def mk(op, a, b=None):
    return Ins('\t%s\t%s' % (op, a if b is None else a + ',\t' + b))


LO = {'ax': 'al', 'bx': 'bl', 'dx': 'dl'}
HI = {'ax': 'ah', 'bx': 'bh', 'dx': 'dh'}


def one_pass(body, log, fname):
    lo = liveness(body)
    for i in range(len(body) - 1):
        if body[i][0] != 'ins' or body[i + 1][0] != 'ins':
            continue
        a, b = body[i][1], body[i + 1][1]
        # shift8
        if a.op == 'movb' and a.args == ['$8', '%cl'] and b.op in ('shlw', 'shrw') \
                and len(b.args) == 2 and b.args[0] == '%cl' and b.args[1][1:] in LO \
                and 'flags' not in lo[i + 1]:
            r = b.args[1][1:]
            if b.op == 'shlw':
                new = [mk('movb', '%' + LO[r], '%' + HI[r]), mk('xorb', '%' + LO[r], '%' + LO[r])]
            else:
                new = [mk('movb', '%' + HI[r], '%' + LO[r]), mk('xorb', '%' + HI[r], '%' + HI[r])]
            keep_cl = 'cl' in lo[i + 1]
            body[i:i + 2] = ([('ins', a)] if keep_cl else []) + [('ins', x) for x in new]
            log.append('%s: shift8 %s %%%s%s' % (fname, b.op, r, '' if keep_cl else ', movb $8,%cl dropped'))
            return True
        # fold
        if a.op == 'movw' and len(a.args) == 2 and a.args[0].startswith('$') \
                and re.fullmatch(r'\$[A-Za-z_][\w.]*', a.args[0]) and a.args[1] in ('%si', '%di', '%bx'):
            R = a.args[1]
            sym = a.args[0][1:]
            uses = [k for k, x in enumerate(b.args) if R in x]
            if len(uses) == 1 and is_mem(b.args[uses[0]]) and not set(W[R[1:]]) & lo[i + 1] \
                    and b.args[uses[0]].count(R) == 1:
                m = re.fullmatch(r'(%[a-z]s:)?(-?\w*)\((%\w\w)(?:,\s*(%\w\w))?\)', b.args[uses[0]])
                if m:
                    seg, disp, r1, r2 = m.groups()
                    others = [x for x in (r1, r2) if x and x != R]
                    if len(others) <= 1 and (r1 == R or r2 == R) and 'bp' not in (others[0] if others else ''):
                        d = sym + ('' if disp in ('', '0') else ('+' + disp if not disp.startswith('-') else disp))
                        newop = (seg or '') + d + ('(%s)' % others[0] if others else '')
                        nb = Ins(b.text)
                        nb.args = list(b.args)
                        nb.args[uses[0]] = newop
                        nb.text = '\t%s\t%s' % (nb.op, ',\t'.join(nb.args))
                        body[i:i + 2] = [('ins', nb)]
                        log.append('%s: fold %s into %s' % (fname, a.args[0], nb.text.strip()))
                        return True
        # copy
        SEG = ('ds', 'es', 'ss', 'cs', 'sp', 'bp')
        if a.op == b.op and a.op in ('movb', 'movw') and len(a.args) == 2 and len(b.args) == 2 \
                and is_reg(a.args[1]) and is_reg(b.args[1]) and b.args[0] == a.args[1] \
                and a.args[1][1:] not in SEG and b.args[1][1:] not in SEG \
                and a.args[0] != b.args[1] and not set(W[a.args[1][1:]]) & lo[i + 1]:
            nb = mk(a.op, a.args[0], b.args[1])
            body[i:i + 2] = [('ins', nb)]
            log.append('%s: copy %s' % (fname, nb.text.strip()))
            return True
    # deadreg
    for i in range(len(body)):
        if body[i][0] != 'ins':
            continue
        a = body[i][1]
        if a.op in ('movb', 'movw') and len(a.args) == 2 and is_reg(a.args[1]) \
                and a.args[1][1:] not in ('sp', 'bp', 'ds', 'es', 'ss', 'cs') \
                and not set(W[a.args[1][1:]]) & lo[i]:
            del body[i]
            log.append('%s: deadreg %s' % (fname, a.text.strip()))
            return True
    return False


def dead_slots(body, log, fname):
    """stores into n(%bp) slots that no instruction of the function reads"""
    txt = [x.text for k, x in body if k == 'ins']
    if any(re.search(r'lea\w?\s+-?\d+\(%bp\)', t) for t in txt):
        return False
    reads = set()
    stores = []
    for i, (k, x) in enumerate(body):
        if k != 'ins':
            continue
        for j, op in enumerate(x.args):
            m = re.fullmatch(r'(-?\d+)\(%bp\)', op)
            if not m:
                if '%bp' in op and is_mem(op):
                    return False
                continue
            off = int(m.group(1))
            if off >= 0:
                continue
            size = 1 if x.width() == 8 else 2
            span = set(range(off, off + size))
            if x.base() == 'mov' and j == len(x.args) - 1:
                stores.append((i, span))
            else:
                reads |= span
    dead = [i for i, s in stores if not s & reads]
    for i in sorted(dead, reverse=True):
        log.append('%s: deadslot %s' % (fname, body[i][1].text.strip()))
        del body[i]
    return bool(dead)


IMM_OPS = ('mov', 'add', 'sub', 'and', 'or', 'xor', 'cmp', 'test', 'adc', 'sbb')
BYTE_OF = {'al': ('ax', 0), 'ah': ('ax', 1), 'bl': ('bx', 0), 'bh': ('bx', 1),
           'cl': ('cx', 0), 'ch': ('cx', 1), 'dl': ('dx', 0), 'dh': ('dx', 1)}


def const_regs(body, log, fname):
    """a register set once, to a constant, before the first label, and never
    written again: its reads as a source operand become the constant"""
    ins = [(i, x) for i, (k, x) in enumerate(body) if k == 'ins']
    if any(x.use_def() is None and x.op not in ('ret', 'jmp') and not JCC.match(x.op) for i, x in ins):
        return False
    first_label = next((i for i, (k, x) in enumerate(body) if k == 'label' and x != fname), len(body))
    # the entry block ends at the first jump too: what follows may be skipped
    first_label = min(first_label, next((i for i, (k, x) in enumerate(body) if k == 'ins' and
                                         (x.op in ('jmp', 'ret', 'call') or JCC.match(x.op) or x.op.startswith('loop'))),
                                        len(body)))
    done = False
    for i, x in ins:
        if i >= first_label or x.op not in ('movb', 'movw') or len(x.args) != 2 \
                or not re.fullmatch(r'\$-?\d+', x.args[0]) or not is_reg(x.args[1]):
            continue
        r = x.args[1][1:]
        if r not in W or r in ('sp', 'bp', 'ds', 'es', 'ss', 'cs'):
            continue
        u = set(W[r])
        writers = [j for j, y in ins if (y.use_def() or (set(), set()))[1] & u]
        if writers != [i]:
            continue
        for j, y in ins:
            if j == i or y.base() not in IMM_OPS or len(y.args) != 2 or y.args[0] != '%' + r \
                    or r in y.args[1] or y.width() != x.width():
                continue
            if y.base() == 'mov' and y.args[1][1:] in ('ds', 'es', 'ss', 'cs'):
                continue
            y.args[0] = x.args[0]
            y.text = '\t%s\t%s' % (y.op, ',\t'.join(y.args))
            log.append('%s: constreg %%%s = %s in %s' % (fname, r, x.args[0], y.text.strip()))
            done = True
    return done


SLOT = re.compile(r'(-\d+)\(%bp\)')


def frame_ok(body):
    """the frame is used only through n(%bp): no lea, no copy of bp"""
    for k, x in body:
        if k != 'ins':
            continue
        t = x.text
        if x.base() == 'lea' and '%bp' in t:
            return False
        for a in x.args:
            if '%bp' in a and is_mem(a) and not re.fullmatch(r'-?\d+\(%bp\)', a):
                return False
        if '%bp' in x.args and x.op not in ('pushw', 'popw') and x.args not in (['%sp', '%bp'], ['%bp', '%sp']):
            return False
    return True


def const_slots(body, log, fname):
    """a slot stored once, before the first label, from a constant or from a
    register just set to one, and never stored again: reads become it"""
    if not frame_ok(body):
        return False
    first_label = next((i for i, (k, x) in enumerate(body) if k == 'label' and x != fname), len(body))
    # the entry block ends at the first jump too: what follows may be skipped
    first_label = min(first_label, next((i for i, (k, x) in enumerate(body) if k == 'ins' and
                                         (x.op in ('jmp', 'ret', 'call') or JCC.match(x.op) or x.op.startswith('loop'))),
                                        len(body)))
    done = False
    known = {}
    for i in range(first_label):
        k, x = body[i]
        if k != 'ins':
            continue
        if x.op in ('movb', 'movw') and len(x.args) == 2 and is_reg(x.args[1]) and x.args[0].startswith('$'):
            known[x.args[1]] = x.args[0]
            continue
        ud = x.use_def()
        if ud:
            for r in list(known):
                if set(W.get(r[1:], [])) & ud[1]:
                    del known[r]
        if x.base() == 'mov' and len(x.args) == 2 and SLOT.fullmatch(x.args[1]) and x.args[0] in known:
            off = int(SLOT.fullmatch(x.args[1]).group(1))
            size = 1 if x.width() == 8 else 2
            span = set(range(off, off + size))
            stores = []
            ok = True
            for j, (kk, y) in enumerate(body):
                if kk != 'ins':
                    continue
                for n, a in enumerate(y.args):
                    m = SLOT.fullmatch(a)
                    if not m:
                        continue
                    o = int(m.group(1))
                    sz = 1 if y.width() == 8 else 2
                    sp = set(range(o, o + sz))
                    if not sp & span:
                        continue
                    if sp != span:
                        ok = False
                    elif n == len(y.args) - 1 and y.base() not in ('cmp', 'test', 'push'):
                        stores.append(j)
            if not ok or stores != [i]:
                continue
            for j, (kk, y) in enumerate(body):
                if kk == 'ins' and j != i and y.base() in IMM_OPS and len(y.args) == 2 \
                        and y.args[0] == x.args[1] and is_reg(y.args[1]) \
                        and y.args[1][1:] not in ('ds', 'es', 'ss', 'cs'):
                    y.args[0] = known[x.args[0]]
                    y.text = '\t%s\t%s' % (y.op, ',\t'.join(y.args))
                    log.append('%s: constslot %s = %s in %s' % (fname, x.args[1], known[x.args[0]], y.text.strip()))
                    done = True
    return done


def promote_slots(body, log, fname):
    """stack slots into registers the function leaves free: the ones it
    already saves on entry (si, di), or bx, cx, dx when it calls nothing"""
    if not frame_ok(body):
        return False
    used = set()
    calls = False
    for k, x in body:
        if k != 'ins':
            continue
        if x.op == 'call':
            calls = True
        ud = x.use_def()
        if ud is None:
            if x.op in ('ret', 'jmp') or JCC.match(x.op):
                continue
            return False
        u, d = ud
        if x.op in ('pushw', 'popw') and x.args and x.args[0] in ('%si', '%di'):
            continue                    # the save and restore of the entry
        used |= u | d
    saved = {x.args[0][1:] for k, x in body if k == 'ins' and x.op == 'pushw' and x.args}
    free16 = [r for r in ('si', 'di') if r in saved and r not in used]
    if not calls:
        free16 += [r for r in ('bx', 'dx', 'cx') if not set(W[r]) & used]
    free8 = [] if calls else [b for b in ('bl', 'bh', 'dl', 'dh', 'cl', 'ch') if b not in used
                              and BYTE_OF[b][0] not in free16]
    # the accesses of each slot: offset -> list of (index, operand, width)
    acc = {}
    for i, (k, x) in enumerate(body):
        if k != 'ins':
            continue
        for n, a in enumerate(x.args):
            m = SLOT.fullmatch(a)
            if m:
                acc.setdefault(int(m.group(1)), []).append((i, n, 8 if x.width() == 8 else 16))
    offs = sorted(acc)
    # clusters of overlapping bytes
    clusters = []
    for o in offs:
        span = set()
        for i, n, w in acc[o]:
            span |= set(range(o, o + w // 8))
        for c in clusters:
            if c[0] & span:
                c[0].update(span); c[1].append(o)
                break
        else:
            clusters.append([span, [o]])
    changed = False
    clusters.sort(key=lambda c: -sum(len(acc[o]) for o in c[1]))
    for span, os_ in clusters:
        lo = min(span)
        words = [(i, n) for o in os_ for i, n, w in acc[o] if w == 16]
        bytes_ = [(o, i, n) for o in os_ for i, n, w in acc[o] if w == 8]
        if len(span) == 2 and all(o == lo for o in os_ if any(w == 16 for _, _, w in acc[o])) \
                and all(o in (lo, lo + 1) for o, _, _ in bytes_) and words:
            cand = [r for r in free16 if not bytes_ or r in ('bx', 'dx', 'cx')]
            if not cand:
                continue
            r = cand[0]
            free16.remove(r)
            for b in W[r]:
                if b in free8:
                    free8.remove(b)
            for i, n in words:
                rep(body, i, n, '%' + r)
            for o, i, n in bytes_:
                rep(body, i, n, '%' + W[r][o - lo])
            log.append('%s: promote slot %d (%d uses) to %%%s' % (fname, lo, len(words) + len(bytes_), r))
            changed = True
        elif len(span) == 1 and not words and free8:
            r = free8.pop(0)
            for o, i, n in bytes_:
                rep(body, i, n, '%' + r)
            log.append('%s: promote slot %d (%d uses) to %%%s' % (fname, lo, len(bytes_), r))
            changed = True
    return changed


def rep(body, i, n, r):
    x = body[i][1]
    x.args[n] = r
    x.text = '\t%s\t%s' % (x.op, ',\t'.join(x.args))


def main():
    lines = open(sys.argv[1]).read().split('\n')
    items = parse(lines)
    out, log = [], []
    i = 0
    while i < len(items):
        k, x, ln = items[i]
        if k == 'dir' and re.match(r'\s*\.type\s+(\w+),\s*@function', ln):
            fname = re.match(r'\s*\.type\s+(\w+)', ln).group(1)
            out.append(ln)
            j = i + 1
            body, raw = [], []
            while j < len(items) and not (items[j][0] == 'dir' and re.match(r'\s*\.size\s+' + fname + r'\b', items[j][2])):
                kk, xx, ll = items[j]
                if kk == 'dir':
                    raw.append((len(body), ll))
                else:
                    body.append((kk, xx if kk == 'ins' else xx))
                j += 1
            if raw:                     # directives inside: leave the function alone
                for kk, xx, ll in items[i + 1:j]:
                    out.append(ll)
                i = j
                continue
            const_regs(body, log, fname)
            for _ in range(200):
                if not one_pass(body, log, fname):
                    break
            const_slots(body, log, fname)
            promote_slots(body, log, fname)
            for _ in range(200):
                if not one_pass(body, log, fname):
                    break
            dead_slots(body, log, fname)
            for kk, xx in body:
                out.append(xx + ':' if kk == 'label' else xx.text)
            i = j
            continue
        out.append(ln)
        i += 1
    open(sys.argv[2], 'w').write('\n'.join(out))
    for l in log:
        print(l, file=sys.stderr)


if __name__ == '__main__':
    main()
