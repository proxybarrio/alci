"""Lock-step co-simulation: translated 8086 code (Unicorn) against the
reference Z80, instruction by instruction, for a whole session of play.

Both sides take the NMI under the same rule as the translated code:
the frame flag is raised every 59659 Z80 T-states (reference clock) and
the NMI is accepted at the next poll point or HALT. With the same rule
on both sides, the two runs must match exactly:
  - before every Z80 instruction: A BC DE HL SP PC, plus every flag the
    analysis says is read exactly later (S Z C, and H P where needed)
  - at every frame: the 1 KB of RAM and the 16 KB of VRAM
The first difference stops the run and is reported with context.
"""

import argparse
import collections
import os
import struct
import sys

from unicorn import Uc, UC_ARCH_X86, UC_MODE_16, UC_HOOK_CODE, UC_HOOK_INSN, UC_HOOK_INTR
from unicorn.x86_const import (UC_X86_INS_IN, UC_X86_INS_OUT, UC_X86_REG_AX, UC_X86_REG_BX,
                               UC_X86_REG_CX, UC_X86_REG_DX, UC_X86_REG_SP, UC_X86_REG_SI,
                               UC_X86_REG_CS, UC_X86_REG_DS, UC_X86_REG_SS, UC_X86_REG_ES,
                               UC_X86_REG_FLAGS, UC_X86_REG_DI)

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import screens
from coleco_ref import Coleco, TICKS_PER_FRAME, TICK_WRAP  # noqa: E402

ZSEG, CSEG, TSEG, VSEG = 0x1000, 0x2000, 0x3000, 0x4000
ZBASE, CBASE = ZSEG << 4, CSEG << 4
FBIT = {'S': 0x80, 'Z': 0x40, 'H': 0x10, 'P': 0x04, 'C': 0x01}


class Stop(Exception):
    pass


def read_map(path):
    syms, on = {}, False
    for line in open(path):
        if line.startswith('Real'):
            on = True
            continue
        p = line.split()
        if on and len(p) == 3:
            syms[p[2]] = int(p[0], 16)
    return syms


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('rom')
    ap.add_argument('run')
    ap.add_argument('--frames', type=int, default=3600)
    ap.add_argument('--seed', type=int, default=1)
    ap.add_argument('--check-stack', action='store_true')
    ap.add_argument('--bios', default=None)
    ap.add_argument('--keypad', action='store_true')
    ap.add_argument('--profile', action='store_true', help='8086 code bytes run for each Z80 address (from frame PROFFROM)')
    ap.add_argument('--watch', type=lambda v: int(v, 16), default=None)
    ap.add_argument('--video', type=int, default=-1,
                    help='load the video engine in this display mode (0 CGA4, 1 mono, 2 160x100, 4 VGA) and check every frame drawn')
    ap.add_argument('--vbin', default=os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'video', 'VIDEO.BIN'))
    ap.add_argument('--png', default=None, help='save the last frame drawn as PNG here')
    ap.add_argument('--vskip', type=int, default=0, help='video options byte: bits 0-1 frames skipped between two drawn, bit 2 no limit of 4 sprites a line')
    ap.add_argument('--vpal', default=None, help='CGA 320x200 palette chosen by cga_palette.py (JSON)')
    a = ap.parse_args()
    prof_from = int(os.environ.get('PROFFROM', '0'))
    b = os.path.join(a.run, 'build')
    syms = read_map(os.path.join(b, 'game.map'))
    code = open(os.path.join(b, 'game.bin'), 'rb').read()
    rom = open(a.rom, 'rb').read()
    z_at = collections.defaultdict(list)
    for n, off in syms.items():
        if n.startswith('z_'):
            z_at[off].append(int(n[2:], 16))
    for v in z_at.values():
        v.sort()
    polls, pushaf, keepf, idiom, fill, vwb = set(), set(), set(), {}, {}, {}
    ram_base = 0x7000
    scratch = 0x7E00
    for line in open(os.path.join(b, 'game.asm')):
        if line.startswith('z80_scratch equ'):
            scratch = int(line.split()[2], 16)
            break
    pkind = {}
    # routines written by hand (hand.pl): the reference catches up at the
    # next label of the translation the 8086 reaches
    hand = set()
    if os.path.exists(os.path.join(b, 'hand.pl')):
        for line in open(os.path.join(b, 'hand.pl')):
            if line.startswith('hand('):
                hand.add(int(line[5:].split(')')[0], 0))
    for line in open(os.path.join(b, 'game.pl')):
        if line.startswith('poll('):
            polls.add(int(line[5:line.index(')')]))
        elif line.startswith('insn(') and line.endswith(',push(af)).\n'):
            pushaf.add(int(line[5:line.index(',')]))
        elif line.startswith('p_kind('):
            x, ks = line[7:].split(',', 1)
            pkind[int(x)] = ks.strip().rstrip(').\n').strip('[]')
        elif line.startswith('block_idiom('):
            f_ = line[12:line.index(')')].split(',')
            idiom[int(f_[0])] = int(f_[2])
        elif line.startswith('fill_idiom('):
            f_ = line[11:line.index(')')].split(',')
            fill[int(f_[0])] = int(f_[1])
        elif line.startswith('vset_idiom('):
            f_ = line[len('vset_idiom('):].rstrip(').\n').split(',')
            vwb[int(f_[0])] = int(f_[1])
        elif line.startswith('vwb_idiom('):
            f_ = line[10:line.index(')')].split(',')
            vwb[int(f_[0])] = int(f_[1])
        elif line.startswith('ram_base('):
            ram_base = int(line[9:line.index(')')])
        elif line.startswith(('fimage(', 'push_raw(')):
            keepf.add(int(line[line.index('(') + 1:line.index(')')]))
    # PUSH AF where the analysis proved F irrelevant stores A twice: the F
    # byte on the stack is a don't-care; copy the reference's byte over it
    cheap_push = pushaf - keepf
    idiom_body = {z for x, e in idiom.items() for z in range(x + 1, e)}
    exact = collections.defaultdict(set)
    for line in open(os.path.join(a.run, 'out', 'live_in_x.csv')):
        x, f = line.split()
        if f in FBIT:
            exact[int(x)].add(f)
    pending_off = None          # set once the scratch address is known
    int_step, ipc_off, iflg_off, pk_off, zsp_off = (syms.get(k, -1) for k in (
        'int_step', 'rt_ipc', 'rt_iflg', 'rt_pk', 'rt_zsp'))

    # the translated program keeps the 1 KB of RAM in one canonical window
    def canon(x):
        return ram_base + ((x - ram_base) & 0x3FF) if 0x6000 <= x < 0x8000 else x

    def canon_sp(x):
        return canon((x - 1) & 0xFFFF) + 1 if 0x6000 < x <= 0x8000 else x
    order = [canon(0x7000 + i) - ram_base for i in range(0x400)]   # reference byte i lives here

    # --- reference side ---------------------------------------------
    bios = open(a.bios, 'rb').read() if a.bios else None
    ref = Coleco(rom, a.seed, bios)
    ref.keypad_script = a.keypad
    rm = ref.m
    rm.pc = 0 if bios else rom[0x0A] | rom[0x0B] << 8
    nmi_vec = 0x0066 if bios else 0x8021
    # --- translated side --------------------------------------------
    dev = Coleco(rom, a.seed)          # only its ports are used
    dev.keypad_script = a.keypad
    uc = Uc(UC_ARCH_X86, UC_MODE_16)
    uc.mem_map(0, 0x50000)
    uc.mem_map(0xA0000, 0x20000)        # video memory
    uc.mem_write(CBASE, code)
    uc.mem_write(TSEG << 4, open(os.path.join(b, 'table.bin'), 'rb').read())   # as the loader does
    uc.mem_write(ZBASE + 0x8000, rom)
    resume_at, render_done = syms['rt_resume'], syms['rt_render_done']
    hw0 = syms['rt_halt_wait']
    hw1 = min(v for k, v in syms.items() if v > hw0 and not k.startswith('rt_halt_wait'))
    if a.video >= 0:
        vbin = open(a.vbin, 'rb').read()
        uc.mem_write(VSEG << 4, vbin)
        vmap = screens.default_map(a.video)
        cga4 = screens.CGA4_DEFAULT
        if a.vpal and a.video == 0:
            import json
            pj = json.load(open(a.vpal))
            vmap, cga4 = pj['map'], pj['cga4']
        import tms_oracle
        tms_oracle.NO_LIMIT = bool(a.vskip & 4)
        uc.mem_write((VSEG << 4) + 4, bytes([a.video, a.vskip]) + struct.pack('<H', scratch) + bytes(vmap))
        uc.mem_write(CBASE + syms['rt_video'], struct.pack('<HH', 0, VSEG))
        uc.mem_write((VSEG << 4) + 0x18, struct.pack('<HH', syms['rt_render_back'], CSEG))
    else:
        vmap = None
    uc.mem_write(ZBASE, bytes(ref.mem[0:0x2000]))   # same BIOS stub bytes as the reference
    for r, v in ((UC_X86_REG_CS, CSEG), (UC_X86_REG_DS, ZSEG), (UC_X86_REG_SS, ZSEG),
                 (UC_X86_REG_ES, TSEG), (UC_X86_REG_SP, 0xFFF0)):
        uc.reg_write(r, v)

    st = {'side': 0, 'idle': 0, 'idle_mark': 0, 'el': 0, 'zt': 0, 'bus': 0, 'bus_frame': [], 'bus_mark': 0, 'n': 0, 'frame': 0, 't0': 0, 'pending': False, 'n86': 0, 'err': None,
          'frames_ok': 0, 'interp': 0}
    hist = collections.deque(maxlen=24)
    last_visit = {}
    loop_heads = set()
    for line in open(os.path.join(a.run, 'facts', 'flow.facts')):
        x, y = map(int, line.split())
        if y <= x:
            loop_heads.add(y)
    prof = {}
    ref.new_input(0)
    dev.joy = ref.joy
    dev.key = ref.key

    def hook_vcode(uc, addr, size, user):
        if os.environ.get('VTRACE'):
            if addr - (VSEG << 4) == 0x9e:
                print('DBG retf SS=%04x SP=%04x CS=%04x stack=%s' % (uc.reg_read(UC_X86_REG_SS), uc.reg_read(UC_X86_REG_SP),
                      uc.reg_read(UC_X86_REG_CS), bytes(uc.mem_read((uc.reg_read(UC_X86_REG_SS) << 4) + uc.reg_read(UC_X86_REG_SP), 8)).hex()))
            vtrace.append((addr - (VSEG << 4), uc.reg_read(UC_X86_REG_SP)))
            del vtrace[:-40]
        st['bus'] += size                # drawing counts as work
        st['vbus'] = st.get('vbus', 0) + size
        if vprof is not None:
            o = addr - (VSEG << 4)
            vprof[o] = vprof.get(o, 0) + size
        if rlog_at is not None and addr - (VSEG << 4) == rlog_at:
            rlog.write('%d %04x %04x\n' % (st['frame'], uc.reg_read(UC_X86_REG_AX), uc.reg_read(UC_X86_REG_DX)))

    vtrace = []
    ega = screens.EgaCard()
    vprof = {} if os.environ.get('VPROF') else None
    # ZLOG=file@hex,hex: DE and HL of the reference at those Z80 addresses
    zlog = open(os.environ['ZLOG'].split('@')[0], 'w') if os.environ.get('ZLOG') else None
    zlog_at = set(int(x, 16) for x in os.environ['ZLOG'].split('@')[1].split(',')) if zlog else set()
    # RLOG=file@hexoffset: each call there (a range of the video engine) with AX and DX
    rlog_at = int(os.environ['RLOG'].split('@')[1], 16) if os.environ.get('RLOG') else None
    rlog = open(os.environ['RLOG'].split('@')[0], 'w') if rlog_at is not None else None

    def check_screen():
        want = screens.expected(a.video, ref.vram, ref.vreg, vmap)
        if a.video == 3:
            got = ega.dump()
        else:
            base, n = screens.REGION[a.video]
            got = bytes(uc.mem_read(base, n))
        bad = [i for i in range(len(want)) if want[i] is not None and want[i] != got[i]]
        st['screens'] = st.get('screens', 0) + 1
        if bad:
            raise Stop('screen differs after drawing frame %d (mode %d): %d bytes, first at offset %04x: want %02x got %02x' % (
                st['frame'], a.video, len(bad), bad[0], want[bad[0]], got[bad[0]]))
        st['last_screen'] = got

    def frame_boundary():
        # end of frame on the reference clock: VDP frame flag on both sides
        ref.vstatus |= 0x80
        vs = uc.mem_read(ZBASE + scratch + 0x1A, 1)[0]
        uc.mem_write(ZBASE + scratch + 0x1A, bytes([vs | 0x80]))
        ram_r = bytes(rm.memory[0x7000:0x7400])
        tcopy = bytes(uc.mem_read(ZBASE + ram_base, 0x400))
        ram_t = bytes(tcopy[order[i]] for i in range(0x400))
        # bytes just below SP are free stack: the 8086 runtime's own CALLs
        # and hardware interrupts may write there, the Z80 never reads them
        sp = rm.sp
        if sp > st.get('minsp', 0xFFFF) + 0x200:
            st['minsp'] = sp             # a new stack somewhere else
        st['minsp'] = min(st.get('minsp', 0xFFFF), sp)
        # garbage below SP: the 8086 runtime's CALLs/PUSHF may have written
        # anywhere below the deepest Z80 stack seen so far
        if 0x6000 < sp <= 0x8000:
            rr, tt = bytearray(ram_r), bytearray(ram_t)
            for x in range(max(0x6000, min(sp, st['minsp']) - 64), sp):
                rr[x & 0x3FF] = tt[x & 0x3FF] = 0
            ram_r, ram_t = bytes(rr), bytes(tt)
        # F bytes of PUSH AF still on the stack are approximate images
        if f_slots or cheap_push:
            rr, tt = bytearray(ram_r), bytearray(ram_t)
            for slot in f_slots:
                if 0x6000 <= slot < 0x8000:
                    tt[slot & 0x3FF] = rr[slot & 0x3FF]
            ram_r, ram_t = bytes(rr), bytes(tt)
        if ram_r != ram_t:
            d = next(i for i in range(0x400) if ram_r[i] != ram_t[i])
            raise Stop('RAM differs at frame %d, address %04x (SP %04x): ref %s, 8086 %s' % (
                st['frame'], 0x7000 + d, rm.sp, ram_r[d - 6:d + 6].hex(), ram_t[d - 6:d + 6].hex()))
        # the runtime emulates the VDP: VRAM at DS:2000h, registers in CS
        tv = bytes(uc.mem_read(ZBASE + 0x2000, 0x4000))
        treg = list(uc.mem_read(ZBASE + scratch + 0x28, 8))
        tvaddr = struct.unpack('<H', bytes(uc.mem_read(ZBASE + scratch + 0x10, 2)))[0]
        if bytes(ref.vram) != tv or ref.vreg != treg:
            dv = [i for i in range(0x4000) if ref.vram[i] != tv[i]]
            raise Stop('VRAM/VDP registers differ at frame %d: regs %s vs %s, %d VRAM bytes differ, first %s (ref %s, 8086 %s), vaddr %04x vs %04x' % (
                st['frame'], ref.vreg, treg, len(dv), ['%04x' % i for i in dv[:4]],
                [ref.vram[i] for i in dv[:4]], [tv[i] for i in dv[:4]], ref.vaddr, tvaddr))
        st['frames_ok'] += 1
        work = (st['bus'] - st['bus_mark']) - (st['idle'] - st['idle_mark'])
        st['bus_frame'].append(max(0, work))
        st['bus_mark'] = st['bus']
        st['idle_mark'] = st['idle']
        st['frame'] += 1
        # bit 1: a frame to draw, every frame; bit 0: the frame interrupt
        if os.environ.get('SNAPDIR') and (st['frame'] % 120 == 119 or
                                          os.environ.get('SNAPFROM') and 0 <= st['frame'] - int(os.environ['SNAPFROM']) < 64):   # pictures for cga_palette.py, or a run of frames
            with open(os.path.join(os.environ['SNAPDIR'], 'snap%05d.bin' % st['frame']), 'wb') as f:
                f.write(bytes(ref.vram) + bytes(ref.vreg))
        pb = uc.mem_read(ZBASE + scratch + 0x19, 1)[0] | 2
        if ref.vreg[1] & 0x20:
            st['pending'] = True
            pb |= 1
        uc.mem_write(ZBASE + scratch + 0x19, bytes([pb]))
        ref.new_input(st['frame'])
        dev.joy = ref.joy
        dev.key = ref.key
        if st['frame'] >= a.frames:
            raise Stop(None)

    def ref_one(pc0):
        rm.ticks_to_stop = 1
        t_before = rm.frame_tick
        rm.run()
        dt = (rm.frame_tick - t_before) % TICK_WRAP
        st['zt'] += dt
        st['el'] += dt
        if st['el'] >= TICKS_PER_FRAME:
            st['el'] -= TICKS_PER_FRAME
            st['boundary'] = True

    def ref_step(interp=False):
        pc0 = rm.pc
        rep = rm.memory[pc0] == 0xED and rm.memory[(pc0 + 1) & 0xFFFF] in (
            0xB0, 0xB1, 0xB2, 0xB3, 0xB8, 0xB9, 0xBA, 0xBB)
        if pc0 in fill and not interp:          # (the interpreter runs it byte by byte)
            # a VRAM fill loop runs as one block: run the reference to its
            # LD A,D with DE=0
            while True:
                ref_one(rm.pc)
                if rm.pc == fill[pc0] and rm.de == 0:
                    break
            return
        if pc0 in hand and not interp:
            st['hand'] = True            # run by the hand code: see check()
            return
        if pc0 in vwb and not interp:
            # a byte to VRAM at DE runs as one call: the reference to its RET
            while rm.pc != vwb[pc0]:
                ref_one(rm.pc)
            return
        if pc0 in idiom and not interp:
            # an OUTI/INI loop runs as one block on the 8086: run the
            # reference until it leaves the loop
            end = idiom[pc0]
            while True:
                ref_one(rm.pc)
                if rm.pc == end or not pc0 <= rm.pc < end:
                    break
            return
        while True:
            rm.ticks_to_stop = 1
            t_before = rm.frame_tick
            rm.run()
            q = pc0
            while rm.memory[q] in (0xDD, 0xFD) and rm.pc == ((q + 1) & 0xFFFF):
                rm.ticks_to_stop = 1        # prefix ran as a separate step
                rm.run()
                q = (q + 1) & 0xFFFF
            dt = (rm.frame_tick - t_before) % TICK_WRAP
            st['zt'] += dt
            st['el'] += dt
            if st['el'] >= TICKS_PER_FRAME:
                st['el'] -= TICKS_PER_FRAME
                st['boundary'] = True      # handled when both sides are in step
            # a repeating block instruction is one 8086 'rep' on the other side
            if not (rep and rm.pc == pc0):
                break

    def pend():
        # the 8086 side raises the NMI itself when the game turns the
        # interrupt on with the frame flag up (VDP register 1)
        if uc.mem_read(ZBASE + scratch + 0x19, 1)[0] & 1:
            st['pending'] = True
        return st['pending']

    def ref_take_nmi():
        st['pending'] = False
        st['nmi_prologue'] = True   # until the handler saves AF
        st['nmi_flags'] = True
        ref.nmi()          # pushes PC, jumps to 0x0066
        if not bios:       # our stub at 0x0066 is one JP 8021h, skipped by the 8086 side
            rm.ticks_to_stop = 1
            rm.run()

    REGLO = {0xC1: UC_X86_REG_CX, 0xD1: UC_X86_REG_DX, 0xE1: UC_X86_REG_BX}
    f_slots = set()          # stack slots holding an F image from PUSH AF
    f_as_data = collections.Counter()

    def flags_now(interp):
        if interp:
            return struct.unpack('<H', bytes(uc.mem_read(CBASE + iflg_off, 2)))[0]
        return uc.reg_read(UC_X86_REG_FLAGS)

    def flags_set(interp, v):
        if interp:
            uc.mem_write(CBASE + iflg_off, struct.pack('<H', v))
        else:
            uc.reg_write(UC_X86_REG_FLAGS, v)

    def check(z, interp=False):
        if st.pop('skip', False):
            return
        st['lastz'] = z
        if zlog is not None and z in zlog_at:
            zlog.write('%04x %02x%02x %02x%02x\n' % (z, rm.d, rm.e, rm.h, rm.l))
        if st.pop('hand', False):
            n = 0
            while rm.pc != z:
                ref_one(rm.pc)
                n += 1
                if n > 3000000:
                    raise Stop('after the routine written by hand, the reference never reached %04x' % z)
        fx = st.pop('fix_lo', None)
        if fx is not None:
            # F image popped into an ordinary register: align the low byte with
            # the reference and remember the site (exact F as data: to review)
            reg, val = fx
            v = uc.reg_read(reg)
            uc.reg_write(reg, (v & 0xFF00) | val)
        if st.pop('nmi_flags', False):
            # flags at the interrupted safe point are don't-care; align them
            fl = flags_now(interp) & ~0xD5
            flags_set(interp, fl | (rm.f & 0xD5))
        if st.pop('fix_f', False):
            uc.mem_write(ZBASE + canon(rm.sp), bytes([rm.memory[rm.sp]]))
        if st.pop('boundary', False):
            frame_boundary()
        if rm.halted and pend():
            cont = rm.pc            # where the HALT resumes
            ref_take_nmi()          # the 8086 side left its HALT loop for the handler
            # flags at a HALT must match only if read after it resumes
            st['nmi_flags'] = not exact.get(cont)
        ax = uc.reg_read(UC_X86_REG_AX)
        got = (ax & 0xFF, uc.reg_read(UC_X86_REG_CX), uc.reg_read(UC_X86_REG_DX),
               uc.reg_read(UC_X86_REG_BX),
               struct.unpack('<H', bytes(uc.mem_read(CBASE + zsp_off, 2)))[0] if interp
               else uc.reg_read(UC_X86_REG_SP), z)
        want = (rm.a, rm.bc, rm.de, rm.hl, canon_sp(rm.sp), rm.pc)
        if got != want:
            si = uc.reg_read(UC_X86_REG_SI)
            es = uc.reg_read(UC_X86_REG_ES)
            tw = struct.unpack('<H', bytes(uc.mem_read(es * 16 + (2 * si & 0xFFFF), 2)))[0]
            raise Stop('registers differ before Z80 %04x: want A BC DE HL SP PC %s, got %s '
                       '(SI=%04x ES=%04x table word=%04x)' % (
                z, ' '.join('%04x' % v for v in want), ' '.join('%04x' % v for v in got),
                si, es, tw))
        if a.check_stack and 0x7000 <= rm.sp < 0x7400:
            rs = bytes(rm.memory[rm.sp:0x7400])
            ts = bytes(uc.mem_read(ZBASE + rm.sp, 0x7400 - rm.sp))
            if rs != ts:
                raise Stop('stack differs before Z80 %04x: ref %s, 8086 %s' % (z, rs.hex(), ts.hex()))
        fl = flags_now(interp)
        if interp:
            st['interp'] += 1
        # at the NMI vector the flags are those of the interrupted point; they
        # are checked where execution resumes after RETN
        for f in (() if st.get('nmi_prologue') else exact.get(z, ())):
            bit = FBIT[f]
            if f == 'P':
                k = pkind.get(z)
                if interp:
                    k = 'ovf' if uc.mem_read(CBASE + pk_off, 1)[0] else 'par'
                if k == 'ovf':
                    bit = 0x800          # overflow lives in OF on the 8086
                elif k != 'par':
                    continue             # meaning not settled: not comparable
            if bool(fl & bit) != bool(rm.f & FBIT[f]):
                raise Stop('flag %s differs before Z80 %04x (reference F=%02x, 8086 FLAGS=%04x)' % (
                    f, z, rm.f, fl))
        if z in loop_heads:
            # an iteration that changed no byte of memory, wrote no port and
            # left the Z80 registers as they were is waiting for an event
            regs_now = (rm.af, rm.bc, rm.de, rm.hl, rm.ix, rm.iy, rm.sp)
            prev = last_visit.get(z)
            if prev is not None and prev[1] == st['side'] and prev[2] == regs_now:
                # count each byte once, also for nested waiting loops
                start = max(prev[0], st.get('idle_upto', 0))
                if st['bus'] > start:
                    st['idle'] += st['bus'] - start
                    st['idle_upto'] = st['bus']
            last_visit[z] = (st['bus'], st['side'], regs_now)
        if rm.sp > st.get('minsp', 0xFFFF) + 0x200:
            st['minsp'] = rm.sp
        if rm.sp < st.get('minsp', 0xFFFF):
            st['minsp'] = rm.sp
        hist.append(z)
        if (interp or z in polls) and pend():
            # the poll code at this label is about to take the NMI; this
            # instruction runs later, after the handler's RETN
            ref_take_nmi()
            return
        st['n'] += 1
        if z in cheap_push:
            st['fix_f'] = True
        op = rm.memory[z]
        if op == 0xE3 and rm.sp in f_slots:
            # EX (SP),HL picking up an F image: same as POP HL of it
            f_slots.discard(rm.sp)
            f_as_data[z] += 1
            st['fix_lo_pending'] = UC_X86_REG_BX
        elif op in REGLO and rm.sp in f_slots:
            f_slots.discard(rm.sp)
            f_as_data[z] += 1
            st['fix_lo_pending'] = REGLO[op]
        elif op == 0xF5:
            st['push_af'] = True
            st['nmi_prologue'] = False
        elif op in (0xC1, 0xD1, 0xE1, 0xF1):
            f_slots.discard(rm.sp)
        ref_step(interp)
        if st.pop('push_af', False):
            f_slots.add(rm.sp)
        r = st.pop('fix_lo_pending', None)
        if r is not None:
            lo = {UC_X86_REG_CX: rm.c, UC_X86_REG_DX: rm.e, UC_X86_REG_BX: rm.l}[r]
            st['fix_lo'] = (r, lo)
        # HALT: the reference sleeps until the end of the frame
        spins = 0
        while rm.halted and not pend():
            st['el'] = 0                 # sleep to the end of the frame
            frame_boundary()
            spins += 1
            if spins > 600:
                raise Stop('HALT with the NMI disabled for 10 seconds')

    def hook_code(uc, addr, size, user):
        st['n86'] += 1
        st['bus'] += size
        if hw0 <= addr - CBASE < hw1:
            st['idle'] += size + 1       # HALT: waiting for the frame (HLT on a PC)
        if os.environ.get('VTRACE') and addr - CBASE in (0x2E36, 0x2E3B, 0x2E50):
            print('DBG at %04x SP=%04x SS=%04x ES=%04x stack=%s' % (addr - CBASE, uc.reg_read(UC_X86_REG_SP),
                  uc.reg_read(UC_X86_REG_SS), uc.reg_read(UC_X86_REG_ES),
                  bytes(uc.mem_read((uc.reg_read(UC_X86_REG_SS) << 4) + uc.reg_read(UC_X86_REG_SP), 16)).hex()))
        if addr - CBASE == resume_at:
            st['skip'] = True            # back to the same Z80 instruction after drawing
            return
        if addr - CBASE == render_done and a.video >= 0:
            if not uc.mem_read((VSEG << 4) + 0x28, 1)[0]:
                return                   # frame skipped by the engine
            uc.mem_write((VSEG << 4) + 0x28, b'\x00')
            try:
                check_screen()
            except Stop as e:
                st['err'] = e.args[0]
                uc.emu_stop()
            return
        if a.profile and hist and st['frame'] >= prof_from:
            prof[hist[-1]] = prof.get(hist[-1], 0) + size
        if addr - CBASE == int_step:
            z = struct.unpack('<H', bytes(uc.mem_read(CBASE + ipc_off, 2)))[0]
            try:
                check(z, True)
            except Stop as e:
                st['err'] = e.args[0]
                uc.emu_stop()
            return
        zs = z_at.get(addr - CBASE, ())
        zs = [z for z in zs if not (z in idiom_body and rm.pc != z)]
        if len(zs) > 1 and rm.pc in zs:
            # several Z80 instructions with no 8086 code share this address:
            # start from the one execution actually entered
            zs = zs[zs.index(rm.pc):]
        for z in zs:
            try:
                check(z)
            except Stop as e:
                st['err'] = e.args[0]
                uc.emu_stop()
                return

    def hook_in(u, p, size, d):
        if p == 0x5F:          # LD A,R in the test runtime: same value as the reference
            return rm.a
        return dev.port_in(p)
    uc.hook_add(UC_HOOK_INSN, hook_in, None, 1, 0, UC_X86_INS_IN)
    def hook_out(u, p, size, v, d):
        if p in (0x3C4, 0x3C5, 0x3CE, 0x3CF):
            ega.port(p, v, size)         # the EGA card of the video engine
            return
        if (p & 0xE0) not in (0x80, 0xC0):
            st['side'] += 1              # selecting keypad or joystick reading is not work
        dev.port_out(p, v)
    uc.hook_add(UC_HOOK_INSN, hook_out, None, 1, 0, UC_X86_INS_OUT)
    uc.hook_add(UC_HOOK_CODE, hook_code, None, CBASE, CBASE + len(code))
    if a.video >= 0:
        uc.hook_add(UC_HOOK_CODE, hook_vcode, None, VSEG << 4, (VSEG << 4) + len(vbin))
    if os.environ.get('VTRACE2'):
        seen_ret = []
        def hook_all(uc, addr, size, user):
            if addr == (VSEG << 4) + 0x9e:
                seen_ret.append(0)
            if seen_ret and len(seen_ret) < 12:
                seen_ret.append(0)
                print('ALL %05x CS=%04x' % (addr, uc.reg_read(UC_X86_REG_CS)))
        uc.hook_add(UC_HOOK_CODE, hook_all, None, 1, 0)
    if a.watch is not None:
        from unicorn import UC_HOOK_MEM_WRITE

        def hook_w(uc, acc, addr, size, value, user):
            print('  write %04x <- %0*x (size %d) during Z80 %04x, ref writes there: %s' % (
                addr - ZBASE, size * 2, value & ((1 << (8 * size)) - 1), size,
                hist[-1] if hist else 0, bytes(rm.memory[a.watch:a.watch + 2]).hex()))
        uc.hook_add(UC_HOOK_MEM_WRITE, hook_w, None, ZBASE + a.watch - 1, ZBASE + a.watch + 1)

    def hook_intr(uc, intno, user):
        si = uc.reg_read(UC_X86_REG_SI)
        es = uc.reg_read(UC_X86_REG_ES)
        tw = struct.unpack('<H', bytes(uc.mem_read(es * 16 + (2 * si & 0xFFFF), 2)))[0]
        st['err'] = 'int %d (jump to an address with no translated code, SI=%04x, ES=%04x, table word %04x, ref PC %04x)' % (
            intno, si, es, tw, rm.pc)
        uc.emu_stop()
    uc.hook_add(UC_HOOK_INTR, hook_intr)
    from unicorn import UC_HOOK_MEM_READ, UC_HOOK_MEM_WRITE, UC_MEM_WRITE

    def hook_mem(uc, acc, addr, size, value, user):
        st['bus'] += size
        if a.video == 3 and 0xA0000 <= addr < 0xB0000:
            for k in range(size):
                if acc == UC_MEM_WRITE:
                    ega.write(addr - 0xA0000 + k, (value >> (8 * k)) & 0xFF)
                else:
                    ega.read(addr - 0xA0000 + k)
            return
        if acc == UC_MEM_WRITE and ZBASE <= addr < ZBASE + 0x10000 and not (
                0 <= addr - ZBASE - scratch < 0x200):   # runtime state is not a result
            mask = (1 << (8 * size)) - 1
            old = int.from_bytes(bytes(uc.mem_read(addr, size)), 'little')
            if old != value & mask:
                st['side'] += 1  # a byte of RAM, VRAM or stack actually changed
        if a.profile and hist:
            prof[hist[-1]] = prof.get(hist[-1], 0) + size
        if dread is not None and acc != UC_MEM_WRITE and ZBASE + 0x8000 <= addr < ZBASE + 0x10000 \
                and st['frame'] >= dread_from:
            k = (st.get('lastz', 0), addr - ZBASE)
            dread[k] = dread.get(k, 0) + 1
    # DREAD=file@frame: reads of the cartridge as data (by the Z80 instruction doing them), from that frame
    dread = {} if os.environ.get('DREAD') else None
    dread_from = int(os.environ['DREAD'].split('@')[1]) if dread is not None else 0
    uc.hook_add(UC_HOOK_MEM_READ | UC_HOOK_MEM_WRITE, hook_mem)

    try:
        import signal

        def on_term(*_):                 # a time limit: stop and still report
            st['err'] = st['err'] or 'stopped by the time limit after %d frames' % st['frame']
            uc.emu_stop()
        signal.signal(signal.SIGTERM, on_term)
        uc.emu_start(CBASE, CBASE + len(code) + 0x10000, count=2_000_000_000)
    except Exception as e:  # noqa: BLE001
        st['err'] = 'unicorn: %s' % e
    name = os.path.basename(os.path.normpath(a.run))
    ok = st['err'] is None
    if dread is not None:
        import pickle
        pickle.dump(dread, open(os.environ['DREAD'].split('@')[0], 'wb'))
    print('%s: %d Z80 instructions checked in lock step, %d frames of RAM+VRAM identical, '
          '%.2f 8086 instructions per Z80 instruction' % (
              name, st['n'], st['frames_ok'], st['n86'] / max(1, st['n'])))
    bf = sorted(st['bus_frame'][2:]) or [0]
    print('  bus bytes: %d, of which waiting loops (no memory or port write): %.1f%%' % (
        st['bus'], 100.0 * st['idle'] / max(1, st['bus'])))
    # 8088: 4 clock cycles per byte on the bus; the real cost is a bit higher
    print('  8088 bus estimate of real work (CPU, VDP emulation and drawing when the video engine is loaded): average %d cycles/frame, '
          'median %d, 99%% %d, max %d; budget per frame: 79545 at 4.77 MHz, 133333 at 8 MHz' % (
              4 * sum(bf) // len(bf), 4 * bf[len(bf) // 2], 4 * bf[int(len(bf) * 0.99)], 4 * bf[-1]))
    if st['interp']:
        print('  instructions run by the interpreter: %d' % st['interp'])
    if getattr(ref, 'snd_writes', 0):
        print('  sound chip writes: %d' % ref.snd_writes)
    if a.video >= 0:
        print('  video mode %d: %d screens drawn, each identical to the reference picture; drawing: %d bus bytes (%.1f%% of all)' % (
            a.video, st.get('screens', 0), st.get('vbus', 0), 100.0 * st.get('vbus', 0) / max(1, st['bus'])))
        stv = struct.unpack('<6H', bytes(uc.mem_read((VSEG << 4) + 0x1C, 12)))
        print('  video engine: %d whole redraws (%d from too many VRAM ranges), %d cells drawn, %d sprite lines' % (
            stv[0], stv[1], stv[2] | stv[3] << 16, stv[4] | stv[5] << 16))
        if vprof:
            with open(os.environ['VPROF'], 'w') as f:
                for o, n in sorted(vprof.items()):
                    f.write('%04x %d\n' % (o, n))
        if a.png and 'last_screen' in st:
            screens.to_png(a.video, st['last_screen'], vmap, a.png, cga4)
    if f_as_data:
        print('  F byte used as data (PUSH AF / POP other) at: %s' % ', '.join(
            '%04x x%d' % kv for kv in sorted(f_as_data.items())))
    if a.profile:
        with open(os.path.join(a.run, 'prof.tsv'), 'w') as fp:
            for z, v in sorted(prof.items()):
                fp.write('%d\t%d\n' % (z, v))
        tot = sum(prof.values())
        for z, v in sorted(prof.items(), key=lambda kv: -kv[1])[:12]:
            print('  %04x %5.1f%%' % (z, 100.0 * v / tot))
    if not ok:
        print('  STOPPED:', st['err'])
        if vtrace:
            print('  video trace:', ' '.join('%04x/%04x' % v for v in vtrace))
        print('  last Z80 instructions:', ' '.join('%04x' % z for z in hist))
    return 0 if ok else 1


if __name__ == '__main__':
    sys.exit(main())
