# a88: a small language for the 8088

a88 is for the routines where every cycle counts: drawing, decoding,
emulation. It is translated to 8086 assembly (GNU as, AT&T syntax) that
links with the gcc-ia16 programs of Alci (small model, arguments on the
stack, results in `ax`).

    python3 alci/tools/a88/a88.py [-m8088 | -m186 | -mauto] [-msmall | -mmedium] \
        [-DNAME=value] [--as ia16-elf-as] in.a88 -o out.s
    ia16-elf-as --32-segelf -o out.o out.s
    python3 alci/tools/a88/a88.py --runtime [-mmedium] -o a88rt.s     # for -mauto

`-m8088` (the default) runs on every PC. `-m186` uses the instructions
of the NEC V20/V30, 80186 and 80286 and must never run on an 8088.
`-mauto` builds each routine both ways behind a two-instruction choice:
the program calls `a88_init()` once (from `a88rt.s`), which tells the
CPU apart as Alci's kernel does; until then, or on an 8088, the 8088
build runs. `-mmedium` makes far routines for programs built with
`-mcmodel=medium`.

`-mauto` has a price: twice the code and the jump tables, and the choice
at every call (on the langbench kernels, 3% on the text cells, which are
called once a cell, 1% or less on the others). Where one CPU is known
beforehand, `-m8088` or `-m186` alone is smaller and faster.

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
  shifts by a count and `push` of a constant; `-mauto` carries both and
  picks at run time;
- flow checks, following every jump (see below).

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
    extern cs word mode;                    // lives in the code segment: read as cs:mode
    data word tone[3] = {0, 0, 0};          // data of a88's own, in .data
    data cs byte dbl[256] = {0, 2, 4};      // ... or in the code segment; the rest is 0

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
- a constant (`12`, `0x3ff`, `'?'`, `WC`, `ROW[3]`, and in brackets
  `(WC * 2)`) or an address `&sym`, `&sym[bx + 4]` (into a register: `MOV`
  or `LEA`). Outside brackets a constant is one value: `x = y | 1 + 2`
  is `(y | 1) + 2`, as every chain goes left to right;
- memory: `sym[index]`, `byte[index]`, `word[index]`, with a segment in
  front if needed: `es:byte[di + 0x2000]`. The index is a sum of at most
  one of `bx`/`bp`, one of `si`/`di`, and constants, counted in bytes.
  So on a table of words (or far pointers) a constant odd index reads
  across two elements, and is refused: `t.w[k]` is the k-th word (offset
  2k), `t.b[k]` the k-th byte, and `byte t[1]` or `word t[1]` say that
  the odd offset is meant.

Statements:

    x = y;                  x = y + z - 4 & 0xff;   // left to right, in x
    x += y;  x -= y;  x &= y;  x |= y;  x ^= y;  x <<= n;  x >>= n;
    ++x;  --x;              x = ~y;  x = -y;  x = ~(x | y);
    a = b = y + 1;          // y + 1 into b, then b into a
    ah = flags;  flags = ah;  ax = sext(al);      // LAHF, SAHF, CBW
    swap(a, b);  push(x);  pop(x);  les(di, far_ptr);  rcl(x, 1);
    lodsb; lodsw; stosb; stosw; movsb; movsw; rep_movsb; rep_stosw; cld; ...
    if(c) { } else { }      while(c) { }      do { } while(c);
    loop { }   (cx times; none when cx is 0)    forever { }    repeat 8 as r { }
    break;  continue;  return;  goto label;  goto table[bx];  label:
    table ops default other { 0x01: op01, 0x20: op20 }
    in(al, 0x60);  in(ax, dx);  out(0x20, al);  out(dx, ax);   // ports: 0 to 255, or dx
    mul(bl);  imul(word[si]);  div(cx);  idiv(bh);    // al or ax times x, into ax or dx:ax
    x += y + carry;  x -= y + carry;  x += carry;     // ADC, SBB
    cmpsb; cmpsw; scasb; scasw; repe_cmpsb; repne_scasw; ...   // the result in zero (and carry)
    call name;  call bx (in: ...);  call word[t + bx] like name;  call far fp;  call far old as int;
    goto far fp;  goto bx;  goto word[t + bx];        // entry routines (goto far: interrupt procs too)
    int 0x10 (in: ah, al; out: ax; clobbers: bx);     // INT with its registers, as for a call
    pushf;  popf;  hlt;  iret;                        // iret only in an entry routine
    asm "raw assembly";
    asm "xchg %ax, %bx" reads(ax, bx) writes(ax, bx);   // with its effects: still checked around it

Shifts by a constant become that many shifts by one on the 8088 (a
shift of a word register by 8 becomes a byte move); `x <<= cl` shifts by
`cl`. `++x` and `--x` are `INC` and `DEC`, which leave the carry alone;
`x += 1` is a real addition. `x = 0` becomes `XOR`, which changes the
flags.

Conditions: `a == b`, `!=`, `<`, `>`, `<=`, `>=` (unsigned), `s<`, `s>`,
`s<=`, `s>=` (signed), `a & b` (any bit in common), `a` (not zero),
`!c`, `(--x)` / `(++x)` (the step, then not zero), `carry`, `zero`,
`sign`, `overflow` (the flags as the statement just before left them),
joined by `&&` and `||`. A flag condition is refused when the statement
before does not set that flag as its meaning says: after a label, after
a move, `carry` after `++`/`--`, `overflow` after a logic operation, any
flag after a word shifted by 8 (a byte move).

Interrupt procs:

    extern word ticks;
    interrupt proc tick()       // no arguments; ends with IRET
    {
      ds = data;                // the program's data segment
      ticks += 1;
      al = 0x20;
      out(0x20, al);
    }

An interrupt proc pushes, on entry, every register it may change and
pops them before `IRET`. It finds them from its statements and from the
instructions they become. With an `asm` line, it pushes all of them. The
flags come back with `IRET`. Nothing is known on entry: the registers,
`ds`, `es` and the direction flag are as the interrupted code left them.
So memory through `ds` (C variables, `[bx]`, `lods`, `movs`, a jump
table in the small model) is refused before `ds = data`, and a string
instruction before `cld`. `ds = data` loads the data segment from a word
kept in the code segment. C stores it there by calling `tick_keepds()`
once, before the interrupt can happen. Under `-mauto` an interrupt proc
is built once, from the 8088 build: a stub choosing the build would have
to read through `ds`. One caveat for ELKS: the word lives in the code,
and two copies of the same program running at once share their code,
so the second copy's `keepds` overwrites the first one's. An interrupt
proc is for one program owning an interrupt at a time.

Subs and calls:

    sub cell(in: si, di; out: ax; clobbers: bx)     // called with CALL, inside the file
    {
      ...                       // every register written and not named as out
    }                           // or clobbers is saved on entry, given back at RET

    sub later(in: ax);          // declared here, written further on
    data word backend[] = {&cell, &later};          // their addresses, for call ... like

A contract names, each part optional, `in:` (registers that must be set
at the call), `out:` (set by the sub), `clobbers:` (changed, no longer
known after the call), `ds: data | other | any` (`ds` holds the data
segment, which is the default; or ds points elsewhere and the sub uses
it; or the sub does not use `ds`), and `es: set` (the sub uses `es` as
the caller left it). `flags` can be an input or an output. Inside the
sub, only the inputs are known at the start. A call checks the inputs,
`ds` and `es` as the contract says, and a clear direction flag. After
the call, the outputs are known, and the clobbered registers and the
flags (unless they are an output) are not. A call through a register or
memory takes the contract written after it, or the one of a sub named
with `like`. Without one, the routine called may change every register,
`ds` and `es` included, and the flags. `call far fp` is a far call
(`LCALL`). `call far old as int` pushes the flags first, for a handler
that ends with `IRET`.

In the medium model a file with subs, or with `data cs`, puts all its
routines in one segment, so that the near calls reach.

Entry routines:

    entry runtime(in: ax; ds: any)      // a global label: no frame, nothing saved
    {
      bx = ax;
      goto word[vectors + bx];          // it leaves by a far or an indirect goto,
    }                                   // never by return or by reaching its end

`goto far` in an interrupt proc gives back every saved register first,
then jumps to the other handler. Its pointer is read through `cs`
(`extern cs far old8;`), because `ds` is the interrupted code's by then.

`int n` takes a contract like a call (`ds` defaults to `any` for it),
and without one it may change every register. It does not need the
direction flag clear, nor does `call far ... as int`: an interrupt
handler takes the flags as they come. `popf` gives back flags that may
include a set direction flag, so a string instruction, a call or the
end of a proc after it needs `cld` first.

`asm "..." reads(...) writes(...)` declares what the lines read and
write (registers, `flags`): the flow checks make sure the reads are set,
take the writes as set afterwards and the rest as unchanged, and an
interrupt proc saves only what is declared. Without a declaration
everything is taken as set after the lines, and an interrupt proc saves
all nine registers. The declaration is believed, not checked: it must
be right.

An interrupt proc can run on a stack of its own:

    data cs word mystack;           // its segment, set by the program
    interrupt proc tick() stack(mystack, 0x400)     // top: a constant or a cs word
    { ... }

Before anything is pushed, `ss` and `sp` are kept in two words of the
code segment and loaded from the two given, `ss` first and `sp` right
after it (the 8086 lets no interrupt come between the two); before
`IRET` or the jump of `goto far` they are given back the same way. Code
that uses the stack for something else (a translated game keeping the
Z80's stack on the 8086's) is then never written below its `sp`. The
interrupt proc must not interrupt itself.

A proc without arguments has no frame on `bp`: `bp` is saved, like `si`
and `di`, only when written.

Multiplication and division follow the 8088: `mul` and `imul` leave
`carry` and `overflow` (the high half is not zero, or not the sign of
the low half), and `zero` and `sign` undefined; `div` and `idiv` leave
every flag undefined. A flag test after them is refused where the 8088
does not define it. With `repe` and `repne`, a count of zero compares
nothing and leaves the flags as they were, so a flag test after them
needs the flags set before as well (for example by `if (cx == 0)`).

Data: `data [cs] byte|word name[n] = { values };`, `name[]` takes its
size from the values, `name` alone is one value; what is not given is
zero. Values are constants, or `&name` for a word. `data cs` lives in
the code segment and is read through `cs:`, which a88 writes for it, as
for `extern cs`, `extern ss` and `extern es`. A name declared in `cs`
cannot be read through another segment. With `-mauto` data is written
once, except a table holding the addresses of subs, which each build has
with its own.

## Flat modules (-mflat)

`-mflat` makes a module whose code and data are one segment, for a
program that loads it at offset 0 of a segment of its own and calls it
far. At its start is a table of entries: proc number k, in the order of
the source, is at offset 3 * k (a near jump); with `-mauto`, `a88_init`
follows the procs, and the stubs read the answer through `cs`. A proc
is called far, its arguments at 6(%bp), and sets `ds` to its own segment
on entry (it gives it back at the end); `ds = data` in an interrupt
proc is `push cs; pop ds`. Subs, entry routines and data are as in the
other models; there is no `.data`.

A flat module is assembled without `--32-segelf`: with it, the
segmented relocations put every address wrong, as they expect ELKS's
link scripts. Then:

    a88.py -mflat -m8088 --as ia16-elf-as mod.a88 -o mod.s
    ia16-elf-as -o mod.o mod.s
    ia16-elf-ld -T flat.ld -o mod.elf mod.o     # flat.ld is in this folder
    ia16-elf-objcopy -O binary mod.elf mod.bin  # mod.bin: the module
    ia16-elf-nm mod.elf                         # the offsets of its symbols

`flatmod.py mod.elf mod.bin [names]` writes the module as a C array on
a paragraph, with the offsets of the names, for a C program that runs
it where it is (as `fuzz.py` does with `FZFLAT=1`).

## The listing (-l)

`a88.py ... --as ia16-elf-as -l out.lst` writes, for each instruction,
its offset, its bytes and their number, an estimate of its 8088 cycles
and the a88 line it comes from, and for each routine its size and the
cycles of a pass straight through (jumps not taken). The estimate takes
Intel's execution times, adds the 8088's 4 cycles for each word moved
over its 8-bit bus, and never goes under 4 cycles a byte of the
instruction (what fetching it costs). A jump shows taken/not taken
(16/4), a shift by cl and a `rep` their cost per count (8+4n). The
prefetch queue makes the real time differ, so it is a guide to where
the time goes, not a measure; MartyPC measures.

## Running the tests elsewhere

The scripts take their places from the environment, when set:
`ALCI_ROOT` (the folder holding the rest, by default /home/claude),
`ELKS_TREE` (the Alci tree, with cross/bin and elks/tools/bin),
`MARTYPC` (the martypc_headless binary), `MPC_DIR` (MartyPC's folder
with martypc.toml and martypc-v20.toml), `B86` and `R86` (the 86Box
binary and its ROMs), `AS` (ia16-elf-as), and `OUT`, `VOLDIR`, `EMUDIR`
for where programs are built. QEMU is `qemu-system-i386` from the path.

## Flow checks

Every routine is followed along all its jumps before it is written out.
It is refused when, on some path:

- a register, or a byte of one, is read before anything was put in it;
- a conditional jump looks at flags no instruction set;
- `push` and `pop` do not balance, or paths meet with different amounts
  pushed;
- a C variable is read or written through `ds` while `ds` may point
  elsewhere;
- `es` is used (`es:`, `stosb`, `movsb`) before the routine set it;
- an argument is read after `bp` may have changed;
- the direction flag may still be set at the return (C expects it clear);
- a `goto` names a label never placed;
- a call's inputs are not all set, `ds` or `es` is not as the routine
  called expects, or the direction flag may be set;
- a sub reaches its end with an output not set;
- an entry routine can reach its end;
- an `asm` with declared effects reads a register that may not be set;
- a proc or a sub may return with interrupts disabled (`cli` with no
  `sti` on some path, or `popf` of flags not pushed with `pushf` there).

Refused while translating as well: a constant odd index on a table of
words (see the operands); `rep` with a segment prefix in an `asm` line
(on the 8086 and 8088 an interrupt during the repetition loses the
prefix, and the copy goes on from the wrong segment); and a write of
`ss` not followed right away by a write of `sp`, in a88's code or in
`asm` (the 8086 holds interrupts back for one instruction only).

Lines written with `asm "..."` are not checked, and a warning says so.

## How it is tested

- `test.py`: 288 small programs and the exact instructions each must
  become, the mistakes the translator must refuse, and right code the
  flow checks must accept.
- `fuzz.py` and `fuzzrun.sh`: random routines with results worked out by
  a model of the 8086 written apart from the translator. The routines use
  every statement and condition above: loops with zero turns, string
  instructions, edges of comparisons, `flags`, `sext`, far pointers
  (`les`, `lds`, `es:` addresses), jump tables, macros and nested
  `repeat`. Each batch is built four ways (8088, 186, auto, auto in the
  medium model) and run on MartyPC's 8088 and NEC V20, each routine with
  24 random arguments and memories. A run also checks that `si`, `di` and
  `es` come back as they were, and that `-mauto` chose the 8088 build on
  the 8088 and the 186 build on the V20. Since 5 Dec 2026 the routines
  also use `adc` and `sbb`, `mul`, `imul`, `div` and `idiv` (dividends
  and divisors set just before, so that the quotient fits), `cmps` and
  `scas` with `repe` and `repne` (a count of zero too), `data` tables in
  `ds` and in `cs`, and two to four subs with random contracts, called by
  name and through a table of their addresses; and `int` to a handler
  of the same file, `pushf` and `popf`, `asm` lines with declared
  effects, and (as interrupt procs) a stack of their own for half the
  routines. `FZFLAT=1` builds the routines as a flat module (`-mflat`,
  at most 40) with its own memory, which a C program runs where it is
  and calls far, with `ds` set to the program's data as a C caller has it. FZDEPTH, FZBLOCK, FZBUDGET and
  FZSTMTS make the routines larger and deeper.
- `mutants.py` and `mutate.sh`: copies of the translator with one planted
  mistake each (64: comparisons, shifts, chains, loops, saved registers,
  the medium model, the choice at run time, the CPU test, stepping
  stones, `sext`, `les`, jump tables, `flags`, and in interrupt procs a
  register left unsaved, `RET` for `IRET`, `ds` not loaded, a stub under
  `-mauto`, the direction flag and `ds` taken as known on entry; and for
  calls, subs and data: inputs, outputs, clobbers, `ds` and the direction
  flag left unchecked, a sub saving nothing, `bp` unsaved without a frame,
  `adc` as `add`, the segment of `extern cs` dropped, a short `.fill`, a
  chain to the old handler without the pops, the zero and sign flags kept
  after `mul`, the flags taken as set by `repe`, a table of sub addresses
  shared by the builds; and `int` asking for a clear direction flag,
  `asm` effects unchecked or ignored, undeclared `asm` saving nothing,
  the direction flag known after `popf`, an own stack not given back or
  loaded `sp` first, and in flat modules the table of entries shifted,
  `ds` not set, a near return, arguments at 4 and `ds = data` wrong; and
  the odd index, `rep` with a prefix, `ss` without `sp` and the interrupt
  flag at the return left unchecked, `t.w[k]` taken as bytes, `popf`
  taken as enabling interrupts, `cli` taken as `sti`); every one must be
  found
  by `test.py`, by translating the langbench kernels, or by a fuzz run.
- `tfuzz.py`: broken sources. Valid programs with tokens deleted,
  doubled, swapped, replaced or inserted, and strings of random tokens;
  the translator must refuse each with its own message, or write
  assembly that the assembler takes. A Python exception, a hang or
  assembly the assembler refuses counts as a failure.
- `FZISR=1` (`fuzz.py`, `fuzzrun.sh`, `volrun.sh`): the random routines
  as interrupt procs, raised with `INT 0xF0` by `isrcall.S` with every
  register, `ds`, `bp` and the flags (the direction flag included) set at
  random. All of them must come back unchanged, along with `sp`, and the
  memories must be as the model says.
- `volrun.sh`: many fuzz seeds in one boot of 86Box, on the IBM XT and
  the XT with a NEC V20, one program at a time and then three at once
  with a disk copy beside them, so that timer and disk interrupts and
  task switches fall inside a88 code. MEMKB sets the XT's memory.
- `emurun.sh`: the same test programs on QEMU and on six 86Box machines,
  from the IBM XT to the 386.
- `tests/langbench/rndrun.sh`: the three langbench kernels in a88 against
  the same kernels in C (gcc-ia16) on random inputs, compared after every
  call; the Z80 interpreters stepped side by side through memories of
  random bytes.

Results with the translator as it is (5 Dec 2026):

- `test.py`: 288 of 288.
- Fuzz seeds 5 to 12 and 21 (800 and more routines x 24 cases in each of
  7 runs: 8088, auto and auto-medium builds on the 8088; 8088, 186, auto
  and auto-medium on the V20): no difference, no register left changed,
  the right build chosen every time.
- Large routines (seeds 31 to 34: up to 4700 lines of a88, ten levels of
  nesting, up to 45 stepping stones and 11 LOOPs turned into DEC/JNZ in
  a program, and jumps left to the assembler's long form): 7 of 7 runs
  clean for each.
- 50 seeds (102 to 151, 40 routines x 40 cases) on 86Box's IBM XT and
  XT with a NEC V20: 350 runs one at a time and 300 three at a time
  beside a disk copy, 650 of 650 with no difference and the right build
  chosen every time.
- The XT with 320 KB: every program that loaded gave the right results;
  with three at once ELKS refuses the third ("Cannot fork: not enough
  memory"). With 256 KB this kernel does not boot.
- `tfuzz.py`: about 38,000 broken sources while the mistakes below were
  found and fixed; with the translator as it is, 36,000 more (seeds 41,
  42, 61, 62, 71, 72, 91, 92, 101 and 102, the later ones with interrupt
  procs, ports, subs, calls, data, `int`, `asm` effects, `-mflat`, `cli`
  and element indexes), all refused with a88's message or translated
  into assembly the assembler takes.
- `rndrun.sh 20` in the same 7 runs, each 4000 cells, 3000 letters and
  30000 Z80 steps: no difference.
- Interrupt procs (`FZISR=1`, 5 Dec 2026): seeds 51 and 52 on MartyPC
  (7 runs each, 100 routines x 24 calls through `INT`); seeds 160 to 169
  on 86Box's XT and XT with V20, one at a time and three at once (130
  runs), and on the T1200, PC1512, AT, 386 and QEMU's 486 (330 runs):
  no difference, every register, `sp` and flag back as it was, the
  right build chosen. With one register left unsaved (a planted
  mistake) every call shows it; with `RET` for `IRET` the program stops.
- Since 5 Dec 2026, with the widened generator: seeds 101 to 103 on
  MartyPC (102 and 103, one of them as interrupt procs, in all 7 runs),
  and seeds 200 to 229 on 86Box's XT and XT with V20, one at a time and
  three at once (390 runs, the last ten seeds as interrupt procs): no
  difference, no register left changed, the right build chosen.
- Group B (5 Dec 2026): seeds 401 to 403 and 411 to 414 on MartyPC
  (411 and 412, the latter as interrupt procs, in all 7 runs; 413 and 414
  as flat modules in all 5); flat seed 413 also on 86Box's XT, T1200,
  PC1512, XT with V20, AT and 386 and on QEMU's 486 (18 runs); seeds 420
  to 444 on 86Box's XT and XT with V20, one at a time and three at once
  (325 runs, the last ten as interrupt procs): no difference, no register
  left changed, the right build chosen.
- Group C (5 Dec 2026), with `cli` and `sti` and `t.w[k]` in the
  routines: seeds 501 to 503 on MartyPC (7 runs normal, 7 as interrupt
  procs, 5 as a flat module), seeds 510 to 534 on 86Box's XT and XT with
  V20 (325 runs, the last ten as interrupt procs): no difference.
- The 64 planted mistakes: all found.

On other emulators (`emurun.sh`, 4 Dec 2026): QEMU with a 486 and a
Pentium, and 86Box as an IBM XT (8088), a Toshiba T1200 (8086), an Amstrad
PC1512 (8086), an IBM XT with a NEC V20, an IBM AT (286) and a 386. Two
fuzz seeds and `rndrun` (10 rounds), each in all four builds (24 runs on
QEMU, 63 on 86Box): no difference, no register left changed, and
`-mauto` chose the 8088 build on the 8088 and 8086 machines and the 186
build on all the others. The 186 builds were not run on the 8088 and
8086 machines.

Mistakes the testing found in a88 on the way, and fixed:

- A constant written after an operator was read as a sum of the rest of
  the chain (`y | 1 + 2`).
- `x += 1` was an INC, which leaves the carry, so a `carry` test after it
  read an older flag.
- A flag test after a word shifted by 8 read the flags of a byte move.
- In the medium model, a jump could be given a stepping stone in another
  routine's segment.
- `pop(ds)` after `push(ds)` was not seen as giving ds back.
- Broken sources could stop the translator with a Python error instead
  of a message: a source ending inside a statement; a shift counted by a
  memory operand; an index outside a constant table (a negative one was
  even taken, from the end); a constant shifted by a negative count,
  which also broke sums such as `5 + (0 - 1)`; a macro that uses itself;
  `les`, `push`, `swap` and the rest given the wrong number or kind of
  operands; blocks or parentheses nested hundreds deep.
- When one far jump had no place for a stepping stone nearby, the
  translator gave up on all the others too, leaving them to the
  assembler's slower long form.

Found in ELKS, not in a88: ash, ELKS's shell, keeps some of its heap for
every job put in the background, so a shell that starts about 140 of
them runs out ("SBRK FAIL, OUT OF HEAP SPACE"), with any programs
(`sleep` shows it too). `volrun.sh` runs each line of background jobs in
a shell of its own.

## What can still go wrong

No translator can be proved free of mistakes by testing; these are the
limits of what was tested:

- Everything ran on emulators (MartyPC, 86Box, QEMU), not yet on a real
  machine.
- The fuzz runs cover the statements and conditions listed in `fuzz.py`;
  what they do not generate (`asm` lines, `lds` with other registers than
  `si`, segment overrides other than `es:`) is covered only by `test.py`
  and the langbench kernels.
- The model in `fuzz.py` is written from the same reading of the 8086 as
  the translator; where both read it wrong alike, MartyPC (which runs
  the real instruction set) and the comparison with gcc-ia16's code in
  `rndrun.sh` are what would show it.
- `asm "..."` lines are not checked.
- a88 depends on Python 3 and on gcc-ia16's assembler and conventions
  (small and medium models, arguments on the stack).


## Tests

    python3 alci/tools/a88/test.py

Small programs and the exact instructions each must become, and mistakes
the translator must refuse.
