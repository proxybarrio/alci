#!/usr/bin/env python3
"""mkmod.py: turn a Contiki program into a module for the desktop's loader
(loader-elks.c), the ELKS counterpart of the C64's relocatable programs.

  mkmod.py imports OUT.imp OBJ...         list the desktop symbols it uses
  mkmod.py module OUT.prg EXPORTS OBJ...  build the module

The program is compiled for the small model with its own code segment.
It calls desktop functions through stubs (generated here) and uses
desktop variables at their addresses. The module is linked four times,
with the code, the data and the imported addresses each moved by a known
amount; the words that move tell the loader what to fix:
  D  add the address of the program's data
  F  a pointer to a program function: give the desktop a slot (ldr.S)
  I  the address of desktop symbol number n (EXPORTS, ldr_exports[])
File: "CM", exports hash, text size, data size, bss size, entry, number
of fixes; code; data; fixes (offset, part 0 code/1 data, kind 0 D/1 F/2 I).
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
    for l in run('ia16-elf-readelf', '-rW', part).splitlines():
        m = re.match(r'\s*[0-9a-f]+\s+[0-9a-f]+\s+(R_386_\w+)\s+[0-9a-f]+\s+(\S+)', l)
        if m and m.group(2) in undef:
            (called if m.group(1) == 'R_386_PC16' else taken).add(m.group(2))
    both = called & taken
    if both:
        sys.exit('mkmod: called and taken as address: ' + ' '.join(sorted(both)))
    return undef, called

def link(part, stubs, exports, called, textpad, datapad, imppad, tmp, tag):
    out = os.path.join(tmp, 'm%s.elf' % tag)
    syms = os.path.join(tmp, 'syms%s.ld' % tag)
    with open(syms, 'w') as f:
        f.write('TEXTPAD = %d;\nDATAPAD = %d;\n' % (textpad, datapad))
        for k, name in enumerate(exports):
            sym = '__imp_' + name if name in called else name
            seg = 0x10000 if name in called else 0
            f.write('"%s" = 0x%x;\n"%s!" = 0x%x;\n"%s&" = 0x%x;\n' %
                    (sym, IMPBASE + 2 * k + imppad, name, seg, name, seg))
    run(LD, '-T', os.path.join(HERE, 'module.ld'), '-o', out, syms, stubs, part)
    parts = {}
    for sec in ('.text', '.data'):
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

def diffs(a, b, shift, delta):
    """offsets in a of the words that are delta more in b (b moved by shift)"""
    found, o = [], 0
    while o + 1 < len(a):
        if a[o] != b[o + shift]:        # the deltas change the low byte
            wa = a[o] | a[o + 1] << 8
            wb = b[o + shift] | b[o + shift + 1] << 8
            if (wb - wa) & 0xffff != delta:
                sys.exit('mkmod: unexplained change at %#x: %#x -> %#x (expected +%#x)' % (o, wa, wb, delta))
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
    with tempfile.TemporaryDirectory() as tmp:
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
        text, data = A[0]['.text'], A[0]['.data']
        if os.environ.get('MKMOD_SYMS'):    # the code's symbols, for a profile
            with open(out + '.sym', 'w') as f:
                for a, n in sorted((a - 0x10000, n) for n, a in A[2].items() if 0x10000 <= a < 0x20000):
                    f.write('%04x %s\n' % (a, n))
        fixes = []
        for sec, p in (('.text', 0), ('.data', 1)):
            tshift = TEXTPAD if sec == '.text' else 0
            dshift = DATAPAD if sec == '.data' else 0
            for o in diffs(A[0][sec], D[0][sec], dshift, DATAPAD):
                fixes.append((o, p, 0))
            for o in diffs(A[0][sec], T[0][sec], tshift, TEXTPAD):
                fixes.append((o, p, 1))
            for o in diffs(A[0][sec], I[0][sec], 0, IMPPAD):
                fixes.append((o, p, 2))
        if len(set((o, p) for o, p, k in fixes)) != len(fixes):
            sys.exit('mkmod: a word fixed twice')
        bss = A[1].get('.bss', 0)
        entry = A[2]['loader_appinit'] - 0x10000
        dis = run('ia16-elf-objdump', '-d', '-m', 'i8086', '-j', '.text', os.path.join(tmp, 'mA.elf'))
        bad = [l for l in dis.splitlines() if '%cs:' in l]
        if bad:
            sys.exit('mkmod: code reads data through CS:\n' + '\n'.join(bad[:5]))
        h = zlib.crc32('\n'.join(exports).encode()) & 0xffff
        rest = data + b''.join(struct.pack('<HBB', o, p, k) for o, p, k in sorted(fixes))
        payload = text + rest
        ptext, prest = pack(text, tmp, False), pack(rest, tmp, True)
        if ptext is not None and prest is not None and not os.environ.get('NOPACK'):
            blob = struct.pack('<2sHHHHHHHH', b'CZ', h, len(text), len(data), bss, entry,
                               len(fixes), len(ptext), len(prest)) + ptext + prest
        else:
            blob = struct.pack('<2sHHHHHH', b'CM', h, len(text), len(data), bss, entry,
                               len(fixes)) + payload
        open(out, 'wb').write(blob)
        print('%s: code %d, data %d, bss %d, fixes %d, imports %d, file %d' %
              (out, len(text), len(data), bss, len(fixes), len(undef), len(blob)))

main()
