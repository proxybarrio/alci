#!/usr/bin/env python3
"""tfuzz.py: the translator against broken sources.

    tfuzz.py N SEED [source.a88 ...]

Makes N sources: valid ones (the files given, and fuzz.py batches) with
tokens deleted, doubled, swapped, replaced or inserted, and some made of
random tokens only. a88 must either refuse each with its own error
message, or accept it and write assembly that the assembler takes
without an error. Anything else (a Python exception, a hang, assembly the
assembler refuses) is counted and shown.
"""
import os
import random
import re
import signal
import subprocess
import sys
import tempfile
import traceback

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import a88  # noqa: E402

AS = os.environ.get('AS') or __import__('shutil').which('ia16-elf-as') or \
    os.path.join(os.environ.get('ELKS_TREE', os.path.join(os.environ.get('ALCI_ROOT', '/home/claude'), 'elks')),
                 'cross', 'bin', 'ia16-elf-as')
VOCAB = (a88.R16 + a88.R8 + a88.SEG +
         ['proc', 'var', 'free', 'if', 'else', 'while', 'do', 'loop', 'forever', 'repeat', 'as', 'break',
          'continue', 'goto', 'return', 'table', 'default', 'macro', 'const', 'extern', 'byte', 'word', 'far',
          'flags', 'sext', 'push', 'pop', 'swap', 'les', 'lds', 'lodsb', 'stosb', 'movsb', 'rep_movsb', 'cld',
          'std', 'carry', 'zero', 'sign', 'overflow', 's', 'asm', 'x', 'y', 'n', 'buf', 'L1', 'L2',
          'interrupt', 'in', 'out', 'data', 'dx', 'arg', 'sub', 'entry', 'call', 'like', 'clobbers', 'other',
          'any', 'set', 'mul', 'imul', 'div', 'idiv', 'repe_cmpsb', 'repne_scasw', 'cmpsw', 'scasb', 'cs', 'ss',
          '-', 'as', 'int', 'fz_subs', 's0', 's1', 'fz_cw', 'pushf', 'popf', 'hlt', 'iret', 'stack', 'reads',
          'writes', 'flags', 'fz_ss', 'fz_stk', 'cli', 'sti', '.', 'w', 'b', 'ss', 'sp',
          '{', '}', '(', ')', '[', ']', ';', ',', ':', '=', '+=', '-=', '&=', '|=', '^=', '<<=', '>>=', '==',
          '!=', '<=', '>=', '<', '>', '&&', '||', '++', '--', '<<', '>>', '+', '-', '&', '|', '^', '~', '!',
          '*', '0', '1', '7', '8', '255', '256', '65535', '65536', '0x8000', "'a'", '"nop"'])


class Hang(Exception):
    pass


def on_alarm(sig, frame):
    raise Hang()


def text_of(toks):
    out = []
    for kind, v, line in toks:
        if kind == 'eof':
            break
        if kind == 'num':
            out.append(str(v))
        else:
            out.append(v)
    return ' '.join(out)


def mutate(rng, toks):
    t = [x for x in toks if x[0] != 'eof']
    for _ in range(rng.randint(1, 3)):
        if not t:
            break
        k = rng.randrange(len(t))
        op = rng.randrange(5)
        new = ('id', rng.choice(VOCAB), 0)
        if op == 0:
            del t[k]
        elif op == 1:
            t.insert(k, t[k])
        elif op == 2 and k + 1 < len(t):
            t[k], t[k + 1] = t[k + 1], t[k]
        elif op == 3:
            t[k] = new
        else:
            t.insert(k, new)
    return text_of(t)


def one(src, cpu, model):
    """'refused', 'accepted', or a description of the failure"""
    signal.alarm(60)
    try:
        toks = a88.lex(src, 't.a88')
        builds = []
        for c, suf, tag in ((('8088', '__8088', 'e'), ('186', '__186', 'v')) if cpu == 'auto' else ((cpu, '', ''),)):
            b = a88.A88(a88.lex(src, 't.a88'), 't.a88', c, model, suf, tag)
            b.program()
            builds.append(b)
        text = a88.near_jumps(a88.assemble(builds, model), AS, flat=model == 'flat')
    except a88.Err:
        signal.alarm(0)
        return 'refused'
    except Hang:
        return 'hang'
    except RecursionError:
        signal.alarm(0)
        return 'refused'                # main() turns it into its own message
    except Exception:
        signal.alarm(0)
        return 'python: ' + traceback.format_exc().strip().split('\n')[-1]
    signal.alarm(0)
    with tempfile.TemporaryDirectory() as d:
        open(d + '/t.s', 'w').write(text)
        r = subprocess.run([AS] + ([] if model == 'flat' else ['--32-segelf']) + ['-o', d + '/t.o', d + '/t.s'],
                           capture_output=True, text=True)
        errs = [l for l in r.stderr.split('\n') if 'Error' in l]
        if r.returncode or errs:
            return 'assembler: ' + (errs[0] if errs else r.stderr.strip()[:200])
    return 'accepted'


def main():
    n, seed = int(sys.argv[1]), int(sys.argv[2])
    rng = random.Random(seed)
    corpus = [open(f).read() for f in sys.argv[3:]]
    signal.signal(signal.SIGALRM, on_alarm)
    sys.setrecursionlimit(4000)
    counts = {}
    bad = []
    for i in range(n):
        if rng.random() < 0.15 or not corpus:
            src = ' '.join(rng.choice(VOCAB) for _ in range(rng.randint(1, 60)))
            if rng.random() < 0.5:
                src = 'extern byte buf[]; proc t(word a) { ' + src + ' }'
        else:
            base = rng.choice(corpus)
            src = mutate(rng, a88.lex(base, 'c'))
        cpu = rng.choice(['8088', '186', 'auto'])
        model = rng.choice(['small', 'medium', 'flat'])
        r = one(src, cpu, model)
        key = r if r in ('refused', 'accepted') else 'FAILURE'
        counts[key] = counts.get(key, 0) + 1
        if key == 'FAILURE':
            bad.append((r, cpu, model, src))
    print('tfuzz seed %d: %d sources, %s' % (seed, n, ', '.join('%s %d' % kv for kv in sorted(counts.items()))))
    seen = set()
    for r, cpu, model, src in bad:
        sig = re.sub(r'\d+', 'N', r)[:120]
        if sig in seen:
            continue
        seen.add(sig)
        print('FAILURE (%s, %s): %s\n  source: %s' % (cpu, model, r, src[:400]))
        if os.environ.get('TFOUT'):
            os.makedirs(os.environ['TFOUT'], exist_ok=True)
            open('%s/fail%d-%s-%s.a88' % (os.environ['TFOUT'], len(seen), cpu, model), 'w').write(src)
    sys.exit(1 if bad else 0)


if __name__ == '__main__':
    main()
