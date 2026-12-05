"""a88 flow checks: run over the instructions a88 made for one routine,
following every jump, and refuse the routine when on some path:

  - a register (or a part of one) is read before anything was put in it;
  - the flags a conditional jump looks at were never set;
  - push and pop do not balance, or the paths meeting at a label have
    pushed different amounts;
  - a C variable (a symbol, through ds) is read or written while ds may
    point elsewhere;
  - es is used (es: in an address, stos, movs) before the routine set it;
  - an argument (n(%bp)) is read after bp may have changed;
  - the direction flag may be set when the routine returns (C expects it
    clear).

In an interrupt proc (isr=True) nothing is known on entry: ds and es
point wherever the interrupted code had them, and the direction flag may
be either. So memory through ds (a C variable, [bx], lods, movs, a jump
table) is refused until `ds = data`, and a string instruction until cld.
The flags need not be clear at the end: iret brings them back.

A sub (kind='sub') and an entry routine (kind='entry') start from their
contract: only the registers it names as input are set, ds is the data
(ds: data), something else (ds: other) or not to be used (ds: any), es is
set only with es: set. A sub must end with its outputs set; an entry
routine must not end at all (it leaves with a far or indirect jump).

The interrupt flag is followed like the direction flag: a proc or a sub
must not return with interrupts disabled (cli with no sti on some path,
or popf of flags that were not pushed by pushf here).

A call follows the callee's contract: its inputs must be set, ds and es
as it expects, the direction flag clear; after it the outputs are set,
the registers it may change (clobbers) are no longer known, and so are
the flags unless they are an output. A call with no contract (an indirect
or far call to code a88 cannot see) may change every register.

Lines written with asm "..." are not checked: after one, everything is
taken as set, and a warning says so.
"""
import re

GEN = ['al', 'ah', 'bl', 'bh', 'cl', 'ch', 'dl', 'dh', 'si', 'di']
PARTS = {'ax': ['al', 'ah'], 'bx': ['bl', 'bh'], 'cx': ['cl', 'ch'], 'dx': ['dl', 'dh']}
FLAGS = ['cf', 'zf', 'sf', 'of']
ALLF = set(FLAGS)
JREAD = {
    'jc': {'cf'}, 'jb': {'cf'}, 'jnae': {'cf'}, 'jnc': {'cf'}, 'jae': {'cf'}, 'jnb': {'cf'},
    'jz': {'zf'}, 'je': {'zf'}, 'jnz': {'zf'}, 'jne': {'zf'},
    'js': {'sf'}, 'jns': {'sf'}, 'jo': {'of'}, 'jno': {'of'},
    'ja': {'cf', 'zf'}, 'jbe': {'cf', 'zf'}, 'jnbe': {'cf', 'zf'}, 'jna': {'cf', 'zf'},
    'jl': {'sf', 'of'}, 'jge': {'sf', 'of'}, 'jnge': {'sf', 'of'}, 'jnl': {'sf', 'of'},
    'jle': {'zf', 'sf', 'of'}, 'jg': {'zf', 'sf', 'of'}, 'jng': {'zf', 'sf', 'of'}, 'jnle': {'zf', 'sf', 'of'},
}


class FlowErr(Exception):
    pass


class Contract:
    """what a routine expects and changes: ins and outs and clobbers are
    register names ('flags' for the four flags), ds is 'data', 'other' or
    'any', es True when it must be set; pops: words the call itself takes
    off the stack (a call made as an interrupt, after pushf)"""

    def __init__(self, ins=(), outs=(), clobbers=(), ds='data', es=False, known=True, pops=0, name='?'):
        self.ins, self.outs, self.clobbers = set(), set(), set()
        self.in_flags = 'flags' in ins
        self.out_flags = 'flags' in outs
        for r in ins:
            if r != 'flags':
                self.ins |= units(r)
        for r in outs:
            if r != 'flags':
                self.outs |= units(r)
        for r in clobbers:
            if r != 'flags':
                self.clobbers |= units(r)
        self.ds, self.es, self.known, self.pops, self.name = ds, es, known, pops, name

    def changes(self):
        """the register units the callee may leave different"""
        return self.outs | self.clobbers


def unknown_contract(pops=0):
    return Contract(clobbers=GEN + ['bp', 'ds', 'es'], ds='any', known=False, pops=pops, name='an unknown routine')


def units(r):
    r = r.lstrip('%')
    return set(PARTS.get(r, [r]))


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


class Mem:
    def __init__(self, text):
        self.text = text
        m = re.match(r'%(\w\w):', text)
        self.seg = m.group(1) if m else None
        rest = text[m.end():] if m else text
        self.base = re.findall(r'%(\w\w)', rest)
        disp = rest.split('(')[0]
        self.symbol = bool(re.search(r'[A-Za-z_]', disp))
        if self.seg is None:
            self.seg = 'ss' if 'bp' in self.base else 'ds'


def operand(t):
    if t.startswith('$'):
        return ('imm', t)
    if re.fullmatch(r'%\w\w', t):
        return ('reg', t[1:])
    if t.startswith('*'):
        return ('ind', t[1:])
    return ('mem', Mem(t))


def effects(line):
    """(reads, writes, flags read, flags written, stack change, notes) for
    one instruction; notes: ('mem', Mem, write?), ('df', 0/1), ('str', es?)"""
    t = line.strip()
    parts = t.split(None, 1)
    m = parts[0]
    ops = [operand(o) for o in split_ops(parts[1])] if len(parts) > 1 else []
    R, Wr, FR, FW, notes = set(), set(), set(), set(), []
    stack = 0

    def rd(o):
        if o[0] == 'reg':
            R.update(units(o[1]))
        elif o[0] == 'mem':
            for b in o[1].base:
                R.update(units(b))
            notes.append(('mem', o[1], False))

    def wr(o, read_too=False):
        if o[0] == 'reg':
            if read_too:
                R.update(units(o[1]))
            Wr.update(units(o[1]))
        elif o[0] == 'mem':
            for b in o[1].base:
                R.update(units(b))
            notes.append(('mem', o[1], True))

    base = m
    if m in ('rep', 'repe', 'repne', 'repz', 'repnz'):
        base = parts[1]
    b = re.sub(r'[bw]$', '', base) if base not in ('sub', 'sbb', 'stosb', 'stosw', 'lodsb', 'lodsw', 'movsb', 'movsw',
                                                    'cbw', 'cmpsb', 'cmpsw', 'scasb', 'scasw') else base
    if base.startswith('rep '):
        b = base
    if m in ('rep', 'repe', 'repne', 'repz', 'repnz'):
        s = parts[1]
        R.add('cl')
        R.add('ch')
        Wr.update({'cl', 'ch'})
        if s.startswith('movs') and m == 'rep':
            R.update({'si', 'di'})
            Wr.update({'si', 'di'})
            notes.append(('str', True))
            notes.append(('dsstr', True))
        elif s.startswith('stos') and m == 'rep':
            R.update({'di', 'al'} | ({'ah'} if s.endswith('w') else set()))
            Wr.add('di')
            notes.append(('str', True))
        elif s.startswith('cmps') and m != 'rep':
            R.update({'si', 'di'})
            Wr.update({'si', 'di'})
            notes.append(('str', True))
            notes.append(('dsstr', True))
            # with cx = 0 nothing is compared and the flags stay as they
            # were: so they count as set only if they were set before
        elif s.startswith('scas') and m != 'rep':
            R.update({'di', 'al'} | ({'ah'} if s.endswith('w') else set()))
            Wr.add('di')
            notes.append(('str', True))
        else:
            raise FlowErr('flow check does not know %r' % t)
        return R, Wr, FR, FW, stack, notes
    if m in ('cmpsb', 'cmpsw'):
        R.update({'si', 'di'})
        Wr.update({'si', 'di'})
        notes.append(('str', True))
        notes.append(('dsstr', True))
        FW.update(ALLF)
        return R, Wr, FR, FW, stack, notes
    if m in ('scasb', 'scasw'):
        R.update({'di', 'al'} | ({'ah'} if m == 'scasw' else set()))
        Wr.add('di')
        notes.append(('str', True))
        FW.update(ALLF)
        return R, Wr, FR, FW, stack, notes
    if b in ('mul', 'imul', 'div', 'idiv') and len(ops) == 1:
        word = m.endswith('w')
        rd(ops[0])
        R.update({'al', 'ah'} if (word or b in ('div', 'idiv')) else {'al'})
        if word and b in ('div', 'idiv'):
            R.update({'dl', 'dh'})
        Wr.update({'al', 'ah'} | ({'dl', 'dh'} if word else set()))
        if b in ('mul', 'imul'):
            FW.update({'cf', 'of'})
            notes.append(('kill', {'zf', 'sf'}))     # left undefined by the 8088
        else:
            notes.append(('kill', set(ALLF)))
        return R, Wr, FR, FW, stack, notes
    if m == 'int':
        notes.append(('call',))
        return R, Wr, FR, FW, stack, notes
    if m in ('hlt', 'iret'):
        return R, Wr, FR, FW, stack, notes
    if m in ('call', 'lcall', 'ljmp'):
        if ops and ops[0][0] == 'ind':
            o = operand(ops[0][1])
            if o[0] == 'reg':
                R.update(units(o[1]))
            elif o[0] == 'mem':
                rd(o)
        if m != 'ljmp':
            notes.append(('call',))
        return R, Wr, FR, FW, stack, notes
    if m == 'pushfw' or m == 'pushf':
        return R, Wr, FR, FW, 1, notes
    if m == 'popfw' or m == 'popf':
        FW.update(ALLF)
        notes.append(('df', 2))
        return R, Wr, FR, FW, -1, notes
    if b in ('mov',) and len(ops) == 2:
        rd(ops[0])
        wr(ops[1])
    elif b in ('add', 'sub', 'and', 'or', 'xor', 'adc', 'sbb') and len(ops) == 2:
        if b == 'xor' and ops[0] == ops[1] and ops[0][0] == 'reg':
            wr(ops[1])
        else:
            rd(ops[0])
            wr(ops[1], True)
        if b in ('adc', 'sbb'):
            FR.add('cf')
        FW.update(ALLF)
    elif b in ('cmp', 'test') and len(ops) == 2:
        rd(ops[0])
        rd(ops[1])
        FW.update(ALLF)
    elif b in ('inc', 'dec', 'neg', 'not') and len(ops) == 1:
        wr(ops[0], True)
        if b in ('inc', 'dec'):
            FW.update({'zf', 'sf', 'of'})
        elif b == 'neg':
            FW.update(ALLF)
    elif b in ('shl', 'shr', 'sar', 'sal', 'rol', 'ror', 'rcl', 'rcr'):
        if len(ops) == 2:
            rd(ops[0])
            wr(ops[1], True)
        else:
            wr(ops[0], True)
        if b in ('rcl', 'rcr'):
            FR.add('cf')
            FW.update({'cf', 'of'})
        elif b in ('rol', 'ror'):
            FW.update({'cf', 'of'})
        else:
            FW.update(ALLF)
    elif b == 'xchg' and len(ops) == 2:
        wr(ops[0], True)
        wr(ops[1], True)
    elif m == 'lea' and len(ops) == 2:
        for r in ops[0][1].base:
            R.update(units(r))
        wr(ops[1])
    elif m in ('les', 'lds') and len(ops) == 2:
        rd(ops[0])
        wr(ops[1])
        Wr.add('es' if m == 'les' else 'ds')
    elif b == 'push' and len(ops) == 1:
        rd(ops[0])
        stack = 1
    elif b == 'pop' and len(ops) == 1:
        wr(ops[0])
        stack = -1
    elif m in ('lodsb', 'lodsw'):
        R.add('si')
        Wr.update({'si', 'al'} | ({'ah'} if m == 'lodsw' else set()))
        notes.append(('dsstr', True))
    elif m in ('stosb', 'stosw'):
        R.update({'di', 'al'} | ({'ah'} if m == 'stosw' else set()))
        Wr.add('di')
        notes.append(('str', True))
    elif m in ('movsb', 'movsw'):
        R.update({'si', 'di'})
        Wr.update({'si', 'di'})
        notes.append(('str', True))
        notes.append(('dsstr', True))
    elif m == 'cbw':
        R.add('al')
        Wr.add('ah')
    elif m == 'cwd':
        R.update({'al', 'ah'})
        Wr.update({'dl', 'dh'})
    elif m == 'lahf':
        FR.update(ALLF)
        Wr.add('ah')
    elif m == 'sahf':
        R.add('ah')
        FW.update(ALLF)
    elif m in ('clc', 'stc'):
        FW.add('cf')
    elif m == 'cmc':
        FR.add('cf')
        FW.add('cf')
    elif m == 'cld':
        notes.append(('df', 0))
    elif m == 'std':
        notes.append(('df', 1))
    elif m in ('nop',):
        pass
    elif m in ('cli', 'sti'):
        notes.append(('if', 0 if m == 'cli' else 1))
    elif m in ('inb', 'inw') and len(ops) == 2:
        rd(ops[0])
        wr(ops[1])
    elif m in ('outb', 'outw') and len(ops) == 2:
        rd(ops[0])
        rd(ops[1])
    elif m in JREAD:
        FR.update(JREAD[m])
    elif m in ('jmp', 'loop', 'jcxz'):
        if m in ('loop', 'jcxz'):
            R.update({'cl', 'ch'})
        if m == 'loop':
            Wr.update({'cl', 'ch'})
        if ops and ops[0][0] == 'ind':
            o = operand(ops[0][1])
            if o[0] == 'reg':
                R.update(units(o[1]))
            else:
                mm = Mem(ops[0][1])
                for r in mm.base:
                    R.update(units(r))
                notes.append(('mem', mm, False))
    else:
        raise FlowErr('flow check does not know %r' % t)
    return R, Wr, FR, FW, stack, notes


class State:
    """tags: what each pushed word is known to hold: ('ds', ds pointed at
    the data then) for a push of ds, likewise for es, None otherwise; a pop
    into ds or es gives back what was known"""

    def __init__(self, undef, depth, ds_data, es_set, bp_frame, df, tags=(), iflag=1):
        self.undef, self.depth, self.ds_data = undef, depth, ds_data
        self.es_set, self.bp_frame, self.df = es_set, bp_frame, df
        self.tags = tuple(tags)
        self.iflag = iflag      # interrupts: 1 as on entry (enabled), 0 off (cli), '?' either

    def key(self):
        return (frozenset(self.undef), self.depth, self.ds_data, self.es_set, self.bp_frame, self.df, self.tags,
                self.iflag)

    def copy(self):
        return State(set(self.undef), self.depth, self.ds_data, self.es_set, self.bp_frame, self.df, self.tags,
                     self.iflag)


def ds_merge(x, y):
    """ds_data: True (the data segment), False (set by the routine to
    something else), None (still as the interrupt found it)"""
    if x is None or y is None:
        return None
    return x and y


def merge(a, b, where):
    if a.depth != b.depth:
        raise FlowErr('%s: paths arrive with %d and %d words pushed' % (where, a.depth, b.depth))
    tags = tuple(x if x == y else None for x, y in zip(a.tags, b.tags))
    return State(a.undef | b.undef, a.depth, ds_merge(a.ds_data, b.ds_data), a.es_set and b.es_set,
                 a.bp_frame and b.bp_frame, max(a.df, b.df), tags, a.iflag if a.iflag == b.iflag else '?')


def check(body, src_lines, raw, tables, ret_label, name, isr=False, kind=None, contract=None, calls=None,
          exits=(), rawdecl=None, flat=False):
    """body: the routine's lines (labels end with ':'); src_lines: the a88
    line each came from; raw: indexes of lines from asm "..."; tables:
    name -> list of labels a jump through it can reach; kind: 'proc',
    'isr', 'sub' or 'entry'; contract: a sub's or an entry routine's;
    calls: index of a call line -> the callee's Contract; exits: labels
    that leave the routine as its return does (an interrupt proc's chain
    to another handler); rawdecl: index of an asm line -> its declared
    effects (a Contract, ins read and outs written, flags kept unless
    written), or 'cont' for the following lines of the same asm; flat: the
    module's data is its code segment, so pushing cs and popping ds gives
    the data"""
    rawdecl = rawdecl or {}
    kind = kind or ('isr' if isr else 'proc')
    isr = kind == 'isr'
    calls = calls or {}
    n = len(body)
    lab = {}
    for i, l in enumerate(body):
        if l.endswith(':') and not l.startswith('\t'):
            lab[l[:-1]] = i
    lab[ret_label] = n
    for e in exits:
        lab[e] = n

    def succ(i):
        t = body[i].strip()
        if body[i].endswith(':') and not body[i].startswith('\t'):
            return [i + 1]
        p = t.split()
        m = p[0]
        if m == 'jmp':
            tgt = p[1]
            if tgt.startswith('*'):
                tm = re.match(r'\*(?:%cs:)?(\w+)\(', tgt)
                if tm and tm.group(1) in tables:
                    return [lab[x] for x in tables[tm.group(1)]]
                return []                   # leaves for code a88 cannot see
            return [lab[tgt]] if tgt in lab else []
        if m in ('ljmp', 'iret'):
            return []
        if m in JREAD or m in ('loop', 'jcxz'):
            return ([lab[p[1]]] if p[1] in lab else []) + [i + 1]
        return [i + 1]

    # df: 0 clear, 1 set, 2 unknown (an interrupt may come with it set)
    if kind == 'proc':
        start = State(set(GEN) | ALLF, 0, True, False, True, 0)
    elif kind == 'isr':
        start = State(set(GEN) | {'bp'} | ALLF, 0, None, False, True, 2)
    else:
        c = contract
        undef = (set(GEN) | {'bp'} | ALLF) - c.ins - (ALLF if c.in_flags else set())
        start = State(undef, 0, {'data': True, 'other': False, 'any': None}[c.ds], c.es, True, 0)
    states = {0: start}
    work = [0]
    warned = []
    seen = {}
    while work:
        i = work.pop()
        st = states[i]
        if seen.get(i) == st.key():
            continue
        seen[i] = st.key()
        if i >= n:
            where = 'the end of %s' % name
            if kind == 'entry':
                raise FlowErr('%s: an entry routine cannot end or return: it leaves with goto far or an '
                              'indirect goto' % where)
            if st.depth:
                raise FlowErr('%s: %d words still pushed at the return' % (where, st.depth))
            if st.df and not isr:
                raise FlowErr('%s: the direction flag may still be set (std without cld)' % where)
            if kind in ('proc', 'sub') and st.iflag != 1:
                raise FlowErr('%s: the interrupts %s disabled at the return (cli with no sti on some path)' %
                              (where, 'are' if st.iflag == 0 else 'may be'))
            if kind == 'sub':
                miss = (contract.outs & st.undef) | (ALLF & st.undef if contract.out_flags else set())
                if miss:
                    raise FlowErr('%s: output %s may not be set' % (where, ', '.join(sorted(miss))))
            continue
        line = body[i]
        loc = 'line %s' % src_lines[i] if src_lines[i] else name
        nst = st.copy()
        if not (line.endswith(':') and not line.startswith('\t')):
            if i in raw and i in rawdecl:
                d = rawdecl[i]
                if d != 'cont':
                    miss = (d.ins & st.undef) | (ALLF & st.undef if d.in_flags else set())
                    if miss:
                        raise FlowErr('%s: asm reads %s, which may not be set' % (loc, ', '.join(sorted(miss))))
                    nst.undef -= d.outs
                    if d.out_flags:
                        nst.undef -= ALLF
                    if 'ds' in d.outs:
                        nst.ds_data = False
                    if 'es' in d.outs:
                        nst.es_set = True
                    if 'bp' in d.outs:
                        nst.bp_frame = False
            elif i in raw:
                nst.undef = set()
                nst.es_set = True
                rm = line.split()[0] if line.split() else ''
                if rm == 'cli':
                    nst.iflag = 0
                elif rm == 'sti':
                    nst.iflag = 1
                elif rm in ('popf', 'popfw', 'iret'):
                    nst.iflag = '?'
                if not warned:
                    warned.append('%s: lines written with asm are not checked' % loc)
            else:
                try:
                    R, Wr, FR, FW, dstack, notes = effects(line)
                except FlowErr as e:
                    raise FlowErr('%s: %s' % (loc, e))
                bad = (R - {'sp', 'ds', 'es', 'ss', 'cs'}) & st.undef
                if bad:
                    raise FlowErr('%s: %s may be read before it is set (%s)' %
                                  (loc, ', '.join(sorted(bad)), line.strip()))
                badf = FR & st.undef
                if badf:
                    raise FlowErr('%s: no instruction before it sets the flag%s %s on every path (%s)' %
                                  (loc, 's' if len(badf) > 1 else '', ', '.join(sorted(badf)), line.strip()))
                for note in notes:
                    if note[0] == 'mem':
                        mm = note[1]
                        if mm.seg == 'ds' and st.ds_data is None:
                            raise FlowErr('%s: memory through ds before ds = data, in an interrupt proc (%s)' %
                                          (loc, line.strip()))
                        if mm.seg == 'ds' and mm.symbol and not st.ds_data:
                            raise FlowErr('%s: %s is a C variable read through ds, which may point '
                                          'elsewhere here (%s)' % (loc, mm.text, line.strip()))
                        if mm.seg == 'es' and not st.es_set:
                            raise FlowErr('%s: es used before the routine set it (%s)' % (loc, line.strip()))
                        if mm.seg == 'ss' and 'bp' in mm.base and not st.bp_frame and kind == 'proc':
                            raise FlowErr('%s: bp may have changed: %s no longer reaches the argument' %
                                          (loc, mm.text))
                    elif note[0] == 'str' and not st.es_set:
                        raise FlowErr('%s: es used before the routine set it (%s)' % (loc, line.strip()))
                    elif note[0] == 'dsstr' and st.ds_data is None:
                        raise FlowErr('%s: memory through ds before ds = data, in an interrupt proc (%s)' %
                                      (loc, line.strip()))
                    elif note[0] == 'df':
                        nst.df = note[1]
                    elif note[0] == 'kill':
                        nst.undef |= note[1]
                    elif note[0] == 'if':
                        nst.iflag = note[1]
                    if note[0] in ('str', 'dsstr') and st.df == 2:
                        raise FlowErr('%s: the direction flag is not known in an interrupt proc: cld first (%s)' %
                                      (loc, line.strip()))
                nst.undef -= Wr
                nst.undef -= FW
                for note in notes:
                    if note[0] == 'kill':
                        nst.undef |= note[1]
                c = calls.get(i) or (unknown_contract() if any(nt[0] == 'call' for nt in notes) else None)
                if c:
                    what = 'call of %s' % c.name
                    miss = (c.ins & st.undef) | (ALLF & st.undef if c.in_flags else set())
                    if miss:
                        raise FlowErr('%s: %s: its input %s may not be set' % (loc, what, ', '.join(sorted(miss))))
                    if c.ds == 'data' and st.ds_data is not True:
                        raise FlowErr('%s: %s expects ds to hold the data segment, and here it may not' % (loc, what))
                    if c.ds == 'other' and st.ds_data is None:
                        raise FlowErr('%s: %s uses ds, which is not set here' % (loc, what))
                    if c.es and not st.es_set:
                        raise FlowErr('%s: %s expects es set, and here it may not be' % (loc, what))
                    if st.df and not c.pops and not getattr(c, 'nodf', False):   # a handler takes it as it comes
                        raise FlowErr('%s: %s with the direction flag perhaps set (cld first)' % (loc, what))
                    nst.undef |= c.clobbers
                    nst.undef -= c.outs
                    if c.out_flags:
                        nst.undef -= ALLF
                    else:
                        nst.undef |= ALLF
                    for r, sym in (('ds', 'ds'), ('es', 'es')):
                        if r in c.clobbers:
                            if r == 'ds':
                                nst.ds_data = None
                            else:
                                nst.es_set = False
                        elif r in c.outs:
                            if r == 'ds':
                                nst.ds_data = False
                            else:
                                nst.es_set = True
                    if 'bp' in c.changes():
                        nst.bp_frame = False
                    dstack -= c.pops
                if 'ds' in Wr:
                    nst.ds_data = bool(re.match(r'\s*movw\s+%cs:\w+__dsk,\s*%ds$', line))
                if 'es' in Wr:
                    nst.es_set = True
                if 'bp' in Wr:
                    nst.bp_frame = False
                nst.depth += dstack
                if nst.depth < 0:
                    raise FlowErr('%s: pop with nothing pushed (%s)' % (loc, line.strip()))
                p = line.split()
                if dstack == 1:
                    what = p[1] if len(p) > 1 else ''
                    tag = ('ds', st.ds_data) if what == '%ds' else ('es', st.es_set) if what == '%es' else \
                        ('ds', True) if what == '%cs' and flat else \
                        ('if', st.iflag) if p[0] in ('pushf', 'pushfw') else None
                    nst.tags = st.tags + (tag,)
                elif dstack == -1:
                    top = st.tags[-1] if st.tags else None
                    nst.tags = st.tags[:-1]
                    what = p[1] if len(p) > 1 else ''
                    if what == '%ds' and top and top[0] == 'ds':
                        nst.ds_data = top[1]        # ds back as it was when pushed
                    elif what == '%ds' and isr:
                        nst.ds_data = None          # could be what the interrupt found
                    if what == '%es' and top and top[0] == 'es':
                        nst.es_set = top[1]
                    if p[0] in ('popf', 'popfw'):       # the interrupt flag back as pushed, if known
                        nst.iflag = top[1] if top and top[0] == 'if' else '?'
                # pop(ds) / pop(es) after push of the same: still unknown, kept as written
        for s in succ(i):
            if s in states:
                states[s] = merge(states[s], nst, 'line %s' % (src_lines[s] if s < n and src_lines[s] else name))
            else:
                states[s] = nst.copy()
            work.append(s)
    return warned
