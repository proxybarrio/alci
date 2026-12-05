#!/usr/bin/env python3
"""mutants.py OUTDIR: copies of a88 with one planted mistake each, to check
that test.py and the fuzz runs find every one (see mutate.sh)."""
import os
import shutil
import sys

D = os.path.dirname(os.path.abspath(__file__))
MUT = [
    ('signed-less', "'s<': ('jl', 'jge')", "'s<': ('jle', 'jg')"),
    ('unsigned-gte', "'>=': ('jae', 'jb')", "'>=': ('ja', 'jbe')"),
    ('shr8-wrong-half', "self.emit('movb\\t%%%s,\\t%%%s' % (hi, lo))", "self.emit('movb\\t%%%s,\\t%%%s' % (lo, hi))"),
    ('loop-no-zero-guard', "self.emit('jz\\t' + out)\n            self.put(top)", "self.put(top)"),
    ('unary-order', "for u in reversed(un):          # ~ and - apply to the first value", "for u in un:          # ~ and - apply to the first value"),
    ('commutative-swap-sub', "o2 in ('+', '&', '|', '^') and not rest and not un", "o2 in ('+', '-', '&', '|', '^') and not rest and not un"),
    ('or-chain-jump', "self.cond_and(False, target)\n            self.put(ok)", "self.cond_and(True, target)\n            self.put(ok)"),
    ('no-save-di', "KEPT = ['si', 'di', 'es', 'ds']", "KEPT = ['si', 'es', 'ds']"),
    ('swap-relation', "'<': '>', '>': '<',", "'<': '<', '>': '>',"),
    ('shift-count', "for _ in range(k):\n            self.ins(m, Op('imm', text='1'), x)", "for _ in range(k - 1 if k > 1 else k):\n            self.ins(m, Op('imm', text='1'), x)"),
    ('xor-zero-width', "self.ins('xor', x, x)       # shorter and faster; changes the flags", "self.ins('xor', Op('reg', 16, reg=FULL.get(x.reg, x.reg)), Op('reg', 16, reg=FULL.get(x.reg, x.reg)))       # mutant"),
    ('medium-args-at-4', "off = 6 if self.model == 'medium' else 4", "off = 4 if self.model == 'medium' else 4"),
    ('auto-stub-inverted', "'\\tje\\t%s%s' % (name, builds[0].suffix)", "'\\tjne\\t%s%s' % (name, builds[0].suffix)"),
    ('runtime-nec-test', "\\tjne\\t1f\\t\\t\\t// NEC V20, V30", "\\tje\\t1f\\t\\t\\t// NEC V20, V30"),
    ('stones-any-section', "            sect.append(cur)", "            sect.append(0)"),
    ('sext-as-zero', "            self.emit('cbw')", "            self.emit('xorb\\t%ah,\\t%ah')"),
    ('les-as-lds', "self.emit('%s\\t%s,\\t%%%s' % (w, m.att(), r.reg))", "self.emit('%s\\t%s,\\t%%%s' % ('lds' if w == 'les' else 'les', m.att(), r.reg))"),
    ('table-shifted', "                tab.append('\\t.word\\t%s' % p.labels[ent.get(k, d)])", "                tab.append('\\t.word\\t%s' % p.labels[ent.get((k + 1) % 256, d)])"),
    ('lahf-as-zero', "            self.emit('lahf')\n            return\n        if self.at('sext'):", "            self.emit('movb\\t$2,\\t%ah')\n            return\n        if self.at('sext'):"),
    # interrupt procs (the fuzz runs of these are made with FZISR=1)
    ('isr-save-one-less', "        save = [r for r in allregs if r in wr]\n", "        save = [r for r in allregs if r in wr][1:]\n"),
    ('isr-ret-not-iret', "        o.append('\\tiret')", "        o.append('\\tret')"),
    ('isr-no-ds-load', "            self.emit('movw\\t%%cs:%s__dsk,\\t%%ds' % self.p.name)", "            self.emit('nop')"),
    ('isr-auto-stub', "        if len(builds) == 2 and name not in builds[0].isrs:", "        if len(builds) == 2:"),
    ('isr-flow-df-known', "                    if note[0] in ('str', 'dsstr') and st.df == 2:", "                    if note[0] in ('str', 'dsstr') and st.df == 3:", 'flow.py'),
    ('isr-flow-ds-known', "    start = State(set(GEN) | ALLF, 0, None if isr else True,", "    start = State(set(GEN) | ALLF, 0, True,", 'flow.py'),
    ('test-zero-cmp', "self.ins('test', a, a)\n            else:\n                self.ins('cmp', b, a)", "self.ins('cmp', Op('imm', text='1'), a)\n            else:\n                self.ins('cmp', b, a)"),
]

if __name__ == '__main__':
    out = sys.argv[1]
    for mu in MUT:
        name, old, new = mu[:3]
        f = mu[3] if len(mu) > 3 else 'a88.py'
        src = open(os.path.join(D, f)).read()
        if src.count(old) != 1:
            sys.exit('mutant %s: the text to change is found %d times' % (name, src.count(old)))
        d = os.path.join(out, name)
        shutil.rmtree(d, ignore_errors=True)
        shutil.copytree(D, d, ignore=shutil.ignore_patterns('__pycache__'))
        open(os.path.join(d, f), 'w').write(src.replace(old, new))
        print(name)
