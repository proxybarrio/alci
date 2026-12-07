#!/usr/bin/env python3
# STRICT COPY of alci/tests/t86.py (original untouched): checks echo and prompt, lists skipped commands, exit 1 on any problem.
# usage: st86.py <machine> <image> <cmdfile> [--times]
# Boots an ELKS image (serial console build, see mkimg.sh) on 86Box through the
# automation socket, runs one command per line, prints the output and, with
# --times, the emulated seconds each command took.
# Needs 86Box built with -DAUTOMATION=ON: env B86 (binary), R86 (roms dir).
import socket, json, subprocess, sys, os, time, tempfile, shutil
MACHINES = {
  # name: (cfg body, floppy type, drive type key)
  'xt':    ('machine = ibmxt86\ncpu_family = 8088\ncpu_speed = 4772728\nmem_size = 640\n', 'cga', '35_2dd'),
  't1200': ('machine = t1200\ncpu_family = 8086\ncpu_speed = 9545456\nmem_size = 1024\n', 'internal', '35_2dd'),
  'pc1512':('machine = pc1512\ncpu_family = 8086\ncpu_speed = 8000000\nmem_size = 640\n', 'internal', '35_2dd'),
  # more 8088/8086 machines and laptops, for the floppy drivers (ALCI)
  't1000': ('machine = t1000\ncpu_family = 8088\ncpu_speed = 4772728\nmem_size = 640\n', 'internal', '35_2dd'),
  '5140':  ('machine = ibm5140\ncpu_family = 8088\ncpu_speed = 4772728\nmem_size = 640\n', 'internal', '35_2dd'),
  'ppc512':('machine = ppc512\ncpu_family = 8086\ncpu_speed = 8000000\nmem_size = 640\n', 'internal', '35_2dd'),
  'elt':   ('machine = elt\ncpu_family = 8086\ncpu_speed = 8000000\nmem_size = 640\n', 'internal', '35_2dd'),
  'z184':  ('machine = zdsupers\ncpu_family = 8088\ncpu_speed = 4772728\nmem_size = 640\n', 'internal', '35_2dd'),
  'v86p':  ('machine = v86p\ncpu_family = 8086\ncpu_speed = 8000000\nmem_size = 640\n', 'internal', '35_2dd'),
  'pc1640':('machine = pc1640\ncpu_family = 8086\ncpu_speed = 8000000\nmem_size = 640\n', 'internal', '525_2dd'),
  'm24':   ('machine = m24\ncpu_family = 8086\ncpu_speed = 8000000\nmem_size = 640\n', 'internal', '525_2dd'),
  'europc':('machine = europc\ncpu_family = 8088\ncpu_speed = 4772728\nmem_size = 640\n', 'internal', '35_2dd'),
  'ps2m30':('machine = ibmps2_m30\ncpu_family = 8086\ncpu_speed = 8000000\nmem_size = 640\n', 'internal', '35_2dd'),
  'ltxt':  ('machine = ltxt\ncpu_family = 8088\ncpu_speed = 4772728\nmem_size = 640\n', 'cga', '525_2dd'),
  'genxt': ('machine = genxt\ncpu_family = 8088\ncpu_speed = 4772728\nmem_size = 640\n', 'cga', '35_2dd'),
  'glabios':('machine = glabios\ncpu_family = 8088\ncpu_speed = 4772728\nmem_size = 640\n', 'cga', '35_2dd'),
  'tandyhx':('machine = tandy1000hx\ncpu_family = 8088\ncpu_speed = 7159092\nmem_size = 640\n', 'internal', '35_2dd'),
  'portable':('machine = portable\ncpu_family = 8088\ncpu_speed = 4772728\nmem_size = 640\n', 'internal', '525_2dd'),
  'xtv20': ('machine = ibmxt86\ncpu_family = necv20\ncpu_speed = 4772728\nmem_size = 640\n', 'cga', '35_2dd'),
  '386':   ('machine = ecs386\ncpu_family = i386dx\ncpu_speed = 16000000\nmem_size = 1024\n', 'ega', '35_2dd'),
  'at':    ('machine = ibmat\ncpu_family = 286\ncpu_speed = 8000000\nmem_size = 512\n', 'ega', '35_2dd'),
  # 286 with extended memory (the IBM AT stops at 512K): NEAT DataExpert, 2 MB
  '486':   ('machine = ami471\ncpu_family = i486dx\ncpu_speed = 33333333\nmem_size = 4096\n', 'ega', '35_2dd'),
  '586':   ('machine = 5sbm2\ncpu_family = pentium_p54c\ncpu_speed = 75000000\nmem_size = 8192\n', 'ega', '35_2dd'),
  'at2':   ('machine = ami286\ncpu_family = 286\ncpu_speed = 12000000\nmem_size = 2048\n', 'ega', '35_2dd'),
}
mach, img, cmdf = sys.argv[1:4]; times = '--times' in sys.argv
B86 = os.environ.get('B86', '/home/claude/86box/86box/build/src/86Box')
R86 = os.environ.get('R86', '/home/claude/86box/roms')
vm = tempfile.mkdtemp(prefix='alci86-'); m, vid, fdt = MACHINES[mach]
fdt = os.environ.get('FDTYPE', fdt)          # e.g. 35_2hd for a 1.44M drive (AT machines)
# FPU=8087|287|387...: maths coprocessor (86Box fpu_type); MEMKB=<kb>: memory
if os.environ.get('FPU'):
    m += 'fpu_type = %s\n' % os.environ['FPU']
if os.environ.get('MEMKB'):
    import re as _re; m = _re.sub(r'mem_size = \d+', 'mem_size = ' + os.environ['MEMKB'], m)
shutil.copy(img, vm + '/disk.img')
hd = img.endswith('hd32.img') or os.environ.get('HDGEOM') is not None
# HDGEOM='spt,heads,cyls,bus,controller' overrides the hard disk: e.g. the
# T1200's own RLL adapter is '17,8,306,mfm,internal'. EXTRA_HD adds it as a
# second, empty-or-given disk while booting from the floppy image.
hdgeom = os.environ.get('HDGEOM')
cfg = '[Machine]\n' + m + 'cpu_use_dynarec = 0\n\n[Video]\ngfxcard = %s\n\n[Ports (COM & LPT)]\nserial1_device = automation\n\n' % vid
hdfile = vm + '/disk.img'
if os.environ.get('EXTRA_HD'):
    shutil.copy(os.environ['EXTRA_HD'], vm + '/hd.img'); hdfile = vm + '/hd.img'
if hd:
    spt, hpc, cyl, bus, ctl = (hdgeom or '63,16,63,ide,' + ('xtide_at' if mach in ('at', 'at2', '386', '486', '586') else 'xtide')).split(',')
    cfg += '[Storage controllers]\nhdc_1 = %s\n\n' % ctl
    cfg += '[Hard disks]\nhdd_01_parameters = %s, %s, %s, 0, %s\nhdd_01_fn = %s\n' % (spt, hpc, cyl, bus, hdfile)
    cfg += ('hdd_01_ide_channel = 0:0\n\n' if bus == 'ide' else 'hdd_01_mfm_channel = 0\n\n')
if hd and hdfile == vm + '/disk.img':
    cfg += '[Floppy and CD-ROM drives]\nfdd_01_type = %s\n' % fdt
else:
    cfg += '[Floppy and CD-ROM drives]\nfdd_01_type = %s\nfdd_01_fn = %s/disk.img\n' % (fdt, vm)
# FD2=<image>: second 720K drive (disk 2 of the floppy suite, functional-fd.txt)
cfg += ('fdd_02_type = 35_2dd\nfdd_02_fn = %s\n' % os.environ['FD2']) if os.environ.get('FD2') else 'fdd_02_type = none\n'
if os.environ.get('WP'):                 # boot floppy write-protected (notch covered)
    cfg += 'fdd_01_writeprot = 1\n'
if os.environ.get('EMSKB') and os.environ.get('EMSCARD') == 'ev159':
    # Everex EV-159 RAM 3000 Deluxe (Above Board register layout, port 258h,
    # frame D0000): EMSCARD=ev159 EMSKB=<kb>
    cfg += '\n[Other peripherals]\nisamem0_type = ev159\n\n[Everex EV-159 RAM 3000 Deluxe #1]\nbase = 0258\nbase2 = 0268\nsize = %s\nstart = 0\nlength = 0\nems = 1\n' % os.environ['EMSKB']
elif os.environ.get('EMSKB') and os.environ.get('EMSCARD') in ('rampage', 'iab'):
    # AST RAMpage/XT or Intel AboveBoard at port 258h, frame E0000 (86Box
    # builds them only with USE_ISAMEM_RAMPAGE / USE_ISAMEM_IAB defined)
    sec = 'AST RAMpage/XT' if os.environ['EMSCARD'] == 'rampage' else 'Intel AboveBoard'
    cfg += '\n[Other peripherals]\nisamem0_type = %s\n\n[%s #1]\nbase = 0258\nframe = E0000\nsize = %s\nstart = 0\n' % (
        os.environ['EMSCARD'], sec, os.environ['EMSKB'])
elif os.environ.get('EMSKB'):
    # Lo-tech EMS board (EMSKB=<kb>, EMSFRAME=E0000 or D0000, port 260h)
    cfg += '\n[Other peripherals]\nisamem0_type = lotechems\n\n[Lo-tech EMS Board #1]\nbase = 0260\nframe = %s\nsize = %s\n' % (
        os.environ.get('EMSFRAME', 'E0000'), os.environ['EMSKB'])
if os.environ.get('PICOMEM'):
    # PicoMEM card (os8088's 86Box patch and libpmhost): NE2000 over the
    # emulator's network (slirp: the host is 10.0.2.2), card IRQ 7, NE2000 300h/IRQ 3
    cfg += '\n[Other peripherals]\nisamem0_type = picomem\n\n[PicoMEM #1]\nirq = 7\nirq7 = 1\ndma = 1\nlib = %s\nsd_image = %s\n' % (
        os.environ['PICOMEM'], os.environ.get('PICOMEM_SD', ''))
    cfg += '\n[Network]\nnet_01_card = picomem_ne2k\nnet_01_net_type = slirp\nnet_01_link = 0\n'
# NETCARD=<86Box card>: a network card with its default settings on slirp,
# e.g. NETCARD=wd8003e (300h, IRQ 3, RAM D000h) or NETCARD=3c509b
if os.environ.get('NETCARD'):
    cfg += '\n[Network]\nnet_01_card = %s\nnet_01_net_type = slirp\nnet_01_link = 0\n' % os.environ['NETCARD']
open(vm + '/86box.cfg', 'w').write(cfg)
sock = vm + '/a.sock'
env = dict(os.environ, SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy')
p = subprocess.Popen([B86, '-R', R86, '-P', vm, '--automation', 'unix:' + sock, '--automation-hold'],
                     stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, env=env)
for _ in range(100):
    if os.path.exists(sock): break
    time.sleep(0.1)
s = socket.socket(socket.AF_UNIX); s.connect(sock); f = s.makefile('rw')
def q(c):
    f.write(c + '\n'); f.flush(); return json.loads(f.readline())
pos = 0
def wait(text, tmo):
    global pos
    r = q('wait serial %d 1 %d %s' % (tmo, pos, text))
    if not r.get('matched'): return None, r['ms']
    d = q('serial read 1 %d' % pos); data = bytes.fromhex(d['data'])
    i = data.find(text.encode()); out = data[:i]; pos += i + len(text)
    return out.decode('latin1'), r['ms']
def key(code):
    q('key down 0x%x' % code); q('key up 0x%x' % code)
if mach in ('at', 'at2', '386', '486', '586'):
    # IBM AT keeps drive types in CMOS and has no setup in ROM: write them
    cm = {0x0e: 0, 0x0f: 0, 0x10: 0x30, 0x12: 0, 0x14: 0x01, 0x15: 0x00, 0x16: 0x02, 0x17: 0, 0x18: 0} if mach == 'at' else \
         {0x0e: 0, 0x0f: 0, 0x10: 0x30, 0x12: 0, 0x14: 0x01, 0x15: 0x80, 0x16: 0x02, 0x17: 0x80, 0x18: 0x01}
    if os.environ.get('FD2'):
        cm[0x10] = 0x33; cm[0x14] |= 0x40     # second 720K drive
    if mach == 'at2':                       # extended memory above 1 MB
        import re as _re2; ext = int(_re2.search(r'mem_size = (\d+)', m).group(1)) - 1024
        cm[0x17], cm[0x18] = ext & 0xff, ext >> 8
    if os.environ.get('FPU'):               # equipment byte: coprocessor present
        cm[0x14] |= 0x02
    if fdt == '35_2hd': cm[0x10] = 0x40           # CMOS: 1.44M drive A:
    for r in range(0x10, 0x2e): cm.setdefault(r, 0)
    cs = sum(cm[r] for r in range(0x10, 0x2e))
    cm[0x2e] = cs >> 8; cm[0x2f] = cs & 0xff
    for r, v in sorted(cm.items()):
        q('iow 0x70 1 0x%x' % r); q('iow 0x71 1 0x%x' % v)
    q('reset hard')
    if mach in ('386', '486', '586'):
        # AMI BIOS: extended CMOS left unset, continue with F1 as a user would
        if q('wait text 30000 F1').get('matched'):
            q('step 300'); key(0x3b)
            if mach == '386' and q('wait text 10000 EXIT FOR BOOT').get('matched'):
                q('step 300'); key(0x1c)
            elif mach != '386' and q('wait text 10000 SETUP UTILITIES').get('matched'):
                # 1993 AMI setup: F10 save and exit, Y
                q('step 500'); key(0x44); q('step 500'); key(0x15); q('step 200'); key(0x1c)
if mach == 't1200':
    # empty configuration RAM: accept the default type at the prompt
    if q('wait text 30000 SYSTEM CONFIGURATION').get('matched'):
        q('step 500'); key(0x1c)
if os.environ.get('MEMR'): print(q('memr %s 16' % os.environ['MEMR']))
for t in os.environ.get('SHOTS', '').split(','):
    if t: q('step %s' % t); q('screenshot /tmp/t86-%s.png' % q('status')['ms'])
SCAN = {**{c: k for c, k in zip('1234567890-=', range(2, 14))},
        **{c: k for c, k in zip('qwertyuiop', range(0x10, 0x1a))},
        **{c: k for c, k in zip('asdfghjkl;', range(0x1e, 0x28))},
        **{c: k for c, k in zip('zxcvbnm,./', range(0x2c, 0x36))},
        ' ': 0x39, "'": 0x28, '\\': 0x2b, '\n': 0x1c}
SHIFTED = {'!': '1', '@': '2', '#': '3', '$': '4', '%': '5', '&': '7', '*': '8', '(': '9', ')': '0',
           '_': '-', '+': '=', ':': ';', '"': "'", '<': ',', '>': '.', '?': '/', '|': '\\'}
# the AT keyboard controller loses keys sent 2 ms apart: give it time
keydelay = int(os.environ.get('KEYDELAY', 20 if mach in ('at', 'at2', '386', '486', '586') else 0))
def typeline(text):
    for ch in text:
        sh = ch in SHIFTED or ch.isupper()
        base = SHIFTED.get(ch, ch.lower())
        if sh: q('key down 0x2a')
        q('key down 0x%x' % SCAN[base]); q('key up 0x%x' % SCAN[base])
        if sh: q('key up 0x2a')
        if keydelay: q('step %d' % keydelay)
if os.environ.get('SCREEN'):
    # console on the machine's own screen: type on the keyboard, read the text screen
    # PREKEY=<ms>:<scancode hex>[,...]: keys for BIOS setup prompts (CMOS errors)
    for pk in [x for x in os.environ.get('PREKEY', '').split(',') if x]:
        ms_, sc = pk.split(':')
        q('step %d' % int(ms_)); q('key down 0x%s' % sc); q('key up 0x%s' % sc)
    if os.environ.get('LOGIN'):
        # a normal image: answer the date question (1 s later) and log in as root
        if mach not in ('at', 'at2', '386', '486', '586'):       # no clock: rc.sys asks the date
            r = q('wait text %d New date' % int(os.environ.get('BOOT_MS', 400000)))
            if r.get('matched'):
                q('step 1000'); typeline('\n')
        r = q('wait text %d login:' % int(os.environ.get('BOOT_MS', 400000)))
        if times and r.get('matched'): print('## login: %.2f s (emulated, includes BIOS POST)' % (r['ms'] / 1000))
        q('step 1000'); typeline('root\n')
    r = q('wait text %d # ' % int(os.environ.get('BOOT_MS', 400000)))
    if not r.get('matched'):
        bs = os.environ.get('BOOTSHOT', '/tmp/t86-boot.png')
        q('screenshot %s' % bs); print('BOOT TIMEOUT, screen in %s' % bs); q('quit'); sys.exit(1)
    if times: print('## boot to prompt %.2f s (emulated, includes BIOS POST)' % (r['ms'] / 1000))
    q('step 1000')
    for n, c in enumerate(l for l in open(cmdf).read().split('\n') if l.strip() and not l.startswith('##')):
        typeline(c + '; echo @@S""%d@@' % n)
        q('step 200')
        t0 = q('status')['ms']
        # PROF=<n>:<file>: exact cycle profile of command n (86box-prof.patch)
        pn, _, pf = os.environ.get('PROF', '').partition(':')
        if pn and int(pn) == n: q('prof clear'); q('prof start')
        typeline('\n')
        r = q('wait text %d @@S%d@@' % (int(os.environ.get('CMD_MS', 600000)), n))
        if pn and int(pn) == n: q('prof stop'); q('prof dump %s' % pf)
        if not r.get('matched'): q('screenshot /tmp/t86-timeout.png')
        print('=== ' + c + (' [%.2f s]' % ((r['ms'] - t0) / 1000) if times else '') + ('' if r.get('matched') else ' TIMEOUT'))
        q('step 500')
    if os.environ.get('DEBUGLOG'): print(q('log').get('text','')[-3000:])
    # EXPECT=a,b: texts that must be on the final screen; REFUSE=c,d: texts that must not
    for t in [x for x in os.environ.get('EXPECT', '').split(',') if x]:
        print('## expect %s: %s' % (t, 'ok' if q('wait text 100 %s' % t).get('matched') else 'MISSING'))
    for t in [x for x in os.environ.get('REFUSE', '').split(',') if x]:
        print('## refuse %s: %s' % (t, 'FOUND' if q('wait text 100 %s' % t).get('matched') else 'ok'))
    if os.environ.get('FINALSHOT'): q('screenshot %s' % os.environ['FINALSHOT'])
    q('quit')
    if os.environ.get('KEEPIMG'):
        time.sleep(2); shutil.copy(hdfile if hd else vm + '/disk.img', os.environ['KEEPIMG'])
    shutil.rmtree(vm, ignore_errors=True); sys.exit(0)
out, ms = wait('# ', int(os.environ.get('BOOT_MS', 400000)))
if out is None:
    q('screenshot /tmp/t86-boot.png'); print(json.dumps(q('info'))[:900]); print(q('log').get('text','')[-1500:]); print('BOOT TIMEOUT, screen in /tmp/t86-boot.png'); q('quit'); sys.exit(1)
if os.environ.get('BOOTLOG'):
    for l in out.replace('\r', '').split('\n'):
        if any(k in l for k in os.environ['BOOTLOG'].split(',')): print('## boot: ' + l)
if times: print('## boot to prompt %.2f s (emulated, includes BIOS POST)' % (ms / 1000))
cmds = [l for l in open(cmdf).read().split('\n') if l.strip() and not l.startswith('##')]
bad = 0; stop = None
for n, c in enumerate(cmds):
    mark = '@@E%d@@' % n; typed = '@@E""%d@@' % n
    line = c + '; echo ' + typed
    if len(line) > 78:
        print('=== %s\nLINE TOO LONG (ELKS tty input is 80 chars)' % c); bad += 1; continue
    t0 = q('status')['ms']
    q('serial write 1 ' + (line + '\r').encode().hex())
    out, ms = wait(mark, int(os.environ.get('CMD_MS', 600000)))
    if out is None and os.environ.get('INTR'):
        # INTR=1: after a timeout send Ctrl-C and see whether the shell comes back
        q('serial write 1 03'); pr, _ = wait('# ', 20000)
        print('=== %s\nTIMEOUT, %s' % (c, 'Ctrl-C helped' if pr is not None else 'no answer to Ctrl-C')); bad += 1
        if pr is None: stop = n; break
        continue
    if out is None:
        print('=== %s\nTIMEOUT' % c); bad += 1; stop = n; break
    body = out.replace('\r', '').split('\n', 1)
    echo = body[0]
    body = body[1] if len(body) > 1 else ''
    flags = '' if echo == line else ' !ECHOBAD'
    pr, _ = wait('# ', 20000)
    if pr is None: flags += ' !NOPROMPT'
    if flags: bad += 1
    print('=== ' + c + (' [%.2f s]' % ((ms - t0) / 1000) if times else '') + flags)
    if flags and 'ECHOBAD' in flags: print('## echo was: %r' % echo)
    if body.strip('\n'): print(body.strip('\n'))
    if 'NOPROMPT' in flags: stop = n; break
if stop is not None:
    for c in cmds[stop + 1:]: print('## SKIPPED: ' + c)
try:
    d = q('serial read 1 0'); open(os.environ.get('RAWLOG', '/dev/null'), 'wb').write(bytes.fromhex(d['data']))
except Exception as e: print('## raw log failed: %s' % e)
if os.environ.get('DEBUGLOG'): print('## 86box log:'); print('\n'.join(l for l in q('log').get('text','').split('\n') if any(k in l.lower() for k in os.environ['DEBUGLOG'].split(',')))[-3000:])
q('quit')
# KEEPIMG=<file>: keep the disk image as the machine left it, to check it on the host
if os.environ.get('KEEPIMG'):
    time.sleep(2); shutil.copy(hdfile if hd else vm + '/disk.img', os.environ['KEEPIMG'])
shutil.rmtree(vm, ignore_errors=True)
sys.exit(1 if bad else 0)
