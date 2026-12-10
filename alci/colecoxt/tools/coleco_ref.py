"""Reference ColecoVision run for the ColecoXT test bench.

Runs a cartridge on a proven Z80 core (the 'z80' package, MIT) with a
minimal ColecoVision around it: our own few-byte BIOS stub (no Coleco
code), TMS9918 port interface with 16 KB VRAM, controllers driven by a
fixed pseudo-random input script, NMI at every frame.

Outputs (in --out directory):
  trace.pc     every executed PC, 2 bytes little-endian each
  regs.bin     full register state after each instruction, first
               --reg-frames frames (16 bytes: AF BC DE HL IX IY SP PC)
  frames.txt   per-frame checksum of RAM and VRAM (for later
               comparison against the 8086 translation)
  dyncheck.txt dynamic flag reads: for each flag read, the address of
               the instruction that last wrote that flag
"""

import argparse
import hashlib
import os
import random
import struct
import sys

import z80

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from z80cls import decode  # noqa: E402

TICKS_PER_FRAME = 59659      # 3579545 Hz / 60
TICK_WRAP = 100000           # the z80 package's frame_tick counter wraps here


class Coleco:
    def __init__(self, rom, seed=1, bios=None, mirror_log=False):
        self.m = z80.Z80Machine()
        self.mem = bytearray(0x10000)
        if bios is not None:
            self.mem[0:len(bios)] = bios          # real OS-7 (private tests only)
        else:
            # BIOS stub: RST vectors, NMI vector, prestart RET.
            for i, tgt in enumerate((0x800C, 0x800F, 0x8012, 0x8015,
                                     0x8018, 0x801B, 0x801E)):
                a = 8 * (i + 1)
                self.mem[a:a + 3] = bytes((0xC3, tgt & 0xFF, tgt >> 8))
            self.mem[0x002E] = 0xC9
            self.mem[0x0066:0x0069] = bytes((0xC3, 0x21, 0x80))
        self.mem[0x8000:0x8000 + len(rom)] = rom
        self.m.set_memory_block(0, bytes(self.mem))
        # 1 KB of RAM at 7000h, mirrored over 6000h-7FFFh; ROM is read-only
        m = self.m
        self.mirror_reads = self.mirror_writes = self.rom_writes = 0
        self.rom_write_log = {}
        self.cur_pc = 0
        mm = m.memory

        self.mirror_log = None          # pc -> [count, lowest, highest RAM address]

        def rd(addr):
            self.mirror_reads += 1
            if self.mirror_log is not None:
                self.log_ram(addr)
            return mm[0x7000 | (addr & 0x3FF)]

        def wr(addr, v):
            if 0x6000 <= addr < 0x8000:
                self.mirror_writes += 1
                if self.mirror_log is not None:
                    self.log_ram(addr)
                mm[0x7000 | (addr & 0x3FF)] = v
            else:
                self.rom_writes += 1
                k = (self.cur_pc, addr)
                self.rom_write_log[k] = self.rom_write_log.get(k, 0) + 1
        m.set_read_callback(rd)
        m.set_write_callback(wr)
        m.mark_addrs(0x6000, 0x1000, m.READ_MARK | m.WRITE_MARK)
        m.mark_addrs(0x7400, 0x0C00, m.READ_MARK | m.WRITE_MARK)
        if mirror_log:
            # log every RAM access by window (also the real 1 KB at 7000h)
            self.mirror_log = {}
            m.mark_addrs(0x7000, 0x0400, m.READ_MARK | m.WRITE_MARK)
        m.mark_addrs(0x0000, 0x6000, m.WRITE_MARK)
        m.mark_addrs(0x8000, 0x8000, m.WRITE_MARK)
        self.vram = bytearray(0x4000)
        self.vreg = [0] * 8
        self.vaddr = 0
        self.vlatch = None
        self.vstatus = 0
        self.read_ahead = 0
        self.pad_mode = 'joy'
        self.rng = random.Random(seed)
        self.joy = 0x7F
        self.key = 0x7F                 # keypad: low 4 bits = key code, 0xF = none
        self.keypad_script = False
        self.m.set_input_callback(self.port_in)
        self.m.set_output_callback(self.port_out)

    # --- I/O -------------------------------------------------------
    def port_in(self, port):
        p = port & 0xFF
        if 0xA0 <= p <= 0xBF:
            if p & 1:
                s = self.vstatus
                self.vstatus &= 0x1F
                self.vlatch = None
                return s
            v = self.read_ahead
            self.read_ahead = self.vram[self.vaddr]
            self.vaddr = (self.vaddr + 1) & 0x3FFF
            self.vlatch = None
            return v
        if 0xE0 <= p:
            if not p & 2:           # A1=0: controller 1 (0xFC); A1=1: player 2 (0xFF)
                return self.joy if self.pad_mode == 'joy' else self.key
            return 0x7F
        return 0xFF

    def port_out(self, port, value):
        p = port & 0xFF
        if 0xA0 <= p <= 0xBF:
            if p & 1:
                if self.vlatch is None:
                    self.vlatch = value
                    return
                lo, self.vlatch = self.vlatch, None
                if value & 0x80:
                    self.vreg[value & 7] = lo
                else:
                    self.vaddr = (lo | (value << 8)) & 0x3FFF
                    if not value & 0x40:
                        self.read_ahead = self.vram[self.vaddr]
                        self.vaddr = (self.vaddr + 1) & 0x3FFF
            else:
                self.vram[self.vaddr] = value
                self.read_ahead = value
                self.vaddr = (self.vaddr + 1) & 0x3FFF
                self.vlatch = None
        elif 0x80 <= p <= 0x9F:
            self.pad_mode = 'key'
        elif 0xC0 <= p <= 0xDF:
            self.pad_mode = 'joy'
        else:                       # 0xE0-0xFF: SN76489 sound, only counted
            self.snd_writes = getattr(self, 'snd_writes', 0) + 1

    # --- frame / NMI -----------------------------------------------
    def log_ram(self, addr):
        e = self.mirror_log.get(self.cur_pc)
        if e is None:
            self.mirror_log[self.cur_pc] = [1, addr, addr]
        else:
            e[0] += 1
            if addr < e[1]:
                e[1] = addr
            if addr > e[2]:
                e[2] = addr

    def nmi(self):
        m = self.m
        sp = (m.sp - 2) & 0xFFFF
        for a_, v in ((sp, m.pc & 0xFF), ((sp + 1) & 0xFFFF, m.pc >> 8)):
            if 0x6000 <= a_ < 0x8000:
                a_ = 0x7000 | (a_ & 0x3FF)      # the push goes through the RAM mirror too
            if 0x6000 <= a_ < 0x8000:
                m.memory[a_] = v
        m.sp = sp
        m.iff2 = m.iff1
        m.iff1 = 0
        m.halted = False
        m.pc = 0x0066

    def new_input(self, frame):
        if self.keypad_script:
            # press '1' (code 0x0D) on the keypad now and then, to get past
            # game-option screens
            self.key = 0x7D if frame % 300 in range(200, 220) else 0x7F
        # active-low: bit0 up, 1 right, 2 down, 3 left, 6 fire
        if os.environ.get('CXBOT'):
            # a steadier player, to reach the later stages: fire pressed and
            # released every 4 frames, a direction held for 40 frames
            v = 0x7F
            if (frame // 4) % 2 == 0:
                v &= ~0x40
            v &= ~(1 << ((frame // 40) % 4)) & 0xFF
            self.joy = v
            if self.keypad_script:
                self.key = 0x7D if frame % 600 in range(200, 220) else 0x7F
            return
        if frame % 12 == 0:
            v = 0x7F
            d = self.rng.choice((None, 0, 1, 2, 3, 1, 3))
            if d is not None:
                v &= ~(1 << d)
            if self.rng.random() < 0.5:
                v &= ~0x40
            self.joy = v


def run(rom_path, out, frames, reg_frames, seed, bios_path=None, keypad=False, mirror_log=False):
    rom = open(rom_path, 'rb').read()
    bios = open(bios_path, 'rb').read() if bios_path else None
    c = Coleco(rom, seed, bios, mirror_log)
    c.keypad_script = keypad
    m = c.m
    mem = m.memory
    hdr = rom[0] | rom[1] << 8
    start = rom[0x0A] | rom[0x0B] << 8
    if hdr not in (0xAA55, 0x55AA):
        raise SystemExit('not a ColecoVision cartridge')
    m.pc = 0 if bios else start          # a real BIOS boots the console itself
    os.makedirs(out, exist_ok=True)
    fpc = open(os.path.join(out, 'trace.pc'), 'wb')
    freg = open(os.path.join(out, 'regs.bin'), 'wb')
    fframes = open(os.path.join(out, 'frames.txt'), 'w')
    fnmi = open(os.path.join(out, 'nmi.txt'), 'w')   # state when each NMI is taken

    cache = {}

    def insn_at(a):
        i = cache.get(a)
        if i is None:
            i = decode(lambda x: mem[x], a)
            if a >= 0x8000:
                cache[a] = i
        return i

    last_writer = {f: None for f in 'SZHPNC'}
    alt_writer = {f: None for f in 'SZHPNC'}
    shadow, push_at, pairs = {}, {}, set()
    saved_writers = []
    nmi_entry_f = []
    reads = {}          # (reader, flag) -> set of writers
    f_mismatch = 0
    count = 0
    pcbuf = bytearray()

    for frame in range(frames):
        c.new_input(frame)
        elapsed = 0
        while elapsed < TICKS_PER_FRAME:
            tb = m.frame_tick
            pc = m.pc
            i = insn_at(pc)
            op = mem[pc]
            # PUSH AF / POP AF / EX AF,AF' move flag values around without
            # reading them: follow where each saved value came from.
            if op == 0xF5:
                shadow[(m.sp - 2) & 0xFFFF] = dict(last_writer)
                push_at[(m.sp - 2) & 0xFFFF] = pc
            elif op == 0xF1:
                src = shadow.pop(m.sp, None)
                pushed = push_at.pop(m.sp, None)
                pairs.add((pushed, pc))
            elif op == 0x08:
                last_writer, alt_writer = alt_writer, last_writer
            else:
                for f in i.use:
                    w = last_writer[f]
                    reads.setdefault((pc, f), set()).add(w)
            c.cur_pc = pc
            m.ticks_to_stop = 1
            m.run()
            # the z80 package runs a DD/FD prefix as a step of its own:
            # finish the instruction so the trace has real instruction starts
            while mem[pc] in (0xDD, 0xFD) and m.pc == ((pc + 1) & 0xFFFF):
                m.ticks_to_stop = 1
                m.run()
                pc = (pc + 1) & 0xFFFF
                if mem[pc] not in (0xDD, 0xFD):
                    break
            pc = i.addr
            elapsed += (m.frame_tick - tb) % TICK_WRAP
            count += 1
            pcbuf += struct.pack('<H', pc)
            if frame < reg_frames:
                freg.write(struct.pack('<8H', m.af, m.bc, m.de, m.hl,
                                       m.ix, m.iy, m.sp, m.pc))
            if op == 0xF1:
                # flags now hold what was pushed; origin unknown if the
                # slot was written by something other than PUSH AF
                last_writer = src if src is not None else {f: 'STACK' for f in 'SZHPNC'}
            else:
                for f in i.defs:
                    last_writer[f] = pc
            if i.kind == 'retn' and saved_writers:
                last_writer = saved_writers.pop()
                if (m.f & 0xD7) != nmi_entry_f.pop():
                    f_mismatch += 1
            if m.halted:
                break
        if len(pcbuf) > 1 << 20:
            fpc.write(pcbuf)
            pcbuf.clear()
        # end of frame: VDP sets F, NMI if enabled
        c.vstatus |= 0x80
        if c.vreg[1] & 0x20:
            fnmi.write('%d %s %s %d\n' % (count, hashlib.sha1(bytes(mem[0x7000:0x7400])).hexdigest()[:16],
                                          hashlib.sha1(bytes(c.vram)).hexdigest()[:16], c.joy))
            saved_writers.append(last_writer)
            nmi_entry_f.append(m.f & 0xD7)
            last_writer = {f: 'NMI' for f in 'SZHPNC'}
            c.cur_pc = 0x10000          # the NMI's own push: no instruction
            c.nmi()
        if frame % 120 == 119:          # VRAM pictures for the palette chooser
            with open(os.path.join(out, 'snap%05d.bin' % frame), 'wb') as f:
                f.write(bytes(c.vram) + bytes(c.vreg))
        ram = bytes(mem[0x7000:0x7400])
        fframes.write('%d %s %s\n' % (
            frame, hashlib.sha1(ram).hexdigest()[:16],
            hashlib.sha1(bytes(c.vram)).hexdigest()[:16]))
    fpc.write(pcbuf)
    with open(os.path.join(out, 'dyncheck.txt'), 'w') as f:
        for (rd, fl), ws in sorted(reads.items(), key=lambda kv: (kv[0][0], kv[0][1])):
            ws = ' '.join(sorted(('%04x' % w) if isinstance(w, int) else str(w) for w in ws))
            f.write('%04x %s %s\n' % (rd, fl, ws))
    with open(os.path.join(out, 'rom_writes.tsv'), 'w') as f:
        for (pc_, ad), n in sorted(c.rom_write_log.items()):
            f.write('%04x\t%04x\t%d\n' % (pc_, ad, n))
    if c.mirror_log is not None:
        with open(os.path.join(out, 'mirrors.tsv'), 'w') as f:
            for pc_, (n, lo_, hi_) in sorted(c.mirror_log.items()):
                f.write('%x\t%d\t%x\t%x\n' % (pc_, n, lo_, hi_))
    with open(os.path.join(out, 'dyn_pushpop.tsv'), 'w') as f:
        for p, q in sorted(pairs, key=lambda t: (t[0] or -1, t[1])):
            f.write('%s\t%d\n' % ('none' if p is None else p, q))
    # screen dump of name table for a quick visual sanity check
    with open(os.path.join(out, 'vram.bin'), 'wb') as f:
        f.write(bytes(c.vram))
    print('instructions:', count, 'frames:', frames,
          'NMI flag-preservation mismatches:', f_mismatch,
          '| RAM mirror reads/writes: %d/%d, ROM writes ignored: %d' % (
              c.mirror_reads, c.mirror_writes, c.rom_writes))


if __name__ == '__main__':
    ap = argparse.ArgumentParser()
    ap.add_argument('rom')
    ap.add_argument('--out', required=True)
    ap.add_argument('--frames', type=int, default=1800)
    ap.add_argument('--reg-frames', type=int, default=60)
    ap.add_argument('--seed', type=int, default=1)
    ap.add_argument('--bios', default=None)
    ap.add_argument('--keypad', action='store_true', help='press 1 on the keypad every 5 s')
    ap.add_argument('--mirror-log', action='store_true', help='log RAM accesses by 1 KB window')
    a = ap.parse_args()
    run(a.rom, a.out, a.frames, a.reg_frames, a.seed, a.bios, a.keypad, a.mirror_log)
