"""Set up a MartyPC benchmark of a ColecoXT game: the stand-in BIOS
(cxbench.asm), a payload ROM at C000:0 with everything the loader would
place in memory, a ROM definition, a machine configuration and a main
configuration for martypc_headless --benchmark-mode.

usage: mkbench.py GAME.CXT CART.COL OUTDIR [--bios OS7.ROM] [--mode 0|1|2]
                  [--ticks N] [--cxio-elf pc/cxio.elf] [--cpu-mhz ...]

Then:  martypc_headless --config_file OUTDIR/martypc.toml --benchmark-mode
The run prints "CXB ticks <t> nmis <n> rend <r>" (hex) on the debug port.
"""
import argparse
import os
import struct
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.join(HERE, '..', '..')
sys.path.insert(0, os.path.join(ROOT, 'tools'))

ZSEG, TSEG, CSEG, VSEG, XSEG = 0x1000, 0x2000, 0x3000, 0x4000, 0x5000


def nm(elf, name):
    out = subprocess.run(['ia16-elf-nm', elf], capture_output=True, text=True, check=True).stdout
    for line in out.split('\n'):
        p = line.split()
        if len(p) == 3 and p[2] == name:
            return int(p[0], 16)
    sys.exit('%s: no symbol %s' % (elf, name))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('cxt')
    ap.add_argument('cart')
    ap.add_argument('out')
    ap.add_argument('--bios', default=None)
    ap.add_argument('--mode', type=int, default=0)
    ap.add_argument('--pal', action='store_true', help='50 Hz frames (PAL console)')
    ap.add_argument('--adlib', action='store_true', help='an AdLib card, and the sound on it (flag 10h)')
    ap.add_argument('--tandy', action='store_true', help='the sound bytes to port C0h (flag 2; the machine stays an XT)')
    ap.add_argument('--v20', action='store_true', help='NEC V20 instead of the 8088')
    ap.add_argument('--skip', type=int, default=-1, help='video options byte (default: the one in the CXT)')
    ap.add_argument('--ticks', type=int, default=3600)
    ap.add_argument('--frames', type=int, default=0, help='stop after this many frames of the game (the speed is frames / ticks)')
    ap.add_argument('--cxio-elf', default=os.path.join(ROOT, 'pc', 'cxio.elf'))
    ap.add_argument('--seed', type=lambda v: int(v, 0), default=0, help='seed of the scripted joystick (another stretch of play)')
    ap.add_argument('--cxio', default=os.path.join(ROOT, 'pc', 'CXIO.BIN'))
    ap.add_argument('--video', default=os.path.join(ROOT, 'video', 'VIDEO.BIN'))
    ap.add_argument('--install', default=os.environ.get('MARTYPC_INSTALL', ''),
                    help="MartyPC's install folder (configs, assets), copied into OUTDIR")
    ap.add_argument('--cycles', type=int, default=0, help='CPU cycles to run (default: from --ticks)')
    a = ap.parse_args()
    import re
    import shutil
    if not os.path.exists(os.path.join(a.out, 'martypc.toml')):
        if not a.install:
            sys.exit('mkbench: --install (MartyPC install folder) is needed the first time')
        shutil.copytree(a.install, a.out, dirs_exist_ok=True)

    cxt = open(a.cxt, 'rb').read()
    (magic, hsz, flags, code_off, code_len, tab_off, stub_off, p_params, p_start, _d,
     scratch, p3d9) = struct.unpack_from('<4sHHIIIIHHHHB', cxt, 0)
    assert magic == b'CXT1'
    code = bytearray(cxt[code_off:code_off + code_len])
    vopts = cxt[33] if a.skip < 0 else a.skip     # the game's own options unless given
    struct.pack_into('<HHHBBBB', code, p_params, ZSEG, TSEG, VSEG, a.mode, 8 if a.pal else 0, p3d9, vopts)
    table = cxt[tab_off:tab_off + 0x10000]
    zbios = open(a.bios, 'rb').read()[:0x2000] if flags & 1 else cxt[stub_off:stub_off + 0x2000]
    cart = open(a.cart, 'rb').read()
    video = bytearray(open(a.video, 'rb').read())
    video[8:24] = cxt[48 + 16 * a.mode:64 + 16 * a.mode]
    cxio = bytearray(open(a.cxio, 'rb').read())
    par = nm(a.cxio_elf, 'par')
    struct.pack_into('<HHHBBB', cxio, par, CSEG, p_params, scratch, a.mode, (8 if a.pal else 0) | (0x10 if a.adlib else 0) | (2 if a.tandy else 0), p3d9)

    blocks = [(ZSEG, zbios), (ZSEG + 0x800, cart), (TSEG, table), (CSEG, bytes(code)),
              (VSEG, bytes(video)), (XSEG, bytes(cxio))]
    hdr = bytearray(32 + 6 * len(blocks))
    body = bytearray()
    para = (len(hdr) + 15) // 16
    ents = []
    for seg, data in blocks:
        n = (len(data) + 15) // 16
        ents.append((seg, para, n))
        body += data.ljust(16 * n, b'\0')
        para += n
    struct.pack_into('<4sHHHHHHHHHH', hdr, 0, b'CXB1', len(blocks), a.ticks, CSEG, p_start, p_params,
                     XSEG, ZSEG, scratch, a.frames, a.seed)
    for k, e in enumerate(ents):
        struct.pack_into('<HHH', hdr, 32 + 6 * k, *e)
    payload = bytes(hdr).ljust(16 * ((len(hdr) + 15) // 16), b'\0') + bytes(body)
    if len(payload) > 0x3E000:
        sys.exit('payload of %d bytes: more than C000:0..FDFF:F' % len(payload))
    open(os.path.join(a.out, 'CXPAY.ROM'), 'wb').write(payload)
    subprocess.run(['nasm', '-f', 'bin', '-o', os.path.join(a.out, 'CXBENCH.ROM'),
                    os.path.join(HERE, 'cxbench.asm')], check=True)

    rdir = os.path.join(a.out, 'media', 'roms')
    os.makedirs(rdir, exist_ok=True)
    for f in ('CXPAY.ROM', 'CXBENCH.ROM'):
        os.replace(os.path.join(a.out, f), os.path.join(rdir, f))
    with open(os.path.join(a.out, 'configs', 'rom_definitions', 'romdef_cxbench.toml'), 'w') as f:
        f.write('''[[romset]]
alias = "cxbench"
desc = "ColecoXT benchmark stand-in BIOS"
priority = 100
provides = ["bios", "ibm5160", "expansion", "ibm_basic"]
rom = [
    { filename = "CXBENCH.ROM", addr = 0xFE000, size = 8192, chip = "cxbench" },
    { filename = "CXPAY.ROM", addr = 0xC0000, chip = "cxpayload" },
]
''')
    with open(os.path.join(a.out, 'configs', 'machines', 'cxbench.toml'), 'w') as f:
        f.write('''[meta]
file_type = "machine_config"
config_version = "0.5"

[[machine]]
name = "cxbench"
type = "Ibm5160"
rom_set = "cxbench"
speaker = true
%s

    [machine.memory]
    conventional.size = 0xA0000
    conventional.wait_states = 0

    [[machine.video]]
    bus_type = "ISA"
    type = "CGA"
    clock_mode = "Dynamic"
''' % 'overlays = []')
    # main configuration: the benchmark runs this machine for a number of
    # CPU cycles (4.77 MHz: 79545 a frame), with the debug port on
    cyc = a.cycles or int(a.ticks * (95454 if a.pal else 79545) * 1.05) + 2000000
    t = open(os.path.join(a.out, 'martypc.toml')).read()
    t = re.sub(r'(?m)^#?terminal_port = .*$', 'terminal_port = 0xE9', t)
    t = re.sub(r'(?ms)^\[emulator\.benchmark\].*?(?=^\[)', '[emulator.benchmark]\nconfig_name = "cxbench"\n'
               'config_overlays = [%s]\nprefer_oem = false\nend_condition = "Cycles"\ntimeout = 600\n'
               'cycles = %d\n\n' % (', '.join(x for x in ('"cpu_v20"' if a.v20 else '', '"adlib"' if a.adlib else '') if x), cyc), t)
    open(os.path.join(a.out, 'martypc.toml'), 'w').write(t)
    print('payload %d bytes, %d blocks; run: martypc_headless --config_file %s --benchmark-mode'
          % (len(payload), len(blocks), os.path.join(a.out, 'martypc.toml')))


if __name__ == '__main__':
    main()
