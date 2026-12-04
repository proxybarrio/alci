# langbench: C, tuned C and assembly on the 8088

Three hot routines of Alci, each built four ways and timed on MartyPC
(8088 at 4.77 MHz, CGA), to see how much each way of writing them is worth:

- `O2`: the kernels in C, `ia16-elf-gcc -O2`
- `Os`: the kernels in C, `-Os` (what `elkscmd` uses)
- `Osp`: `-Os`, then `peep.py` on the compiler's assembly
- `asm`: the kernels written by hand in 8086 assembly

The kernels (`kern.c`, `kern_asm.S`):

- **K1**, a text cell of the desktop on CGA 640x200: `comp_text` and
  `blit_bytes` of `contiki/ctk-gfx.c`, 6 screens of 80x24 cells.
- **K2**, a proportional letter ORed into a 1-bit canvas at any pixel: the
  plain path of Alci Write's `glyph1`; the assembly is its fast path.
  3000 letters.
- **K3**, a small Z80 interpreter, the core a ColecoVision emulator would
  need: 60000 Z80 instructions of a copy loop (13 opcodes, flags S, Z, C).

The driver (`main.c`) is the same in all four programs and always built
with `-Os`. Each kernel's time is its run minus a baseline run of the same
program, after a first run that puts the program in the buffer cache.
Every run prints a checksum of what it drew or computed: the four builds
must agree.

    bash alci/tests/langbench/build.sh
    bash alci/tests/langbench/run.sh      # -> work/langbench/results.txt

Other builds: `VARIANTS` for `build.sh` (name:flags:peep[:source]) and `V`
for `run.sh` (the names), for example the second round below:

    VARIANTS="Os:-Os:0 Osp:-Os:1 C88:-Os:0:kern88.c C88p:-Os:1:kern88.c C88O2:-O2:0:kern88.c asm::0" \
      bash alci/tests/langbench/build.sh
    V="Os Osp C88 C88p C88O2 asm" bash alci/tests/langbench/run.sh

## Results (3 Dec 2026)

Cycles of the 8088 at 4.77 MHz, kernel only; the line below is the speed
against `-Os`.

| kernel                  |      O2 |      Os |     Osp |     asm |
|-------------------------|--------:|--------:|--------:|--------:|
| K1 desktop text cells   | 34.4 M  | 37.1 M  | 33.8 M  | 20.2 M  |
|                         | 1.08x   | 1.00x   | 1.10x   | 1.83x   |
| K2 proportional letters | 47.3 M  | 44.7 M  | 42.0 M  | 13.6 M  |
|                         | 0.95x   | 1.00x   | 1.07x   | 3.28x   |
| K3 Z80 interpreter      | 21.5 M  | 26.8 M  | 26.5 M  |  7.5 M  |
|                         | 1.25x   | 1.00x   | 1.01x   | 3.56x   |

Checksums: the same in all four builds, for all three kernels.

Size of the three kernels: `O2` 1121 bytes of code, `Os` 946, `Osp` 950,
`asm` 970 bytes of code plus a 512-byte jump table for the Z80 opcodes.

Measured with an image built without LZSA packing of the kernel and of
the programs (the timings of the kernels do not depend on it).

## What the numbers say

- Hand-written assembly is 1.8 to 3.6 times faster than the best C build.
  The gap is widest where gcc keeps values on the stack instead of in
  registers (K3: all the Z80 registers are spilled, the `switch` becomes a
  chain of compares) and where it shifts by 8 with `shl %cl` (K2).
- K1 gains least because much of its time goes to writing CGA memory,
  which costs the same in every build.
- `-O2` against `-Os` is not one-sided: faster on the Z80 `switch`,
  slower on K2, and 18% bigger.
- `peep.py`, a first version with five rewrites, gives 7 to 10% on K1 and
  K2 for no extra size. Its rewrites: a shift by 8 turned into a byte move
  (44 cycles to about 13), constant addresses folded into the addressing
  mode, a copy through a dead register removed, moves into dead registers
  removed, stores into stack slots that nothing reads removed. Every
  rewrite is proved by a liveness analysis over the function's jumps; an
  instruction it does not know stops it.

## Second round (3 Dec 2026): options, a wider peephole, C for the 8088

Compiler options, all four builds with C kernels (speed against `-Os`):

| kernel                  | Os    | O2    | Os -mregparmcall | O2 -mregparmcall |
|-------------------------|------:|------:|-----------------:|-----------------:|
| K1 desktop text cells   | 1.00x | 1.08x | 1.01x            | 1.07x            |
| K2 proportional letters | 1.00x | 0.95x | 0.99x            | 0.94x            |
| K3 Z80 interpreter      | 1.00x | 1.26x | 0.90x            | 1.18x            |

`-march=i8088` gives the same code as `-mtune=i8086`. No option wins
everywhere: the gains have to come from the code.

`peep.py` gained three rules (`constreg`, `constslot`, `promote`: see its
header), and `kern88.c` holds the same kernels written in C with the 8088
in mind: work hoisted out of the loops as the assembly does it, bytes
reached as bytes, pixel rows unrolled, the Z80 opcodes dispatched through
a table of labels (GNU C). Same checksums in every build.

| kernel                  | Os    | Osp   | C88   | C88p  | C88 -O2 | asm   |
|-------------------------|------:|------:|------:|------:|--------:|------:|
| K1 desktop text cells   | 1.00x | 1.10x | 1.86x | 1.89x | 1.82x   | 1.84x |
| K2 proportional letters | 1.00x | 1.09x | 1.23x | 1.39x | 1.52x   | 3.25x |
| K3 Z80 interpreter      | 1.00x | 1.03x | 1.75x | 1.82x | 1.63x   | 3.52x |

Size of the kernels' code: `Os` 946 bytes, `Osp` 921, `C88` 1413 and
`C88p` 1416 (plus the 512-byte table of the Z80), `C88 -O2` 1821, `asm` 970
(plus its table).

- Writing the C for the 8088 is worth more than any option or peephole
  rule so far: K1 in C now matches the hand-written assembly, K3 gets
  half of the way.
- The peephole adds to it (K2 from 1.23x to 1.39x): gcc turns the byte
  accesses of a union back into shifts by 8, which `shift8` removes.
- The gap left in K2 and K3 is register pressure: the 8086 has seven
  usable registers and gcc keeps the Z80 registers and the letter's loop
  values on the stack. `promote` moves a slot only where a register is
  free, which here is seldom.
- Indirect jumps (`jmp *%ax`) make the liveness analysis assume every
  register is live, so some rewrites stop there.

## Third round (4 Dec 2026): a88

`kern.a88` holds the kernels in a88 (`alci/tools/a88`), a small language
for the 8088 whose statements each become the instructions they read as.
Same checksums in every build.

| kernel                  | Os    | C88p  | asm   | a88   |
|-------------------------|------:|------:|------:|------:|
| K1 desktop text cells   | 1.00x | 1.89x | 1.83x | 1.85x |
| K2 proportional letters | 1.00x | 1.39x | 3.27x | 3.28x |
| K3 Z80 interpreter      | 1.00x | 1.82x | 3.52x | 3.55x |

Code of the kernels: `a88` 973 bytes, `asm` 970 (both with the Z80's
512-byte table). Source lines without comments: `kern.a88` 152,
`kern_asm.S` 308, `kern.c` 102, `kern88.c` 117.

On a NEC V20 (`MPC_CONFIG=martypc-v20.toml`, MartyPC's `cpu_v20` overlay),
the `-m186` build (`a88v20`, shifts by a count) against the 8088 build:
1.01x, 1.01x, 1.00x, 948 bytes of code. MartyPC appears to time its V20
like the 8088, so a real V20 may gain more.

Correctness on random inputs, against the C kernels (`rnd.c`, every call
compared; the two Z80 interpreters stepped side by side through memories
of random bytes), for the a88 builds 8088, 186, auto and auto in the
medium model, on MartyPC's 8088 and V20:

    bash alci/tests/langbench/rndrun.sh 20

    VARIANTS="asm::0 a88::0 a88v20:-m186:0" bash alci/tests/langbench/build.sh
    V="asm a88" bash alci/tests/langbench/run.sh
    V="asm a88 a88v20" MPC_CONFIG=martypc-v20.toml bash alci/tests/langbench/run.sh

## Next steps

- `peep.py`: reallocate registers within a loop (free a register used
  only outside the loop, give it the loop's busiest slot); know the
  targets of a table of labels so that indirect jumps do not stop the
  analysis; then a pass over the whole of `elkscmd` and the desktop with
  the same checksums and timings.
- Rewrite the desktop's and Alci Write's hot paths in the `kern88.c` style
  where they are still plain C.
- A cycle counter for compiler output: each instruction annotated with its
  8088 cost, instruction fetch included, to find what to rewrite next.
