"""Write the Prolog facts the translator needs for one game.

Inputs: the ROM, the analysis facts and the Soufflé results.
Output: game.pl with insn/3, needed/2, through/2, fimage/1, ret_unique/2,
poll/1, tentry/1, entry/1, rst_vector/2.
"""

import argparse
import os
import re
import sys
from collections import defaultdict

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(HERE, '..', 'tools'))
from z80terms import decode as term_of  # noqa: E402
from z80cls import decode as cls_of  # noqa: E402

RST_STUB = {0x08: 0x800C, 0x10: 0x800F, 0x18: 0x8012, 0x20: 0x8015,
            0x28: 0x8018, 0x30: 0x801B, 0x38: 0x801E}
ALL = 'SZHPNC'
STACK_TERMS = {'push', 'pop', 'call', 'callc', 'ret', 'retc', 'retn', 'rst', 'ex_sp_hl', 'ex_sp_ix'}


def rows(path):
    if not os.path.exists(path):
        return []
    with open(path) as f:
        return [l.split() for l in f if l.strip()]


def plist(fs):
    return '[' + ','.join("'%s'" % f for f in sorted(fs)) + ']'


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('rom')
    ap.add_argument('run')
    ap.add_argument('--out', required=True)
    ap.add_argument('--bios', default=None)
    ap.add_argument('--max-insns', type=int, default=0,
                    help='translate at most this many instructions: code the reference run never '
                         'executed is left to the interpreter, the longest stretches first')
    a = ap.parse_args()
    rom = open(a.rom, 'rb').read()
    lo, hi = 0x8000, 0x8000 + len(rom)
    bios = open(a.bios, 'rb').read() if a.bios else None
    blen = len(bios) if bios else 0

    def mem(x):
        if lo <= x < hi:
            return rom[x - lo]
        return bios[x] if x < blen else 0
    is_code = lambda x: lo <= x < hi or x < blen
    fd, od = os.path.join(a.run, 'facts'), os.path.join(a.run, 'out')

    insns = sorted(int(r[0]) for r in rows(os.path.join(fd, 'insn.facts')))
    live_out = defaultdict(set)
    for x, f in rows(os.path.join(od, 'live_out_x.csv')):
        live_out[int(x)].add(f)
    retsite = defaultdict(set)
    for r, n in rows(os.path.join(od, 'retsite.csv')):
        retsite[int(r)].add(int(n))
    saved = defaultdict(set)
    for p, q in rows(os.path.join(fd, 'saved.facts')):
        saved[int(p)].add(int(q))
    safe = {int(r[0]) for r in rows(os.path.join(od, 'safe_point.csv'))}
    p_reach = defaultdict(set)
    for x, k in rows(os.path.join(od, 'p_reach.csv')):
        p_reach[int(x)].add(k)
    n_reach = defaultdict(set)
    for x, k in rows(os.path.join(od, 'n_reach.csv')):
        n_reach[int(x)].add(k)
    dyn_ret = defaultdict(set)
    for r, n in rows(os.path.join(fd, 'dyn_ret.tsv')):
        dyn_ret[int(r)].add(int(n))
    flow = defaultdict(set)
    for x, y in rows(os.path.join(fd, 'flow.facts')):
        flow[int(x)].add(int(y))

    raw = {int(r[0]) for r in rows(os.path.join(od, 'push_raw.csv'))}
    mixed = {int(r[0]) for r in rows(os.path.join(od, 'push_mixed.csv'))}
    out = [':- discontiguous p_kind/2, n_kind/2, push_raw/1, push_mixed/1, insn/3, needed/2, through/2, fimage/1, ret_unique/2, executed/1, mirror_pc/1, guard_pc/1, ram_entry/1, block_idiom/3, port_c/2, fill_idiom/2, poll_live/1, vwb_idiom/2, vset_idiom/3, wait_loop/1.']
    executed = {int(r[0]) for r in rows(os.path.join(fd, 'counts.tsv'))}
    table = set()
    polls = set()
    back_pairs = []
    back_edges = []
    for x in insns:
        size, term = term_of(mem, x)
        c = cls_of(mem, x)
        out.append('insn(%d,%d,%s).' % (x, size, term))
        if x in executed:
            out.append('executed(%d).' % x)
        if p_reach[x]:
            out.append('p_kind(%d,[%s]).' % (x, ','.join(sorted(p_reach[x]))))
        if n_reach[x]:
            out.append('n_kind(%d,[%s]).' % (x, ','.join(sorted(n_reach[x]))))
        lo_ = live_out[x]
        out.append('needed(%d,%s).' % (x, plist(c.defs & lo_)))
        out.append('through(%d,%s).' % (x, plist(lo_ - c.defs)))
        if x in raw and x not in saved:
            out.append('push_raw(%d).' % x)
        if x in mixed and x not in saved:
            # F may be raw data or computed flags: pushed as an F image;
            # the co-simulation shows whether the difference matters
            out.append('push_mixed(%d).' % x)
        if mem(x) == 0xF5:
            if x not in saved or any(live_out[q] for q in saved[x]):
                out.append('fimage(%d).' % x)
        if c.kind in ('ret', 'cret', 'retn'):
            dyn = {t for t in dyn_ret[x] if t != c.next or c.kind == 'ret'}
            table.update(t for t in dyn if is_code(t))
            # a RET straight to its only caller: only where the stack is not
            # played with (no BIOS games, whose code does that on purpose)
            if not bios and len(retsite[x]) == 1 and dyn <= retsite[x]:
                out.append('ret_unique(%d,%d).' % (x, next(iter(retsite[x]))))
        if c.kind in ('call', 'ccall'):
            table.add(c.next)
        if c.kind == 'indirect':
            table.update(t for t in flow[x] if is_code(t))
        if c.kind == 'seq' and mem(x) == 0x76:          # halt resumes here
            table.add(c.next)
        if c.kind == 'cjump' and c.target is not None and c.target <= x:
            back_pairs.append((c.target, x))
        # NMI polls go on safe loop heads: targets of backward jumps
        if c.kind in ('jump', 'cjump') and c.target is not None and c.target <= x \
                and mem(c.target) != 0x76:                         # HALT waits by itself
            if c.target in safe:
                polls.add(c.target)
            else:
                back_edges.append((c.target, x))
    # RAM mirrors: 1 KB at 7000h repeats over 6000h-7FFFh. The translated
    # program keeps one canonical copy: a 1 KB region [R, R+400h) chosen to
    # hold the main stack whole (it may straddle two mirror windows) and as
    # many other accesses as possible. Absolute addresses are moved into it
    # at translation time; pointer accesses seen outside it get a run-time fix.
    span = {}
    for r in rows(os.path.join(a.run, 'mirrors.tsv')):
        pc_ = int(r[0], 16)
        if pc_ < 0x10000 and is_code(pc_):
            span[pc_] = (int(r[1]), int(r[2], 16), int(r[3], 16))
    is_stack = {pc_: term_of(mem, pc_)[1].split('(')[0] in STACK_TERMS for pc_ in span}
    # a stack only needs to stay contiguous in the copy (SP is moved into it);
    # a pointer access needs its addresses inside the copy to run unchanged
    def contiguous(R, l, h):
        return h - l < 0x400 and ((l - R) & 0x3FF) + (h - l) < 0x400

    def score(R):
        st_ = sum(n for pc_, (n, l, h) in span.items() if is_stack[pc_] and contiguous(R, l, h))
        ot_ = sum(n for pc_, (n, l, h) in span.items() if not is_stack[pc_] and R <= l and h < R + 0x400)
        return (st_, ot_, R & 0x3FF == 0, R == 0x7000)
    R = max(range(0x6000, 0x7C01, 0x10), key=score) if span else 0x7000
    out.append('ram_base(%d).' % R)
    nmir, stack_bad = 0, []
    mirror_pcs = set()
    for pc_, (n, l, h) in sorted(span.items()):
        if is_stack[pc_]:
            if not contiguous(R, l, h):
                stack_bad.append(pc_)
            continue
        if R <= l and h < R + 0x400:
            continue
        t = term_of(mem, pc_)[1]
        if 'mi(' not in t and 'mw(' not in t:
            out.append('mirror_pc(%d).' % pc_)
            mirror_pcs.add(pc_)
            nmir += 1
    # writes outside RAM are lost on the console; where the reference saw
    # one, the translated store is guarded so the ROM copy stays intact
    guards = sorted({int(r[0], 16) for r in rows(os.path.join(a.run, 'rom_writes.tsv'))
                     if int(r[0], 16) < 0x10000 and is_code(int(r[0], 16))})
    for g in guards:
        out.append('guard_pc(%d).' % g)
    if guards:
        print('stores outside RAM guarded at: %s' % ' '.join('%04x' % g for g in guards))
    print('RAM copy at %04x-%04x, %d pointer accesses fixed at run time, %d stack accesses outside it%s' % (
        R, R + 0x3FF, nmir, len(stack_bad), (': ' + ' '.join('%04x' % x for x in stack_bad[:8])) if stack_bad else ''))
    # OUTI / INI, maybe some NOPs, then JR NZ / JP NZ back to it: the same
    # as OTIR / INIR. The loop runs as one block transfer (no NMI poll inside)
    starts_ = set(insns)
    for x in insns:
        if mem(x) == 0xED and mem(x + 1) in (0xA3, 0xA2):
            y = x + 2
            while mem(y) == 0x00 and y - x < 8:
                y += 1
            end = None
            if mem(y) == 0x20 and ((y + 2 + ((mem(y + 1) ^ 0x80) - 0x80)) & 0xFFFF) == x:
                end = y + 2
            elif mem(y) == 0xC2 and (mem(y + 1) | mem(y + 2) << 8) == x:
                end = y + 3
            # (not where HL needs the RAM-copy fix: that one assumes a step of one)
            if end is not None and y in starts_ and x not in mirror_pcs and x not in guards:
                out.append('block_idiom(%d,%s,%d).' % (x, 'otir' if mem(x + 1) == 0xA3 else 'inir', end))
                polls.discard(x)
    # LD A,C / OUT (VDP data),A / DEC DE / LD A,D / OR E / JR NZ back: a fill
    # of VRAM (the BIOS FILL_VRAM loop has this shape); it runs as one block
    # and then goes on at LD A,D, which sees DE=0
    for x in insns:
        if (mem(x) == 0x79 and mem(x + 1) == 0xD3 and 0xA0 <= mem(x + 2) <= 0xBF and not mem(x + 2) & 1
                and [mem(x + k) for k in range(3, 8)] == [0x1B, 0x7A, 0xB3, 0x20, 0xF8]
                and all(x + k in starts_ for k in (1, 3, 4, 5, 6))
                and not any(x + k in mirror_pcs or x + k in guards for k in range(8))):
            out.append('fill_idiom(%d,%d).' % (x, x + 4))
            polls.discard(x)
    vwb_at = set()
    # PUSH AF / LD A,E / OUT (ctl),A / LD A,D / OR 40h / OUT (ctl),A / POP AF /
    # OUT (data),A / RET: a byte to VRAM at DE; it runs as one call, then
    # goes on at its RET
    for x in insns:
        seq = [mem(x + k) for k in range(13)]
        if (seq[0] == 0xF5 and seq[1] == 0x7B and seq[2] == 0xD3 and seq[4] == 0x7A
                and seq[5:7] == [0xF6, 0x40] and seq[7] == 0xD3 and seq[9] == 0xF1
                and seq[10] == 0xD3 and seq[12] == 0xC9
                and 0xA0 <= seq[3] <= 0xBF and seq[3] & 1 and seq[8] == seq[3]
                and 0xA0 <= seq[11] <= 0xBF and not seq[11] & 1
                and all(x + k in starts_ for k in (1, 2, 4, 5, 7, 9, 10, 12))
                and not any(x + k in mirror_pcs or x + k in guards for k in range(13))):
            out.append('vwb_idiom(%d,%d).' % (x, x + 12))
            vwb_at.add(x)
            polls.discard(x)
    # LD A,E / OUT (ctl),A / LD A,D / OUT (ctl),A (or L and H): a VRAM address
    # set in one call, then on after the second OUT
    for x in insns:
        seq = [mem(x + k) for k in range(6)]
        if (seq[0] in (0x7B, 0x7D) and seq[3] == seq[0] - 1 and seq[1] == seq[4] == 0xD3
                and seq[2] == seq[5] and 0xA0 <= seq[2] <= 0xBF and seq[2] & 1
                and x not in vwb_at and x - 1 not in vwb_at
                and all(x + k in starts_ for k in (1, 3, 4))
                and not any(x + k in mirror_pcs or x + k in guards for k in range(6))):
            out.append('vset_idiom(%d,%d,%s).' % (x, x + 6, 'de' if seq[0] == 0x7B else 'hl'))
            polls.discard(x)
    # the value of C where a port is reached through it: a forward pass over
    # the flow graph; LD C,n / LD BC,nn set it, anything else writing C (or a
    # call, or an entry from the address table) makes it unknown
    succ = defaultdict(set)
    for x, y in rows(os.path.join(fd, 'intra.facts')):
        succ[int(x)].add(int(y))
    terms = {x: term_of(mem, x)[1] for x in insns}

    def c_effect(x):
        t = terms[x]
        head = t.split('(')[0]
        if t.startswith('ld(r(c),imm('):
            return int(t[len('ld(r(c),imm('):-2])
        if t.startswith('ld(rp(bc),imm16('):
            return int(t[len('ld(rp(bc),imm16('):-2]) & 0xFF
        if head in ('call', 'callc', 'rst', 'exx') or t.startswith(('block(ld', 'block(cp')):
            return None
        if head in ('ld', 'inc', 'dec', 'inc16', 'dec16', 'in_c', 'pop') and \
                t[len(head) + 1:].startswith(('r(c)', 'rp(bc)', 'bc)')):
            return None
        if head in ('cb', 'res', 'set') and t.endswith(',r(c))'):
            return None
        return 'keep'
    UNK = object()
    cin = {}
    work = []
    has_pred = {y for ys in succ.values() for y in ys}
    called = {int(r[1]) for r in rows(os.path.join(fd, 'call.facts'))}
    for x in insns:
        # entered from outside the known flow: C is unknown there
        if x in table or x in (0, 0x66) or x in called or x not in has_pred:
            cin[x] = UNK
            work.append(x)
    while work:
        x = work.pop()
        v = cin[x]
        e = c_effect(x)
        out_v = v if e == 'keep' else (UNK if e is None else e)
        for y in succ[x]:
            if y not in starts_:
                continue
            old_v = cin.get(y, 'top')
            new_v = out_v if old_v == 'top' else (old_v if old_v == out_v else UNK)
            if new_v != old_v:
                cin[y] = new_v
                work.append(y)
    nport = 0
    for x in insns:
        t = terms[x]
        v = cin.get(x, UNK)
        if v is not UNK and v != 'top' and (t.startswith(('out_c', 'in_c')) or t in (
                'block(outi)', 'block(otir)', 'block(ini)', 'block(inir)')):
            out.append('port_c(%d,%d).' % (x, v))
            nport += 1
    print('port through C known at translation time: %d places' % nport)
    # A loop with no safe point in it would never take the frame interrupt:
    # a game waiting there for a flag the NMI sets would wait for ever. Such
    # a loop gets a poll at its head all the same when the flags live there
    # are ones the NMI path gives back exactly (carry, zero, sign).
    live_in = defaultdict(set)
    for x_, f_ in rows(os.path.join(od, 'live_in_x.csv')):
        live_in[int(x_)].add(f_)
    forced = 0
    for t_, x_ in back_edges:
        if t_ in polls or any(t_ <= q <= x_ for q in polls):
            continue
        if live_in[t_] <= {'C', 'Z', 'S'}:
            polls.add(t_)
            out.append('poll_live(%d).' % t_)
            forced += 1
    print('loops polled with live flags (carry, zero, sign): %d' % forced)
    for p in sorted(polls):
        out.append('poll(%d).' % p)
    # waiting loops: a few instructions that only read (a flag in RAM, a
    # register) and jump back; on the PC their idle time can draw a held frame
    WAIT_OK = re.compile(r'^(bit\(\d,(m\(hl\)|m\(i[xy],-?\d+\)|r\(\w\))\)'
                         r'|ld\(r\(\w\),(mi\(\d+\)|m\(hl\)|m\(bc\)|m\(de\)|m\(i[xy],-?\d+\))\)'
                         r'|alu\((cp|and|or),(r\(\w\)|imm\(\d+\)|m\(hl\)|m\(i[xy],-?\d+\))\))$')
    nwait = 0
    for t_, x_ in sorted(set(back_pairs)):
        if t_ not in polls or x_ - t_ > 12:
            continue
        y, ok, n = t_, True, 0
        while y < x_ and ok:
            sz, tm = term_of(mem, y)
            ok = bool(WAIT_OK.match(tm)) and y in starts_
            y += sz
            n += 1
        if ok and y == x_ and n <= 4 and term_of(mem, x_)[1].startswith('jpc('):
            out.append('wait_loop(%d).' % t_)
            nwait += 1
    print('waiting loops: %d' % nwait)
    table |= polls
    # code run from RAM (copied there, or a jump vector): the interpreter runs
    # it. Its entry points get table slots, and so do the places it returns to
    trace = os.path.join(a.run, 'trace.pc')
    ram_in = set()
    if os.path.exists(trace):
        import array
        tr = array.array('H')
        with open(trace, 'rb') as f:
            tr.frombytes(f.read())
        prev_ram = False
        for i, pc_ in enumerate(tr):
            ram = 0x6000 <= pc_ < 0x8000
            if ram and not prev_ram and i:
                ram_in.add(pc_)
            elif prev_ram and not ram:
                table.add(pc_)
            prev_ram = ram
    for r_ in sorted(ram_in):
        out.append('ram_entry(%d).' % r_)
    if ram_in:
        print('code run from RAM, entered at: %s' % ' '.join('%04x' % x for x in sorted(ram_in)))
    table |= ram_in
    starts = set(insns) | ram_in
    missing = [t for t in table if t not in starts]
    if missing:            # e.g. a CALL decoded from data at the end of the ROM
        print('table targets dropped (not code): %s' % [hex(t) for t in missing])
        table -= set(missing)
    # the cartridge start: the BIOS jumps there through the header
    if a.bios:
        st_ = mem(0x800A) | mem(0x800B) << 8
        if st_ in starts and mem(0x8000) in (0xAA, 0x55):
            table.add(st_)
    # X and X+8000h share a slot of the address table. Where the other one is
    # code too, a jump there the reference run never made would land in the
    # wrong code: both go in the table and a stub picks by the top bit
    for t in list(table):
        if (t ^ 0x8000) in starts:
            table.add(t ^ 0x8000)
    # the BIOS against the first 8 KB of the cartridge: every BIOS entry gets
    # a stub (its twin may be code the walk never reached: the interpreter
    # takes it), and so does every cartridge entry whose twin starts a BIOS
    # instruction (the BIOS is walked whole)
    if a.bios:
        for t in list(table):
            if t < 0x2000 or (0x8000 <= t < 0xA000 and (t - 0x8000) in starts):
                table.add(t ^ 0x8000)
    srt = sorted(table)
    for t in srt:
        out.append('tentry(%d).' % t)
        if t < 0x8000 and (t + 0x8000) in table:
            out.append('tconflict(%d,%d).' % (t, t + 0x8000))   # same table slot
    if bios:
        out.append('entry(0).')
        out.append('nmi_entry(%d).' % 0x66)
        for n in range(8, 0x40, 8):
            out.append('rst_vector(%d,%d).' % (n, n))
    else:
        out.append('entry(%d).' % (rom[0x0A] | rom[0x0B] << 8))
        out.append('nmi_entry(%d).' % 0x8021)
        for n, v in sorted(RST_STUB.items()):
            out.append('rst_vector(%d,%d).' % (n, v))
    if a.max_insns and len(insns) > a.max_insns:
        # too much code for one 8086 segment: leave stretches of code the
        # reference run never executed to the interpreter, longest first
        keep = set(executed) | set(table) | {0x66, 0x8021, rom[0x0A] | rom[0x0B] << 8, 0}
        keep |= set(RST_STUB.values()) | {n for n in range(8, 0x40, 8)}
        runs_, cur = [], []
        for x in sorted(insns):
            if x in keep:
                if cur:
                    runs_.append(cur)
                cur = []
            else:
                cur.append(x)
        if cur:
            runs_.append(cur)
        runs_.sort(key=len, reverse=True)
        drop, left = set(), len(insns)
        for r_ in runs_:
            if left <= a.max_insns:
                break
            drop.update(r_)
            left -= len(r_)
        out = [l for l in out if not (l.startswith('insn(') and int(l[5:l.index(',')]) in drop)]
        out += ['dropped(%d).' % x for x in sorted(drop)]
        print('code left to the interpreter (never executed in the reference run): %d instructions' % len(drop))
    with open(a.out, 'w') as f:
        f.write('\n'.join(out) + '\n')
    print('facts: %d instructions, %d table entries, %d NMI poll points' % (
        len(insns), len(table), len(polls)))


if __name__ == '__main__':
    main()
