#!/usr/bin/env python3
# kbudget.py <name> [--set]: memory the kernel just built keeps for good
# (near text, far text without the init code given back after boot, data,
# bss; the kernel heap is fixed on these machines), checked against the
# ceiling for <name> in alci/kernel-budget.txt. Exit 1 when it is over.
# --set writes the current value as the ceiling.
import os, re, struct, sys

root = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..')
boot = os.path.join(root, 'elks', 'arch', 'i86', 'boot')
budget = os.path.join(root, 'alci', 'kernel-budget.txt')
name = sys.argv[1]

h = open(os.path.join(boot, 'system'), 'rb').read(64)
text, data, bss = struct.unpack('<III', h[8:20])
ftext = struct.unpack('<I', h[48:52])[0] if h[4] >= 56 else 0
sym = {}
for line in open(os.path.join(boot, 'system.map')):
    m = re.match(r'([0-9a-f]{8}) \w (__(?:start|end)_fartext_init)$', line.strip())
    if m:
        sym[m.group(2)] = int(m.group(1), 16)
init = sym['__end_fartext_init'] - sym['__start_fartext_init']
kept = text + ftext - init + data + bss

lines = open(budget).read().splitlines() if os.path.exists(budget) else []
limit = None
for l in lines:
    f = l.split()
    if f and not l.startswith('#') and f[0] == name:
        limit = int(f[1])
print('kernel %s: %u bytes kept (text %u, far text %u - init %u, data %u, bss %u), ceiling %s'
      % (name, kept, text, ftext, init, data, bss, limit))
if '--set' in sys.argv[2:]:
    lines = [l for l in lines if l.startswith('#') or not l.split() or l.split()[0] != name]
    lines.append('%s %u' % (name, kept))
    open(budget, 'w').write('\n'.join(lines) + '\n')
    sys.exit(0)
if limit is None:
    sys.exit('no ceiling for %s in %s' % (name, budget))
if kept > limit:
    sys.exit('kernel %s over its ceiling by %u bytes: cut something, or raise the '
             'ceiling in alci/kernel-budget.txt on purpose' % (name, kept - limit))
