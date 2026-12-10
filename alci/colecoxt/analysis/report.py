"""Summarise flag liveness results and check them against the trace.

Soundness check: for every flag read observed in the reference run,
the instruction that last wrote that flag must not be marked dead.
Return check: every observed RET successor must be a computed retsite.
"""

import os
import sys
from collections import defaultdict

FLAGS = 'SZHPNC'


def rows(path):
    with open(path) as f:
        return [l.rstrip('\n').split('\t') for l in f if l.strip()]


def main(run_dir):
    fd = os.path.join(run_dir, 'facts')
    od = os.path.join(run_dir, 'out')
    defs = {(int(a), f) for a, f in rows(os.path.join(fd, 'def.facts'))}
    dead = {(int(a), f) for a, f in rows(os.path.join(od, 'dead.csv'))}
    counts = {int(a): int(n) for a, n in rows(os.path.join(fd, 'counts.tsv'))}
    retsite = {(int(a), int(b)) for a, b in rows(os.path.join(od, 'retsite.csv'))}
    dyn_ret = {(int(a), int(b)) for a, b in rows(os.path.join(fd, 'dyn_ret.tsv'))}

    # soundness against observed reads
    violations = []
    with open(os.path.join(run_dir, 'dyncheck.txt')) as f:
        for line in f:
            rd, fl, *ws = line.split()
            for w in ws:
                if w not in ('None', 'NMI') and (int(w, 16), fl) in dead:
                    violations.append((rd, fl, w))
    flow = {(int(a), int(b)) for a, b in rows(os.path.join(fd, 'flow.facts'))}
    ret_missing = dyn_ret - retsite - flow   # flow covers untaken 'ret cc'
    # every observed PUSH AF -> POP AF pair must agree with the pairing
    saved = {(int(a), int(b)) for a, b in rows(os.path.join(fd, 'saved.facts'))}
    paired_pushes = {p for p, _ in saved}
    for p, q in rows(os.path.join(run_dir, 'dyn_pushpop.tsv')):
        if p != 'none' and int(p) in paired_pushes and (int(p), int(q)) not in saved:
            ret_missing.add(('pushpop', p, q))
    print_pairs = len(saved)

    # static and executed (weighted) statistics
    per_flag = defaultdict(lambda: [0, 0, 0, 0])  # static def, static dead, dyn def, dyn dead
    insn_flags = defaultdict(set)
    for a, f in defs:
        insn_flags[a].add(f)
        n = counts.get(a, 0)
        pf = per_flag[f]
        pf[0] += 1
        pf[2] += n
        if (a, f) in dead:
            pf[1] += 1
            pf[3] += n
    all_dead_static = sum(1 for a, fs in insn_flags.items()
                          if all((a, f) in dead for f in fs))
    exec_writers = sum(counts.get(a, 0) for a in insn_flags)
    exec_all_dead = sum(counts.get(a, 0) for a, fs in insn_flags.items()
                        if all((a, f) in dead for f in fs))
    sd = sum(v[0] for v in per_flag.values())
    sdd = sum(v[1] for v in per_flag.values())
    dd = sum(v[2] for v in per_flag.values())
    ddd = sum(v[3] for v in per_flag.values())

    # NMI latency: distance between executed safe points (no live flag)
    import struct
    safe = {int(a[0]) for a in rows(os.path.join(od, 'safe_point.csv'))}
    data = open(os.path.join(run_dir, 'trace.pc'), 'rb').read()
    trace = struct.unpack('<%dH' % (len(data) // 2), data)
    gaps, last = [], None
    for idx, pc in enumerate(trace):
        if pc in safe:
            if last is not None:
                gaps.append(idx - last)
            last = idx
    gaps.sort()
    safe_exec = sum(1 for pc in trace if pc in safe)

    name = os.path.basename(run_dir.rstrip('/'))
    print('== %s' % name)
    print('flag writes, static : %5d of %5d dead (%.1f%%)' % (sdd, sd, 100.0 * sdd / sd))
    print('flag writes, executed: %.1f%% dead' % (100.0 * ddd / dd))
    print('flag-writing instructions with no flag needed: static %.1f%%, executed %.1f%%' % (
        100.0 * all_dead_static / len(insn_flags), 100.0 * exec_all_dead / exec_writers))
    print('per flag, executed dead %:', ' '.join(
        '%s=%.1f' % (f, 100.0 * per_flag[f][3] / per_flag[f][2]) for f in FLAGS if per_flag[f][2]))
    print('safe points: %.1f%% of executed instructions; gap between them: '
          'median %d, 99.9%% %d, max %d instructions' % (
              100.0 * safe_exec / len(trace), gaps[len(gaps) // 2],
              gaps[int(len(gaps) * 0.999)], gaps[-1]))
    print('soundness violations vs trace:', len(violations),
          '| observed returns not predicted:', len(ret_missing))
    for m in sorted(ret_missing, key=str)[:10]:
        print('  not predicted:', m if isinstance(m[0], str) else '%04x -> %04x' % m)
    for v in violations[:10]:
        print('  read at %s of %s written at %s marked dead' % v)
    return len(violations) + len(ret_missing)


if __name__ == '__main__':
    bad = 0
    for d in sys.argv[1:]:
        bad += main(d)
    sys.exit(1 if bad else 0)
