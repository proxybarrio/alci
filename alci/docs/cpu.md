# CPU and coprocessor detection (task F1)

Done 2026-12-01. Measured on 86Box.

## 1. What was wrong

ELKS's detection (`arch/i86/boot/cputype.S`, marked "obsolete and
inaccurate" in its own header) told Intel from NEC with an interrupted
`REP LODSB`, a test that needs interrupts on; they were off, so every
8088 was reported as a V20 and every 8086 as a V30. Above the 286 it
stopped at "386 or later". The coprocessor was not looked at.

| 86Box machine | ELKS said | Alci says now |
|---|---|---|
| IBM XT, 8088 | V20 | 8088 |
| IBM XT, 8088 + 8087 | V20 | 8088, fpu 8087 |
| IBM XT, NEC V20 | V20 | V20 |
| Amstrad PC1512, 8086 | V30 | 8086 |
| IBM AT, 286 (+ 287) | 286 | 80286 (fpu 80287) |
| NEAT 286 + 287 | 286 | 80286, fpu 80287 |
| ECS 386 (+ 387) | 386+ | 80386 (fpu 80387) |
| SiS 471, 486DX | 386+ | 80486, fpu inside |
| SiS 5501, Pentium P54C | 386+ | Pentium, fpu inside |

## 2. How

In `setup` at boot, before the kernel starts:
- 8086 class (FLAGS bits 12-15 always set): 80186/188 by the shift count
  mask, as before; Intel against NEC by `AAD` with base 16 (Intel uses the
  base, NEC always 10); 8-bit against 16-bit bus by the prefetch queue
  length, as before.
- 286 by FLAGS bits 12-14, 386 and later by NT/IOPL, as before.
- 486: the AC flag (EFLAGS bit 18) can be changed. Pentium and later: the
  ID flag (bit 21) can be changed, then `CPUID` gives the family.
- Coprocessor: `FNINIT`, then `FNSTSW` and `FNSTCW` must give the reset
  values. On an 8086 class CPU it is an 8087; on a 486 or later it is
  built in; on a 286 or 386 the infinity test tells a 287 (+inf equals
  -inf) from a 387.

The results are in `arch_cpu` (codes 0-10: 8088, 8086, V20, V30, 80188,
80186, 80286, 80386, 80486, Pentium, Pentium Pro and later) and
`arch_fpu` (0 none, 1 8087, 2 287, 3 387, 4 built in), and in the boot
line: `PC/XT class cpu 8088 fpu 8087, ...`. Every existing test in the
kernel compares `arch_cpu` with `>=` or `<`, so the new codes above 7
behave as "386 or later" where that is what the code meant.

## 3. Choice of routines

On the 8088, 8086, V20, 186 and 286 there is nothing faster to choose for
the kernel's copies: `REP MOVSW` is already the best they have (the V20
and 186 add `INS/OUTS`, useful only to a direct IDE driver; Alci uses the
BIOS).

On 386 and later, `fmemcpyb` and `fmemcpyw` (block buffers to programs and
back) now copy 4 bytes at a time (`REP MOVSD`), chosen at run time by one
byte, `cpu_wide`. Cost on the 8088: one compare per copy, not measurable.
Gain, measured: about 4% on cached reads on the 386, none visible on the
486. The copies are not where the time goes; finding that is the first
step of F1b (profiling), before any other routine is rewritten.

## 4. Found on the way

- The Pentium machine `586` of the test tools (SiS 5501) boots Alci, but
  the first start of `init` fails and the kernel falls back to `sh`
  (`No ... - running sh`, with the name already overwritten). The same
  happens with XMS off and with the large reads off; the 386 and 486 are
  fine. To study (task F1c).
- On another Pentium board (Shuttle HOT-557, i430VX) the boot stops in
  `setup` with "Bad system header". To study with F1c.

## 5. Test tools

`t86.py` and `st86.py` have two new machines, `486` (SiS 471, 486DX 33 MHz,
4 MB) and `586` (SiS 5501, Pentium 75 MHz, 8 MB; its serial port is off by
default, so use `st86.py`), and `FPU=8087|287|387` adds a coprocessor.
