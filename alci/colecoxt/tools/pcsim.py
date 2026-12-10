"""A small IBM PC around the PC build of a game (GAME.CXT), to test the
PC side of the runtime (pc.asm) before real machines and emulators:
the loader's job done in Python, the 60 Hz timer and the keyboard as
real interrupts through the vector table, INT 10h mode sets, the PIT,
the speaker, the CGA/EGA/VGA registers. Every frame drawn is compared
with the exact TMS9918 picture of the VRAM at that moment; at the end
Esc must bring the machine back to the loader as it was.

usage: pcsim.py GAME.CXT CART.COL [--bios OS7.ROM] [--mode 0-4]
                [--frames N] [--keys F:SC,...] [--png OUT.PNG]
"""
import argparse
import os
import struct
import sys

from unicorn import Uc, UC_ARCH_X86, UC_MODE_16, UC_HOOK_CODE, UC_HOOK_INSN, UC_HOOK_INTR
from unicorn import UC_HOOK_MEM_READ, UC_HOOK_MEM_WRITE, UC_MEM_WRITE
from unicorn.x86_const import (UC_X86_INS_IN, UC_X86_INS_OUT, UC_X86_REG_AX, UC_X86_REG_BX,
                               UC_X86_REG_SP, UC_X86_REG_CS, UC_X86_REG_DS, UC_X86_REG_SS,
                               UC_X86_REG_ES, UC_X86_REG_IP, UC_X86_REG_FLAGS)

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import screens  # noqa: E402

ZSEG, CSEG, TSEG, VSEG, LSEG, BACK = 0x1000, 0x2000, 0x3000, 0x4000, 0x7000, 0x6000
PER_FRAME = 60000            # 8086 instructions between two timer ticks


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('cxt')
    ap.add_argument('cart')
    ap.add_argument('--bios', default=None)
    ap.add_argument('--mode', type=int, default=0)
    ap.add_argument('--frames', type=int, default=300)
    ap.add_argument('--keys', default='', help='frame:scancode list, e.g. 100:39,105:b9')
    ap.add_argument('--png', default=None)
    ap.add_argument('--vbin', default=os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'video', 'VIDEO.BIN'))
    ap.add_argument('--card', default='vga', choices=('cga', 'ega', 'vga'))
    ap.add_argument('--flags', type=int, default=0)
    ap.add_argument('--com', default=None, help='run this DOS loader (COLECOXT.COM) instead of loading in Python')
    ap.add_argument('--menu-key', default='1')
    ap.add_argument('--com-args', default='')
    ap.add_argument('--cxio', default=os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'pc', 'CXIO.BIN'))
    a = ap.parse_args()
    if not a.com:
        sys.exit('pcsim: --com COLECOXT.COM is needed (the drivers are loaded by the loader)')
    if a.com and '-m' not in a.com_args.split():
        a.menu_key = str(a.mode + 1)

    cxt = open(a.cxt, 'rb').read()
    (magic, hsz, flags, code_off, code_len, tab_off, stub_off, p_params, p_start, p_detect,
     scratch, p3d9) = struct.unpack_from('<4sHHIIIIHHHHB', cxt, 0)
    assert magic == b'CXT1'
    render_done = struct.unpack_from('<H', cxt, 34)[0]
    vmap = list(cxt[48 + 16 * a.mode:64 + 16 * a.mode])
    code = cxt[code_off:code_off + code_len]
    uc = Uc(UC_ARCH_X86, UC_MODE_16)
    uc.mem_map(0, 0x100000)
    global CSEG, TSEG
    if a.com:
        CSEG, TSEG = 0x3000, 0x2000                 # the order COLECOXT.COM allocates in
    files = {'G.CXT': a.cxt, 'C.COL': a.cart, 'VIDEO.BIN': a.vbin, 'CXIO.BIN': a.cxio}
    if a.bios:
        files['B.ROM'] = a.bios
    if not a.com:
        # the loader's job
        uc.mem_write(CSEG << 4, code)
        uc.mem_write(TSEG << 4, cxt[tab_off:tab_off + 0x10000])
        if flags & 1:
            bios = open(a.bios, 'rb').read()
        else:
            bios = cxt[stub_off:stub_off + 0x2000]
        uc.mem_write(ZSEG << 4, bios)
        uc.mem_write((ZSEG << 4) + 0x8000, open(a.cart, 'rb').read())
        vbin = open(a.vbin, 'rb').read()
        uc.mem_write(VSEG << 4, vbin)
        uc.mem_write((VSEG << 4) + 8, bytes(vmap))
        uc.mem_write((CSEG << 4) + p_params, struct.pack('<HHHBBBB', ZSEG, TSEG, VSEG, a.mode, a.flags, p3d9, 0))
    # a BIOS: every vector on an EOI and IRET at F000:0000
    uc.mem_write(0xF0000, b'\x50\xB0\x20\xE6\x20\x58\xCF')   # push ax, EOI, pop ax, iret
    for v in range(256):
        uc.mem_write(4 * v, struct.pack('<HH', 0, 0xF000))
    uc.mem_write(BACK << 4, b'\xF4')               # the loader, after pc_start: HLT
    sp = 0xFFF0
    if a.com:
        psp = LSEG
        tail = ('G.CXT C.COL' + (' -b B.ROM' if a.bios else '') + ' ' + a.com_args).rstrip()
        uc.mem_write((psp << 4) + 0x80, bytes([len(tail)]) + tail.encode() + b'\r')
        uc.mem_write((psp << 4) + 0x100, open(a.com, 'rb').read())
        uc.mem_write((psp << 4) + 0xFFFE, b'\0\0')
        for r, v in ((UC_X86_REG_SS, psp), (UC_X86_REG_SP, 0xFFFE), (UC_X86_REG_DS, psp),
                     (UC_X86_REG_ES, psp), (UC_X86_REG_CS, psp), (UC_X86_REG_IP, 0x100)):
            uc.reg_write(r, v)
    else:
        # far call pc_start from the loader's stack
        uc.mem_write((LSEG << 4) + sp - 4, struct.pack('<HH', 0, BACK))
        for r, v in ((UC_X86_REG_SS, LSEG), (UC_X86_REG_SP, sp - 4), (UC_X86_REG_DS, LSEG),
                     (UC_X86_REG_ES, LSEG), (UC_X86_REG_CS, CSEG), (UC_X86_REG_IP, p_start)):
            uc.reg_write(r, v)
    dos = {'next': 0x1000, 'fds': {}, 'out': '', 'exit': None}

    pc = {'mode_set': [], 'pit': {}, 'pit_ctl': [], 'p61': 0, 'isr': 0, 'kbd': 0, 'snd': [],
          'crtc': {}, 'p3d8': None, 'p3d9': None, 'dac': [], 'eoi': 0, 'tandy': []}
    ega = screens.EgaCard()

    def hook_in(u, port, size, d):
        if port == 0x60:
            return pc['kbd']
        if port == 0x61:
            return pc['p61']
        if port == 0x40:
            return 0x5A
        return 0xFF

    def hook_out(u, port, size, v, d):
        v &= 0xFF if size == 1 else 0xFFFF
        if port == 0x20 and v == 0x20:
            pc['eoi'] += 1
            for b in range(8):                 # clears the highest priority in service
                if pc['isr'] & (1 << b):
                    pc['isr'] &= ~(1 << b)
                    break
        elif port == 0x43:
            pc['pit_ctl'].append(v)
            pc['cur'] = v >> 6
            pc['pit'][pc['cur']] = []
        elif 0x40 <= port <= 0x42:
            pc['pit'].setdefault(port - 0x40, []).append(v)
            if port == 0x42 and len(pc['pit'][2]) == 2:
                pc['snd'].append(('div', pc['pit'][2][0] | pc['pit'][2][1] << 8))
        elif port == 0x61:
            if (v & 3) != (pc['p61'] & 3):
                pc['snd'].append(('spk', v & 3))
            pc['p61'] = v
        elif port in (0x3C4, 0x3C5, 0x3CE, 0x3CF):
            ega.port(port, v, size)
        elif port == 0x3D4:
            pc['crtc_i'] = v
        elif port == 0x3D5:
            pc['crtc'][pc.get('crtc_i')] = v
        elif port == 0x3D8:
            pc['p3d8'] = v
        elif port == 0x3D9:
            pc['p3d9'] = v
        elif port == 0x3C9:
            pc['dac'].append(v)
        elif port == 0xC0:
            pc['tandy'].append(v)

    uc.hook_add(UC_HOOK_INSN, hook_in, None, 1, 0, UC_X86_INS_IN)
    uc.hook_add(UC_HOOK_INSN, hook_out, None, 1, 0, UC_X86_INS_OUT)

    def hook_intr(u, intno, d):
        ax = u.reg_read(UC_X86_REG_AX)
        if intno == 0x10:
            ah = ax >> 8
            if ah == 0:
                pc['mode_set'].append(ax & 0x7F)
                if ax & 0x7F in (4, 6):
                    u.mem_write(0xB8000, bytes(0x4000))
                elif ax & 0x7F == 0x13:
                    u.mem_write(0xA0000, bytes(64000))
                elif ax & 0x7F == 3:
                    u.mem_write(0xB8000, b'\x20\x07' * 2000)
            elif ax == 0x1A00:
                if a.card == 'vga':
                    u.reg_write(UC_X86_REG_AX, 0x1A)
                    u.reg_write(UC_X86_REG_BX, 0x08)
            elif ah == 0x12:
                if a.card in ('ega', 'vga'):
                    u.reg_write(UC_X86_REG_BX, 0x0003)
            return
        if intno == 0x21 and a.com:
            dos21(u, ax)
            return
        st['err'] = 'unexpected INT %02xh' % intno
        u.emu_stop()
    from unicorn.x86_const import UC_X86_REG_CX, UC_X86_REG_DX

    def setcf(u, c):
        f = u.reg_read(UC_X86_REG_FLAGS)
        u.reg_write(UC_X86_REG_FLAGS, (f | 1) if c else (f & ~1))

    def dos21(u, ax):
        ah = ax >> 8
        ds, dx = u.reg_read(UC_X86_REG_DS), u.reg_read(UC_X86_REG_DX)
        bx, cx = u.reg_read(UC_X86_REG_BX), u.reg_read(UC_X86_REG_CX)
        if ah == 0x4A:
            setcf(u, 0)
        elif ah == 0x48:
            u.reg_write(UC_X86_REG_AX, dos['next'])
            dos['allocs'] = dos.get('allocs', []) + [dos['next']]
            dos['next'] += 0x1000
            setcf(u, 0)
        elif ah == 0x3D:
            name = bytes(u.mem_read((ds << 4) + dx, 64)).split(b'\0')[0].decode()
            if name.upper() not in files:
                u.reg_write(UC_X86_REG_AX, 2)
                setcf(u, 1)
                return
            h = 5 + len(dos['fds'])
            dos['fds'][h] = [open(files[name.upper()], 'rb').read(), 0]
            u.reg_write(UC_X86_REG_AX, h)
            setcf(u, 0)
        elif ah == 0x3F:
            f = dos['fds'][bx]
            d = f[0][f[1]:f[1] + cx]
            f[1] += len(d)
            u.mem_write(((ds << 4) + dx) & 0xFFFFF, d)
            u.reg_write(UC_X86_REG_AX, len(d))
            setcf(u, 0)
        elif ah == 0x42:
            f = dos['fds'][bx]
            off = (cx << 16) | dx
            f[1] = off if (ax & 0xFF) == 0 else (f[1] + off if (ax & 0xFF) == 1 else len(f[0]) + off)
            u.reg_write(UC_X86_REG_AX, f[1] & 0xFFFF)
            u.reg_write(UC_X86_REG_DX, f[1] >> 16)
            setcf(u, 0)
        elif ah == 0x3E:
            dos['fds'].pop(bx, None)
            setcf(u, 0)
        elif ah == 0x09:
            m = bytes(u.mem_read((ds << 4) + dx, 512)).split(b'$')[0]
            dos['out'] += m.decode('latin-1')
        elif ah == 0x02:
            dos['out'] += chr(dx & 0xFF)
        elif ah == 0x01:
            dos['out'] += a.menu_key
            u.reg_write(UC_X86_REG_AX, (ax & 0xFF00) | ord(a.menu_key))
        elif ah == 0x4C:
            dos['exit'] = ax & 0xFF
            u.emu_stop()
        else:
            st['err'] = 'unexpected INT 21h AH=%02xh' % ah
            u.emu_stop()
    uc.hook_add(UC_HOOK_INTR, hook_intr)

    if a.mode == 3:
        def hook_mem(u, acc, addr, size, value, d):
            for k in range(size):
                if acc == UC_MEM_WRITE:
                    ega.write(addr - 0xA0000 + k, (value >> (8 * k)) & 0xFF)
                else:
                    ega.read(addr - 0xA0000 + k)
        uc.hook_add(UC_HOOK_MEM_WRITE | UC_HOOK_MEM_READ, hook_mem, None, 0xA0000, 0xAFFFF)

    st = {'err': None, 'frames': 0, 'drawn': 0, 'checked': 0}

    def hook_done(u, addr, size, d):
        if u.mem_read((VSEG << 4) + 0x28, 1)[0]:
            u.mem_write((VSEG << 4) + 0x28, b'\x00')
            st['drawn'] += 1
            check_screen()
            if st['err']:
                u.emu_stop()

    def check_screen():
        z = ZSEG << 4
        vram = bytes(uc.mem_read(z + 0x2000, 0x4000))
        regs = list(uc.mem_read(z + scratch + 0x28, 8))
        import tms_oracle
        tms_oracle.NO_LIMIT = bool(uc.mem_read((VSEG << 4) + 5, 1)[0] & 4)   # the engine's option
        want = screens.expected(a.mode, vram, regs, vmap)
        if a.mode == 3:
            got = ega.dump()
        else:
            base, n = screens.REGION[a.mode]
            got = bytes(uc.mem_read(base, n))
        bad = [i for i in range(len(want)) if want[i] is not None and want[i] != got[i]]
        st['checked'] += 1
        st['last'] = got
        if bad and os.environ.get('PCSIM_DUMP') and not os.path.exists(os.environ['PCSIM_DUMP']):
            open(os.environ['PCSIM_DUMP'], 'wb').write(vram + bytes(regs) + bytes(got))
        if bad and os.environ.get('PCSIM_GO'):
            print('frame %d: %d bytes differ, first %04x want %02x got %02x' % (st['frames'], len(bad), bad[0], want[bad[0]], got[bad[0]]))
            return
        if bad:
            st['err'] = 'frame %d: screen differs in %d bytes, first at %04x' % (st['frames'], len(bad), bad[0])

    uc.hook_add(UC_HOOK_CODE, lambda u, ad, sz, d: u.emu_stop(), None, BACK << 4, BACK << 4)
    lin_done = (CSEG << 4) + render_done
    uc.hook_add(UC_HOOK_CODE, hook_done, None, lin_done, lin_done)
    keys = {}
    for kv in filter(None, a.keys.split(',')):
        f, sc = kv.split(':')
        keys.setdefault(int(f), []).append(int(sc, 16))
    keys.setdefault(a.frames, []).append(0x01)       # Esc at the end

    def after_mov_ss():
        # the 8086 takes no interrupt between MOV SS and the next instruction:
        # if MOV SP comes next, let it run first
        cs_, ip_ = uc.reg_read(UC_X86_REG_CS), uc.reg_read(UC_X86_REG_IP)
        b = bytes(uc.mem_read((cs_ << 4) + ip_, 3))
        if b[0] == 0x2E:
            b = b[1:]
        if b[0] == 0xBC or (b[0] == 0x8B and (b[1] & 0x38) == 0x20):
            uc.emu_start((cs_ << 4) + ip_, 0xFFFFF, count=1)

    def deliver(irq):
        after_mov_ss()
        vec = 8 + irq
        ip, cs = struct.unpack('<HH', bytes(uc.mem_read(4 * vec, 4)))
        ss, sp_ = uc.reg_read(UC_X86_REG_SS), uc.reg_read(UC_X86_REG_SP)
        fl = uc.reg_read(UC_X86_REG_FLAGS)
        frame = struct.pack('<HHH', uc.reg_read(UC_X86_REG_IP), uc.reg_read(UC_X86_REG_CS), fl & 0xFFFF)
        sp_ = (sp_ - 6) & 0xFFFF
        uc.mem_write((ss << 4) + sp_, frame)
        uc.reg_write(UC_X86_REG_SP, sp_)
        uc.reg_write(UC_X86_REG_FLAGS, fl & ~0x300)
        uc.reg_write(UC_X86_REG_CS, cs)
        uc.reg_write(UC_X86_REG_IP, ip)
        pc['isr'] |= 1 << irq

    pending_kbd = []
    n_since = 0
    timer_due = False
    total = 0
    while st['err'] is None:
        cs, ip = uc.reg_read(UC_X86_REG_CS), uc.reg_read(UC_X86_REG_IP)
        lin = (cs << 4) + ip
        if lin == BACK << 4 or dos['exit'] is not None:
            break                                    # back in the loader
        if uc.mem_read(lin, 1)[0] == 0xF4:           # HLT: idle until the next interrupt
            uc.reg_write(UC_X86_REG_IP, ip + 1)
            n_since = PER_FRAME
            timer_due = True
        else:
            try:
                uc.emu_start(lin, 0xFFFFF, count=2000)
            except Exception as e:                   # noqa: BLE001
                st['err'] = 'emulation stopped: %s at %04x:%04x' % (e, uc.reg_read(UC_X86_REG_CS), uc.reg_read(UC_X86_REG_IP))
                break
            n_since += 2000
            total += 2000
            if total > (a.frames + 50) * PER_FRAME * 4:
                st['err'] = 'no progress: %04x:%04x, IF=%d, in service %x' % (
                    uc.reg_read(UC_X86_REG_CS), uc.reg_read(UC_X86_REG_IP),
                    bool(uc.reg_read(UC_X86_REG_FLAGS) & 0x200), pc['isr'])
                break
            if n_since >= PER_FRAME:
                timer_due = True
        fl = uc.reg_read(UC_X86_REG_FLAGS)
        if not fl & 0x200:
            continue
        if os.environ.get('PCSIM_NOT_VIDEO') and uc.reg_read(UC_X86_REG_CS) == VSEG:
            continue
        lim = os.environ.get('PCSIM_ONLY_BELOW')
        if lim and not (uc.reg_read(UC_X86_REG_CS) == CSEG and uc.reg_read(UC_X86_REG_IP) < int(lim, 16)):
            continue
        if timer_due and not pc['isr'] & 1:
            timer_due = False
            n_since = 0
            st['frames'] += 1
            qh = struct.unpack('<H', bytes(uc.mem_read((CSEG << 4) + p_params + 14, 2)))[0]
            if qh != st.get('qh', 0):
                st['sndq'] = st.get('sndq', 0) + ((qh - st.get('qh', 0)) & 63)
                st['qh'] = qh
            for sc in keys.pop(st['frames'], []):
                pending_kbd.append(sc)
            deliver(0)
            continue
        if pending_kbd and not pc['isr'] & 3:
            pc['kbd'] = pending_kbd.pop(0)
            deliver(1)
            if os.environ.get('PCSIM_PADS'):
                o = int(os.environ['PCSIM_PADS'], 16)
                pc['pads'] = pc.get('pads', []) + [(pc['kbd'],)]
                pc['pad_at'] = o
        if 'pad_at' in pc and pc['pads'] and len(pc['pads'][-1]) == 1 and not pc['isr'] & 2:
            v = bytes(uc.mem_read((CSEG << 4) + pc['pad_at'], 2))
            pc['pads'][-1] = (pc['pads'][-1][0], '%02x/%02x' % (v[0], v[1]))
    # the machine as the loader left it
    ivt8 = struct.unpack('<HH', bytes(uc.mem_read(0x20, 4)))
    ivt9 = struct.unpack('<HH', bytes(uc.mem_read(0x24, 4)))
    ok_back = (st['err'] is None and ivt8 == (0, 0xF000) and ivt9 == (0, 0xF000)
               and pc['mode_set'][-1:] == [3] and pc['pit'].get(0) == [0, 0] and not pc['p61'] & 3
               and (dos['exit'] == 0 if a.com else
                    uc.reg_read(UC_X86_REG_SS) == LSEG and uc.reg_read(UC_X86_REG_SP) == sp))
    if 'pads' in pc:
        print('  after each key (scan code, joystick/keypad bytes): %s' % pc['pads'])
    if a.com:
        print('DOS output: %r' % dos['out'][-300:])
        if os.environ.get('PCSIM_DEBUG'):
            print('  allocations %s, open files %s' % ([hex(x) for x in dos.get('allocs', [])], list(dos['fds'])))
    print('%s mode %d: %d frames, %d drawn, %d screens checked%s; modes set %s; sound events %d (Tandy %d); '
          'back in the loader %s' % (os.path.basename(a.cxt), a.mode, st['frames'], st['drawn'], st['checked'],
                                     '' if st['err'] is None else ' STOPPED: ' + st['err'],
                                     pc['mode_set'], len(pc['snd']), len(pc['tandy']), 'cleanly' if ok_back else 'NOT cleanly'))
    if a.mode == 0:
        print('  port 3D9h = %s' % (None if pc['p3d9'] is None else '%02xh' % pc['p3d9']))
    if a.mode == 2:
        print('  CRTC %s, 3D8h = %s' % (pc['crtc'], pc['p3d8']))
    print('  sound chip bytes queued by the game: %d; queue now: %s' % (st.get('sndq', 0),
          bytes(uc.mem_read((CSEG << 4) + p_params + 16, 64)).hex()))
    if pc['snd']:
        print('  first sound events: %s' % pc['snd'][:8])
    if a.png and 'last' in st:
        screens.to_png(a.mode, st['last'], vmap, a.png)
    return 0 if ok_back else 1


if __name__ == '__main__':
    sys.exit(main())
