"""Explore a ColecoVision ROM and write Soufflé facts for flags.dl.

Static exploration starts from the cartridge entry points (start
address, NMI vector, RST vectors). Indirect jumps (jp (hl), jp (ix),
jp (iy)) get their targets from a reference trace, so the analysis
covers what the game really does; any indirect jump never seen in the
trace is marked 'unknown_out' (all flags assumed live after it).
"""

import argparse
import os
import struct
import sys
from collections import Counter, defaultdict

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'tools'))
from z80cls import decode  # noqa: E402
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'translator'))
from z80terms import decode as term_of  # noqa: E402


def pn_kinds(term):
    """What P/V and N mean after this instruction: P is parity ('par'),
    overflow ('ovf') or something else ('oth'); N says whether a DAA that
    follows must correct an addition ('add') or a subtraction ('sub')."""
    head = term.split('(')[0]
    arg = term[len(head) + 1:].split(',')[0] if '(' in term else ''
    if head == 'alu':
        if arg in ('add', 'adc'):
            return 'ovf', 'add'
        if arg in ('sub', 'sbc', 'cp'):
            return 'ovf', 'sub'
        return 'par', 'add'
    if head in ('inc',):
        return 'ovf', 'add'
    if head in ('dec', 'neg'):
        return 'ovf', 'sub'
    if head == 'adchl':
        return 'ovf', 'add'
    if head == 'sbchl':
        return 'ovf', 'sub'
    if head in ('ld_a_i', 'ld_a_r'):
        return 'ovf', 'add'          # P/V = IFF2: the runtime puts it in OF
    if head == 'block' and arg[:2] in ('cp', 'ld'):
        return 'ovf', ('sub' if arg[:2] == 'cp' else 'add')   # P/V = BC != 0, in OF
    if head in ('cb', 'bit', 'in_c', 'rld', 'rrd'):
        return 'par', 'add'
    if head == 'daa':
        return 'par', None
    if head in ('rot', 'scf', 'ccf', 'addhl', 'addix'):
        return None, 'add'
    if head == 'cpl':
        return None, 'sub'
    return 'oth', 'oth'

RST_STUB = {0x08: 0x800C, 0x10: 0x800F, 0x18: 0x8012, 0x20: 0x8015,
            0x28: 0x8018, 0x30: 0x801B, 0x38: 0x801E}


def load_trace(path):
    data = open(path, 'rb').read()
    return struct.unpack('<%dH' % (len(data) // 2), data)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('rom')
    ap.add_argument('trace')
    ap.add_argument('--out', required=True)
    ap.add_argument('--bios', default=None)
    a = ap.parse_args()

    rom = open(a.rom, 'rb').read()
    lo, hi = 0x8000, 0x8000 + len(rom)
    bios = open(a.bios, 'rb').read() if a.bios else None
    blen = len(bios) if bios else 0

    def mem(x):
        if lo <= x < hi:
            return rom[x - lo]
        if x < blen:
            return bios[x]
        return 0

    def is_code(x):
        return lo <= x < hi or x < blen

    trace = load_trace(a.trace)
    counts = Counter(trace)
    dyn_succ = defaultdict(set)
    for p, n in zip(trace, trace[1:]):
        if n != 0x0066:          # an NMI taken right after p, not a successor
            dyn_succ[p].add(n)

    def code_target(t):
        if not bios:
            t = RST_STUB.get(t, t)
        return t if is_code(t) else None

    if bios:
        entries = [0x0000, 0x0066]          # reset and NMI, as on the console
        # the BIOS reaches the cartridge through its header with indirect
        # jumps, often only after the title screen: the header's entry points
        # (start address, RST and NMI vectors) are explored from the start
        if rom[0:2] in (b'\xaa\x55', b'\x55\xaa'):
            entries.append(rom[0x0A] | rom[0x0B] << 8)
            entries += [v for v in list(RST_STUB.values()) + [0x8021] if mem(v) == 0xC3]
    else:
        entries = [rom[0x0A] | rom[0x0B] << 8, 0x8021]
        entries += [v for v in RST_STUB.values() if mem(v) == 0xC3]
    # addresses right after a CALL/RST: where a normal RET lands
    call_fallthroughs = set()
    for p_ in set(trace):
        if is_code(p_):
            i_ = decode(mem, p_)
            if i_.kind in ('call', 'ccall'):
                call_fallthroughs.add(i_.next)
    seen, work = {}, list(entries)
    padding = set()
    rel = defaultdict(list)

    # code the reference run executed counts as an entry too (reached only
    # through RAM, e.g. a jump vector there): explore from it once the rest
    # is done
    late = sorted(p_ for p_ in counts if is_code(p_))
    while work or late:
        if not work:
            work.append(late.pop())
        pc = work.pop()
        if pc in seen or not is_code(pc):
            continue
        # erased ROM (FFh FFh ...) reads as a run of RST 38h: padding, not
        # code, unless the reference run went there
        if mem(pc) == 0xFF and mem(pc + 1) == 0xFF and pc not in counts:
            padding.add(pc)
            continue
        i = decode(mem, pc)
        seen[pc] = i
        rel['insn'].append((pc,))
        for f in i.use:
            rel['use'].append((pc, f))
        for f in i.defs:
            rel['def'].append((pc, f))
        nxt = i.next
        k = i.kind
        if k == 'seq':
            rel['flow'].append((pc, nxt)); rel['intra'].append((pc, nxt)); work.append(nxt)
        elif k in ('jump', 'cjump'):
            t = code_target(i.target)
            if t is None:
                rel['unknown_out'].append((pc,))
            else:
                rel['flow'].append((pc, t)); rel['intra'].append((pc, t)); work.append(t)
            if k == 'cjump':
                rel['flow'].append((pc, nxt)); rel['intra'].append((pc, nxt)); work.append(nxt)
        elif k in ('call', 'ccall'):
            t = code_target(i.target)
            rel['intra'].append((pc, nxt)); work.append(nxt)
            if t is None:
                # call to something that is not code: assume it reads every
                # flag, exactly S Z C (H P N at best as an F image)
                for f in 'SZHPNC':
                    rel['use'].append((pc, f))
                for f in 'HPN':
                    rel['img_use'].append((pc, f))
                rel['flow'].append((pc, nxt))
            else:
                rel['call'].append((pc, t)); rel['fallthrough'].append((pc, nxt))
                rel['flow'].append((pc, t)); work.append(t)
                if k == 'ccall':
                    rel['flow'].append((pc, nxt))
        elif k in ('ret', 'cret'):
            rel['is_ret'].append((pc,))
            if k == 'cret':
                rel['flow'].append((pc, nxt)); rel['intra'].append((pc, nxt)); work.append(nxt)
            # RET used as a jump ("push address / ret") or returning past a
            # popped address: follow what the reference run actually did
            for t in dyn_succ.get(pc, ()):
                if is_code(t) and (t != nxt or k == 'ret'):   # RET can land just after itself
                    rel['flow'].append((pc, t)); work.append(t)    # liveness: always
                    if t not in call_fallthroughs:
                        rel['intra'].append((pc, t)); rel['dynret'].append((pc, t))
        elif k == 'retn':
            # returns like RET when the handler body is called as a
            # subroutine; as the end of the NMI it goes back to a safe point
            rel['is_ret'].append((pc,)); rel['is_retn'].append((pc,))
        elif k == 'indirect':
            ts = [t for t in dyn_succ.get(pc, ()) if is_code(t)]
            if not ts:
                rel['unknown_out'].append((pc,))
            for t in ts:
                rel['flow'].append((pc, t)); rel['intra'].append((pc, t)); work.append(t)

    # --- pair every PUSH AF with the POP AF that restores it ---------
    # Walk forward from the push tracking how many bytes sit above the
    # saved slot. Calls are assumed stack-balanced (checked by the test
    # bench). Anything else that could touch the slot gives up, and the
    # push then counts as reading every flag (the safe default).
    SP_OPS = {0x31, 0xF9, 0x33, 0x3B}

    def stack_effect(pc):
        b0, b1 = mem(pc), mem(pc + 1)
        if b0 in (0xDD, 0xFD):
            b0, b1 = b1, None
            if b0 in (0xE5,):
                return 'push'
            if b0 in (0xE1,):
                return 'pop_other'
            if b0 == 0xF9:
                return 'sp'
            if b0 == 0xE3:
                return 'exsp'
            return None
        if b0 == 0xED and b1 == 0x7B:
            return 'sp'
        if b0 in (0xC5, 0xD5, 0xE5, 0xF5):
            return 'push'
        if b0 == 0xF1:
            return 'pop_af'
        if b0 in (0xC1, 0xD1, 0xE1):
            return 'pop_other'
        if b0 in SP_OPS:
            return 'sp'
        if b0 == 0xE3:
            return 'exsp'          # ex (sp),hl: swaps the top two bytes only
        return None

    succ_intra = defaultdict(list)
    for x, y in rel['intra']:
        succ_intra[x].append(y)
    unknown = {x for (x,) in rel['unknown_out']}

    def match_push(p):
        """Context-sensitive walk: calls push their return address and are
        followed into the callee; a return goes back to the matching call.
        'depth' = bytes sitting above the saved slot."""
        pops, seenst = set(), set()
        work = [(seen[p].next, 0, ())]
        while work:
            pc, depth, rets = work.pop()
            if (pc, depth, rets) in seenst:
                continue
            seenst.add((pc, depth, rets))
            if len(seenst) > 20000:
                return None
            i = seen.get(pc)
            if i is None or pc in unknown or i.kind == 'indirect':
                return None
            eff = stack_effect(pc)
            if eff == 'sp' or (eff == 'exsp' and depth < 2):
                return None
            if eff == 'exsp':
                eff = None
            if eff in ('pop_af', 'pop_other') and depth == 0:
                if eff == 'pop_other':
                    return None          # flags would end up in another register
                pops.add(pc)
                continue
            if eff:
                depth += 2 if eff == 'push' else -2
            if depth > 64 or depth < 0:
                return None
            k = i.kind
            if k in ('call', 'ccall'):
                t = code_target(i.target)
                if t is None or len(rets) >= 6:
                    return None
                work.append((t, depth + 2, rets + (i.next,)))
                if k == 'ccall':
                    work.append((i.next, depth, rets))
                continue
            if k in ('ret', 'cret', 'retn'):
                if depth < 2 or not rets:
                    return None          # would pop the slot, or leave the function
                work.append((rets[-1], depth - 2, rets[:-1]))
                if k == 'cret':
                    work.append((i.next, depth, rets))
                continue
            for n in succ_intra[pc]:
                work.append((n, depth, rets))
        return pops or None

    pushes = [p for p, i in seen.items() if mem(p) == 0xF5]
    # pairs the reference run saw (PUSH AF -> POP AF of the same slot): used
    # where the static walk gives up, e.g. a register-saving helper entered
    # with EX (SP),HL. A push also seen popped into another register (F as
    # data) or left unpopped is not paired
    dyn_pairs, dyn_bad = defaultdict(set), set()
    dp = os.path.join(os.path.dirname(os.path.abspath(a.trace)), 'dyn_pushpop.tsv')
    if os.path.exists(dp):
        for line in open(dp):
            x, y = line.split()
            if x != 'none':
                dyn_pairs[int(x)].add(int(y))
    matched = dyn_matched = 0
    for p in pushes:
        pops = match_push(p)
        if not pops and dyn_pairs.get(p) and all(mem(q) == 0xF1 for q in dyn_pairs[p]):
            pops = dyn_pairs[p]
            dyn_matched += 1
        if pops:
            matched += 1
            rel['use'] = [u for u in rel['use'] if u[0] != p]
            for q in pops:
                rel['saved'].append((p, q))
    print('PUSH AF paired with POP AF: %d of %d (%d of them from the reference run)' % (
        matched, len(pushes), dyn_matched))
    # an unpaired PUSH AF stores an image of F: S Z C are kept exact,
    # H P N are approximate on the 8086 (AF, parity, not kept)
    paired = {sp for sp, _ in rel['saved']}
    for p in pushes:
        if p not in paired:
            for f in 'HPN':
                rel['img_use'].append((p, f))
    for p, i in seen.items():
        if mem(p) == 0x76:
            rel['halt_next'].append((i.next,))
    for p in seen:
        if mem(p) == 0xF1:
            rel['popaf'].append((p,))
        elif mem(p) == 0xF5:
            rel['pushaf'].append((p,))
        elif mem(p) == 0x08:
            rel['exaf'].append((p,))
    for p, i in seen.items():
        if not i.defs:
            continue
        pk, nk = pn_kinds(term_of(mem, p)[1])
        if 'P' in i.defs and pk:
            rel['pdef'].append((p, pk))
        if 'N' in i.defs and nk:
            rel['ndef'].append((p, nk))
    # EX AF,AF' swaps F through LAHF/SAHF: same approximation
    for p, i in seen.items():
        if mem(p) == 0x08:
            for f in 'HPN':
                rel['img_use'].append((p, f))

    os.makedirs(a.out, exist_ok=True)
    for name in ('insn', 'use', 'def', 'flow', 'intra', 'call', 'fallthrough',
                 'is_ret', 'unknown_out', 'saved', 'is_retn', 'img_use',
                 'popaf', 'pushaf', 'exaf', 'dynret', 'pdef', 'ndef', 'halt_next'):
        with open(os.path.join(a.out, name + '.facts'), 'w') as f:
            for row in sorted(set(rel[name])):
                f.write('\t'.join(str(x) for x in row) + '\n')

    executed_in_rom = {p for p in counts if is_code(p)}
    missed = executed_in_rom - set(seen)
    with open(os.path.join(a.out, 'counts.tsv'), 'w') as f:
        for p, n in sorted(counts.items()):
            f.write('%d\t%d\n' % (p, n))
    with open(os.path.join(a.out, 'dyn_ret.tsv'), 'w') as f:
        for p, i in sorted(seen.items()):
            if i.kind in ('ret', 'cret'):
                for n in sorted(dyn_succ.get(p, ())):
                    f.write('%d\t%d\n' % (p, n))
    if bios:
        used = defaultdict(int)
        for p, i in seen.items():
            if lo <= p < hi and i.kind in ('call', 'ccall', 'jump', 'cjump') \
                    and i.target is not None and i.target < blen:
                used[i.target] += counts.get(p, 0)
        with open(os.path.join(a.out, 'bios_entries.tsv'), 'w') as f:
            for t, n in sorted(used.items(), key=lambda kv: -kv[1]):
                f.write('%04x\t%d\n' % (t, n))
        print('BIOS entry points used by the cartridge: %d' % len(used))
    if padding:
        print('erased ROM (FFh runs) left out: %d places' % len(padding))
    print('static instructions:', len(seen),
          '| executed in ROM:', len(executed_in_rom),
          '| executed but not found statically:', len(missed))


if __name__ == '__main__':
    main()
