#!/usr/bin/env python3
"""Read a MINIX v1 image (ELKS, 1 KB blocks): inodes, directory tree, and
the blocks of each file in order (indirect blocks included).

load(path, offset=0) -> Fs with .files (list of Node), .sb (superblock
fields), .nblocks. Used by fssim.py (task B1b)."""
import struct, sys

S_IFMT, S_IFDIR, S_IFREG, S_IFLNK = 0o170000, 0o040000, 0o100000, 0o120000


class Node:
    def __init__(s, ino, path, mode, size, nlinks):
        s.ino, s.path, s.mode, s.size, s.nlinks = ino, path, mode, size, nlinks
        s.data = []        # data blocks in file order (0 = hole)
        s.meta = []        # indirect blocks
        s.names = []       # directory: names it holds (dirs only)

    @property
    def kind(s):
        t = s.mode & S_IFMT
        return {S_IFDIR: 'dir', S_IFREG: 'file', S_IFLNK: 'link'}.get(t, 'dev')


class Fs:
    pass


def load(path, offset=0):
    raw = open(path, 'rb').read()[offset:]
    B = lambda n: raw[n * 1024:(n + 1) * 1024]
    fs = Fs()
    ninodes, nzones, imap, zmap, firstdata, logz, maxsize, magic = \
        struct.unpack('<HHHHHHIH', B(1)[:18])
    if magic not in (0x137f, 0x138f):
        raise ValueError('%s: not MINIX v1 (magic %x)' % (path, magic))
    fs.namelen = 14 if magic == 0x137f else 30
    fs.dirent = fs.namelen + 2
    fs.ninodes, fs.nblocks, fs.imap, fs.zmap, fs.firstdata = ninodes, nzones, imap, zmap, firstdata
    fs.itable = 2 + imap + zmap
    fs.iblocks = (ninodes * 32 + 1023) // 1024

    def inode(n):
        off = fs.itable * 1024 + (n - 1) * 32
        b = raw[off:off + 32]
        mode, uid, size, mtime, gid, nl = struct.unpack('<HHIIBB', b[:14])
        return mode, size, nl, struct.unpack('<9H', b[14:32])

    seen = {}
    fs.files = []

    def walk(ino, p):
        if ino in seen:
            seen[ino].nlinks_seen += 1
            return
        mode, size, nl, z = inode(ino)
        n = Node(ino, p, mode, size, nl)
        n.nlinks_seen = 1
        seen[ino] = n
        fs.files.append(n)
        t = mode & S_IFMT
        if t in (S_IFDIR, S_IFREG, S_IFLNK):
            nb = (size + 1023) // 1024
            zl = list(z[:7])
            if z[7]:
                n.meta.append(z[7])
                zl += list(struct.unpack('<512H', B(z[7])))
            if z[8]:
                n.meta.append(z[8])
                for zz in struct.unpack('<512H', B(z[8])):
                    if zz:
                        n.meta.append(zz)
                        zl += list(struct.unpack('<512H', B(zz)))
            n.data = zl[:nb]
        if t == S_IFDIR:
            data = b''.join(B(b) if b else bytes(1024) for b in n.data)[:size]
            for i in range(0, len(data), fs.dirent):
                e, = struct.unpack('<H', data[i:i + 2])
                name = data[i + 2:i + fs.dirent].split(b'\0')[0].decode('latin1')
                if e:
                    n.names.append(name)
                if e and name not in ('.', '..'):
                    walk(e, p.rstrip('/') + '/' + name)

    walk(1, '/')
    return fs


if __name__ == '__main__':
    off = int(sys.argv[2]) if len(sys.argv) > 2 else 0
    fs = load(sys.argv[1], off)
    for n in fs.files:
        print('%-5s %7d %3d blk %s' % (n.kind, n.size, len(n.data), n.path))
