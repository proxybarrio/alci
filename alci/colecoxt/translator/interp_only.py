"""Write a game.asm with no translated code: everything runs in the
interpreter. Used to test the interpreter against the reference, game by game."""
import argparse
import re

ap = argparse.ArgumentParser()
ap.add_argument('game_pl')
a = ap.parse_args()
txt = open(a.game_pl).read()
entry = int(re.search(r'^entry\((\d+)\)', txt, re.M).group(1))
nmi = int(re.search(r'^nmi_entry\((\d+)\)', txt, re.M).group(1))
m = re.search(r'^ram_base\((\d+)\)', txt, re.M)
rb = int(m.group(1)) if m else 0x7000
print('; interpreter-only build: no translated code')
print('cpu 8086\nbits 16\nz80_ram_base equ 0x%04x' % rb)
print('z80_scratch equ 0x%04x\nsection .text' % (0x6000 if rb >= 0x6400 else 0x7e00))
print('z80_entry:\n    mov si, 0x%04x\n    jmp rt_interp' % entry)
print('z80_nmi:\n    mov si, 0x%04x\n    jmp rt_interp' % nmi)
open(a.game_pl.rsplit('/', 1)[0] + '/game.tbl', 'w').close()
