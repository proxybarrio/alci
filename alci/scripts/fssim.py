#!/usr/bin/env python3
"""Filesystem study (task B1b): lays the files of real Alci images out in
MINIX v1 (as they are) and in candidate formats, and compares space and
time on modelled floppy and hard disks.

usage: fssim.py space <image> [offset]      space table for one image
       fssim.py speed <image> [offset]      workload times for one image
       fssim.py age <image> [offset]        hard disk ageing (create/delete)

Formats:
  minix       the image itself, blocks where they are (1 KB blocks, inode
              table, 7 direct + indirect zones, 14-char names)
  minix-sort  MINIX v1 rebuilt with files in boot order (layout only)
  ext512      proposed: 512-byte blocks, file data in extents (up to 4 in
              the entry, more in an extent block), inode data inside the
              directory entry, variable-length names up to 30 characters,
              files placed in boot order next to their directory
  ext512-tab  same, with a separate inode table (64-byte inodes) to see
              what keeping inodes out of the directories costs
  minix512    MINIX v1 with 512-byte blocks (block size effect only)
  *-run       file data read in multi-sector commands, one per track, for
              each run of adjacent blocks (needs a driver path that reads
              straight into the program; the floppy already reads tracks)

All times come from the model in Disk below (seek, settle, rotation,
sector time, driver reading to the end of the track, block and track
caches); they are for comparing formats, not absolute predictions."""
import sys, os, re, random, collections
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import minixfs

SECT = 512

# ---------------------------------------------------------------- disks

GEOM = {  # name: (cyls, heads, spt, rpm, step ms, settle ms, kind)
    'fd360':  (40, 2, 9, 300, 6, 15, 'fd'),
    'fd720':  (80, 2, 9, 300, 6, 15, 'fd'),
    'fd1200': (80, 2, 15, 360, 3, 15, 'fd'),
    'fd1440': (80, 2, 18, 300, 3, 15, 'fd'),
    # 20 MB MFM disk of an XT (ST-225 class): 65 ms average seek
    'mfm':    (615, 4, 17, 3600, 0, 0, 'hd'),
    # CompactFlash on XT-IDE: no mechanics, cost per command and sector
    'cf':     (1024, 16, 63, 0, 0, 0, 'cf'),
}


def geom_for(nsect):
    for g in ('fd360', 'fd720', 'fd1200', 'fd1440'):
        c, h, s = GEOM[g][:3]
        if c * h * s == nsect:
            return g
    return 'mfm'


class Disk:
    """Time model of reading sectors in a given order.

    Floppy: the Alci BIOS floppy driver reads from the asked sector to the
    end of the track into a track cache (trk_cache tracks, LRU), and the
    kernel keeps buf_kb of 1 KB blocks (LRU). A miss costs the seek (steps
    and head settle), the wait for the sector and the sectors read.
    MFM: one command per block; seek 3 ms + 0.18 ms per cylinder, rotation.
    CF: 1.5 ms per command plus 0.45 ms per sector (8088 PIO)."""

    def __init__(s, geom, block=1024, buf_kb=64, trk_cache=2, cpu_ms=3.0):
        s.g = geom
        s.cyl, s.heads, s.spt, rpm, s.step, s.settle, s.kind = GEOM[geom]
        s.rev = 60000.0 / rpm if rpm else 0
        s.sect_ms = s.rev / s.spt if rpm else 0
        s.block = block // SECT
        s.bufs = collections.OrderedDict(); s.nbufs = buf_kb * 1024 // block
        s.tracks = collections.OrderedDict(); s.ntracks = trk_cache
        s.t = 0.0; s.pos = 0; s.cpu = cpu_ms
        s.reads = 0; s.cmds = 0; s.seeks = 0; s.writes = 0

    def chs(s, sec):
        trk = sec // s.spt
        return trk // s.heads, trk, sec % s.spt

    def wait_sector(s, sec_in_trk):
        if not s.rev:
            return 0.0
        ang = (s.t % s.rev) / s.sect_ms
        d = (sec_in_trk - ang) % s.spt
        return d * s.sect_ms

    def move(s, cyl):
        if cyl != s.pos:
            d = abs(cyl - s.pos)
            if s.kind == 'fd':
                s.t += s.step * d + s.settle
            elif s.kind == 'hd':
                s.t += 3 + 0.18 * d
            s.seeks += 1
            s.pos = cyl

    def read_block(s, blk):
        """read file system block blk (block size given at creation)"""
        if blk in s.bufs:
            s.bufs.move_to_end(blk); return
        s.t += s.cpu
        sec = blk * s.block
        if s.kind == 'fd':
            cyl, trk, sit = s.chs(sec)
            need = [sec + i for i in range(s.block)]
            if all((x // s.spt) in s.tracks for x in need):
                for x in need: s.tracks.move_to_end(x // s.spt)
                s.t += 0.5 * s.block          # copy from the track cache
            else:
                for x in need:
                    c, tr, si = s.chs(x)
                    if tr in s.tracks and s.tracks[tr] <= si:
                        continue
                    s.move(c)
                    s.t += s.wait_sector(si)
                    s.t += (s.spt - si) * s.sect_ms
                    s.cmds += 1; s.reads += s.spt - si
                    s.tracks[tr] = si; s.tracks.move_to_end(tr)
                    while len(s.tracks) > s.ntracks: s.tracks.popitem(last=False)
        elif s.kind == 'hd':
            cyl = sec // (s.spt * s.heads)
            s.move(cyl)
            s.t += s.wait_sector(sec % s.spt) + s.block * s.sect_ms
            s.cmds += 1; s.reads += s.block
        else:
            s.t += 1.5 + 0.45 * s.block; s.cmds += 1; s.reads += s.block
        s.bufs[blk] = 1
        while len(s.bufs) > s.nbufs: s.bufs.popitem(last=False)

    def read_run(s, blks):
        """read contiguous blocks as multi-sector commands, one per track
        (the extent path: data goes straight to the program, no buffers)"""
        if s.kind == 'fd':
            for b in blks: s.read_block(b)
            return
        sec = blks[0] * s.block; end = (blks[-1] + 1) * s.block
        while sec < end:
            n = min(end - sec, s.spt - sec % s.spt)
            s.t += s.cpu
            if s.kind == 'hd':
                s.move(sec // (s.spt * s.heads))
                s.t += s.wait_sector(sec % s.spt) + n * s.sect_ms
            else:
                s.t += 1.5 + 0.45 * n
            s.cmds += 1; s.reads += n; sec += n

    def write_blocks(s, blks):
        """write the given blocks at sync, one command per run of adjacent
        blocks on one track (what a track-aware sync would do)"""
        runs = []
        for b in sorted(set(blks)):
            sec = b * s.block
            if runs and runs[-1][1] == sec and (s.kind != 'fd' or runs[-1][0] // s.spt == sec // s.spt):
                runs[-1][1] = sec + s.block
            else:
                runs.append([sec, sec + s.block])
        for a, e in runs:
            s.t += s.cpu
            if s.kind == 'fd':
                c, tr, si = s.chs(a)
                s.move(c); s.t += s.wait_sector(si) + (e - a) * s.sect_ms
            elif s.kind == 'hd':
                s.move(a // (s.spt * s.heads)); s.t += s.wait_sector(a % s.spt) + (e - a) * s.sect_ms
            else:
                s.t += 1.5 + 0.45 * (e - a)
            s.cmds += 1; s.writes += e - a

# ---------------------------------------------------------------- layouts


class Layout:
    """Where everything of one format lives, and which blocks an operation
    touches. Blocks are in the layout's own block size."""
    block = 1024

    def lookup(s, path):           # blocks read to resolve path (cold)
        raise NotImplementedError

    def file_blocks(s, path):      # blocks read to read the whole file
        raise NotImplementedError

    def stat_blocks(s, path):      # blocks read to stat one entry
        raise NotImplementedError


class MinixReal(Layout):
    block = 1024

    def __init__(s, fs):
        s.fs = fs
        s.by = {n.path: n for n in fs.files}
        s.ino_blk = lambda ino: fs.itable + (ino - 1) * 32 // 1024

    def lookup(s, path):
        out = [s.ino_blk(1)]
        cur = '/'
        for comp in [c for c in path.split('/') if c][:-1] if path != '/' else []:
            d = s.by[cur]
            out += d.meta + [b for b in d.data if b]
            cur = cur.rstrip('/') + '/' + comp
            out.append(s.ino_blk(s.by[cur].ino))
        if path != '/':
            d = s.by[path.rsplit('/', 1)[0] or '/']
            out += [b for b in d.data if b]
            out.append(s.ino_blk(s.by[path].ino))
        return out

    def file_blocks(s, path):
        n = s.by[path]
        out = []
        for i, b in enumerate(n.data):
            if i == 7 and n.meta: out.append(n.meta[0])
            if b: out.append(b)
        return out

    def stat_blocks(s, path):
        return [s.ino_blk(s.by[path].ino)]

    def new_file(s, size, dirp='/tmp'):
        fs = s.fs
        used = s.space()[0] // 1024
        k = (size + 1023) // 1024
        data = list(range(used, used + k + (1 if k > 7 else 0)))
        ino = len(fs.files) + 1
        return data + [2, 2 + fs.imap, s.ino_blk(ino)] + [b for b in s.by[dirp].data if b][-1:]

    def space(s):
        fs = s.fs
        used = 2 + fs.imap + fs.zmap + fs.iblocks
        for n in fs.files:
            used += len([b for b in n.data if b]) + len(n.meta)
        return used * 1024, fs.nblocks * 1024


def boot_order(fs, first):
    """paths: the ones read at boot first (in that order), then the rest
    directory by directory"""
    by = {n.path: n for n in fs.files}
    seen = set(); out = []
    for p in first:
        if p in by and p not in seen: out.append(p); seen.add(p)
    for n in fs.files:
        if n.path not in seen: out.append(n.path); seen.add(n.path)
    return out


class MinixSorted(Layout):
    """MINIX v1, same inode table, data rewritten in boot order"""
    def __init__(s, fs, order, block=1024):
        s.fs = fs; s.block = block
        s.by = {n.path: n for n in fs.files}
        k = block // 512
        s.ipb = block // 32
        s.iblocks = (fs.ninodes + s.ipb - 1) // s.ipb
        nblk = fs.nblocks * 1024 // block
        s.mapblocks = 2 * ((max(fs.ninodes, nblk) // 8 + block - 1) // block)
        nxt = 2 + s.mapblocks + s.iblocks
        s.pos = {}; s.ind = {}
        s.ino = {p: i + 1 for i, p in enumerate(order)}
        ptrs = block // 2
        for p in [x for x in order if s.by[x].kind == 'dir'] + [x for x in order if s.by[x].kind != 'dir']:
            n = s.by[p]
            if n.kind == 'dev': continue
            size = n.size if n.kind != 'dir' else len(n.names) * fs.dirent
            nb = (size + block - 1) // block
            bl = []
            for i in range(nb):
                if i == 7: s.ind[p] = [nxt]; nxt += 1
                if i == 7 + ptrs: s.ind[p].append(nxt); nxt += 1
                bl.append(nxt); nxt += 1
            s.pos[p] = bl
        s.used = nxt; s.total = nblk

    def new_file(s, size, dirp='/tmp'):
        k = (size + s.block - 1) // s.block
        ptrs = s.block // 2
        data = list(range(s.used, s.used + k + (1 if k > 7 else 0) + (1 if k > 7 + ptrs else 0)))
        return data + [2, 2 + s.mapblocks // 2, 2 + s.mapblocks + (len(s.ino)) // s.ipb] + s.pos[dirp][-1:]

    def ino_blk(s, p):
        return 2 + s.mapblocks + (s.ino[p] - 1) // s.ipb

    def lookup(s, path):
        out = [s.ino_blk('/')]
        parts = [c for c in path.split('/') if c]
        cur = '/'
        for comp in parts:
            out += s.pos.get(cur, [])
            cur = cur.rstrip('/') + '/' + comp
            out.append(s.ino_blk(cur))
        return out

    def file_blocks(s, path):
        bl = s.pos.get(path, []); ind = s.ind.get(path, [])
        out = []
        for i, b in enumerate(bl):
            if i == 7 and ind: out.append(ind[0])
            out.append(b)
        return out

    def stat_blocks(s, path):
        return [s.ino_blk(path)]

    def space(s):
        return s.used * s.block, s.total * s.block


class Ext512(Layout):
    """Proposed format. Sector 0 boot, 1 superblock with the free-space
    bitmap when it fits (up to 3800 sectors: every floppy), else bitmap
    sectors after it. Directory entry: 15 bytes of inode data + name +
    5 bytes per extent (up to 4; more go to an extent sector), entries do
    not cross sectors. Devices keep their number in the entry, symbolic
    links their target. Files are placed in boot order, each directory
    just before the first of its files."""
    block = 512
    HDR = 15
    EXT = 5

    def __init__(s, fs, order, table=False, total=None):
        s.fs = fs; s.table = table
        s.by = {n.path: n for n in fs.files}
        s.total = total or fs.nblocks * 2
        bm = (s.total + 7) // 8
        nxt = 2 if bm <= 400 else 2 + (bm + 511) // 512
        s.meta0 = nxt
        if table:
            s.tab0 = nxt
            nxt += (len(fs.files) * 64 + 511) // 512
            s.inum = {p: i for i, p in enumerate(order)}
        s.pos = {}
        s.dirsize = {}
        kids = collections.defaultdict(list)
        for p in order:
            if p != '/': kids[p.rsplit('/', 1)[0] or '/'].append(p)
        s.kids = kids
        s.extsect = {}
        placed = set()

        def entsize(p):
            n = s.by[p]; name = len(p.rsplit('/', 1)[1]) if p != '/' else 1
            if table: return 2 + 1 + name + 1
            if n.kind == 'dev': return s.HDR + 2 + name
            if n.kind == 'link': return s.HDR + n.size + name
            return s.HDR + s.EXT + name      # one extent: files are laid out whole
        def dsects(d):
            used = 0; sects = 1
            for p in kids[d]:
                e = entsize(p)
                if used + e > 512: sects += 1; used = 0
                used += e
            return sects if kids[d] else 1
        def place(p):
            nonlocal nxt
            if p in placed: return
            n = s.by[p]
            par = p.rsplit('/', 1)[0] or '/'
            if p != '/' and par not in placed: place(par)
            placed.add(p)
            if n.kind == 'dir':
                k = dsects(p); s.dirsize[p] = k
                s.pos[p] = list(range(nxt, nxt + k)); nxt += k
            elif n.kind == 'file':
                k = (n.size + 511) // 512
                s.pos[p] = list(range(nxt, nxt + k)); nxt += k
        for p in order: place(p)
        s.used = nxt

    def new_file(s, size, dirp='/tmp'):
        k = (size + 511) // 512
        bm = [1] if s.meta0 == 2 else [2 + s.used // 4096]
        tab = [s.tab0 + len(s.inum) * 64 // 512] if s.table else []
        return list(range(s.used, s.used + k)) + bm + tab + s.pos[dirp][-1:]

    def ent_sect(s, p):
        """sector of the directory holding p's entry"""
        par = p.rsplit('/', 1)[0] or '/'
        return s.pos[par][0]

    def lookup(s, path):
        out = [s.meta0 if not s.table else s.tab0]     # root entry
        cur = '/'
        for comp in [c for c in path.split('/') if c]:
            out += s.pos[cur]
            cur = cur.rstrip('/') + '/' + comp
            if s.table: out.append(s.tab0 + s.inum[cur] * 64 // 512)
        return out

    def file_blocks(s, path):
        return list(s.pos.get(path, []))

    def stat_blocks(s, path):
        if s.table: return [s.tab0 + s.inum[path] * 64 // 512]
        return [s.ent_sect(path)]

    def space(s):
        return s.used * 512, s.total * 512


class Minix512(MinixSorted):
    def __init__(s, fs, order):
        MinixSorted.__init__(s, fs, order, block=512)


# ---------------------------------------------------------------- workloads

BOOT = ['/bootopts', '/linux', '/bin/init', '/etc/inittab', '/etc/rc.sys', '/bin/sh',
        '/etc/profile', '/bin/clock', '/etc/mount.cfg', '/bin/date', '/bin/getty',
        '/etc/issue', '/bin/login', '/etc/passwd', '/root', '/etc/group',
        '/etc/sashrc', '/etc/net.cfg', '/etc/perror', '/etc/hosts']
# read once each at boot (from the FDCTRACE of the 720K disk 1, 2026-12-01)


def layouts(fs):
    order = boot_order(fs, BOOT)
    return [('minix', MinixReal(fs)), ('minix-sort', MinixSorted(fs, order)),
            ('minix512', Minix512(fs, order)),
            ('ext512-tab', Ext512(fs, order, table=True)), ('ext512', Ext512(fs, order)),
            ('minix-sort-run', runs(MinixSorted(fs, order))), ('ext512-run', runs(Ext512(fs, order)))]


def runs(lay):
    lay.runs = True
    return lay


def run(lay, geom, ops, trk):
    d = Disk(geom, block=lay.block, trk_cache=trk)
    for op, p in ops:
        if op == 'open':
            for b in lay.lookup(p): d.read_block(b)
        elif op == 'read':
            bl = lay.file_blocks(p)
            if getattr(lay, 'runs', False) and bl:
                run_ = [bl[0]]
                for b in bl[1:] + [None]:
                    if b is not None and b == run_[-1] + 1: run_.append(b); continue
                    d.read_run(run_)
                    if b is not None: run_ = [b]
            else:
                for b in bl: d.read_block(b)
        elif op == 'stat':
            for b in lay.stat_blocks(p): d.read_block(b)
        elif op == 'write':
            d.write_blocks(lay.new_file(p))
        elif op == 'write1':            # one command per block, as today
            for b in lay.new_file(p): d.write_blocks([b])
        elif op == 'cold':
            d.bufs.clear(); d.tracks.clear()
    return d


def workloads(fs):
    by = {n.path: n for n in fs.files}
    have = lambda p: p in by
    boot = []
    for p in BOOT:
        if have(p): boot += [('open', p), ('read', p)]
    w = collections.OrderedDict()
    w['boot'] = (boot, 'boot')
    bin_ = [n.path for n in fs.files if n.path.startswith('/bin/')]
    w['ls -l /bin'] = ([('cold', None), ('open', '/bin'), ('read', '/bin')] +
                       [('stat', p) for p in bin_], 'run')
    for prog in ('/bin/ls', '/bin/vi', '/bin/ctk', '/bin/grep'):
        if have(prog):
            w['start ' + prog.split('/')[-1]] = ([('cold', None), ('open', prog), ('read', prog)], 'run')
    if have('/tmp'):
        w['write 45 KB file, sync by block'] = ([('cold', None), ('write1', 45 * 1024)], 'run')
        w['write 45 KB file, sync by track'] = ([('cold', None), ('write', 45 * 1024)], 'run')
        w['write 1 KB file, sync by track'] = ([('cold', None), ('write', 1000)], 'run')
    allf = [n.path for n in fs.files if n.kind == 'file']
    w['read every file'] = ([('cold', None)] + [x for p in allf for x in (('open', p), ('read', p))], 'run')
    return w


def trk_for(geom, phase):
    # boot cache 27 KB during boot, the 9 KB track segment afterwards
    spt = GEOM[geom][2]
    kb = 27 if phase == 'boot' else 9
    return max(1, kb * 2 // spt)


def cmd_space(img, off):
    fs = minixfs.load(img, off)
    print('| format | used KB | free KB | free vs minix |')
    print('|---|---|---|---|')
    base = None
    for name, lay in layouts(fs):
        used, tot = lay.space()
        if base is None: base = tot - used
        print('| %s | %d | %d | %+d KB |' % (name, used // 1024, (tot - used) // 1024, ((tot - used) - base) // 1024))


def cmd_speed(img, off, geoms=None):
    fs = minixfs.load(img, off)
    g0 = geom_for(fs.nblocks * 2)
    geoms = geoms or ([g0] if g0 != 'mfm' else ['mfm', 'cf'])
    ws = workloads(fs)
    for g in geoms:
        print('\n%s, %s (seconds, commands, seeks)\n' % (os.path.basename(img), g))
        names = [n for n, _ in layouts(fs)]
        print('| workload | ' + ' | '.join(names) + ' |')
        print('|---|' + '---|' * len(names))
        for wn, (ops, ph) in ws.items():
            row = []
            for n, lay in layouts(fs):
                d = run(lay, g, ops, trk_for(g, ph) if g.startswith('fd') else 0)
                row.append('%.2f (%d, %d)' % (d.t / 1000, d.cmds, d.seeks))
            print('| %s | %s |' % (wn, ' | '.join(row)))


# ---------------------------------------------------------------- ageing

def cmd_age(img, off, rounds=4000, seed=1, fill=0.7):
    """Hard disk after use: start from the image's files, then delete a
    random file and write a new one (size drawn from the files present)
    `rounds` times. MINIX allocates the first free block from the start
    (as ELKS does), the extent allocator the smallest free run that holds
    the whole file, else the largest runs in turn. Reports pieces per
    file and the time to read every file once on the MFM model."""
    fs = minixfs.load(img, off)
    sizes = [n.size for n in fs.files if n.kind == 'file' and n.size]
    rnd = random.Random(seed)
    total = fs.nblocks * 2
    res = {}
    for kind in ('minix', 'ext512'):
        unit = 2 if kind == 'minix' else 1
        nunits = total // unit
        free = bytearray(b'\1') * nunits
        meta = (2 + fs.imap + fs.zmap + fs.iblocks) * 2 // unit if kind == 'minix' else 2 + 16
        for i in range(meta): free[i] = 0
        files = {}
        hint = [meta]

        def alloc(n):
            if kind == 'minix':
                out = []; i = meta
                while len(out) < n:
                    i = free.find(1, i)
                    if i < 0: break
                    out.append(i); i += 1
                for i in out: free[i] = 0
                return out
            runs = [(m.end() - m.start(), m.start()) for m in re.finditer(rb'\x01+', bytes(free[meta:]))]
            runs = [(l, a + meta) for l, a in runs]
            fit = [r for r in runs if r[0] >= n]
            out = []
            if fit:
                l, a = min(fit); out = list(range(a, a + n))
            else:
                for l, a in sorted(runs, reverse=True):
                    take = min(l, n - len(out)); out += list(range(a, a + take))
                    if len(out) >= n: break
            for i in out: free[i] = 0
            return out
        need = lambda sz: (sz + unit * 512 - 1) // (unit * 512) + (1 if kind == 'minix' and sz > 7 * 1024 else 0)
        rnd = random.Random(seed)
        k = 0
        while nunits - sum(free) < fill * nunits:      # fill to `fill` with copies
            files[k] = alloc(need(sizes[k % len(sizes)])); k += 1
        for r in range(rounds):
            victim = rnd.choice(list(files))
            for i in files.pop(victim): free[i] = 1
            sz = rnd.choice(sizes) * rnd.choice((1, 1, 1, 2, 4))
            got = alloc(need(sz))
            if got: files[k] = got; k += 1
        pieces = [1 + sum(1 for a, b in zip(v, v[1:]) if b != a + 1) for v in files.values() if v]
        row = [sum(pieces) / len(pieces), max(pieces), len(files)]
        for g in ('mfm', 'cf'):
            for mode in ('block', 'run'):
                d = Disk(g, block=unit * 512, buf_kb=64)
                for v in files.values():
                    if mode == 'block':
                        for x in v: d.read_block(x)
                    else:
                        r_ = [v[0]]
                        for x in v[1:] + [None]:
                            if x is not None and x == r_[-1] + 1: r_.append(x); continue
                            d.read_run(r_)
                            if x is not None: r_ = [x]
                row.append(d.t / 1000)
        res[kind] = row
    print('fill %d%%, %d rounds' % (fill * 100, rounds))
    print('| format | pieces per file (mean, max) | files | read all MFM, by block / by run (s) | read all CF, by block / by run (s) |')
    print('|---|---|---|---|---|')
    for k, v in res.items():
        print('| %s | %.2f, %d | %d | %.0f / %.0f | %.0f / %.0f |' % (k, v[0], v[1], v[2], v[3], v[4], v[5], v[6]))


if __name__ == '__main__':
    cmd, img = sys.argv[1], sys.argv[2]
    off = int(sys.argv[3]) if len(sys.argv) > 3 else 0
    {'space': cmd_space, 'speed': cmd_speed, 'age': cmd_age}[cmd](img, off)
