/*
 * YCOPY - ygeom.c: disk layouts, BPBs and boot sectors.
 * Copyright (c) 2026 Francis C Bullen. MIT licence (see LICENSE).
 */
#include <string.h>
#include "ycopy.h"

static int le(const u8 *p) { return p[0] | p[1] << 8; }
static void put(u8 *p, int v) { p[0] = (u8)v; p[1] = (u8)(v >> 8); }

void bpb_get(const u8 *b, Bpb *p)
{
    p->bps = le(b + 11);
    p->spc = b[13];
    p->res = le(b + 14);
    p->nfat = b[16];
    p->ndir = le(b + 17);
    p->total = le(b + 19);
    p->media = b[21];
    p->spf = le(b + 22);
    p->spt = le(b + 24);
    p->sides = le(b + 26);
}

int geom_ok(const Geom *g)
{
    return g->tracks >= 1 && g->tracks <= MAXTRK && g->spt >= 1 && g->spt <= MAXSPT &&
           g->sides >= 1 && g->sides <= 2;
}

int bpb_geom(const Bpb *b, Geom *g)
{
    Geom n;
    if (b->bps != SEC || b->spt < 1 || b->spt > MAXSPT || b->sides < 1 || b->sides > 2 ||
        b->total < 1 || b->total % (b->spt * b->sides)) return 0;
    n.spt = b->spt;
    n.sides = b->sides;
    n.tracks = (int)(b->total / (b->spt * b->sides));
    if (!geom_ok(&n) || n.tracks < 30) return 0;
    *g = n;
    return 1;
}

/* Flopfmt() has fixed gaps: 10 sectors fit on a DD track and 20 on HD;
 * from 13 it takes the disk for HD.  11 and 21 need a track writer. */
int geom_canformat(const Geom *g)
{
    return geom_ok(g) && (g->spt <= 10 || (g->spt >= 13 && g->spt <= 20));
}

int geom_fromsize(long bytes, Geom *g)
{
    static const u8 trk[] = { 80, 81, 82, 83, 84, 79, 85, 86, 78, 40, 41, 42 };
    static const u8 spt[] = { 9, 10, 11, 18, 20, 21, 8, 12, 19, 22 };
    unsigned i, k;
    int s;
    if (bytes <= 0 || bytes % SEC) return 0;
    for (i = 0; i < sizeof trk; i++)
        for (s = 2; s > 0; s--)
            for (k = 0; k < sizeof spt; k++)
                if ((long)trk[i] * s * spt[k] * SEC == bytes) {
                    g->tracks = trk[i];
                    g->sides = s;
                    g->spt = spt[k];
                    return 1;
                }
    return 0;
}

static unsigned checksum(const u8 *b)
{
    unsigned v = 0;
    int i;
    for (i = 0; i < SEC; i += 2) v += b[i] << 8 | b[i + 1];
    return v & 0xFFFF;
}

int boot_exec(const u8 *b) { return checksum(b) == 0x1234; }

/* TOS knows disks apart by this number.  A boot sector that is run at
 * boot is left alone: some check themselves. */
void boot_serial(u8 *b, long serial)
{
    if (boot_exec(b)) return;
    b[8] = (u8)(serial >> 16);
    b[9] = (u8)(serial >> 8);
    b[10] = (u8)serial;
    if (boot_exec(b)) b[10] ^= 1;
}

/* the PC's layouts for 720K and 1.44M, and the same way for the others */
static void blank_bpb(const Geom *g, Bpb *b)
{
    int hd = geom_hd(g);
    long n;
    b->bps = SEC;
    b->spc = hd ? 1 : 2;
    b->res = 1;
    b->nfat = 2;
    b->ndir = hd ? 224 : 112;
    b->total = (long)geom_units(g) * g->spt;
    b->media = hd ? 0xF0 : g->sides == 2 ? 0xF9 : 0xF8;
    b->spt = g->spt;
    b->sides = g->sides;
    for (b->spf = 1; ; b->spf++) {
        n = (b->total - b->res - 2L * b->spf - b->ndir / 16) / b->spc + 2;
        if ((n * 3 + 1) / 2 <= (long)b->spf * SEC) break;
    }
}

int geom_blank(const Geom *g, const char *label, long serial, int unit, u8 *buf)
{
    Bpb b;
    long sec, first = (long)unit * g->spt;
    int i, k, dirs;
    u8 *p;
    blank_bpb(g, &b);
    dirs = b.res + b.nfat * b.spf;
    if (first >= dirs + b.ndir / 16) return 0;
    memset(buf, 0, (size_t)g->spt * SEC);
    for (i = 0; i < g->spt; i++) {
        sec = first + i;
        p = buf + (long)i * SEC;
        if (sec == 0) {
            memcpy(p, "\353\064\220YCOPY", 8);
            put(p + 11, b.bps);
            p[13] = (u8)b.spc;
            put(p + 14, b.res);
            p[16] = (u8)b.nfat;
            put(p + 17, b.ndir);
            put(p + 19, (int)b.total);
            p[21] = (u8)b.media;
            put(p + 22, b.spf);
            put(p + 24, b.spt);
            put(p + 26, b.sides);
            p[510] = 0x55;
            p[511] = 0xAA;
            if (boot_exec(p)) p[509] = 1;
            boot_serial(p, serial);
        } else if (sec < dirs && (sec - b.res) % b.spf == 0) {
            p[0] = (u8)b.media;
            p[1] = p[2] = 0xFF;
        } else if (sec == dirs && label && *label) {
            for (k = 0; k < 11; k++) {
                int c = *label ? (u8)*label++ : ' ';
                p[k] = (u8)(c >= 'a' && c <= 'z' ? c - 32 : c);
            }
            p[11] = 8;
        }
    }
    return 1;
}
