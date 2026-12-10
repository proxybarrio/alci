"""Run translated 8086 code in Unicorn and compare it with the Z80 reference.

Checks:
  1. register by register (A BC DE HL SP PC) at the start of every Z80
     instruction, for as long as the two runs are in step (until the
     first NMI is taken at a different point)
  2. RAM and VRAM at every NMI, against the reference run
NMIs are raised after the same number of Z80 instructions as in the
reference (counted from the previous one) and taken at the next poll
point, exactly as on the real machine with the translated code.
"""

import argparse
import hashlib
import os
import struct
import sys

from unicorn import Uc, UC_ARCH_X86, UC_MODE_16, UC_HOOK_CODE, UC_HOOK_INSN, UC_HOOK_INTR
from unicorn.x86_const import (UC_X86_INS_IN, UC_X86_INS_OUT, UC_X86_REG_AX, UC_X86_REG_BX,
                               UC_X86_REG_CX, UC_X86_REG_DX, UC_X86_REG_SP, UC_X86_REG_SI, UC_X86_REG_BP,
                               UC_X86_REG_CS, UC_X86_REG_DS, UC_X86_REG_SS, UC_X86_REG_ES,
                               UC_X86_REG_IP)

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from coleco_ref import Coleco  # noqa: E402

ZSEG, CSEG, TSEG = 0x1000, 0x2000, 0x3000
ZBASE, CBASE = ZSEG << 4, CSEG << 4


def read_map(path):
    syms = {}
    in_syms = False
    for line in open(path):
        if line.startswith('Real'):
            in_syms = True
            continue
        p = line.split()
        if in_syms and len(p) == 3:
            syms[p[2]] = int(p[0], 16)
    return syms


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('rom')
    ap.add_argument('run')
    ap.add_argument('--frames', type=int, default=3600)
    ap.add_argument('--seed', type=int, default=1)
    a = ap.parse_args()
    b = os.path.join(a.run, 'build')
    syms = read_map(os.path.join(b, 'game.map'))
    code = open(os.path.join(b, 'game.bin'), 'rb').read()
    rom = open(a.rom, 'rb').read()
    z_at = {}
    for n, off in syms.items():          # instructions with no 8086 code share an offset
        if n.startswith('z_'):
            z_at.setdefault(off, []).append(int(n[2:], 16))
    for v in z_at.values():
        v.sort()
    take_nmi = syms['rt_take_nmi']
    pending = syms['rt_nmi_pending']

    ref_nmi = [l.split() for l in open(os.path.join(a.run, 'nmi.txt'))]
    ref_counts = [int(x[0]) for x in ref_nmi]
    regs = open(os.path.join(a.run, 'regs.bin'), 'rb').read()
    nregs = len(regs) // 16

    uc = Uc(UC_ARCH_X86, UC_MODE_16)
    uc.mem_map(0, 0x40000)
    uc.mem_write(CBASE, code)
    uc.mem_write(ZBASE + 0x8000, rom)
    for r, v in ((UC_X86_REG_CS, CSEG), (UC_X86_REG_DS, ZSEG), (UC_X86_REG_SS, ZSEG),
                 (UC_X86_REG_ES, TSEG), (UC_X86_REG_SP, 0xFFF0)):
        uc.reg_write(r, v)

    dev = Coleco(rom, a.seed)
    st = {'count': 0, 'frame': 0, 'nmi': 0, 'next_nmi': ref_counts[0] if ref_counts else None,
          'lockstep': True, 'reg_ok': 0, 'reg_bad': None, 'hash_ok': 0, 'hash_bad': [],
          'last_z': None, 'error': None, 'n86': 0}

    import collections
    hist = collections.deque(maxlen=40)

    def hook_in(uc, port, size, user):
        return dev.port_in(port)

    def hook_out(uc, port, size, value, user):
        dev.port_out(port, value)

    def hook_code(uc, addr, size, user):
        st['n86'] += 1
        off = addr - CBASE
        zs = z_at.get(off)
        for z in zs or ():
            n = st['count']
            if st['lockstep'] and 0 < n <= nregs:
                af, bc, de, hl, ix, iy, sp, pc = struct.unpack_from('<8H', regs, (n - 1) * 16)
                ax = uc.reg_read(UC_X86_REG_AX)
                got = ((ax & 0xFF), uc.reg_read(UC_X86_REG_CX), uc.reg_read(UC_X86_REG_DX),
                       uc.reg_read(UC_X86_REG_BX), uc.reg_read(UC_X86_REG_SP), z)
                want = (af >> 8, bc, de, hl, sp, pc)
                if got == want:
                    st['reg_ok'] += 1
                elif st['reg_bad'] is None:
                    st['reg_bad'] = (n, ['%04x' % v for v in want], ['%04x' % v for v in got])
                    st['lockstep'] = False
            st['count'] = n + 1
            st['last_z'] = z
            hist.append((z, uc.reg_read(UC_X86_REG_SP)))
            if st['next_nmi'] is not None and st['count'] >= st['next_nmi'] and dev.vreg[1] & 0x20:
                uc.mem_write(CBASE + pending, b'\x01')
                st['next_nmi'] = None
        if off == take_nmi:
            k = st['nmi']
            ram = bytes(uc.mem_read(ZBASE + 0x7000, 0x400))
            hr = hashlib.sha1(ram).hexdigest()[:16]
            hv = hashlib.sha1(bytes(dev.vram)).hexdigest()[:16]
            if k < len(ref_nmi):
                if (hr, hv) == (ref_nmi[k][1], ref_nmi[k][2]):
                    st['hash_ok'] += 1
                else:
                    st['hash_bad'].append(k)
            if st['count'] != ref_counts[k] if k < len(ref_counts) else False:
                st['lockstep'] = False
            # schedule the next NMI the same distance after this one
            if k + 1 < len(ref_counts):
                st['next_nmi'] = st['count'] + (ref_counts[k + 1] - ref_counts[k])
            dev.vstatus |= 0x80
            st['nmi'] = k + 1
            if k + 1 < len(ref_joy):
                dev.joy = ref_joy[k + 1]
            if st['nmi'] >= a.frames:
                uc.emu_stop()

    def hook_intr(uc, intno, user):
        sp = uc.reg_read(UC_X86_REG_SP)
        st['error'] = 'int %d at Z80 %04x (SI=%04x BP=%04x SP=%04x stack=%s)' % (
            intno, st['last_z'] or 0, uc.reg_read(UC_X86_REG_SI), uc.reg_read(UC_X86_REG_BP), sp,
            bytes(uc.mem_read(ZBASE + ((sp - 8) & 0xFFFF), 16)).hex())
        uc.emu_stop()

    uc.hook_add(UC_HOOK_INSN, hook_in, None, 1, 0, UC_X86_INS_IN)
    uc.hook_add(UC_HOOK_INSN, hook_out, None, 1, 0, UC_X86_INS_OUT)
    uc.hook_add(UC_HOOK_CODE, hook_code, None, CBASE, CBASE + len(code))
    uc.hook_add(UC_HOOK_INTR, hook_intr)

    # joystick: the value the reference had during each frame
    ref_joy = [int(x[3]) for x in ref_nmi]
    dev.joy = ref_joy[0] if ref_joy else 0x7F

    try:
        uc.emu_start(CBASE, CBASE + len(code) + 0x10000, count=400_000_000)
    except Exception as e:  # noqa: BLE001
        st['error'] = 'unicorn: %s at Z80 %04x' % (e, st['last_z'] or 0)

    total = min(st['nmi'], len(ref_nmi))
    print('Z80 instructions run: %d | 8086 instructions: %d (%.2f per Z80 instruction)' % (
        st['count'], st['n86'], st['n86'] / max(1, st['count'])))
    print('register check: %d instructions identical' % st['reg_ok'],
          '| first difference: %s' % (st['reg_bad'],) if st['reg_bad'] else '| no difference')
    print('RAM+VRAM at NMI: %d of %d identical' % (st['hash_ok'], total),
          '| first different NMI: %s' % (st['hash_bad'][0] if st['hash_bad'] else '-'))
    if st['error']:
        print('STOPPED:', st['error'])
        print('last Z80 instructions (addr SP):', ' '.join('%04x/%04x' % h for h in hist))
    with open(os.path.join(b, 'vram_end.bin'), 'wb') as f:
        f.write(bytes(dev.vram) + bytes(dev.vreg))
    return 0 if (not st['error'] and not st['hash_bad'] and not st['reg_bad']) else 1


if __name__ == '__main__':
    sys.exit(main())
