# a88: a small language for the 8088

a88 is for the routines where every cycle counts: drawing, decoding,
emulation. It is translated to 8086 assembly (GNU as, AT&T syntax) that
links with the gcc-ia16 programs of Alci (small model, arguments on the
stack, results in `ax`).

    python3 alci/tools/a88/a88.py [-m8088 | -m186] [-DNAME=value] [--as ia16-elf-as] in.a88 -o out.s
    ia16-elf-as --32-segelf -o out.o out.s

In `elkscmd`, a program's `.a88` file builds like a `.c` file (rule in
`elkscmd/Makefile-rules`; `A88FLAGS=-m186` for a V20/80186/80286 build).
`-DNAME=value` sets a constant, as `const NAME = value;` would.

The idea: every statement becomes the instructions it reads as, so the
code is as fast as hand-written assembly, while the language does the
chores that make assembly long and easy to get wrong:

- variables named and kept in registers, checked so that two of them
  never share a register and no statement overwrites one by a side effect
  (`lodsb` into `al` while a variable lives there is refused);
- arguments by name; reading one after `bp` has changed is refused;
- `if` / `else`, `while`, `do ... while`, `loop`, `forever`, `break`,
  `continue`, `&&`, `||`: one compare and one jump each;
- `repeat N as i { }`: unrolled, with `i` a constant in each copy;
- jump tables, macros, constant tables;
- the entry and exit code: `si`, `di`, `es`, `ds` are saved only when the
  routine writes them;
- conditional jumps that would be out of reach (127 bytes) get a stepping
  stone nearby, instead of the assembler's slower jump over a jump;
- one source, two CPUs: `-m186` (NEC V20/V30, 80186, 80286) uses their
  shifts by a count and `push` of a constant.

Nothing is hidden: no temporary registers, no calls, no stack variables
the source does not name. When something cannot be one instruction the
translator says so instead of working around it.

## Results (`tests/langbench`, MartyPC, 8088 at 4.77 MHz)

The three kernels of `tests/langbench` (desktop text cells, proportional
letters, a Z80 interpreter), speed against C `-Os`, same checksums:

| kernel                  | C -Os | C for the 8088 + peephole | assembly | a88   |
|-------------------------|------:|--------------------------:|---------:|------:|
| K1 desktop text cells   | 1.00x | 1.89x                     | 1.83x    | 1.85x |
| K2 proportional letters | 1.00x | 1.39x                     | 3.27x    | 3.28x |
| K3 Z80 interpreter      | 1.00x | 1.82x                     | 3.52x    | 3.55x |

Code: a88 973 bytes, assembly 970. Source without comments: a88 152 lines,
assembly 308, C 102, C for the 8088 117.

On MartyPC's NEC V20 the `-m186` build is 1% faster than the 8088 build
(fewer bytes); MartyPC appears to time the V20 like the 8088, so a real
V20 may gain more.

## The language

    const WC = 62;                          // constants, and tables of them
    const ROW[] = { 0, 0x2000, 80, 0x2050 };
    extern byte font8[], rowbg[];           // C data: byte, word, or far
    extern word offs[];                     // (a 4-byte far pointer)
    extern far strip;

    macro NEXT { bl = byte[pc]; ++pc; }     // pasted where NEXT; is written

    proc name(byte c, word x)               // a routine C can call
    {
      var p: di, a: al;                     // variables live in registers
      free a;                               // the register is free again
      ...
    }

Operands:

- a register (`ax` ... `dh`, `si`, `di`, `bp`, `es`, `ds`), a variable,
  an argument;
- a constant (`12`, `0x3ff`, `'?'`, `WC * 2`, `ROW[3]`) or an address
  `&sym`, `&sym[bx + 4]` (into a register: `MOV` or `LEA`);
- memory: `sym[index]`, `byte[index]`, `word[index]`, with a segment in
  front if needed: `es:byte[di + 0x2000]`. The index is a sum of at most
  one of `bx`/`bp`, one of `si`/`di`, and constants, counted in bytes.

Statements:

    x = y;                  x = y + z - 4 & 0xff;   // left to right, in x
    x += y;  x -= y;  x &= y;  x |= y;  x ^= y;  x <<= n;  x >>= n;
    ++x;  --x;              x = ~y;  x = -y;  x = ~(x | y);
    a = b = y + 1;          // y + 1 into b, then b into a
    ah = flags;  flags = ah;  ax = sext(al);      // LAHF, SAHF, CBW
    swap(a, b);  push(x);  pop(x);  les(di, far_ptr);  rcl(x, 1);
    lodsb; lodsw; stosb; stosw; movsb; movsw; rep_movsb; rep_stosw; cld; ...
    if(c) { } else { }      while(c) { }      do { } while(c);
    loop { }                forever { }       repeat 8 as r { }
    break;  continue;  return;  goto label;  goto table[bx];  label:
    table ops default other { 0x01: op01, 0x20: op20 }
    asm "raw assembly";

Shifts by a constant become that many shifts by one on the 8088 (a
shift of a word register by 8 becomes a byte move); `x <<= cl` shifts by
`cl`. Adding or subtracting 1 becomes `INC` or `DEC`, which leave the
carry alone. `x = 0` becomes `XOR`, which changes the flags.

Conditions: `a == b`, `!=`, `<`, `>`, `<=`, `>=` (unsigned), `s<`, `s>`,
`s<=`, `s>=` (signed), `a & b` (any bit in common), `a` (not zero),
`!c`, `(--x)` / `(++x)` (the step, then not zero), `carry`, `zero`,
`sign`, `overflow` (the flags as the last statement left them), joined
by `&&` and `||`.

## Tests

    python3 alci/tools/a88/test.py

Small programs and the exact instructions each must become, and mistakes
the translator must refuse.
