#!/usr/bin/env python3
"""qmodern.py: run QEMU headless through QMP, watch the text screen and type.
usage: qmodern.py <name> <timeout s> -- <qemu args...>
Steps come from env STEPS, separated by '|':
  wait:TEXT   wait until TEXT is on the text screen (all of 0xB8000-0xBFCFF,
              so a console that scrolls by moving the start address is seen)
  type:TEXT   type it (\\n is Enter)        key:NAME  one QEMU key name
  sleep:S     wait S seconds                 shot:FILE screendump (PPM)
  mon:CMD     a human monitor command, its output printed
  hold:KEY    press and keep a key down (QEMU qcode, e.g. shift)
  release:KEY let it go
Prints the time of each wait matched (seconds since QEMU started) and the
text screen at the end. Exit status 1 if a wait timed out.
Used by alci/tests/modern-pc.sh (see alci/docs/modern-pc.md)."""
import os, socket, subprocess, sys, time, re

name = sys.argv[1]; tmo = float(sys.argv[2]); qargs = sys.argv[sys.argv.index('--') + 1:]
mon = f'/tmp/qmon-{name}.sock'
try: os.unlink(mon)
except FileNotFoundError: pass
p = subprocess.Popen(qargs + ['-display', 'none', '-qmp', f'unix:{mon},server,nowait'],
                     stdout=subprocess.DEVNULL, stderr=open(f'/tmp/q-{name}.err', 'w'))
t0 = time.time()
for _ in range(600):
    try:
        s = socket.socket(socket.AF_UNIX); s.connect(mon); break
    except OSError: s.close(); time.sleep(0.05)
else: sys.exit('no monitor')
s.settimeout(None)
import json
f = s.makefile('rwb')
def _rd():
    while True:
        m = json.loads(f.readline())
        if 'return' in m or 'error' in m: return m
json.loads(f.readline()); f.write(b'{"execute":"qmp_capabilities"}\n'); f.flush(); _rd()
def cmd(c):
    f.write(json.dumps({"execute": "human-monitor-command", "arguments": {"command-line": c}}).encode() + b'\n'); f.flush()
    if c == 'quit': return ''
    m = _rd(); return m.get('return', '') if isinstance(m.get('return'), str) else ''
def screen():
    out = cmd('xp /16000hx 0xb8000')
    words = [int(w, 16) for l in out.splitlines() if ':' in l for w in re.findall(r'0x([0-9a-f]{4})', l.split(':', 1)[1])]
    ch = ''.join(chr(w & 0xff) if 32 <= (w & 0xff) < 127 else ' ' for w in words)
    return '\n'.join(ch[i:i + 80].rstrip() for i in range(0, len(ch), 80) if ch[i:i+80].strip())
KEYS = {' ': 'spc', '\n': 'ret', '-': 'minus', '/': 'slash', '.': 'dot', '=': 'equal', ',': 'comma',
        ';': 'semicolon', "'": 'apostrophe', '\t': 'tab', '_': 'shift-minus', '|': 'shift-backslash',
        '>': 'shift-dot', '<': 'shift-comma', ':': 'shift-semicolon', '"': 'shift-apostrophe', '*': 'shift-8',
        '&': 'shift-7', '$': 'shift-4', '~': 'shift-grave_accent', '!': 'shift-1'}
def typ(t):
    for c in t:
        k = KEYS.get(c) or (('shift-' + c.lower()) if c.isupper() else c)
        cmd('sendkey ' + k); time.sleep(0.03)
ok = True
for st in [x for x in os.environ.get('STEPS', '').split('|') if x]:
    op, _, arg = st.partition(':')
    arg = arg.encode().decode('unicode_escape')
    if op == 'wait':
        while time.time() - t0 < tmo:
            if arg in screen(): print(f'[{time.time()-t0:6.2f}s] saw {arg!r}'); break
            if p.poll() is not None: break
            time.sleep(0.01)
        else:
            print(f'[{time.time()-t0:6.2f}s] TIMEOUT waiting for {arg!r}'); ok = False; break
    elif op == 'key': cmd('sendkey ' + arg)
    elif op == 'type': typ(arg)
    elif op == 'sleep': time.sleep(float(arg))
    elif op == 'shot': cmd(f'screendump {arg}')
    elif op == 'mon': print(cmd(arg))
    elif op in ('hold', 'release'):
        f.write(json.dumps({"execute": "input-send-event", "arguments": {"events": [{"type": "key", "data": {"down": op == 'hold', "key": {"type": "qcode", "data": arg}}}]}}).encode() + b'\n'); f.flush(); _rd()
print('----- screen -----'); print(screen())
cmd('quit')
try: p.wait(3)
except Exception: p.kill()
sys.exit(0 if ok else 1)
