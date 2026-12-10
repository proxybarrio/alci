"""Build GAME.CXT, the file the PC loader runs: the translated code
assembled for the PC (rt_test.asm with -DPC: keyboard, timer, speaker),
its address table, the colour maps of the five display modes and, for a
cartridge that does not use the BIOS, the small BIOS stand-in.

The cartridge ROM itself (and the BIOS, when needed) is not in the file:
the loader reads them from the user's own copies.

usage: mkcxt.py BUILD_DIR OUT.CXT [--palette PAL.JSON] [--no-bios] [--vopts N]

Layout (little endian), header of 256 bytes:
  0   'CXT1'
  4   u16 header size          6   u16 flags (bit 0: needs the BIOS)
  8   u32 code offset          12  u32 code size
  16  u32 table offset (64 KB) 20  u32 BIOS stand-in offset (8 KB) or 0
  24  u16 pc_params            26  u16 pc_start      28  u16 0 (unused)
  30  u16 z80_scratch          32  u8  port 3D9h for mode 0
  33  u8  video options for the game (bits 0-1 frames skipped, bit 2 no limit
          of 4 sprites a line); the loader's -s, -n, -l change them
  34  u16 rt_render_done (for test benches)
  48  u8[5][16] colour maps (TMS colour -> mode colour), modes 0-4
"""
import argparse
import json
import os
import shutil
import struct
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import screens  # noqa: E402
from mktable import read_map  # noqa: E402


def stub():
    """the stand-in of coleco_ref.py: RST vectors, NMI vector, prestart RET"""
    m = bytearray(0x2000)
    for i, tgt in enumerate((0x800C, 0x800F, 0x8012, 0x8015, 0x8018, 0x801B, 0x801E)):
        a = 8 * (i + 1)
        m[a:a + 3] = bytes((0xC3, tgt & 0xFF, tgt >> 8))
    m[0x002E] = 0xC9
    m[0x0066:0x0069] = bytes((0xC3, 0x21, 0x80))
    return bytes(m)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('build')
    ap.add_argument('out')
    ap.add_argument('--palette', default=None)
    ap.add_argument('--no-bios', action='store_true')
    ap.add_argument('--vopts', type=lambda v: int(v, 0), default=0, help='video options of this game (see the header)')
    a = ap.parse_args()
    src = os.path.join(HERE, '..', 'translator')
    with tempfile.TemporaryDirectory() as t:
        for f in ('game.asm', 'game.tbl'):
            shutil.copy(os.path.join(a.build, f), t)
        if os.path.exists(os.path.join(a.build, 'hand.asm')):
            shutil.copy(os.path.join(a.build, 'hand.asm'), t)   # routines written by hand
        for f in ('rt_test.asm', 'interp.asm', 'pc.asm'):
            shutil.copy(os.path.join(src, f), t)
        subprocess.run(['nasm', '-f', 'bin', '-O9', '-DPC', 'rt_test.asm', '-o', 'game.bin'], cwd=t, check=True)
        code = open(os.path.join(t, 'game.bin'), 'rb').read()
        if len(code) > 0xFFF0:
            sys.exit('the PC build is %d bytes: it does not fit one segment' % len(code))
        subprocess.run([sys.executable, '-I', os.path.join(HERE, 'mktable.py'), t], check=True)
        table = open(os.path.join(t, 'table.bin'), 'rb').read()
        syms = read_map(os.path.join(t, 'game.map'))
    scratch = 0x7E00
    for line in open(os.path.join(a.build, 'game.asm')):
        if line.startswith('z80_scratch equ'):
            scratch = int(line.split()[2], 16)
            break
    maps = [screens.default_map(m) for m in range(5)]
    p3d9 = 0x30                                     # palette 1, bright, black
    if a.palette:
        pj = json.load(open(a.palette))
        maps[0], p3d9 = pj['map'], pj['port3d9']
    st = b'' if not a.no_bios else stub()
    hdr = bytearray(256)
    code_off = 256
    tab_off = code_off + ((len(code) + 15) & ~15)
    stub_off = tab_off + len(table) if st else 0
    struct.pack_into('<4sHHIIIIHHHHB', hdr, 0, b'CXT1', 256, 0 if a.no_bios else 1,
                     code_off, len(code), tab_off, stub_off,
                     syms['pc_params'], syms['pc_start'], 0, scratch, p3d9)
    hdr[33] = a.vopts & 0x1F
    struct.pack_into('<H', hdr, 34, syms['rt_render_done'])
    for m in range(5):
        hdr[48 + 16 * m:64 + 16 * m] = bytes(maps[m])
    with open(a.out, 'wb') as f:
        f.write(hdr)
        f.write(code.ljust(tab_off - code_off, b'\0'))
        f.write(table)
        f.write(st)
    print('%s: code %d bytes, table 64 KB%s' % (a.out, len(code), ', BIOS stand-in' if st else ''))


if __name__ == '__main__':
    main()
