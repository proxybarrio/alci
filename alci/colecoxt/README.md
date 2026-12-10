# ColecoXT (working name)

Groundwork for a ColecoVision emulator for Alci that runs on a PC XT (8088)
and up. Game code is not interpreted: the Z80 ROM is translated ahead of
time into 8086 code. This step builds the two tools that translation needs.

On Alci and ELKS: `make` here (after `. ./env.sh` at the top of the tree)
builds the program `colecoxt`, the drivers `CXIO.BIN` and the video engine
`VIDEO.BIN` with the tree's toolchain and a88; `make install
DESTDIR=<root>` puts the program in `/bin` and its files, with the free
game in `games/`, in `/lib/colecoxt`, where the program looks for any file
not found in the current directory:

    colecoxt SPACE.CXT SPACE.COL

The translator (`pipeline.sh`) runs on the build machine, not on the PC.

## 1. Reference test bench (`tools/`)

- `z80cls.py`: classifies every Z80 instruction (length, control flow,
  flags read, flags definitely written).
- `coleco_ref.py`: runs a cartridge on a proven Z80 core (PyPI package
  `z80`, MIT) inside a minimal ColecoVision: own BIOS stub (a few bytes,
  no Coleco code), TMS9918 ports and VRAM, joystick driven by a fixed
  pseudo-random script, NMI every frame. Deterministic. Writes the PC
  trace, full registers for the first frames, per-frame RAM/VRAM hashes
  (what the 8086 translation will be compared against), and where every
  flag value read at run time came from.
- `tms_render.py`: draws a VRAM snapshot, to check by eye that the game runs.

## 2. Flag liveness in Datalog (`analysis/`)

- `export_facts.py`: explores the ROM from its entry points, pairs each
  `PUSH AF` with the `POP AF` that restores it (following calls), and
  writes facts.
- `flags.dl`: Soufflé program. Computes where each function returns,
  which flag writes are never read (dead), and safe points where no
  flag is live (NMIs will be delivered only there).
- `report.py`: statistics, plus checks against the real run: no flag
  read at run time may come from a write marked dead, every observed
  return and `PUSH AF`/`POP AF` pair must be predicted.

## Test games

`space_attack`, `viboritas`, `brinquitos` from the CVBasic examples
(BSD licence, Oscar Toledo G.), compiled with CVBasic and gasm80.
One minute of play each (3600 frames).

## Results

See `RESULTS.txt`. Summary over the three games:

- 88-92% of executed flag computations are dead.
- S, H, P/V and N are dead in 98-100% of executed writes. What is left
  is almost only Z and C, which the 8086 produces itself with the same
  meaning for most arithmetic and logic instructions.
- Safe points cover 73-82% of executed instructions; the longest
  stretch without one is 88 instructions (a few scanlines of NMI delay).
- 0 soundness violations, 0 unpredicted returns or PUSH/POP pairs.

## 3. Translator (`translator/`)

- `z80terms.py`: Z80 decoder producing Prolog terms.
- `export_pl.py`: facts for one game (instructions, needed and
  pass-through flags per instruction, address table, NMI poll points).
- `translate.pl` (SWI-Prolog): one rule per Z80 instruction form gives
  8086 code, the flags it clobbers and the flags it provides; a generic
  rule protects flags that must pass through (LAHF/SAHF, with OF kept
  apart when P/V is an overflow, or a merge). Output: NASM source with `cpu 8086`.
- `peephole.py`: a pass over the output that drops reloads of IY (kept in
  memory) where SI still holds it, in straight-line code and at labels
  reached only from places where it does.
- Routines written by hand: a build folder may hold `hand.pl` (`hand(Addr).`
  facts) and `hand.asm`; the translation of each such address jumps to
  `h_Addr` in `hand.asm`, which leaves through labels of the translation
  with the Z80 state the translation has there. `cosim.py` runs the
  reference on to the label the 8086 reaches, then compares as usual.
- Fixed register mapping: A=AL, BC=CX, DE=DX, HL=BX, Z80 SP = 8086 SP,
  DS=SS = Z80 address space, so `(HL)` is `[bx]` and PUSH/POP are native.
  CALL pushes the Z80 return address; RET jumps through a 64 KB table
  indexed by 2 x address, read as `[es:bp+si]` with no flag changes.
- NMI: delivered only at safe loop heads (no flag live) and at HALT.
- `rt_test.asm`: test runtime. The video chip (TMS9918) is emulated in
  the runtime itself (section 7); sound and controller ports go out to
  the harness.
  Runtime routines are entered with a JMP and the return address in BP
  and never touch the 8086 stack, which is the Z80 stack: games may read
  the free area below SP (a random seed, a RAM test) or a return address
  just popped, and find it as the Z80 left it. Flags are saved with
  LAHF/SAHF; OF (P/V after arithmetic) with JNO and an ADD that does or
  does not overflow.
- The address table is not in the code segment: the translator writes
  the (address, label) pairs to `game.tbl` and `tools/mktable.py` turns
  them, with NASM's map file, into `table.bin`, the 64 KB image the
  loader puts in ES.

## 4. Co-simulation (`tools/cosim.py`)

Runs the translated 8086 code in Unicorn and the reference Z80 side by
side, with the same NMI rule. Before every Z80 instruction it compares
A, BC, DE, HL, SP, PC and every flag that is read exactly later; at
every frame it compares RAM and VRAM.

Result (one minute of play each, see `runs/cosim.txt`): Space Attack
4,430,311 instructions, Viboritas 3,346,758, Brinquitos 4,387,538, all
identical, 3600 of 3600 frames identical.

Speed, CPU only, no video yet (bus-cycle estimate, a lower bound): about
4 8088 cycles per Z80 T-state. Average frames fit a 4.77 MHz XT; the
heaviest 1% need about 3x the budget. The hot spots are VDP transfer
loops (OUTI, OUT in loops) going through runtime calls.

## 5. Commercial cartridges with the real BIOS (private tests)

The bench and translator also take the console's own BIOS (`--bios`):
the console boots from address 0, BIOS code is translated together with
the cartridge. Added for this: IX = DI (so `(IX+d)` is `[di+d]`), IY in
memory, P/V read as parity or overflow according to what defined it, DAA
or DAS according to N, LD A,R, RLD/RRD, INI/INIR, the real carry left by
OUTI/INI, RET used as a jump, HALT with live flags.

Eleven commercial cartridges (not distributed) pass lock-step
co-simulation, every frame of RAM and VRAM identical (two to sixteen
million instructions per game in 30 seconds). Later additions: IN/OUT
through (C), CPIR, BIT's S flag, a FLAGS-word merge when P/V is an
overflow that must survive, explicit jumps past overlapping
instructions (code that jumps into the middle of another instruction).

Survey of a full library of 140 commercial cartridges (private tests,
real BIOS, keypad pressed to start a game): all 140 now pass lock-step
co-simulation with every frame of RAM and VRAM identical (2.5 to 6
seconds of play each). The first survey stopped at 123; the 17 others
needed the pieces of section 6 (RAM mirrors, guarded stores, the
interpreter for code run from RAM), the stack-free runtime (games that
read below SP), PUSH AF/POP AF pairs taken from the reference run where
the static walk gives up (a register-saving helper entered with
EX (SP),HL), and leaving erased ROM out of the exploration (two
cartridges whose translation did not fit in one 8086 segment). Earlier
additions for the survey: LD A,I / LD I,A, EI/DI tracking (IFF2),
CPI/CPD and P/V as "BC not zero" in OF, constant H values set
explicitly when read (logic ops, BIT, CB shifts, ADD HL/IX/IY with H).

Cost measure: a loop iteration that changed no byte of memory, wrote
no port and left the Z80 registers as they were is counted as waiting
(on a slower CPU it just runs fewer times); everything else is work,
VRAM writes of the emulated video chip included. With the work of
section 7, over the 140 cartridges (200 frames each): average work per
frame has a median of 14 000 8088 bus cycles and a 90th percentile of
109 000 (budget: 79 545 at 4.77 MHz, 133 333 at 8 MHz). The heaviest
ten spend 130 000 to 220 000 cycles on a typical frame; most of it is
BIOS routines that fill or copy VRAM a byte at a time, which an own
BIOS written in 8086 code will do with string instructions. Places that
push F with PUSH AF and read it back as data (POP into another
register, EX (SP),HL) are listed by the bench, which aligns that byte:
the bits that differ are undocumented ones or flags nobody reads
afterwards.

## 6. RAM mirrors, guarded stores, fallback interpreter

RAM mirrors. The console's 1 KB of RAM repeats eight times over
6000h-7FFFh and some games use several copies at once, stacks included.
The translated program keeps a single copy: a 1 KB region chosen per
game so that every stack stays contiguous in it (a stack may straddle a
mirror boundary) and as many accesses as possible fall inside it.
Absolute addresses are moved into the copy at translation time, SP is
moved when it is loaded from a register, and the few pointer accesses
the reference run saw outside the copy get an address fix at run time.

Stores outside RAM. Writes to ROM or to unmapped space are lost on the
console; some games and BIOS calls do it and read the area back. Stores
the reference run saw going there are guarded, absolute stores outside
RAM are dropped.

Erased ROM. Runs of FFh decode as RST 38h; when never executed they are
left out of the static exploration as padding.

Fallback interpreter (`translator/gen_interp.py` generates
`interp.asm`). A Z80 interpreter in 8086 assembly, one handler per
opcode (all documented instructions, IX/IY halves, DDCB forms). It keeps
the Z80 state where the translated code keeps it and runs on a private
8086 stack, so control passes both ways: any address with no translated
code (code copied to RAM, a jump vector in RAM, self-modifying code, a
path never seen in the reference run) lands in the interpreter, which
hands back to translated code as soon as it reaches an address the
table knows. Memory writes outside RAM are ignored, as on the console.
It takes about 18 KB of the 64 KB code segment (CB-prefixed
instructions are decoded generically rather than with 512 handlers).
It is tested on its own by running whole games with no translated code
at all (`interp_only.py`) in lock step with the reference: identical for
every game tried, at about 40 8086 instructions per Z80 instruction.

## 7. Video chip in the runtime, and speed

The TMS9918 is emulated by the runtime. Its 16 KB of VRAM sit at
DS:2000h-5FFFh, a range the ColecoVision leaves empty, so a write to
the data port is five instructions inline in the translated code, with
no call. The control-port flip-flop and the read-ahead buffer cost
nothing per byte: the flip-flop is known to be reset when the VRAM
address moved since the first control byte, and the read-ahead buffer
always holds the byte just below the address except right after a write
address is set, which is the only moment it is saved. For the renderer
the runtime marks the 64-byte chunks of VRAM written since the last
frame drawn (a map of 256 bytes in its scratch corner); a range closes
when the program sets a new address, so writing a byte costs nothing
extra, and the map cannot fill up however long the renderer waits. Stores into 2000h-5FFFh by the program itself are caught
by the store guards of section 6, and the interpreter ignores them.

Speed work so far:

- `OUTI`/`INI` looping on itself (through NOPs, JR NZ or JP NZ) is
  translated as one block transfer (`OTIR`/`INIR`).
- A small forward analysis finds the value of C where a port is reached
  through it; when it is the VDP data port, `OUT (C),r`, `OUTI` and
  `OTIR` become direct VRAM accesses with no port decoding.
- Conditional jumps whose target turns out to be close after a first
  build become 8086 short jumps in a second build (the code only
  shrinks, so they stay in reach).
- The NMI-pending flag and the hot VDP state live in DS, saving a
  segment prefix at every poll and VRAM access.
- Code the reference run executed but the static walk could not reach
  (code entered only through a jump vector in RAM) is explored and
  translated instead of being left to the interpreter.

The cost measure counts VRAM writes as work: it now includes the
emulated video chip, which the earlier figures did not.

## 8. Video engine (`video/`)

Written in a88 (`video/video.a88`, about 1,500 lines; built by
`video/build.sh` with `vhead.S`, the fixed head that the runtime and the
loaders read, and the tables of `gen_tables.py`). The first version, in
NASM, stays in `video/nasm/` as the reference it was checked against (it reads the older range log, so it no longer runs with the current runtime). A
code segment of its own (`VIDEO.BIN`, about 26 KB), entered once per
frame with a far jump from the runtime, which switches to a stack of its
own so the Z80 stack is untouched, and left with a far jump back. The
runtime asks for a frame through the same flag the safe points already
poll (bit 1: a frame to draw, every frame; bit 0: the frame interrupt), so
frames are drawn also while a game keeps the interrupt off; HALT waits in
the runtime and draws meanwhile.

The common core decodes the TMS9918 mode (Graphics I and II, Text,
Multicolor, blanking), reads the map of VRAM chunks written, and keeps
shadow copies of what is on screen (names, patterns, colours) so that a
cell is drawn again only when what it shows changed. Sprites: at most four
on a line, lower number in front, transparent colour, early clock,
magnification. Sprites are compared with those on screen by content, so a
game that turns the order of its table round every frame (against
flicker) does not make them all count as changed: only the cells under
sprites that changed or went (and under sprites whose shape changed in
the pattern table, checked against a shadow copy) are drawn again, and a
sprite is painted again when it changed or a cell under it was drawn.
Sprites whose boxes overlap, and frames with more than four on a line,
take the safe way (all of them), since their order matters there; which
sprites overlap is carried over from the last frame for those that did
not change, so only pairs with a changed sprite are tested, and a small
bit filter skips the search for sprites that moved.

In Graphics I on CGA 320x200 each pattern is kept as drawn (16 bytes) and
a cell that shows it is a copy; the cells that show each pattern are kept
in lists, so a pattern that changes marks its cells without a search of
the name table; a map of which tables each 256-byte page of VRAM holds
lets a written range be checked only against the tables it can touch.

On CGA 320x200 with no sprite limit and sprites up to 16 pixels, sprites
are drawn the save-under way: the screen bytes under each sprite are
saved as it is painted (an 8x8 sprite in one pass: read, save, mask,
write) and put back before the next drawing, the last painted first; the
cells are drawn again only for what changed in VRAM. Each cell reaches the
drawing module as pointers to its 8 pattern bytes and colour bytes; Text
and Multicolor screens are turned into the same form.

Drawing modules, chosen at start:

| mode | display | picture |
|---|---|---|
| 0 | CGA 320x200, 4 colours (standard) | full size; the palette and the colour map are chosen per game by `tools/cga_palette.py` from pictures of the reference run |
| 1 | CGA 640x200, monochrome | full size, each pixel two dots dithered by brightness |
| 2 | CGA 160x100, 16 colours (text mode with half blocks) | halved both ways |
| 3 | EGA 320x200, 16 colours | full size |
| 4 | VGA 320x200, 256 colours | full size, the exact TMS colours |

The display mode itself (BIOS video mode, CGA palette port, CRTC values
for 160x100, VGA DAC) is set by the drivers (`pc/cxio.a88`). An option
skips 1-3 frames between two drawn, for slow machines: the chunks written
stay marked. The drivers can also hold a frame back (byte 29h of
VIDEO.BIN, set by the timer while the game is behind). Another (bit 2 of the options byte) lifts the limit of four
sprites a line: no flicker, and on CGA each sprite is painted in one pass
with tables (8 pixels to the 3 screen bytes they cover, one read and one
write of video memory each).

Checking: `tools/tms_oracle.py` is an exact TMS9918 picture (sprite rules
included) and `tools/screens.py` turns it into what each mode must leave
in video memory. With `--video N` the bench loads the engine and, every
time a frame is drawn, compares the whole of video memory with it, byte by
byte. For EGA the bench models the card (planes, map mask, latches, bit
mask, write modes 0 and 2), so this mode is checked too; it still has to
be tried on a real card or 86Box/MartyPC. The a88 engine has given
pictures identical to the reference on every frame drawn, sprites
included: all five modes on one cartridge for 1150 frames, well into the
game; mode 4 on a second one for 1000 frames; and 300-700 frames of other
cartridges in modes 0 to 4 (eight cartridges in all). It moves about 3%
more bytes over the bus than the NASM version, mostly registers that the
subs save on entry; the listing of a88 (`-l`) shows where.

Two findings on the way. Unicorn, the x86 emulator of the bench, returns
to the wrong place after a far call when memory hooks are on (far jumps
are fine): hence the far jumps both ways. And with the real BIOS the
first 10-12 seconds are the BIOS title, so a short reference run never
reaches the game, which the BIOS enters through the cartridge header with
an indirect jump: the header's entry points (start, RST and NMI vectors)
are now explored statically from the start, and the slots the BIOS
shares with the first 8 KB of the cartridge in the address table get
stubs (a flag-free test: CX = SI - X is 0 or 8000h, JCXZ).

## 9. VRAM block transfers

The heaviest cartridges spend their time moving bytes to and from the
video chip, much of it in BIOS routines. Three idioms now run as one
8086 block instruction on the emulated VRAM:

- OTIR to the VDP data port (and OUTI loops turned into OTIR): `rep movsb`
  into VRAM when the run does not wrap past 3FFFh, the byte loop otherwise.
- INIR from the VDP data port: `rep movsb` out of VRAM, keeping the
  read-ahead rule (byte k is VRAM[address-1+k]); the byte loop when the
  first byte is the latched one or the run wraps.
- The fill loop `LD A,C / OUT (data),A / DEC DE / LD A,D / OR E / JR NZ`
  (the shape of the BIOS FILL_VRAM loop, and of some games' own):
  `rep stosb`, then on at its `LD A,D` with DE=0, so the flags come from
  the original code. The bench runs the reference to the same point.

The bench runs the reference through such a loop in one step only when
the 8086 does too: code that the interpreter runs takes these loops one
byte at a time (a bench mistake that showed up after 660 frames of one
cartridge, with a 16 KB fill reached through the interpreter).

On the two heaviest cartridges measured the cost per frame went down by
6% and 15%; the rest of their time is real Z80 work. The bench also no
longer counts writes to the controller mode ports (80h, C0h) as work, so
games that poll the controllers while waiting for the frame show their
waiting loops.

Code size: exploring the cartridge header from the start (section 8)
finds much more code, and one cartridge of the library no longer fit one
8086 segment (74 KB). The build scripts now redo such a build with an
instruction budget (`tools/budget.py`, `export_pl.py --max-insns`): the
longest stretches of code the reference run never executed are left to
the interpreter until the code fits, with room for the PC side. That
cartridge then fits in 62 KB with about 6,500 instructions interpreted
when reached. A second code segment would remove the limit; for now this
keeps every cartridge correct, and longer reference runs make the
interpreted part smaller.

Library regression after these changes (header exploration, block
transfers, budget): all 140 cartridges identical to the reference for
200 frames (RAM, VRAM, registers, flags), one of them with the budget.

## 10. On a PC: CXIO.BIN, `pc.asm`, GAME.CXT, loaders

The PC hardware is driven by `pc/cxio.a88`, written in a88 (the 8088
language of Alci) and built by `pc/build.sh` as a flat module (`a88
-mflat`), `CXIO.BIN`: code and data in one segment, entries at 3 * k
far-called by the loaders, about 1.8 KB with the two handler stacks:

- frame clock: PIT channel 0 at 60 Hz on IRQ 0. Each tick sets the VDP
  frame flag and the runtime's flags in the Z80 space (frame to draw;
  frame interrupt when the game enables it). On DOS the old 18.2 Hz
  handler is still called at its own rate, so the clock keeps time.
- controllers: the keyboard on IRQ 1. Arrows or numeric keypad 8 4 6 2:
  joystick; Ctrl, Space or Z: left fire; Alt or X: right fire; 1-9 and 0
  on the top row: keypad, `-` or keypad `*` is `*`, `=` or Enter is `#`.
  Esc ends the game at the next frame.
- sound: the game's SN76489 bytes wait in a 64-byte queue and are played
  at each tick: on the PC speaker (the loudest tone channel, PIT
  channel 2), or as they are on the same chip of a Tandy 1000 / PCjr
  (port C0h), or on the OPL2 of an AdLib or Sound Blaster (port 388h:
  three two-operator voices, the noise on the snare drum); or none. A
  video engine can pick the speaker's note itself (its option bit 5: the
  driver far-calls the routine named at offset 2Eh of its head every
  tick, AX the PIT divisor).
- display: the BIOS mode and registers each mode needs (section 8), and
  the adapter test for the menu.

`translator/pc.asm` (NASM, PC build of the runtime with `-DPC`) keeps
what the translated code touches directly and what runs on the Z80's
stack, which it must not use: the bytes shared with the loader and the
drivers (parameters, controller bytes, the sound queue), the controller
and sound ports, the way in (`pc_start`) and the way out on Esc. The
interrupt handlers move to stacks of their own before saving anything
(`interrupt proc ... stack(...)`), so only the CPU's own 6 bytes land
below the Z80 SP; on DOS the timer handler passes the old 18.2 Hz one
with `goto far`. The drivers have no `asm` lines.

`tools/mkcxt.py` packs a build as GAME.CXT: the PC code, its address
table, the colour maps of the five modes (the CGA one chosen per game by
`cga_palette.py`) and, for a cartridge that does not call the BIOS, the
small BIOS stand-in. The cartridge and the console BIOS are not in it:
the loader reads them from the user's own copies. `pipeline.sh` and
`retranslate.sh` end by writing it.

Loaders (both load GAME.CXT, the cartridge, the BIOS when needed,
VIDEO.BIN and CXIO.BIN):

- `loader/colecoxt_dos.asm`: `COLECOXT.COM` for DOS, about 2 KB.
- `loader/colecoxt.c`: the same in C, for ELKS-family systems
  (`ia16-elf-gcc -mcmodel=small -melks-libc -Os`, about 5.7 KB) and DOS
  (OpenWatcom, or gcc-ia16 with a DOS library). Under ELKS the game owns
  the timer and the keyboard while it runs, as DOS games do, and gives
  them back on Esc.

      COLECOXT GAME.CXT CART.COL [-b BIOS.ROM] [-m 1-5] [-s 0-3] [-n] [-l] [-t] [-a] [-q] [-f] [-v VIDEO.BIN]

  Without `-m` a menu asks for the display mode (1 CGA 320x200 standard,
  2 CGA mono, 3 CGA 160x100, 4 EGA, 5 VGA) and marks the adapters not
  found. A GAME.CXT brings the video options that suit its game
  (`mkcxt.py --vopts`); `-s` (frames skipped), `-n` (no limit of four
  sprites a line) and `-l` (the chip's limit) change them. `-t` uses the
  Tandy/PCjr sound chip, `-a` an AdLib or Sound Blaster, `-q` turns sound off, `-f` prints at the end the
  speed the game ran at (its frames against the 60 Hz clock), `-p` runs
  at 50 frames a second as the European (PAL) console.

`tools/pcsim.py` is a small IBM PC around a GAME.CXT: the timer and the
keyboard as real interrupts through the vector table, INT 10h, the PIT,
the speaker and the video registers, and with `--com` a small DOS that
runs `COLECOXT.COM` itself (files, memory, menu). Every frame drawn is
compared with the exact picture of the VRAM at that moment, and after Esc
the machine must be back as the loader left it. It found one real bug at
once, in the first, NASM version of the handlers: they saved only AL
before switching stacks, and an interrupt arriving inside the video
engine corrupted AH. With the a88 drivers all five modes pass through
the DOS loader, the controller bytes follow the keys, the speaker and the
Tandy chip get the game's sound, and Esc gives the machine back. Real machines and emulators (MartyPC, 86Box) are the
next step.

## 11. Speed on an XT

`tools/marty/` runs a GAME.CXT on MartyPC, a cycle-exact emulator of the
IBM 5150/5160 (headless build, benchmark mode). `mkbench.py` makes a copy
of a MartyPC install with an XT, CGA and 640 KB, and a small stand-in BIOS
ROM (`cxbench.asm`) that loads the payload (game, address table,
cartridge, BIOS, VIDEO.BIN, CXIO.BIN) from an option ROM, scripts the
controller from the game's own frame count, stops after a number of
ticks and prints on port E9h the ticks, the frame interrupts the game
took, the drawings and the engine's counters. `--v20` puts a NEC V20 in.
A cycle profile per address (from a local MartyPC change, not part of
this repository) shows where the time goes.

What the measurements changed:

- The frame interrupt is raised when a game turns the interrupt on while
  the frame flag is up, as the chip does. Without it a game that keeps
  the interrupt off while it works waited for the next tick that found
  it on.
- When a game falls behind the 60 Hz clock, the interrupts it missed are
  owed (two at most) and given at the next HALT instead of waiting for a
  tick; and when it is slow it gets one drawing per frame of its own.
- The log of VRAM ranges became a map of 64-byte chunks: marking a range
  is cheaper than keeping a list, the engine handles each run of marked
  chunks once per drawing (comparing with its shadow copies, as before),
  and a game that writes the same places every frame no longer fills a
  log between two drawings.
- Loops that only wait for a flag in RAM (the frame interrupt sets it) are
  found at translation time and checked by `rt_wait_poll`. Giving a late
  game its owed frame interrupts there made the count of interrupts reach
  the console's, but the game's own loop, which moves the action, went
  slower: the count of interrupts is not a measure of speed.
- A game whose frame interrupt only sets a flag that its main loop waits
  for can name that flag (`FRAMEFLAG`, `FRAMEBIT`, defined before the
  runtime, with `OWEDWAIT`). An interrupt that comes while the flag is
  still up is then kept for the loop's next wait, so each pass of the
  loop gets one interrupt as on the console, and ticks lost while the
  game was busy (up to 20) are given at its waits: the game catches up
  with the clock after a slow stretch. On one cartridge this took the
  real speed from about 72% to about 84%, at more drawings a second.
- With save-under sprites (Graphics I on CGA 320), the cells to draw that
  lie under no sprite, where it was or where it goes (with the screen
  bytes saved past its right edge), are drawn before the sprites are taken
  off the screen: on a screen written while it is shown, the sprites are
  missing for a much shorter time (no more flicker of still sprites drawn
  over each other), at about 2% of the speed.
- The game's sound bytes are played one frame of the game a tick (each
  frame interrupt given marks where its sound ends), so a game that runs
  in bursts keeps an even tempo.
- When the game is behind, the timer holds the drawing back so the time
  goes to the game, with at least one drawing every 8 frames (7.5 a
  second at 60 Hz); when it keeps up every frame can be drawn.
- A routine of the shape PUSH AF / address DE for a write / POP AF /
  OUT (data),A / RET is translated as one call (`rt_vwb_de`) with the
  same effects on the registers, the stack memory and the VDP; so is an
  address set from DE or HL (LD A,E / OUT (ctl),A / LD A,D / OUT (ctl),A,
  `rt_vset_de`, `rt_vset_hl`), found in the BIOS block routines too.
- Back edges whose flags are live get a poll that keeps the flags (a
  wait loop on a RAM bit with the carry live had none, and the game
  froze there).

`mkbench.py --frames N` stops after N frames of the game, so the speed
(frames over ticks) is measured on the same stretch of the game every
time; `--seed` changes the scripted joystick, for an average over several
stretches of play (a change of timing alone already sends a game down
another path, so one stretch can mislead by a few points).

On a cartridge with many moving sprites that turns its sprite table round
every frame. Measured as the passes of the game's own main loop (for a
cartridge whose loop waits for the frame interrupt) against the console's
in the same time, a cartridge with many moving sprites runs at about 45%
on a 4.77 MHz XT with CGA (16 drawings a second), and about 60% with very
few drawings: its main loop alone costs about 1.4 frames of the XT. An
earlier count of frame interrupts taken overstated the speed and is not
used any more.

## Run

    python3 tools/coleco_ref.py GAME.rom --out runs/GAME --frames 3600
    python3 analysis/export_facts.py GAME.rom runs/GAME/trace.pc --out runs/GAME/facts
    souffle -F runs/GAME/facts -D runs/GAME/out analysis/flags.dl
    python3 analysis/report.py runs/GAME

or everything at once: `./pipeline.sh GAME.rom NAME` (translation,
NASM, `mktable.py`, palette, `runs/NAME/NAME.cxt`), then
`python3 tools/cosim.py GAME.rom runs/NAME` (add `--video 0-4` for the
video engine) and `python3 tools/pcsim.py runs/NAME/NAME.cxt GAME.rom
--mode 0-4 --com COLECOXT.COM`. Video engine and drivers:
`A88=path/to/a88.py video/build.sh` and `A88=path/to/a88.py pc/build.sh`
(with `flat.ld` from a88's folder in `pc/`); DOS loader:
`nasm -f bin -o COLECOXT.COM loader/colecoxt_dos.asm`.

Needs Python 3 with `z80`, `unicorn` and `Pillow`, Soufflé 2.4,
SWI-Prolog 9 and NASM; for the video engine, the drivers and the ELKS
loader, gcc-ia16 and a88 (in the Alci tree, `alci/tools/a88`).
