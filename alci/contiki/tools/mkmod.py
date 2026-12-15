#!/usr/bin/env python3
"""mkmod.py: turn a Contiki program into a module for the desktop's loader
(loader-elks.c), the ELKS counterpart of the C64's relocatable programs.

  mkmod.py imports OUT.imp OBJ...         list the desktop symbols it uses
  mkmod.py module OUT.prg EXPORTS OBJ...  build the module

The program is compiled for the small model with its own code segment.
It calls desktop functions through stubs (generated here) and uses
desktop variables at their addresses. Functions declared __far with
__attribute__((far_section)) go to .fartext, a second code segment of up
to 64 KB, called with lcall (gcc-ia16 calls the near ones from there
through __ia16_far_call_thunk). The module is linked six times, with the
code, the data, the imported addresses and the two code segments each
moved by a known amount; the words that move tell the loader what to fix:
  D  add the address of the program's data
  F  a pointer to a program function: give the desktop a slot (ldr.S)
  I  the address of desktop symbol number n (EXPORTS, ldr_exports[])
  S  the segment of the far code (an lcall's segment)
  C  the segment of the code
File: "CM", exports hash, text size, data size, bss size, entry, number
of fixes; code; data; fixes (offset, part 0 code/1 data/2 far code, kind
0 D/1 F/2 I/3 S/4 C). With far code the magic is "Cm" ("Cz" packed) and
after the rest: "FT", its size, its packed size (0: as it is), its bytes.
"CZ": the same header, then the sizes of two raw LZSA1 blocks: the code,
which the loader decodes straight into the program's segment, and the
data with the fixes, decoded in place in a buffer (the kernel's decoder,
elks/fs/lzsa1dec.S); used when it takes less room.
"""
import os, re, struct, subprocess, sys, tempfile, zlib
sys.dont_write_bytecode = True       # elks-pack.py is imported from the tree

HERE = os.path.dirname(os.path.abspath(__file__))
CC, LD = 'ia16-elf-gcc', 'ia16-elf-ld'
TEXTPAD, DATAPAD, IMPBASE, IMPPAD = 0x2014, 0x1012, 0xC000, 0x0816
TEXTBASE, FARBASE, SEGMOVE = 0x10000, 0x50000, 0x10010   # (the low byte of a segment moves too)
ALWAYS = ['ldr_tsp', 'ldr_core_back', 'ldr_core_out', 'loader_arch_unload']

def run(*a):
    r = subprocess.run(a, capture_output=True, text=True)
    if r.returncode:
        sys.exit('mkmod: %s failed:\n%s' % (a[0], r.stderr))
    return r.stdout

def libgcc():
    return run(CC, '-melks-libc', '-mcmodel=small', '-print-libgcc-file-name').strip()

def libc():
    return run(CC, '-melks-libc', '-mcmodel=small', '-print-file-name=libc.a').strip()

def partial(objs, tmp):
    """the program's objects with the helpers it needs from libgcc, and the
    C library members named in PRIVATE (a copy of their own, so that the
    desktop does not have to hold them for this program alone)"""
    out = os.path.join(tmp, 'part.o')
    priv = [m for m in os.environ.get('PRIVATE', '').split() if m]
    if priv:
        d = os.path.join(tmp, 'priv')
        os.makedirs(d, exist_ok=True)
        subprocess.run(['ia16-elf-ar', 'x', libc()] + priv, cwd=d, check=True)
        objs = list(objs) + [os.path.join(d, m) for m in priv]
    run(LD, '-r', '-o', out, *objs, libgcc())
    return out

def imports(part):
    called, taken = set(), set()
    # the "name!" and "name&" symbols are IA-16 segment markers, defined
    # with the name at link time
    undef = set(l.split()[-1] for l in run('ia16-elf-nm', '-u', part).splitlines()
                if l.strip() and l.split()[-1][-1] not in '!&')
    # far code calls a near function through __ia16_far_call_thunk: its
    # address put in BX (mov $f, %bx; lcall thunk), a call too
    thunked = set()             # (section, offset) of those addresses
    dis = run('ia16-elf-objdump', '-dr', '-m', 'i8086', part)
    sec = None
    for l in dis.splitlines():
        m = re.match(r'Disassembly of section (\S+):', l)
        if m:
            sec = m.group(1)
            continue
        if not sec or not sec.startswith('.fartext'):
            continue
        m = re.match(r'\s*([0-9a-f]+):\s+bb ', l)
        if m:                   # (the lcall may come later: si or di set first, or a jump)
            thunked.add((sec, int(m.group(1), 16) + 1))
    sec = None
    for l in run('ia16-elf-readelf', '-rW', part).splitlines():
        m = re.match(r"Relocation section '\.rel(\S+)'", l)
        if m:
            sec = m.group(1)
        m = re.match(r'\s*([0-9a-f]+)\s+[0-9a-f]+\s+(R_386_\w+)\s+[0-9a-f]+\s+(\S+)', l)
        if m and m.group(3) in undef:
            call = m.group(2) == 'R_386_PC16' or (sec, int(m.group(1), 16)) in thunked
            (called if call else taken).add(m.group(3))
    both = called & taken
    if both:
        sys.exit('mkmod: called and taken as address: ' + ' '.join(sorted(both)))
    return undef, called

def link(part, stubs, exports, called, textpad, datapad, imppad, tmp, tag,
         textbase=TEXTBASE, farbase=FARBASE):
    out = os.path.join(tmp, 'm%s.elf' % tag)
    syms = os.path.join(tmp, 'syms%s.ld' % tag)
    with open(syms, 'w') as f:
        f.write('TEXTPAD = %d;\nDATAPAD = %d;\nTEXTBASE = %d;\nFARBASE = %d;\n' %
                (textpad, datapad, textbase, farbase))
        own = set(l.split()[-1] for l in run('ia16-elf-nm', '--defined-only', part).splitlines()
                  if len(l.split()) == 3)
        for k, name in enumerate(exports):
            if name in own and name not in called:
                continue        # (the module's own: memcpy, memcmp in wp.c)
            sym = '__imp_' + name if name in called else name
            seg = textbase if name in called else 0
            f.write('"%s" = 0x%x;\n"%s!" = 0x%x;\n"%s&" = 0x%x;\n' %
                    (sym, IMPBASE + 2 * k + imppad, name, seg, name, seg))
    run(LD, '-T', os.path.join(HERE, 'module.ld'), '-o', out, syms, stubs, part)
    parts = {}
    for sec in ('.text', '.data', '.fartext'):
        b = os.path.join(tmp, 'm%s%s.bin' % (tag, sec))
        run('ia16-elf-objcopy', '-O', 'binary', '-j', sec, out, b)
        parts[sec] = open(b, 'rb').read()
    sizes = {}
    for l in run('ia16-elf-readelf', '-SW', out).splitlines():
        m = re.match(r'\s*\[\s*\d+\]\s+(\S+)\s+\S+\s+[0-9a-f]+\s+[0-9a-f]+\s+([0-9a-f]+)', l)
        if m:
            sizes[m.group(1)] = int(m.group(2), 16)
    nm = {l.split()[2]: int(l.split()[0], 16) for l in run('ia16-elf-nm', out).splitlines()
          if len(l.split()) == 3}
    return parts, sizes, nm

WHERE = ''

def diffs(a, b, shift, delta):
    """offsets in a of the words that are delta more in b (b moved by shift)"""
    found, o = [], 0
    while o + 1 < len(a):
        if a[o] != b[o + shift]:        # the deltas change the low byte
            wa = a[o] | a[o + 1] << 8
            wb = b[o + shift] | b[o + shift + 1] << 8
            if (wb - wa) & 0xffff != delta:
                sys.exit('mkmod: unexplained change (%s) at %#x: %#x -> %#x (expected +%#x)' % (WHERE, o, wa, wb, delta))
            found.append(o)
            o += 2
        else:
            o += 1
    return found

def pack(payload, tmp, inplace):
    """payload as a raw LZSA1 block (decodable in place if asked), if it
    saves room"""
    import importlib.util
    top = os.environ.get('ALCI_TOP') or os.path.join(HERE, '..', '..', '..')
    spec = importlib.util.spec_from_file_location(
        'elks_pack', os.path.join(top, 'elks', 'tools', 'elks-compress', 'elks-pack.py'))
    ep = importlib.util.module_from_spec(spec)
    sys.argv, argv = sys.argv[:1], sys.argv          # elks-pack reads no args on import
    try:
        spec.loader.exec_module(ep)
    finally:
        sys.argv = argv
    a, b = os.path.join(tmp, 'p.raw'), os.path.join(tmp, 'p.lz')
    open(a, 'wb').write(payload)
    lzsa = os.environ.get('LZSA', os.path.join(top, 'elks', 'tools', 'bin', 'lzsa'))
    if subprocess.run([lzsa, '-f1', '-r', a, b], capture_output=True).returncode:
        return None
    c = open(b, 'rb').read()
    if len(c) + 2 >= len(payload) or (inplace and not ep.lzsa1_inplace_ok(c, len(payload))):
        return None
    return c

def main():
    mode, out = sys.argv[1], sys.argv[2]
    keep = os.environ.get('MKMOD_KEEP')
    if keep:
        os.makedirs(keep, exist_ok=True)
    with (tempfile.TemporaryDirectory() if not keep else __import__('contextlib').nullcontext(keep)) as tmp:
        if mode == 'imports':
            undef, called = imports(partial(sys.argv[3:], tmp))
            open(out, 'w').write(''.join(n + '\n' for n in sorted(undef | set(ALWAYS))))
            return
        exports = open(sys.argv[3]).read().split()
        part = partial(sys.argv[4:], tmp)
        undef, called = imports(part)
        missing = undef - set(exports)
        if missing:
            sys.exit('mkmod: not in %s: %s' % (sys.argv[3], ' '.join(sorted(missing))))
        # the stubs: each called desktop function, through ldr_mod_out
        s = os.path.join(tmp, 'stubs.S')
        with open(s, 'w') as f:
            f.write('\t.arch i8086, nojumps\n\t.code16\n')
            f.write(open(os.path.join(HERE, 'ldrhead.S')).read() + '\n\t.text\n')
            for n in sorted(called):
                f.write('\t.global %s\n%s:\n\tmov $__imp_%s, %%ax\n\tjmp ldr_mod_out\n' % (n, n, n))
        so = os.path.join(tmp, 'stubs.o')
        run(CC, '-c', '-o', so, s)
        A = link(part, so, exports, called, 0, 0, 0, tmp, 'A')
        T = link(part, so, exports, called, TEXTPAD, 0, 0, tmp, 'T')
        D = link(part, so, exports, called, 0, DATAPAD, 0, tmp, 'D')
        I = link(part, so, exports, called, 0, 0, IMPPAD, tmp, 'I')
        ftext = A[0]['.fartext']
        if ftext:
            C = link(part, so, exports, called, 0, 0, 0, tmp, 'C', textbase=TEXTBASE + SEGMOVE)
            S = link(part, so, exports, called, 0, 0, 0, tmp, 'S', farbase=FARBASE + SEGMOVE)
        text, data = A[0]['.text'], A[0]['.data']
        if os.environ.get('MKMOD_SYMS'):    # the code's symbols, for a profile
            with open(out + '.sym', 'w') as f:
                for a, n in sorted((a - TEXTBASE, n) for n, a in A[2].items() if TEXTBASE <= a < TEXTBASE + 0x10000):
                    f.write('%04x %s\n' % (a, n))
            if ftext:
                with open(out + '.fsym', 'w') as f:
                    for a, n in sorted((a - FARBASE, n) for n, a in A[2].items() if FARBASE <= a < FARBASE + 0x10000):
                        f.write('%04x %s\n' % (a, n))
        fixes = []
        for sec, p in (('.text', 0), ('.data', 1), ('.fartext', 2)):
            if not A[0][sec]:
                continue
            globals()['WHERE'] = sec
            tshift = TEXTPAD if sec == '.text' else 0
            dshift = DATAPAD if sec == '.data' else 0
            segs = set()
            if ftext:
                for o in diffs(A[0][sec], S[0][sec], 0, SEGMOVE >> 4):
                    fixes.append((o, p, 3))
                for o in diffs(A[0][sec], C[0][sec], 0, SEGMOVE >> 4):
                    fixes.append((o, p, 4))
                    segs.add(o)
            for o in diffs(A[0][sec], D[0][sec], dshift, DATAPAD):
                fixes.append((o, p, 0))
            a = A[0][sec]
            for o in diffs(a, T[0][sec], tshift, TEXTPAD):
                if o + 2 in segs:           # (an lcall into the code: its offset as it is)
                    continue
                if p == 2 and o >= 1 and a[o - 1] == 0xbb:
                    continue                # (mov $f, %bx for __ia16_far_call_thunk: f called near, as it is)
                fixes.append((o, p, 1))
            for o in diffs(A[0][sec], I[0][sec], 0, IMPPAD):
                fixes.append((o, p, 2))
        if len(set((o, p) for o, p, k in fixes)) != len(fixes):
            sys.exit('mkmod: a word fixed twice')
        bss = A[1].get('.bss', 0)
        entry = A[2]['loader_appinit'] - 0x10000
        dis = run('ia16-elf-objdump', '-d', '-m', 'i8086', '-j', '.text', os.path.join(tmp, 'mA.elf'))
        if ftext:
            dis += run('ia16-elf-objdump', '-d', '-m', 'i8086', '-j', '.fartext', os.path.join(tmp, 'mA.elf'))
        bad = [l for l in dis.splitlines() if '%cs:' in l]
        if bad:
            sys.exit('mkmod: code reads data through CS:\n' + '\n'.join(bad[:5]))
        h = zlib.crc32('\n'.join(exports).encode()) & 0xffff
        rest = data + b''.join(struct.pack('<HBB', o, p, k) for o, p, k in sorted(fixes))
        payload = text + rest
        ptext, prest = pack(text, tmp, False), pack(rest, tmp, True)
        packed = ptext is not None and prest is not None and not os.environ.get('NOPACK')
        magic = (b'CZ' if packed else b'CM') if not ftext else (b'Cz' if packed else b'Cm')
        if packed:
            blob = struct.pack('<2sHHHHHHHH', magic, h, len(text), len(data), bss, entry,
                               len(fixes), len(ptext), len(prest)) + ptext + prest
        else:
            blob = struct.pack('<2sHHHHHH', magic, h, len(text), len(data), bss, entry,
                               len(fixes)) + payload
        if ftext:
            if len(ftext) > 0xfff0:
                sys.exit('mkmod: far code over 64 KB: %d' % len(ftext))
            pf = None if os.environ.get('NOPACK') else pack(ftext, tmp, False)
            blob += struct.pack('<2sHH', b'FT', len(ftext), len(pf) if pf else 0) + (pf or ftext)
        open(out, 'wb').write(blob)
        print('%s: code %d%s, data %d, bss %d, fixes %d, imports %d, file %d' %
              (out, len(text), ' + far %d' % len(ftext) if ftext else '', len(data), bss,
               len(fixes), len(undef), len(blob)))

main()
