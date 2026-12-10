"""Peephole pass over the translator's output (game.asm), in place.

IY lives in memory (rt_iy) and every (IY+d) operand loads it into SI first.
In straight-line code SI often still holds IY from the instruction before:
those reloads are dropped. A label keeps what is known at it only when it
is reached by falling through and by jumps seen earlier in the file, each
with SI = IY too; a label in the address table, or named anywhere other
than as a jump target, may be entered from anywhere.

usage: peephole.py BUILD_DIR   (rewrites BUILD_DIR/game.asm)
"""
import os
import re
import sys

LOAD = 'mov si, [cs:rt_iy]'
JUMP = re.compile(r'^(j[a-z]+)\s+(?:short\s+|near\s+)?([A-Za-z_.][\w.]*)$')
NAME = re.compile(r'[A-Za-z_.][\w.]*')


def si_written(op):
    """does this instruction (or macro) possibly change SI?"""
    word = op.split()[0]
    if word.isupper() or word in ('call', 'jmp', 'ret', 'retf', 'iret', 'int', 'rep', 'repe', 'repne',
                                  'movsb', 'movsw', 'lodsb', 'lodsw', 'cmpsb', 'cmpsw', 'pusha', 'popa'):
        return True
    # SI outside brackets is a register operand: assume it is written
    return re.search(r'\bsi\b', re.sub(r'\[[^\]]*\]', '', op)) is not None


def main():
    d = sys.argv[1]
    path = os.path.join(d, 'game.asm')
    lines = open(path).read().split('\n')
    table = set()
    tpath = os.path.join(d, 'game.tbl')
    if os.path.exists(tpath):
        for t in open(tpath):
            p = t.split()
            if len(p) == 2:
                table.add(p[1])
    # every use of a name: as a jump target (line index) or anything else
    jumps, other = {}, set()
    for i, ln in enumerate(lines):
        s = ln.strip()
        if not s or s.startswith(';') or s.endswith(':'):
            continue
        m = JUMP.match(s)
        if m:
            jumps.setdefault(m.group(2), []).append(i)
            continue
        for n in NAME.findall(re.sub(r';.*', '', s)):
            other.add(n)
    out, state, at_jump, dropped = [], False, {}, 0
    reach = True                      # the line before can fall through
    for i, ln in enumerate(lines):
        s = ln.strip()
        if s.endswith(':') and not s.startswith(';'):
            name = s[:-1]
            refs = jumps.get(name, [])
            if name in table or name in other or any(r > i for r in refs):
                state = False
            else:
                ok = (state or not reach) and all(at_jump.get((name, r), False) for r in refs)
                state = ok and (reach or bool(refs))
            reach = True
            out.append(ln)
            continue
        if not s or s.startswith(';'):
            out.append(ln)
            continue
        if s == LOAD and state:
            dropped += 1
            continue
        out.append(ln)
        m = JUMP.match(s)
        if m:
            at_jump[(m.group(2), i)] = state
            if m.group(1) == 'jmp':
                reach, state = False, False
            continue
        if s in (LOAD, 'mov [cs:rt_iy], si'):
            state = True
        elif 'rt_iy' in s and not s.startswith('push word'):
            state = False             # IY changed another way
        elif si_written(s):
            state = False
    open(path, 'w').write('\n'.join(out))
    print('peephole: %d IY reloads dropped' % dropped)


if __name__ == '__main__':
    main()
