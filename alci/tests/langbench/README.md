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

## Next steps

- `peep.py`: keep values in registers across loops (the main loss in
  K2 and K3), shifts by small constants without CL, and a pass over the
  whole of `elkscmd` and the desktop with the same checksums and timings.
- A cycle counter for compiler output: each instruction annotated with its
  8088 cost, instruction fetch included, to find what to rewrite next.
