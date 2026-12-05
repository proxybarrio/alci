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
    ('medium-args-at-4', "        off = 6 if self.model in ('medium', 'flat') else 4      # a far call pushes cs too", "        off = 6 if self.model == 'flat' else 4      # a far call pushes cs too"),
    ('auto-stub-inverted', "'\\tje\\t%s%s' % (name, builds[0].suffix)", "'\\tjne\\t%s%s' % (name, builds[0].suffix)"),
    ('runtime-nec-test', "\\tjne\\t1f\\t\\t\\t// NEC V20, V30", "\\tje\\t1f\\t\\t\\t// NEC V20, V30"),
    ('stones-any-section', "            sect.append(cur)", "            sect.append(0)"),
    ('sext-as-zero', "            self.emit('cbw')", "            self.emit('xorb\\t%ah,\\t%ah')"),
    ('les-as-lds', "self.emit('%s\\t%s,\\t%%%s' % (w, m.att(), r.reg))", "self.emit('%s\\t%s,\\t%%%s' % ('lds' if w == 'les' else 'les', m.att(), r.reg))"),
    ('table-shifted', "                tab.append('\\t.word\\t%s' % p.labels[ent.get(k, d)])", "                tab.append('\\t.word\\t%s' % p.labels[ent.get((k + 1) % 256, d)])"),
    ('lahf-as-zero', "            self.emit('lahf')\n            return\n        if self.at('sext'):", "            self.emit('movb\\t$2,\\t%ah')\n            return\n        if self.at('sext'):"),
    # interrupt procs (the fuzz runs of these are made with FZISR=1)
    ('isr-save-one-less', "        save = [r for r in self.ALLREGS if r in wr]\n", "        save = [r for r in self.ALLREGS if r in wr][1:]\n"),
    ('isr-ret-not-iret', "        o.append('\\tiret')", "        o.append('\\tret')"),
    ('isr-no-ds-load', "            self.emit('movw\\t%%cs:%s__dsk,\\t%%ds' % self.p.name)", "            self.emit('nop')"),
    ('isr-auto-stub', "        elif len(builds) == 2 and name not in builds[0].isrs:", "        elif len(builds) == 2:"),
    ('isr-flow-df-known', "                    if note[0] in ('str', 'dsstr') and st.df == 2:", "                    if note[0] in ('str', 'dsstr') and st.df == 3:", 'flow.py'),
    ('isr-flow-ds-known', "        start = State(set(GEN) | {'bp'} | ALLF, 0, None, False, True, 2)", "        start = State(set(GEN) | {'bp'} | ALLF, 0, True, False, True, 2)", 'flow.py'),
    # group A: calls, subs, entry routines, data, mul and div, adc, strings
    ('call-ins-unchecked', "                    miss = (c.ins & st.undef) | (ALLF & st.undef if c.in_flags else set())",
     "                    miss = set()", 'flow.py'),
    ('sub-outs-unchecked', "                miss = (contract.outs & st.undef) | (ALLF & st.undef if contract.out_flags else set())",
     "                miss = set()", 'flow.py'),
    ('call-clobbers-kept', "                    nst.undef |= c.clobbers\n", "                    pass\n", 'flow.py'),
    ('call-flags-kept', "                    else:\n                        nst.undef |= ALLF\n", "                    else:\n                        pass\n", 'flow.py'),
    ('call-ds-unchecked', "                    if c.ds == 'data' and st.ds_data is not True:", "                    if False:", 'flow.py'),
    ('call-df-unchecked', "                    if st.df and not c.pops and not getattr(c, 'nodf', False):", "                    if False:", 'flow.py'),
    ('entry-may-end', "            if kind == 'entry':\n                raise", "            if False:\n                raise", 'flow.py'),
    ('mul-kills-nothing', "            notes.append(('kill', {'zf', 'sf'}))", "            notes.append(('kill', set()))", 'flow.py'),
    ('repe-sets-flags', "            # with cx = 0 nothing is compared and the flags stay as they", "            FW.update(ALLF)", 'flow.py'),
    ('sub-save-none', "                save.append(r)\n        o = ['\\t.arch", "                pass\n        o = ['\\t.arch"),
    ('argless-bp-unsaved', "KEPT + ([] if frame else ['bp'])", "KEPT"),
    ('adc-as-add', "                self.ins('adc' if o == '+=' else 'sbb', y, x)", "                self.ins('add' if o == '+=' else 'sub', y, x)"),
    ('carry-alone-as-one', "            self.ins('adc' if o == '+=' else 'sbb', Op('imm', text='0'), x)", "            self.ins('adc' if o == '+=' else 'sbb', Op('imm', text='1'), x)"),
    ('extern-seg-dropped', "            seg = seg or home\n", "            seg = seg\n"),
    ('data-fill-short', "            lines.append('\\t.fill\\t%d, %d, 0' % (count - len(vals), width // 8))", "            lines.append('\\t.fill\\t%d, %d, 0' % (count - len(vals) - 1, width // 8))"),
    ('chain-no-pops', "            o += ['\\tpopw\\t%%%s' % r for r in reversed(save)]\n            o += back\n            o.append('\\tljmp", "            o += back\n            o.append('\\tljmp"),
    ('call-direct-wrong-build', "            self.emit('call\\t%s%s' % (n, self.suffix))", "            self.emit('call\\t%s%s' % (n, '__8088' if self.suffix else ''))"),
    ('perbuild-shared', "            if k == 0 or perbuild:", "            if k == 0:"),
    ('div-word-as-byte', "            self.wrote(['ax'] + (['dx'] if x.width == 16 else []), implicit=True, stmt=w)\n            self.ins(w, x)", "            self.wrote(['ax'] + (['dx'] if x.width == 16 else []), implicit=True, stmt=w)\n            self.ins(w, x, width=8) if w == 'div' else self.ins(w, x)"),
    # group B: int, pushf and popf, asm with its effects, an interrupt's own stack, -mflat
    ('int-df-required', "                    if st.df and not c.pops and not getattr(c, 'nodf', False):", "                    if st.df and not c.pops:", 'flow.py'),
    ('asm-reads-unchecked', "                    miss = (d.ins & st.undef) | (ALLF & st.undef if d.in_flags else set())", "                    miss = set()", 'flow.py'),
    ('asm-writes-ignored', "                    nst.undef -= d.outs\n", "                    pass\n", 'flow.py'),
    ('asm-raw-saves-none', "                wr |= set(self.ALLREGS)\n                continue\n            Wr = set(flow.effects(l)[1])", "                continue\n            Wr = set(flow.effects(l)[1])"),
    ('popf-df-known', "        notes.append(('df', 2))\n        return R, Wr, FR, FW, -1, notes", "        notes.append(('df', 0))\n        return R, Wr, FR, FW, -1, notes", 'flow.py'),
    ('stack-no-restore', "        o += back\n        o.append('\\tiret')", "        o.append('\\tiret')"),
    ('stack-sp-first', "                  '\\tmovw\\t%s,\\t%%ss' % sg, '\\tmovw\\t%s,\\t%%sp' % top]", "                  '\\tmovw\\t%s,\\t%%sp' % top, '\\tmovw\\t%s,\\t%%ss' % sg]"),
    ('flat-entry-shift', "            out += ['\\t.byte\\t0xe9', '\\t.word\\t%s-(.+2)' % n]", "            out += ['\\t.byte\\t0xe9', '\\t.word\\t%s-(.+3)' % n]"),
    ('flat-ds-unset', "            o += ['\\tpushw\\t%ds', '\\tpushw\\t%cs', '\\tpopw\\t%ds']", "            o += ['\\tpushw\\t%ds']"),
    ('flat-ret-near', "        o.append('\\tlret' if self.model in ('medium', 'flat') else '\\tret')", "        o.append('\\tlret' if self.model == 'medium' else '\\tret')"),
    ('flat-args-at-4', "        off = 6 if self.model in ('medium', 'flat') else 4      # a far call pushes cs too", "        off = 6 if self.model == 'medium' else 4      # a far call pushes cs too"),
    ('flat-isr-ds', "            if self.model == 'flat':        # the data is the code segment\n                self.emit('push\\t%cs')", "            if self.model == 'flat':        # the data is the code segment\n                self.emit('push\\t%ss')"),
    # group C: odd offsets, rep with a segment prefix, mov ss, the interrupt flag
    ('odd-index-unchecked', "                    if odd:\n                        self.err('%s%s: an odd offset", "                    if False:\n                        self.err('%s%s: an odd offset"),
    ('w-element-as-bytes', "                off = 2 * k if unit == 'w' else k", "                off = k"),
    ('rep-seg-unchecked', "                if re.search(r'\\brep(n?e|n?z)?\\b', line) and \\", "                if False and \\"),
    ('ss-check-off', "        ins = [l for l in lines if l.startswith('\\t') and not l.strip().startswith('.')]", "        ins = []"),
    ('iflag-unchecked', "            if kind in ('proc', 'sub') and st.iflag != 1:", "            if False:", 'flow.py'),
    ('popf-enables', "                        nst.iflag = top[1] if top and top[0] == 'if' else '?'", "                        nst.iflag = 1", 'flow.py'),
    ('cli-as-sti', "        notes.append(('if', 0 if m == 'cli' else 1))", "        notes.append(('if', 1))", 'flow.py'),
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
