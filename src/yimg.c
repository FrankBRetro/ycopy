/*
 * YCOPY - yimg.c: disk images, .ST (the plain sectors) and .MSA (packed,
 * a side of a track at a time).
 * Copyright (c) 2026 Francis C Bullen. MIT licence (see LICENSE).
 *
 * Only one side of one track is ever in memory.  A "unit" is a side of a
 * track: track * sides + side.
 */
#include <stdlib.h>
#include <string.h>
#include "ycopy.h"

#define MSA_ID   0x0E0F
#define PACKROOM (TRKMAX + 64)

static const char e_mem[] = "Not enough memory";
static const char e_short[] = "The image is cut short";
static const char e_full[] = "The file can't be written (disk full?)";

static int be(const u8 *p) { return p[0] << 8 | p[1]; }
static void put(u8 *p, long v) { p[0] = (u8)(v >> 8); p[1] = (u8)v; }

/* from the name's own extension: not a dot in a folder's name */
int img_type(const char *path)
{
    const char *n = strrchr(path, sys_sep), *e;
    e = strrchr(n ? n + 1 : path, '.');
    if (!e) return IMG_NONE;
    if ((e[1] | 32) == 's' && (e[2] | 32) == 't' && !e[3]) return IMG_ST;
    if ((e[1] | 32) == 'm' && (e[2] | 32) == 's' && (e[3] | 32) == 'a' && !e[4]) return IMG_MSA;
    return IMG_NONE;
}

/* 0xE5, the byte, how many: for 5 or more of a byte, and for any 0xE5 */
long msa_pack(const u8 *s, long n, u8 *d)
{
    long i = 0, o = 0, k;
    while (i < n) {
        for (k = 1; i + k < n && s[i + k] == s[i]; k++) ;
        if (k > 4 || s[i] == 0xE5) {
            if (o + 4 >= n) return n;
            d[o++] = 0xE5;
            d[o++] = s[i];
            put(d + o, k);
            o += 2;
            i += k;
        } else {
            if (o + k >= n) return n;
            while (k-- > 0) d[o++] = s[i++];
        }
    }
    return o;
}

int msa_unpack(const u8 *s, long n, u8 *d, long want)
{
    long i = 0, o = 0, k;
    while (i < n) {
        if (s[i] != 0xE5) {
            if (o >= want) return 0;
            d[o++] = s[i++];
            continue;
        }
        if (i + 4 > n) return 0;
        k = be(s + i + 2);
        if (o + k > want) return 0;
        memset(d + o, s[i + 1], (size_t)k);
        o += k;
        i += 4;
    }
    return o == want;
}

static const char *give_up(Image *m, const char *why)
{
    if (m->f >= 0) sys_close(m->f);
    free(m->idx);
    free(m->pack);
    memset(m, 0, sizeof *m);
    m->f = -1;
    return why;
}

static const char *open_msa(Image *m, const u8 *h, long size)
{
    long pos = 10, want, n;
    int u;
    u8 w[2];
    m->type = IMG_MSA;
    m->g.spt = be(h + 2);
    m->g.sides = be(h + 4) + 1;
    m->g.tracks = be(h + 8) + 1;
    if (be(h + 6) != 0) return give_up(m, "An MSA of only some tracks can't be used");
    if (!geom_ok(&m->g)) return give_up(m, "Not a disk image (a damaged MSA?)");
    want = (long)m->g.spt * SEC;
    m->idx = malloc((size_t)geom_units(&m->g) * sizeof(long));
    m->pack = malloc(PACKROOM);
    if (!m->idx || !m->pack) return give_up(m, e_mem);
    for (u = 0; u < geom_units(&m->g); u++) {
        if (sys_seek(m->f, pos) < 0 || sys_read(m->f, w, 2) != 2) return give_up(m, e_short);
        n = be(w);
        if (n > want || n < 1) return give_up(m, "The MSA is damaged");
        m->idx[u] = pos;
        pos += 2 + n;
        if (pos > size) return give_up(m, e_short);
    }
    return 0;
}

const char *img_open(Image *m, const char *path)
{
    u8 h[SEC];
    long size;
    Bpb b;
    Geom g;
    memset(m, 0, sizeof *m);
    m->f = sys_open(path);
    if (m->f < 0) return "The image can't be opened";
    size = sys_size(m->f);
    if (size < 10 || sys_seek(m->f, 0) < 0 || sys_read(m->f, h, size < SEC ? size : SEC) < 10)
        return give_up(m, "Not a disk image");
    if (be(h) == MSA_ID && be(h + 2) <= MAXSPT && be(h + 4) <= 1) return open_msa(m, h, size);
    m->type = IMG_ST;
    if (size < SEC) return give_up(m, "Not a disk image");
    bpb_get(h, &b);
    if (bpb_geom(&b, &g) && b.total * SEC == size) m->g = g;
    else if (!geom_fromsize(size, &m->g)) return give_up(m, "Not a disk image: no disk has this size");
    return 0;
}

const char *img_create(Image *m, const char *path, int type, const Geom *g)
{
    u8 h[10];
    memset(m, 0, sizeof *m);
    m->type = type;
    m->g = *g;
    m->writing = 1;
    m->f = sys_create(path);
    if (m->f < 0) return "The file can't be made";
    if (type == IMG_MSA) {
        m->pack = malloc(PACKROOM);
        if (!m->pack) { give_up(m, 0); sys_delete(path); return e_mem; }
        put(h, MSA_ID);
        put(h + 2, g->spt);
        put(h + 4, g->sides - 1);
        put(h + 6, 0);
        put(h + 8, g->tracks - 1);
        if (sys_write(m->f, h, 10) != 10) { give_up(m, 0); sys_delete(path); return e_full; }
    }
    return 0;
}

const char *img_read(Image *m, int unit, u8 *buf)
{
    long n = (long)m->g.spt * SEC, k;
    u8 w[2];
    if (unit < 0 || unit >= geom_units(&m->g)) return e_short;
    if (m->type == IMG_ST) {
        if (sys_seek(m->f, unit * n) < 0 || sys_read(m->f, buf, n) != n) return e_short;
        return 0;
    }
    if (sys_seek(m->f, m->idx[unit]) < 0 || sys_read(m->f, w, 2) != 2) return e_short;
    k = be(w);
    if (k == n) return sys_read(m->f, buf, n) == n ? 0 : e_short;
    if (k > n || sys_read(m->f, m->pack, k) != k) return e_short;
    return msa_unpack(m->pack, k, buf, n) ? 0 : "The MSA is damaged";
}

const char *img_write(Image *m, const u8 *buf)
{
    long n = (long)m->g.spt * SEC, k = n;
    u8 w[2];
    m->unit++;
    if (m->type == IMG_MSA) {
        k = msa_pack(buf, n, m->pack);
        put(w, k);
        if (sys_write(m->f, w, 2) != 2) return e_full;
        if (k < n) return sys_write(m->f, m->pack, k) == k ? 0 : e_full;
    }
    return sys_write(m->f, buf, n) == n ? 0 : e_full;
}

const char *img_close(Image *m)
{
    int bad = 0;
    if (m->f >= 0 && m->type) bad = sys_close(m->f) != 0;
    m->f = -1;
    give_up(m, 0);
    return bad ? e_full : 0;
}
