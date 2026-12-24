#!/usr/bin/env python3
# Copyright (c) 2026 Francis C Bullen. MIT licence (see LICENSE).
"""mkimg.py DIR - test images made without YCopy's own code: TOS disks in
DIR/img as .ST and (unpacked) .MSA, a disk that isn't one, and in DIR/want
the files YCEXTR.REX should take out of them."""
import os, random, struct, sys
top = sys.argv[1]
random.seed(7)


def fat12(tree, spt, sides, tracks, spc, spf, ndir, media):
    total = spt * sides * tracks
    root = 1 + 2 * spf
    data = root + ndir // 16
    img = bytearray(total * 512)
    n = (total - data) // spc
    free = list(range(2, n + 2))
    random.shuffle(free)                        # fragmented
    fat = {0: 0xF00 | media, 1: 0xFFF}

    def store(b):
        cs = [free.pop() for _ in range((len(b) + spc * 512 - 1) // (spc * 512))]
        for i, c in enumerate(cs):
            fat[c] = cs[i + 1] if i + 1 < len(cs) else 0xFFF
            o = (data + (c - 2) * spc) * 512
            part = b[i * spc * 512:(i + 1) * spc * 512]
            img[o:o + len(part)] = part
        return cs[0] if cs else 0

    def ent(name, attr, clus, size):
        base, _, ext = (name, '', '') if name[0] == '.' else name.partition('.')
        return struct.pack('<8s3sB10xHHHI', base.encode().ljust(8), ext.encode().ljust(3), attr,
                           0x6000, 0x3521, clus, size)

    def folder(t, isroot):
        out = b'' if isroot else ent('.', 16, 0, 0) + ent('..', 16, 0, 0)
        for k, v in t.items():
            if isinstance(v, dict):
                out += ent(k, 16, store(folder(v, False)), 0)
            else:
                out += b'\xe5' + bytes(31)      # a deleted one before each
                out += ent(k, 0x20, store(v), len(v))
        return out if isroot else out + bytes(32)
    r = ent('TESTDISK', 8, 0, 0) + folder(tree, True)
    img[root * 512:root * 512 + len(r)] = r
    f = bytearray(spf * 512)
    for c, v in fat.items():
        o = c + c // 2
        if c & 1:
            f[o] = f[o] & 15 | (v & 15) << 4; f[o + 1] = v >> 4
        else:
            f[o] = v & 255; f[o + 1] = f[o + 1] & 0xF0 | v >> 8
    img[512:512 + len(f)] = f
    img[512 + len(f):512 + 2 * len(f)] = f
    struct.pack_into('<HBHBHHBHHH', img, 11, 512, spc, 1, 2, ndir, total, media, spf, spt, sides)
    return bytes(img)


def msa(img, spt, sides, tracks):
    out = struct.pack('>5H', 0x0E0F, spt, sides - 1, 0, tracks - 1)
    n = spt * 512
    for i in range(0, len(img), n):
        out += struct.pack('>H', n) + img[i:i + n]
    return out


def write(tree, d):
    os.makedirs(d, exist_ok=True)
    for k, v in tree.items():
        p = os.path.join(d, k)
        write(v, p) if isinstance(v, dict) else open(p, 'wb').write(v)


rnd = lambda n: bytes(random.randrange(256) for _ in range(n))
A = {'README.TXT': b'hello\r\n', 'EMPTY.DAT': b'', 'AUTO': {'BOOT.PRG': rnd(30001), 'DEEP': {'A': {'B.BIN': rnd(1024)}}},
     'NOEXT': rnd(5), 'MANY': {'F%d.X' % i: rnd(i * 40) for i in range(120)}}
B = {'BIG.DAT': rnd(700000), 'DATA': {'ONE.TXT': b'1' * 511}}
os.makedirs(top + '/img'); os.makedirs(top + '/work')
open(top + '/img/GAMES 1.ST', 'wb').write(fat12(A, 9, 2, 80, 2, 5, 112, 0xF9))
open(top + '/img/bighd.msa', 'wb').write(msa(fat12(B, 18, 2, 80, 1, 9, 224, 0xF0), 18, 2, 80))
open(top + '/img/GAMES1.st', 'wb').write(fat12({'X.TXT': b'x'}, 10, 1, 82, 2, 5, 112, 0xF8))
open(top + '/img/LOADER.ST', 'wb').write(rnd(80 * 9 * 512) * 2)
open(top + '/img/JUNK.ST', 'wb').write(b'not an image')
open(top + '/img/My first long file name.v2.ST', 'wb').write(fat12({'L.TXT': b'long'}, 9, 2, 80, 2, 5, 112, 0xF9))
write(A, top + '/want/GAMES1'); write({'X.TXT': b'x'}, top + '/want/GAMES1_2'); write(B, top + '/want/BIGHD'); write({'L.TXT': b'long'}, top + '/want/MYFIRSTL')
