#!/usr/bin/env python3
# A small driver for 86Box's automation socket (86Box built as in
# alci/scripts/setup.sh), for timing programs from outside: boot a machine
# with up to two floppies and a hard disk, press keys, step the emulated
# clock and watch the screen change. Used by os8088.py and alci.py.
import socket, json, subprocess, os, time, tempfile, shutil, base64, hashlib, io

B86 = os.environ.get('B86', '/home/claude/86box/86box/build/src/86Box')
R86 = os.environ.get('R86', '/home/claude/86box/roms')

SCAN = {}
for i, c in enumerate('1234567890-='): SCAN[c] = 0x02 + i
for i, c in enumerate('qwertyuiop[]'): SCAN[c] = 0x10 + i
for i, c in enumerate("asdfghjkl;'`"): SCAN[c] = 0x1e + i
for i, c in enumerate('zxcvbnm,./'): SCAN[c] = 0x2c + i
SCAN['\\'] = 0x2b; SCAN[' '] = 0x39; SCAN['\n'] = 0x1c; SCAN['\t'] = 0x0f
SHIFTED = {'!': '1', '@': '2', '#': '3', '$': '4', '%': '5', '^': '6', '&': '7', '*': '8',
           '(': '9', ')': '0', '_': '-', '+': '=', '{': '[', '}': ']', ':': ';', '"': "'",
           '~': '`', '<': ',', '>': '.', '?': '/', '|': '\\'}


class Box:
    def __init__(self, a, b=None, video='cga', mem=640, cpu='8088', speed=4772728,
                 machine='ibmxt86', bdrive='35_2dd', adrive='35_2dd', keep=False, hd=None, serial=False):
        self.vm = tempfile.mkdtemp(prefix='osb-')
        cfg = ('[Machine]\nmachine = %s\ncpu_family = %s\ncpu_speed = %d\ncpu_multi = 1\n'
               'mem_size = %d\ncpu_use_dynarec = 0\npit_mode = 0\n\n[Video]\ngfxcard = %s\n\n'
               '[Input devices]\nkeyboard_type = keyboard_pc_xt\nmouse_type = %s\n\n'
               % (machine, cpu, speed, mem, video, 'none' if serial else 'msserial'))
        if serial:
            cfg += '[Ports (COM & LPT)]\nserial1_device = automation\n\n'
        if hd:
            shutil.copy(hd, self.vm + '/hd.img')
            cfg += ('[Storage controllers]\nhdc_1 = xtide\n\n[Hard disks]\n'
                    'hdd_01_parameters = 63, 16, 63, 0, ide\nhdd_01_fn = %s/hd.img\n'
                    'hdd_01_ide_channel = 0:0\n\n' % self.vm)
        cfg += '[Floppy and CD-ROM drives]\nfdd_01_type = %s\n' % adrive
        if a:
            shutil.copy(a, self.vm + '/a.img'); cfg += 'fdd_01_fn = %s/a.img\n' % self.vm
        if b:
            shutil.copy(b, self.vm + '/b.img')
            cfg += 'fdd_02_type = %s\nfdd_02_fn = %s/b.img\n' % (bdrive, self.vm)
        else:
            cfg += 'fdd_02_type = none\n'
        open(self.vm + '/86box.cfg', 'w').write(cfg)
        sock = self.vm + '/a.sock'
        env = dict(os.environ, SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy', QT_QPA_PLATFORM='offscreen')
        self.p = subprocess.Popen([B86, '-R', R86, '-P', self.vm, '--automation', 'unix:' + sock,
                                   '--automation-hold'], stdout=subprocess.DEVNULL,
                                  stderr=subprocess.DEVNULL, env=env)
        for _ in range(200):
            if os.path.exists(sock): break
            time.sleep(0.1)
        self.s = socket.socket(socket.AF_UNIX); self.s.connect(sock)
        self.f = self.s.makefile('rw')
        self.keep = keep

    def q(self, c):
        self.f.write(c + '\n'); self.f.flush()
        return json.loads(self.f.readline())

    def ms(self):
        return self.q('status')['ms']

    def step(self, ms):
        return self.q('step %d' % ms)

    def frame(self):
        r = self.q('screenshot')
        return r.get('png', '')

    def fhash(self):
        return hashlib.md5(self.frame().encode()).hexdigest()

    def save(self, path):
        self.q('screenshot ' + path)

    def key(self, code, up=True):
        self.q('key down 0x%x' % code)
        if up: self.q('key up 0x%x' % code)

    def press(self, *codes, hold=0):
        # a chord: hold the first ones, tap the last
        for c in codes[:-1]:
            self.q('key down 0x%x' % c)
            if hold: self.step(hold)
        self.q('key down 0x%x' % codes[-1])
        if hold: self.step(hold)
        self.q('key up 0x%x' % codes[-1])
        for c in reversed(codes[:-1]):
            if hold: self.step(hold)
            self.q('key up 0x%x' % c)

    def type(self, text, gap=60):
        for ch in text:
            sh = False
            if ch in SHIFTED: ch = SHIFTED[ch]; sh = True
            elif ch.isalpha() and ch.isupper(): ch = ch.lower(); sh = True
            if sh: self.q('key down 0x2a')
            self.key(SCAN[ch])
            if sh: self.q('key up 0x2a')
            if gap: self.step(gap)

    def settle(self, quiet=600, tick=20, limit=600000, ignore=None):
        """Step until the screen stays the same for `quiet` ms. Returns the
        emulated time of the last change. `ignore(png_b64)` may map a frame to
        a key that leaves out a blinking caret or a clock."""
        t0 = self.ms(); last = t0; prev = None
        while True:
            self.step(tick)
            fr = self.frame()
            if not fr: continue
            k = ignore(fr) if ignore else fr
            now = self.ms()
            if k != prev:
                prev = k; last = now
            elif now - last >= quiet:
                return last
            if now - t0 > limit:
                return None

    def close(self):
        try: self.q('quit')
        except Exception: pass
        try: self.p.wait(5)
        except Exception: self.p.kill()
        if not self.keep: shutil.rmtree(self.vm, ignore_errors=True)


def png_rgb(b64):
    from PIL import Image
    return Image.open(io.BytesIO(base64.b64decode(b64))).convert('RGB')


def crop_key(top=0, bottom=None):
    """A frame key that leaves out rows above `top` (a clock in a menu bar)."""
    def k(b64):
        im = png_rgb(b64)
        w, h = im.size
        return hashlib.md5(im.crop((0, top, w, bottom or h)).tobytes()).hexdigest()
    return k


def latency(b, action, quiet=2000, tick=4, limit=180000, key=None):
    """Do `action(b)` and time the screen's answer in emulated ms:
    (first change, done). Done is the first moment the screen shows what it
    shows once it has been still for `quiet` ms. A key that changes nothing
    gives (None, None) after `limit` ms."""
    key = key or (lambda x: x)
    base = key(b.frame()); t0 = b.ms()
    action(b)
    seq = []; prev = base; tq = t0; first = None
    while True:
        b.step(tick)
        k = key(b.frame()); now = b.ms()
        if k != prev:
            if first is None: first = now - t0
            seq.append((now - t0, k)); prev = k; tq = now; tick = 4
        elif first is not None and now - tq >= quiet:
            final = seq[-1][1]
            for t, h in seq:
                if h == final: return first, t
        elif now - t0 > limit:
            return first, None
        elif now - tq > 60:
            tick = 20
