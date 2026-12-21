#!/usr/bin/env python3
"""
mkrsc.py - builds YCopy's GEM resource files, one per language, from the
texts in rsc/lang/*.txt (FArchive's resource builder, with YCopy's own
trees).
Copyright (c) 2026 Francis C Bullen. MIT licence (see LICENSE).

    python3 rsc/mkrsc.py          (from the project folder; make rsc)

Writes
    rsc/ycopy.rsc (and ycopyde.rsc ... for each rsc/lang/xx.txt there is)
    src/ycrsc.h                       object and string numbers for the C code

Every language gets the same trees with the same object numbers; only the
texts, and the positions and widths that follow from them, differ.

The files are plain (pre-AES 4) RSC files that every TOS loads, and the
script refuses anything that could upset TOS 1.x-4.x or EmuTOS:
  - a file over 32000 bytes (rsrc_load offsets are 16 bit; keep clear of
    the signed range);
  - alerts with more than 5 lines of 32 characters or 3 buttons of 10
    (the TOS form_alert limits; %.30s counts as 30, %ld as 8, %d as 5);
  - drop-down menus wider than 32 characters, longer than 20 items, or
    bigger than the AES's save buffer (a quarter of a 640x200 screen);
  - a menu bar wider than 79 characters;
  - dialogs that don't fit a 640x400 or 640x200 desktop in a window
    (also with MagiC's wider check boxes);
  - translations whose printf codes differ from the English ones;
  - characters the Atari character set doesn't have (Czech is written
    without accents: the ST system font has no Czech letters).
"""
import os, re, sys, struct, unicodedata

HERE = os.path.dirname(os.path.abspath(__file__))
TOP = os.path.dirname(HERE)

LANGS = [('en', ''), ('de', 'DE'), ('fr', 'FR'), ('it', 'IT'), ('es', 'ES'), ('cs', 'CZ')]

# ------------------------------------------------------------ AES values
G_BOX, G_TEXT, G_BOXTEXT, G_IMAGE, G_IBOX, G_BUTTON = 20, 21, 22, 23, 25, 26
G_STRING, G_FTEXT, G_FBOXTEXT, G_ICON, G_TITLE = 28, 29, 30, 31, 32
SELECTABLE, DEFAULT, EXIT, EDITABLE, RBUTTON, LASTOB = 1, 2, 4, 8, 16, 32
HIDETREE, TOUCHEXIT = 128, 64
SELECTED, DISABLED, OUTLINED, SHADOWED = 1, 8, 16, 32

# Atari ST character set, 0x80-0xFF (Wikipedia, "Atari ST character set")
ATARI_HIGH = ("ÇüéâäàåçêëèïîìÄÅÉæÆôöòûùÿÖÜ¢£¥ßƒáíóúñÑªº¿⌐¬½¼¡«»ãõØøœŒÀÃÕ¨´†¶©®™"
              "ĳĲאבגדהוזחטיכלמנסעפצקרשתןךםףץ§∧∞αβΓπΣσµτΦΘΩδ∮ϕ∈∩≡±≥≤⌠⌡÷≈°•·√ⁿ²³¯")
assert len(ATARI_HIGH) == 128
ATARI = {c: 0x80 + i for i, c in enumerate(ATARI_HIGH)}


def encode(text, lang, where):
    if lang == 'cs':          # no Czech letters in the ST font: no accents
        text = ''.join(c for c in unicodedata.normalize('NFD', text)
                       if unicodedata.category(c) != 'Mn')
    out = bytearray()
    for c in text:
        o = ord(c)
        if o < 0x80:
            out.append(o)
        elif c in ATARI:
            out.append(ATARI[c])
        else:
            die('%s: %r has no Atari character (%s)' % (where, c, lang))
    return bytes(out)


ERRORS = []


def die(msg):
    ERRORS.append(msg)


# ------------------------------------------------------------- the texts
def load_texts(lang):
    t = {}
    path = os.path.join(HERE, 'lang', lang + '.txt')
    with open(path, encoding='utf-8') as f:
        for n, line in enumerate(f, 1):
            line = line.rstrip('\n')
            if not line.strip() or line.lstrip().startswith('#'):
                continue
            m = re.match(r'^\s*(\w+)\s*=\s*"(.*)"\s*$', line)
            if not m:
                die('%s:%d: not key = "text"' % (path, n))
                continue
            v = m.group(2).replace('\\"', '"').replace('\\\\', '\\')
            t[m.group(1)] = v
    return t


SPEC = re.compile(r'%(?:%|[-+ #0]*(\d+)?(?:\.(\d+))?(l?)([sdxuc]))')


def specs(s):
    return [m.group(0) for m in SPEC.finditer(s) if m.group(0) != '%%']


def shown_len(s):
    """longest length of s once formatted (for the limit checks)"""
    n, pos = 0, 0
    for m in SPEC.finditer(s):
        n += m.start() - pos
        pos = m.end()
        if m.group(0) == '%%':
            n += 1
        elif m.group(4) == 's':
            n += int(m.group(2)) if m.group(2) else 32
        else:
            # a width says how wide it is (%3d: 3); otherwise a guess
            n += int(m.group(1)) if m.group(1) else (8 if m.group(3) else 5)
    return n + len(s) - pos


def check_alert(key, s, lang):
    m = re.match(r'^\[(\d)\]\[(.*)\]\[(.*)\]$', s)
    if not m:
        die('%s %s: not an alert: %s' % (lang, key, s))
        return
    lines, buttons = m.group(2).split('|'), m.group(3).split('|')
    if len(lines) > 5:
        die('%s %s: %d lines (5 at most)' % (lang, key, len(lines)))
    for l in lines:
        if shown_len(l) > 32:
            die('%s %s: line "%s" can be %d characters (32 at most)' % (lang, key, l, shown_len(l)))
    if len(buttons) > 3:
        die('%s %s: %d buttons (3 at most)' % (lang, key, len(buttons)))
    for b in buttons:
        if shown_len(b) > 10:
            die('%s %s: button "%s" can be %d characters (10 at most)' % (lang, key, b, shown_len(b)))
    if len(s) > 255:
        die('%s %s: alert longer than 255 characters' % (lang, key))


# -------------------------------------------------------------- trees
def ch(c, px=0):
    """object coordinate: characters in the low byte, pixels in the high"""
    return (c & 0xFF) | ((px & 0xFF) << 8)


class Obj:
    def __init__(self, typ, flags, state, spec, x, y, w, h, name):
        self.typ, self.flags, self.state, self.spec = typ, flags, state, spec
        self.x, self.y, self.w, self.h = x, y, w, h
        self.name = name
        self.next = self.head = self.tail = -1


class Tree:
    def __init__(self, name):
        self.name = name
        self.objs = []

    def add(self, parent, typ, spec, x, y, w, h, flags=0, state=0, name=None):
        o = Obj(typ, flags, state, spec, x, y, w, h, name)
        idx = len(self.objs)
        self.objs.append(o)
        if parent is not None:
            p = self.objs[parent]
            if p.head < 0:
                p.head = idx
            else:
                self.objs[p.tail].next = idx
            p.tail = idx
            o.next = parent
        return idx

    def finish(self):
        self.objs[-1].flags |= LASTOB
        return self


class Ted:
    def __init__(self, text, tmpl, valid, font=3, just=0, color=0x1180, thick=-1):
        self.text, self.tmpl, self.valid = text, tmpl, valid
        self.font, self.just, self.color, self.thick = font, just, color, thick


class Bits:                       # a picture in one colour, 32 wide
    def __init__(self, color=1):
        self.px = [[0] * 32 for _ in range(32)]
        self.color = color

    def set(self, x, y):
        if 0 <= x < 32 and 0 <= y < 32:
            self.px[y][x] = 1

    def words(self):
        out = b''
        for row in self.px:
            v = 0
            for b in row:
                v = (v << 1) | b
            out += struct.pack('>I', v)
        return out


class Icon:
    def __init__(self, data, mask, text):
        self.data, self.mask, self.text = data, mask, text


# ------------------------------------------------------------- pictures
FONT5x7 = {
    '!': ["..#..", "..#..", "..#..", "..#..", "..#..", ".....", "..#.."],
    '?': [".###.", "#...#", "....#", "...#.", "..#..", ".....", "..#.."],
}


def glyph(b, ch_, x0, y0, scale):
    for r, row in enumerate(FONT5x7[ch_]):
        for c, v in enumerate(row):
            if v == '#':
                for dy in range(scale):
                    for dx in range(scale):
                        b.set(x0 + c * scale + dx, y0 + r * scale + dy)


def alert_icons():
    note, quest, stop = Bits(), Bits(), Bits()
    for y in range(3, 30):                       # note: triangle with !
        half = (y - 3) * 14 // 26
        for x in (16 - half, 16 + half, 15 - half, 17 + half):
            note.set(x, y)
    for x in range(2, 31):
        note.set(x, 29); note.set(x, 30)
    for r, row in enumerate(FONT5x7['!']):
        for c, v in enumerate(row):
            if v == '#':
                for dy in range(3):
                    for dx in range(2):
                        note.set(12 + c * 2 + dx, 9 + r * 3 + dy)
    for i in range(32):                          # question: box with ?
        for t in (1, 2):
            quest.set(i, t); quest.set(i, 31 - t + 1); quest.set(t, i); quest.set(31 - t + 1, i)
    glyph(quest, '?', 9, 6, 3)
    import math                                  # stop: octagon and a bar
    pts = []
    for k in range(8):
        a = math.pi / 8 + k * math.pi / 4
        pts.append((16 + 15 * math.cos(a), 16 + 15 * math.sin(a)))
    for y in range(32):
        for x in range(32):
            inside = all((pts[(k + 1) % 8][0] - pts[k][0]) * (y + .5 - pts[k][1]) -
                         (pts[(k + 1) % 8][1] - pts[k][1]) * (x + .5 - pts[k][0]) >= 0
                         for k in range(8))
            if inside:
                stop.set(x, y)
    for y in range(13, 19):
        for x in range(7, 25):
            stop.px[y][x] = 0
    return note, quest, stop


# ----------------------------------------------------------------- menus
def menu_tree(T, titles, menus, lang, tname):
    """titles: keys; menus: lists of (key | '-' | ('$text',)) , shortcut).
    The layout of build_menu() in the old tree.c: root, bar, active area,
    titles, screen area, then each drop-down's box and items."""
    t = Tree(tname)
    tt = [' ' + T(k) + ' ' for k in titles]
    width = sum(len(s) for s in tt)
    if width + 2 > 79:
        die('%s %s: menu bar is %d characters wide' % (lang, tname, width + 2))
    root = t.add(None, G_IBOX, 0, 0, 0, 80, 25)
    bar = t.add(root, G_BOX, 0x00001100, 0, 0, 80, ch(0, 2) | 1)
    act = t.add(bar, G_IBOX, 0, 2, 0, width, ch(1, 3))
    x, tx = 0, []
    for i, s in enumerate(tt):
        tx.append(x)
        t.add(act, G_TITLE, s, x, 0, len(s), ch(1, 3), name='MT_%d' % i)
        x += len(s)
    scr = t.add(root, G_IBOX, 0, 0, ch(1, 3), 80, 19)
    items = {}
    for i, m in enumerate(menus):
        rows = []
        for key, short in m:
            if key == '-':
                rows.append(None)
            else:
                label = key[1:] if key.startswith('$') else T(key)
                rows.append((key, label, short))
        need = max(2 + shown_len(r[1]) + 2 + len(r[2]) + 1 for r in rows if r)
        if i == 0:
            need = max(need, 21)
        w = need
        texts = []
        for r in rows:
            if r is None:
                texts.append(('-', '-' * w, DISABLED))
                continue
            key, label, short = r
            pad = w - 2 - shown_len(label) - len(short) - 1
            texts.append((key, '  ' + label + ' ' * pad + short + ' ', 0))
        if w > 32:
            die('%s %s: menu %d is %d characters wide (32 at most)' % (lang, tname, i, w))
        if len(rows) > 20:
            die('%s %s: menu %d has %d items (20 at most)' % (lang, tname, i, len(rows)))
        # TOS saves the screen under a drop-down in a buffer of a quarter
        # of the screen: 640x200 in 2 planes is 8000 bytes = 32000 pixels
        if (w * 8 + 2) * (len(rows) * 8 + 2) > 32000:
            die('%s %s: menu %d is too big for the AES menu buffer' % (lang, tname, i))
        bx = 2 + tx[i]
        if bx + w > 80:
            bx = 80 - w
        box = t.add(scr, G_BOX, 0x00FF1100, bx, 0, w, len(rows), name='MB_%d' % i)
        for k, (key, text, st) in enumerate(texts):
            nm = None if key == '-' else ('MI_' + key.split('_', 1)[1].upper() if not key.startswith('$') else None)
            o = t.add(box, G_STRING, text, 0, k, w, 1, state=st, name=nm)
            items.setdefault(i, []).append(o)
    return t.finish(), items


# --------------------------------------------------------- flow dialogs
MAXW = 78        # root width in characters: 624 pixels, fits 640 with the frame
MAXH = 21        # rows: 336 + window frame fits 640x400; 168 fits 640x200


def check_dialog(t, lang, magic_right=0):
    """magic_right: the right edge of the widest row once MagiC has made
    its check boxes 1.5 characters wider each (tree_finish in wdlg.c)"""
    root = t.objs[0]
    w, h = root.w & 0xFF, (root.h & 0xFF) + (root.h >> 8) / 8     # rows of 8, the worst
    if max(w, magic_right + 1) > MAXW:
        die('%s %s: dialog is %d characters wide (%.1f with MagiC check boxes)'
            % (lang, t.name, w, magic_right + 1))
    if h > MAXH:
        die('%s %s: dialog is %.1f rows high (%d at most)' % (lang, t.name, h, MAXH))


def row_buttons(t, root, T, keys, x, y, exit_=True, default=None, gap=1, minw=8):
    out = []
    for k in keys:
        w = max(len(T(k)) + 2, minw)
        o = t.add(root, G_BUTTON, T(k), x, y, w, 1,
                  flags=SELECTABLE | (EXIT if exit_ else 0) | (DEFAULT if k == default else 0),
                  name=None)
        out.append(o)
        x += w + gap
    return out, x


def alert_tree(icons):
    """laid out by the program (wdlg.c) for each alert"""
    t = Tree('ALERT')
    root = t.add(None, G_BOX, 0x00021100, 0, 0, 40, 9, state=OUTLINED, name='A_ROOT')
    t.add(root, G_BOX, 0x00FF1170, 0, 0, 1, 1, flags=HIDETREE, name='A_PANEL')
    for nm, b in zip(('A_NOTE', 'A_QUEST', 'A_STOP'), icons):
        t.add(root, G_IMAGE, ('bitblk', b), 2, 1, ch(0, 32), ch(0, 32), flags=HIDETREE, name=nm)
    for i in range(5):
        t.add(root, G_STRING, '', 9, 1 + i, 32, 1, name='A_L%d' % (i + 1))
    for i in range(3):
        t.add(root, G_BUTTON, '', 9 + i * 12, 7, 10, 1, flags=SELECTABLE | EXIT, name='A_B%d' % (i + 1))
    return t.finish()


# ------------------------------------------------------------ the writer
def write_rsc(path, trees, frstrs, lang):
    strings = bytearray()
    sref = {}

    def addstr(b):
        off = 36 + len(strings)
        strings.extend(b + b'\0')
        return off

    # pass 1: strings
    tedlist, iconlist, bitlist = [], [], []
    for t in trees:
        for o in t.objs:
            s = o.spec
            if isinstance(s, str):
                o._soff = addstr(encode(s, lang, t.name))
            elif isinstance(s, Ted):
                s._t = addstr(encode(s.text, lang, t.name).ljust(len(s.tmpl), b'\0')[:len(s.tmpl)])
                s._m = addstr(s.tmpl.encode())
                s._v = addstr(s.valid.encode())
                tedlist.append(s)
            elif isinstance(s, Icon):
                s._txt = addstr(encode(s.text, lang, t.name).ljust(12, b'\0'))
                iconlist.append(s)
            elif isinstance(s, tuple) and s[0] == 'bitblk':
                bitlist.append(s[1])
    froffs = [addstr(encode(s, lang, 'free string')) for s in frstrs]
    if len(strings) & 1:
        strings.append(0)
    pos = 36 + len(strings)
    # image data
    imdata = bytearray()
    for ic in iconlist:
        ic._m = pos + len(imdata); imdata += ic.mask.words()
        ic._d = pos + len(imdata); imdata += ic.data.words()
    for b in bitlist:
        b._d = pos + len(imdata); imdata += b.words()
    o_imdata = pos
    pos += len(imdata)
    o_frstr = pos
    frtab = b''.join(struct.pack('>I', x) for x in froffs)
    pos += len(frtab)
    o_bitblk = pos
    bits = b''
    for b in bitlist:
        b._off = pos + len(bits)
        bits += struct.pack('>Ihhhhh', b._d, 4, 32, 0, 0, b.color)
    pos += len(bits)
    o_frimg = pos
    o_ted = pos
    teds = b''
    for s in tedlist:
        s._off = pos + len(teds)
        teds += struct.pack('>IIIhhhhhhhh', s._t, s._m, s._v, s.font, 0, s.just, s.color, 0,
                            s.thick, len(s.tmpl) + 1, len(s.tmpl) + 1)
    pos += len(teds)
    o_icon = pos
    icons = b''
    for ic in iconlist:
        ic._off = pos + len(icons)
        icons += struct.pack('>IIIhhhhhhhhhhh', ic._m, ic._d, ic._txt, 0x1000, 0, 0,
                             16, 0, 32, 32, 0, 32, 64, 8)
    pos += len(icons)
    o_obj = pos
    objs = b''
    nobs = 0
    roots = []
    for t in trees:
        roots.append(pos + len(objs))
        for o in t.objs:
            s = o.spec
            if isinstance(s, str):
                spec = o._soff
            elif isinstance(s, Ted):
                spec = s._off
            elif isinstance(s, Icon):
                spec = s._off
            elif isinstance(s, tuple):
                spec = s[1]._off
            else:
                spec = s & 0xFFFFFFFF
            objs += struct.pack('>hhhHHHIHHHH', o.next, o.head, o.tail, o.typ, o.flags,
                                o.state, spec, o.x, o.y, o.w, o.h)
            nobs += 1
    pos += len(objs)
    o_tree = pos
    trtab = b''.join(struct.pack('>I', r) for r in roots)
    pos += len(trtab)
    size = pos
    hdr = struct.pack('>18H', 0, o_obj, o_ted, o_icon, o_bitblk, o_frstr, 36, o_imdata,
                      o_frimg, o_tree, nobs, len(trees), len(tedlist), len(iconlist),
                      len(bitlist), len(frstrs), 0, size)
    data = hdr + bytes(strings) + bytes(imdata) + frtab + bits + teds + icons + objs + trtab
    assert len(data) == size
    if size > 32000:
        die('%s: %d bytes (32000 at most)' % (os.path.basename(path), size))
    with open(path, 'wb') as f:
        f.write(data)
    return size


# ---------------------------------------------------------- YCopy's icons
WHITE, BLACK, RED, GREEN, BLUE, YELLOW, GREY = 0, 1, 2, 3, 4, 6, 8


class Pic:
    """An icon as one bitmap for each colour, none over another: plain
    G_IMAGEs, so every TOS shows it in colour.  With 4 colours
    the program makes do with red and green (ycopy.c), and in mono it shows
    only the black one, so that must do alone."""
    def __init__(self):
        self.px = [[None] * 32 for _ in range(32)]

    def dot(self, x, y, c):
        if 0 <= x < 32 and 0 <= y < 32:
            self.px[y][x] = c

    def fill(self, x, y, w, h, c):
        for j in range(y, y + h):
            for i in range(x, x + w):
                self.dot(i, j, c)

    def frame(self, x, y, w, h):
        self.fill(x, y, w, 1, BLACK); self.fill(x, y + h - 1, w, 1, BLACK)
        self.fill(x, y, 1, h, BLACK); self.fill(x + w - 1, y, 1, h, BLACK)

    def art(self, x, y, rows, key):
        for j, r in enumerate(rows):
            for i, c in enumerate(r):
                if c in key:
                    self.dot(x + i, y + j, key[c])

    def layers(self):
        out = []
        for c in (WHITE, GREY, YELLOW, BLUE, GREEN, RED, BLACK):
            b = Bits(c)
            for y in range(32):
                for x in range(32):
                    if self.px[y][x] == c:
                        b.set(x, y)
            if any(map(any, b.px)):
                out.append(b)
        return out


def floppy(p, x, y, s, color=BLUE):
    p.fill(x, y, s, s, color)
    p.frame(x, y, s, s)
    p.dot(x + s - 1, y, None); p.dot(x + s - 2, y + 1, BLACK)       # its corner
    u = s // 4
    w = s - 2 * u
    p.fill(x + u, y, w, s // 3, GREY)                               # shutter
    p.frame(x + u, y, w, s // 3 + 1)
    p.fill(x + u + w - max(2, s // 6) - 1, y + 2, max(1, s // 9), s // 3 - 3, BLACK)
    top = y + s // 2 + 1
    p.fill(x + 3, top, s - 6, y + s - top, WHITE)                   # label
    p.frame(x + 2, top - 1, s - 4, y + s - top + 1)
    for j in range(top + 1, y + s - 2, 2):
        p.fill(x + 4, j, s - 8, 1, BLACK)


def page(p, x, y, w=13, h=17):
    p.fill(x, y, w, h, WHITE)
    p.frame(x, y, w, h)
    for i in range(4):                                              # dog-ear
        for j in range(4):
            p.dot(x + w - 4 + i, y + j, BLACK if i == j or i == 0 or j == 3 else None if i > j else WHITE)
    for j in range(y + 6, y + h - 2, 3):
        p.fill(x + 3, j, w - 6, 1, BLACK)


def folder(p, x, y, w=20, h=15):
    p.fill(x, y + 2, w, h - 2, YELLOW)
    p.fill(x + 1, y, w // 2 - 1, 3, YELLOW)
    p.frame(x, y + 2, w, h - 2)
    p.fill(x + 1, y, w // 2 - 1, 1, BLACK)
    p.dot(x, y + 1, BLACK); p.dot(x + w // 2, y + 1, BLACK)
    p.fill(x + 1, y + 2, w // 2 - 1, 1, YELLOW)
    p.fill(x + 1, y + 5, w - 2, 1, BLACK)


DOWN = ["..#####..", "..#ggg#..", "..#ggg#..", "..#ggg#..", "###ggg###", "#ggggggg#",
        ".#ggggg#.", "..#ggg#..", "...#g#...", "....#...."]
RIGHT = [''.join(DOWN[j][i] for j in range(10)) for i in range(9)]
LEFT = [r[::-1] for r in RIGHT]
AKEY = {'#': BLACK, 'g': GREEN}


def icons():
    d = {}
    p = d['READ'] = Pic()
    floppy(p, 0, 0, 18); p.art(20, 1, DOWN, AKEY); page(p, 19, 14)
    p = d['WRITE'] = Pic()
    page(p, 0, 0); p.art(17, 1, DOWN, AKEY); floppy(p, 14, 14, 18)
    p = d['COPY'] = Pic()
    floppy(p, 0, 0, 16); p.art(20, 2, DOWN, AKEY); floppy(p, 16, 16, 16)
    p = d['BATCH'] = Pic()
    floppy(p, 0, 0, 18); floppy(p, 7, 7, 18); floppy(p, 14, 14, 18)
    p = d['FORMAT'] = Pic()                     # a disk's tracks and sectors
    for y in range(32):
        for x in range(32):
            r = ((x - 15.5) ** 2 + (y - 15.5) ** 2) ** .5
            if r < 16:
                ring = r >= 14.8 or 10 <= r < 10.9 or 6 <= r < 7
                a, b = abs(x - 15.5), abs(y - 15.5)
                spoke = r > 6 and (a < 1 or b < 1 or abs(a - b) < .8)
                p.dot(x, y, BLACK if ring or spoke else WHITE if r < 6 else GREY)
    p.fill(14, 14, 4, 4, BLACK)
    p = d['EXTRACT'] = Pic()
    floppy(p, 0, 0, 16); p.art(20, 2, DOWN, AKEY); folder(p, 10, 15, 22, 17)
    p = d['CONVERT'] = Pic()
    page(p, 0, 0); page(p, 19, 15); p.art(16, 2, RIGHT, AKEY); p.art(5, 21, LEFT, AKEY)
    p = d['STOP'] = Pic()
    stop = alert_icons()[2]
    for y in range(32):
        for x in range(32):
            if stop.px[y][x]:
                p.dot(x, y, RED)
    for y in range(32):                         # an outline, and a white bar
        for x in range(32):
            if p.px[y][x] == RED and any(not (0 <= x + i < 32 and 0 <= y + j < 32 and stop.px[y + j][x + i])
                                         for i, j in ((1, 0), (-1, 0), (0, 1), (0, -1))):
                p.dot(x, y, BLACK)
    p.fill(8, 14, 16, 4, WHITE)
    p = d['DRIVE'] = Pic()                      # a floppy drive, a disk going in
    floppy(p, 6, 0, 20)
    p.fill(0, 14, 32, 17, GREY); p.frame(0, 14, 32, 17)
    p.fill(3, 18, 26, 3, BLACK)
    p.fill(22, 24, 6, 3, WHITE); p.frame(21, 23, 8, 5)
    p.fill(4, 24, 4, 3, GREEN); p.frame(3, 23, 6, 5)
    p = d['FOLDER'] = Pic()
    folder(p, 1, 4, 30, 24)
    p = d['DISK'] = Pic()                       # by the progress bar: the disk,
    floppy(p, 0, 0, 20)                         # and which way it goes
    p = d['OUT'] = Pic()
    p.art(21, 5, RIGHT, AKEY)
    p = d['IN'] = Pic()
    p.art(21, 5, LEFT, dict(AKEY, g=RED))
    return d


# ---------------------------------------------------------- YCopy's trees
YC_MENUS = (
    ['m_ycopy', 'm_file', 'm_disk', 'm_image', 'm_options'],
    [
        [('mi_about', ''), ('-', ''), ('$Desk Accessory 1', ''), ('$Desk Accessory 2', ''),
         ('$Desk Accessory 3', ''), ('$Desk Accessory 4', ''), ('$Desk Accessory 5', ''),
         ('$Desk Accessory 6', '')],
        [('mi_work', ''), ('mi_save', '^S'), ('-', ''), ('mi_quit', '^Q')],
        [('mi_detect', '^D'), ('mi_layout', '^L'), ('-', ''), ('mi_read', '^R'), ('mi_write', '^W'),
         ('mi_copy', '^Y'), ('mi_batch', '^B'), ('-', ''), ('mi_format', '^F'), ('-', ''), ('mi_stop', '^K')],
        [('mi_extract', '^E'), ('mi_convert', '^T')],
        [('mi_fmt', ''), ('mi_verify', ''), ('mi_serial', ''), ('mi_over', '')],
    ])

SEGS, SEGW = 40, 11             # the progress bar: SEGS as in ycopy.h


def px(v):
    """pixels, for a font 8 wide"""
    return ch(v // 8, v % 8)


def button(t, root, text, x, y, w, name, flags=SELECTABLE | EXIT):
    return t.add(root, G_BUTTON, text, x, y, w, 1, flags=flags, name=name)


def radios(t, root, texts, names, x, y, w):
    """on one row in a box of their own; room for the pictures"""
    box = t.add(root, G_IBOX, 0, x, y, len(texts) * (w + 3), 1)
    for i, s in enumerate(texts):
        t.add(box, G_BUTTON, s, i * (w + 2), 0, w, 1, flags=SELECTABLE | RBUTTON, name=names[i])


def picture(t, parent, pic, x, y):
    for b in pic.layers():
        t.add(parent, G_IMAGE, ('bitblk', b), x, y, ch(0, 32), ch(0, 32))


def panels(t, root, n=1):
    """white, behind the text where the window has a colour: the first
    objects in the tree, placed and shown by the program"""
    for _ in range(n):
        t.add(root, G_BOX, 0x00001170, 0, 0, 1, 1, flags=HIDETREE)


def popup(t, root, x, y, w, name):
    """a pop-up menu's button: the program puts the text in, with an arrow"""
    return t.add(root, G_BOXTEXT, Ted('', ' ' * w, ''), x, y, w, 1, flags=SELECTABLE | TOUCHEXIT,
                 state=SHADOWED, name=name)


def tool(t, root, pic, text, x, y, name):
    """an icon to click, 8 characters wide, with its name in small letters"""
    b = t.add(root, G_BOX, 0x00FF1100, x, y, 8, ch(0, 46), flags=SELECTABLE | EXIT, name=name)
    picture(t, b, pic, ch(2, 0), ch(0, 3))
    t.add(b, G_TEXT, Ted(text, '_' * len(text), '', font=5, just=2, color=0x1100, thick=0),
          ch(0, 2), ch(0, 37), ch(7, 4), ch(0, 6))


def main_tree(T, lang, ic):
    t = Tree('MAIN')
    w = 75
    root = t.add(None, G_BOX, 0x00021100, 0, 0, w, ch(5, 92), name='M_ROOT')
    panels(t, root, 2)
    picture(t, root, ic['DRIVE'], 2, ch(0, 8))
    popup(t, root, 8, ch(0, 10), 6, 'M_DRIVE')
    popup(t, root, 17, ch(0, 10), 26, 'M_LAYOUT')
    t.add(root, G_STRING, '', 8, ch(1, 18), 60, 1, name='M_INFO')
    for i, k in enumerate(('READ', 'WRITE', 'COPY', 'BATCH', 'FORMAT', 'EXTRACT', 'CONVERT', 'STOP')):
        tool(t, root, ic[k], T('t_' + k.lower()), 2 + i * 9, ch(1, 38), 'M_' + k)

    # the progress bar: a segment for every SEGS-th of the disk.  The disk's
    # arrow points to the bar for reading, and to the disk for writing
    y = 92
    picture(t, root, ic['DISK'], 2, ch(1, y))
    for nm, k in (('M_READING', 'OUT'), ('M_WRITING', 'IN')):
        b = t.add(root, G_IBOX, 0, 2, ch(1, y), ch(0, 32), ch(0, 20), flags=HIDETREE, name=nm)
        picture(t, b, ic[k], 0, 0)
    g = t.add(root, G_BOX, 0x00FF1100, 7, ch(1, y), px(SEGS * SEGW + 3), ch(0, 20), name='M_BAR')
    for i in range(SEGS):
        t.add(g, G_BOX, 0x00001173, px(2 + i * SEGW), ch(0, 2), px(SEGW - 1), ch(0, 16), flags=HIDETREE,
              name='M_SEG' if i == 0 else None)
    t.add(root, G_STRING, '', 65, ch(1, y + 2), 5, 1, name='M_PERCENT')
    t.add(root, G_STRING, '', 2, ch(2, y + 18), w - 4, 1, name='M_TEXT')
    t.objs[0].h = ch(4, 110)
    check_dialog(t, lang)
    return t.finish()


def ok_cancel(t, root, T, y, w, ok, names, default=True):
    b = max(len(T(ok)), len(T('b_cancel'))) + 4
    button(t, root, T(ok), w - 4 - 2 * b, y, b, names[0], SELECTABLE | EXIT | (DEFAULT if default else 0))
    button(t, root, T('b_cancel'), w - 2 - b, y, b, names[1])


def layout_tree(T, lang):
    """any layout, in numbers"""
    t = Tree('LAYOUT')
    w = 38
    root = t.add(None, G_BOX, 0x00021100, 0, 0, w, 9, name='LA_ROOT')
    panels(t, root)
    a = max(len(T(k)) for k in ('l_tracks', 'l_sectors', 'l_sides')) + 4
    for i, (k, nm) in enumerate((('l_tracks', 'LA_TRACKS'), ('l_sectors', 'LA_SECTORS'))):
        t.add(root, G_STRING, T(k), 2, 1 + 2 * i, len(T(k)), 1)
        t.add(root, G_FBOXTEXT, Ted('', '__', '99'), a, 1 + 2 * i, 3, 1, flags=EDITABLE, name=nm)
    t.add(root, G_STRING, T('l_sides'), 2, 5, len(T('l_sides')), 1)
    radios(t, root, ['1', '2'], ['LA_SIDE1', 'LA_SIDE2'], a, 5, 4)
    ok_cancel(t, root, T, 7, w, 'b_ok', ('LA_OK', 'LA_CANCEL'))
    check_dialog(t, lang)
    return t.finish()


def format_tree(T, lang, ic):
    t = Tree('FORMAT')
    w = 50
    root = t.add(None, G_BOX, 0x00021100, 0, 0, w, 10, name='FO_ROOT')
    panels(t, root)
    picture(t, root, ic['FORMAT'], 2, 1)
    a = 8 + max(len(T('l_layout')), len(T('l_label'))) + 2
    t.add(root, G_STRING, T('l_layout'), 8, 1, len(T('l_layout')), 1)
    popup(t, root, a, 1, 26, 'FO_LAYOUT')
    t.add(root, G_STRING, T('l_label'), 8, 3, len(T('l_label')), 1)
    t.add(root, G_FBOXTEXT, Ted('', '_' * 11, 'N' * 11), a, 3, 12, 1, flags=EDITABLE, name='FO_LABEL')
    t.add(root, G_STRING, T('fo_warn'), 8, 5, len(T('fo_warn')), 1)
    # no button for Return: it shouldn't take a disk's contents away
    ok_cancel(t, root, T, 7, w, 'b_format', ('FO_OK', 'FO_CANCEL'), default=False)
    t.objs[0].h = 9
    check_dialog(t, lang)
    return t.finish()


def batch_tree(T, lang, ic):
    t = Tree('BATCH')
    w = 60
    root = t.add(None, G_BOX, 0x00021100, 0, 0, w, 12, name='BA_ROOT')
    panels(t, root)
    picture(t, root, ic['BATCH'], 2, 1)
    f = t.add(root, G_BOX, 0x00FF1100, 8, 1, ch(5, 0), ch(0, 38), flags=SELECTABLE | EXIT, name='BA_FOLDER')
    picture(t, f, ic['FOLDER'], ch(0, 4), ch(0, 3))
    t.add(root, G_STRING, '', 15, 1, 44, 1, name='BA_PATH')
    t.add(root, G_STRING, '', 15, 3, 44, 1, name='BA_FIRST')
    x = 8
    y = ch(3, 24)
    t.add(root, G_STRING, T('ba_name'), x, y, len(T('ba_name')), 1)
    x += len(T('ba_name')) + 1
    t.add(root, G_FBOXTEXT, Ted('', '_' * 5, 'N' * 5), x, y, 6, 1, flags=EDITABLE, name='BA_NAME')
    x += 9
    t.add(root, G_STRING, T('ba_from'), x, y, len(T('ba_from')), 1)
    x += len(T('ba_from')) + 1
    t.add(root, G_FBOXTEXT, Ted('', '_' * 4, '9' * 4), x, y, 5, 1, flags=EDITABLE, name='BA_FROM')
    radios(t, root, ['.ST', '.MSA'], ['BA_ST', 'BA_MSA'], x + 8, y, 7)
    button(t, root, T('ba_auto'), 8, ch(5, 24), len(T('ba_auto')) + 2, 'BA_AUTO', SELECTABLE)
    ok_cancel(t, root, T, ch(7, 24), w, 'b_start', ('BA_OK', 'BA_CANCEL'))
    t.objs[0].h = ch(9, 24)
    check_dialog(t, lang, x + 8 + 20)
    return t.finish()


def about_tree(T, lang, ic):
    t = Tree('ABOUT')
    lines = [T('ab_1'), T('ab_2'), T('ab_3')]
    w = max(44, max(len(s) for s in lines) + 10)
    root = t.add(None, G_BOX, 0x00021100, 0, 0, w, 10, name='AB_ROOT')
    panels(t, root)
    picture(t, root, ic['COPY'], 2, 1)
    t.add(root, G_STRING, '', 8, 1, w - 10, 1, name='AB_VER')
    for i, s in enumerate(lines):
        t.add(root, G_STRING, s, 8, 3 + i, len(s), 1)
    y = 3 + len(lines) + 1
    b = len(T('b_ok')) + 6
    button(t, root, T('b_ok'), w - 2 - b, y, b, 'AB_OK', SELECTABLE | EXIT | DEFAULT)
    t.objs[0].h = y + 2
    check_dialog(t, lang)
    return t.finish()


def popup_tree():
    """filled in by wdlg.c (MAXPOP items)"""
    t = Tree('POPUP')
    root = t.add(None, G_BOX, 0x00FF1100, 0, 0, 20, 10, state=SHADOWED)
    for i in range(10):
        t.add(root, G_STRING, '', 0, i, 20, 1, flags=SELECTABLE)
    return t.finish()


def icon_window(ic):
    """what the iconified window shows: object 1"""
    t = Tree('ICONIFY')
    root = t.add(None, G_BOX, 0x00001100, 0, 0, ch(0, 72), ch(0, 72))
    b = t.add(root, G_IBOX, 0, 0, 0, ch(0, 32), ch(0, 32))
    picture(t, b, ic['COPY'], 0, 0)
    return t.finish()


def header_name(key):
    return 'S_' + key.upper()


# free strings: everything in en.txt that the trees don't use
TREE_ONLY = re.compile(r'^(m_|mi_|ab_|b_|ba_|l_|t_|fo_)')


def build(lang, texts, en):
    def T(k):
        if k not in texts:
            if lang != 'en':
                print('  %s: %s not translated, English used' % (lang, k))
            return en[k]
        return texts[k]

    for k, v in texts.items():
        if k not in en:
            die('%s: unknown key %s' % (lang, k))
        elif specs(v) != specs(en[k]):
            die('%s %s: printf codes %s, English has %s' % (lang, k, specs(v), specs(en[k])))
    for k in en:
        if T(k).startswith('[') and T(k)[1:2].isdigit():
            check_alert(k, T(k), lang)

    note, quest, stop = alert_icons()
    menu, _ = menu_tree(T, YC_MENUS[0], YC_MENUS[1], lang, 'MENU')
    ic = icons()
    trees = [menu, main_tree(T, lang, ic), layout_tree(T, lang), format_tree(T, lang, ic), batch_tree(T, lang, ic),
             about_tree(T, lang, ic), alert_tree((note, quest, stop)), popup_tree(), icon_window(ic)]
    strings = [k for k in en if not TREE_ONLY.match(k)]
    suffix = dict(LANGS)[lang]
    size = write_rsc(os.path.join(HERE, 'ycopy%s.rsc' % suffix.lower()), trees,
                     [T(k) for k in strings], lang)
    return trees, strings, size


def write_header(path, prog, trees, strings):
    lines = ['/* %s - generated by rsc/mkrsc.py: do not edit (edit rsc/lang/xx.txt)' % os.path.basename(path),
             ' * Copyright (c) 2026 Francis C Bullen. MIT licence (see LICENSE). */',
             '#ifndef %s_H' % prog.upper(), '#define %s_H' % prog.upper(), '']
    for i, t in enumerate(trees):
        lines.append('#define T_%-12s %d' % (t.name, i))
    lines.append('')
    for t in trees:
        named = [(o.name, i) for i, o in enumerate(t.objs) if o.name]
        if named:
            lines.append('/* %s */' % t.name)
            for nm, i in named:
                lines.append('#define %-14s %d' % (nm, i))
        lines.append('#define %-14s %d' % (t.name + '_NOBJ', len(t.objs)))
        lines.append('')
    for i, k in enumerate(strings):
        lines.append('#define %-18s %d' % (header_name(k), i))
    lines.append('#define %-18s %d' % ('S_COUNT', len(strings)))
    lines += ['', '#endif', '']
    with open(path, 'w') as f:
        f.write('\n'.join(lines))


def main():
    en = load_texts('en')
    results = {}
    for lang, suf in LANGS:
        if lang != 'en' and not os.path.exists(os.path.join(HERE, 'lang', lang + '.txt')):
            continue
        texts = load_texts(lang) if lang != 'en' else en
        results[lang] = build(lang, texts, en)
    if ERRORS:
        print('\n'.join(ERRORS))
        print('%d problem(s): the resource files are not usable' % len(ERRORS))
        sys.exit(1)
    for lang in results:
        a = [[(o.typ, o.flags & ~DEFAULT, o.name) for o in t.objs] for t in results[lang][0]]
        b = [[(o.typ, o.flags & ~DEFAULT, o.name) for o in t.objs] for t in results['en'][0]]
        if a != b:
            print('%s: trees differ from English' % lang)
            sys.exit(1)
    trees, strings, _ = results['en']
    write_header(os.path.join(TOP, 'src', 'ycrsc.h'), 'ycrsc', trees, strings)
    for lang in results:
        print('%-2s  ycopy%s.rsc %5d bytes' % (lang, dict(LANGS)[lang].lower(), results[lang][2]))


if __name__ == '__main__':
    main()
