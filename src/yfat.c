/*
 * YCOPY - yfat.c: reads the files out of an image of a TOS disk.
 * Copyright (c) 2026 Francis C Bullen. MIT licence (see LICENSE).
 *
 * Images come from anywhere, so nothing in them is believed: chains can't
 * loop, and names can't leave the folder they are extracted into.
 */
#include <stdlib.h>
#include <string.h>
#include "ycopy.h"

static const char no_tos[] = "Not a TOS disk (no directory)";

static int le(const u8 *p) { return p[0] | p[1] << 8; }

const u8 *fat_sector(Fat *f, long sec)
{
    int unit = (int)(sec / f->im->g.spt);
    if (sec < 0 || unit >= geom_units(&f->im->g)) return 0;
    if (unit != f->have) {
        f->have = -1;
        if (img_read(f->im, unit, f->trk)) return 0;
        f->have = unit;
    }
    return f->trk + (sec % f->im->g.spt) * SEC;
}

int fat_next(Fat *f, int c)
{
    long o = c + (c >> 1);
    int v;
    if (c < 2 || c >= f->clusters + 2 || o + 1 >= (long)f->b.spf * SEC) return 0;
    v = le(f->fat + o);
    v = c & 1 ? v >> 4 : v & 0xFFF;
    return v < 2 || v >= f->clusters + 2 ? 0 : v;
}

/* 1 an entry, 0 the end of the directory, -1 deleted, -2 not an entry */
static int entry(Fat *f, const u8 *e, Dent *d)
{
    static const char illegal[] = "\\/:*?\"<>|.";
    int i, n = 0, c, len = 0;
    if (!e[0]) return 0;
    if (e[0] == 0xE5) return -1;
    if (e[11] == 0x0F) return -1;               /* a long name's (VFAT)  */
    if (e[11] & 0xC0) return -2;
    if (e[0] == '.' ) return -1;                /* "." and ".."          */
    for (i = 0; i < 11; i++) {
        c = e[i];
        if (i == 0 && c == 5) c = 0xE5;
        if (c < 32) return -2;
    }
    for (i = 0; i < 11; i++) {
        if (i == 8) {
            for (len = 11; len > 8 && e[len - 1] == ' '; len--) ;
            if (len == 8) break;
            if (e[11] & 8 ? 0 : 1) d->name[n++] = '.';
        } else if (i == 0) for (len = 8; len > 1 && e[len - 1] == ' '; len--) ;
        if (i < 8 ? i >= len && !(e[11] & 8) : i >= len) continue;
        c = i == 0 && e[0] == 5 ? 0xE5 : e[i];
        if (!(e[11] & 8) && (c == ' ' || c == 127 || strchr(illegal, c))) c = '_';
        d->name[n++] = (char)c;
    }
    d->name[n] = 0;
    d->attr = e[11];
    d->time = (u16)le(e + 22);
    d->date = (u16)le(e + 24);
    d->clus = (u16)le(e + 26);
    d->size = (u32)le(e + 28) | (u32)le(e + 30) << 16;
    if (d->attr & 8) return 1;
    if (d->clus && (d->clus < 2 || d->clus >= f->clusters + 2)) return -2;
    if ((d->attr & 0x10) && !d->clus) return -2;
    return 1;
}

const char *fat_open(Fat *f, Image *im)
{
    const u8 *p;
    long n, i;
    int good = 0, bad = 0, r = -1;
    Dent d;
    memset(f, 0, sizeof *f);
    f->im = im;
    f->have = -1;
    f->trk = malloc((size_t)im->g.spt * SEC);
    if (!f->trk) return "Not enough memory";
    p = fat_sector(f, 0);
    if (!p) { fat_close(f); return "The image can't be read"; }
    bpb_get(p, &f->b);
    n = (long)geom_units(&im->g) * im->g.spt;
    if (f->b.bps != SEC || !(f->b.spc == 1 || f->b.spc == 2 || f->b.spc == 4 || f->b.spc == 8) ||
        f->b.res < 1 || f->b.nfat < 1 || f->b.nfat > 2 || f->b.spf < 1 || f->b.spf > 12 ||
        f->b.ndir < 16 || f->b.ndir > 1024 || f->b.total < 100 || f->b.total > n) {
        fat_close(f);
        return "Not a TOS disk (its boot sector has no layout)";
    }
    f->root = f->b.res + (long)f->b.nfat * f->b.spf;
    f->data = f->root + (f->b.ndir + 15) / 16;
    f->clusters = (int)((f->b.total - f->data) / f->b.spc);
    if (f->data >= f->b.total || f->clusters > 4085) { fat_close(f); return no_tos; }
    f->fat = malloc((size_t)f->b.spf * SEC);
    if (!f->fat) { fat_close(f); return "Not enough memory"; }
    /* TOS uses the second FAT, and so do we */
    for (i = 0; i < f->b.spf; i++) {
        p = fat_sector(f, f->b.res + (f->b.nfat - 1L) * f->b.spf + i);
        if (!p) { fat_close(f); return "The image can't be read"; }
        memcpy(f->fat + i * SEC, p, SEC);
    }
    for (i = 0; i < f->b.ndir && r; i++) {
        p = fat_sector(f, f->root + i / 16);
        r = p ? entry(f, p + i % 16 * 32, &d) : -2;
        if (r == 1) good++;
        if (r == -2) bad++;
    }
    if (bad > good) { fat_close(f); return no_tos; }
    return 0;
}

void fat_close(Fat *f)
{
    free(f->fat);
    free(f->trk);
    f->fat = f->trk = 0;
}

void fat_label(Fat *f, char *label)
{
    const u8 *p;
    Dent d;
    int i, r;
    label[0] = 0;
    for (i = 0; i < f->b.ndir; i++) {
        p = fat_sector(f, f->root + i / 16);
        r = p ? entry(f, p + i % 16 * 32, &d) : 0;
        if (r == 0) return;
        if (r == 1 && (d.attr & 8)) {
            strncpy(label, d.name, 11);
            label[11] = 0;
            for (i = (int)strlen(label); i > 0 && label[i - 1] == ' '; ) label[--i] = 0;
            return;
        }
    }
}

void walk_start(Walk *w, Fat *f)
{
    memset(w, 0, sizeof *w);
    w->f = f;
    w->depth = 1;
}

int walk_next(Walk *w)
{
    Fat *f = w->f;
    Level *l;
    const u8 *p;
    long sec;
    int r, per = f->b.spc * 16;
    size_t n;
    while (w->depth > 0) {
        l = &w->lv[w->depth - 1];
        if (!l->clus) {                         /* the root              */
            if (l->idx >= f->b.ndir) { w->depth--; continue; }
            sec = f->root + l->idx / 16;
        } else {
            if (l->idx >= per) {
                l->clus = (u16)fat_next(f, l->clus);
                l->idx = 0;
                if (!l->clus || --l->left <= 0) { w->depth--; continue; }
            }
            sec = fat_first(f, l->clus) + l->idx / 16;
        }
        p = fat_sector(f, sec);
        if (!p) { w->depth--; return -1; }
        r = entry(f, p + l->idx % 16 * 32, &w->d);
        l->idx++;
        if (r == 0) { w->depth--; continue; }
        if (r == -1) continue;
        if (r == -2) return -1;
        if (w->d.attr & 8) continue;            /* the disk's label      */
        n = strlen(w->d.name);
        if (l->pathlen + n + 2 > sizeof w->path / 2) return -1;
        if (l->pathlen) w->path[l->pathlen - 1] = sys_sep;
        strcpy(w->path + l->pathlen, w->d.name);
        if (w->d.attr & 0x10) {
            if (w->depth >= MAXDEPTH) return -1;
            if (w->seen[w->d.clus >> 3] & 1 << (w->d.clus & 7)) return -1;     /* a loop */
            w->seen[w->d.clus >> 3] |= (u8)(1 << (w->d.clus & 7));
            w->lv[w->depth].clus = w->d.clus;
            w->lv[w->depth].idx = 0;
            w->lv[w->depth].left = f->clusters;
            w->lv[w->depth].pathlen = l->pathlen + (int)n + 1;
            w->depth++;
        }
        return 1;
    }
    return 0;
}
