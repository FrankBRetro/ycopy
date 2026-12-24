/*
 * YCOPY - ysys.c: floppies through the XBIOS, and files through GEMDOS.
 * Copyright (c) 2026 Francis C Bullen. MIT licence (see LICENSE).
 *
 * The XBIOS is used rather than the floppy controller itself, so this
 * works beside MiNT, MagiC and hard disk drivers, and on every machine
 * with its own idea of high density.  One call is a side of a track at
 * most: 0.2 s to read or write, about 0.5 s to format.
 */
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <mint/osbind.h>
#include <mint/mintbind.h>
#include <mint/cookie.h>
#include <mint/ostruct.h>
#include "ycopy.h"

const char sys_sep = '\\';

/* ---- the machine ---------------------------------------------------------- */

static short nflops;
static unsigned short osver;

static long look(void)                  /* Supexec()                     */
{
    nflops = *(volatile short *)0x4A6L;
    osver = (*(unsigned short **)0x4F2L)[1];
    return 0;
}

static int have(long id, long *v)
{
    long d = 0;
    if (Getcookie(id, &d) != C_FOUND) return 0;
    if (v) *v = d;
    return 1;
}

int fl_drives(void)
{
    if (!osver) Supexec(look);
    return nflops >= 2 ? 3 : nflops == 1 ? 1 : 0;
}

/* the _FDC cookie's high byte: 0 DD, 1 HD, 2 ED.  TOS 1.x has none. */
int fl_hd(void)
{
    long v;
    return have(0x5F464443L, &v) && ((v >> 24) & 0xFF) >= 1;
}

void *fl_buf(void)                      /* the floppy's DMA needs ST RAM */
{
    static void *p;
    long r;
    if (p) return p;
    r = (long)Mxalloc(FL_BUF, 0);
    if (r == -32) r = (long)Malloc(FL_BUF);     /* no Mxalloc: old TOS   */
    if (r > 0) p = (void *)r;
    return p;
}

/* ---- floppies --------------------------------------------------------------- */

static int locked = -1;                 /* the drive Dlock() took        */

void fl_lock(int dev, int on)
{
    if (!on) {
        if (locked == dev) Dlock(0, dev);       /* MiNT forgets the old disk */
        locked = -1;
        return;
    }
    if (locked == dev) return;
    if ((have(0x4D694E54L, 0) || have(0x4D616758L, 0)) && Dlock(1, dev) == 0) locked = dev;
}

int fl_locked(int dev) { return locked == dev; }

void fl_touch(int dev)
{
    long b[4];
    Dfree(b, dev + 1);
}

#define CHANGED (-14)                   /* only news to GEMDOS           */

int fl_read(int dev, int t, int s, int sec, int n, void *buf)
{
    int r = Floprd(buf, 0L, dev, sec, t, s, n);
    if (r == CHANGED) r = Floprd(buf, 0L, dev, sec, t, s, n);
    return r;
}

int fl_write(int dev, int t, int s, int sec, int n, const void *buf)
{
    int r = Flopwr((void *)buf, 0L, dev, sec, t, s, n);
    if (r == CHANGED) r = Flopwr((void *)buf, 0L, dev, sec, t, s, n);
    return r;
}

int fl_verify(int dev, int t, int s, int spt)
{
    short *bad = (short *)fl_buf();     /* it lists the bad sectors      */
    int r = Flopver(bad, 0L, dev, 1, t, s, spt);
    if (r == CHANGED) r = Flopver(bad, 0L, dev, 1, t, s, spt);
    if (r) return r;
    return bad[0] ? -16 : 0;
}

/* Sectors start further round on each side, so that the next one comes by
 * just after the program has got to it: TOS 1.2 and up take a table. */
int fl_format(int dev, int t, int s, int spt, int shift)
{
    static short order[MAXSPT];
    int i, r;
    fl_drives();
    for (i = 0; i < spt; i++) order[i] = (short)((i + spt - shift) % spt + 1);
    if (osver >= 0x0102 && spt > 1)
        r = Flopfmt(fl_buf(), order, dev, spt, t, s, -1, 0x87654321L, 0xE5E5);
    else
        r = Flopfmt(fl_buf(), 0L, dev, spt, t, s, 1, 0x87654321L, 0xE5E5);
    return r;
}

/* ---- files --------------------------------------------------------------------- */

long sys_open(const char *p)   { return Fopen(p, 0); }
long sys_create(const char *p) { return Fcreate(p, 0); }
long sys_append(const char *p)
{
    long f = Fopen(p, 2);
    if (f < 0) return Fcreate(p, 0);
    Fseek(0L, (short)f, 2);
    return f;
}
long sys_read(long f, void *p, long n)        { return Fread((short)f, n, p); }
long sys_write(long f, const void *p, long n) { return Fwrite((short)f, n, p); }
long sys_seek(long f, long pos)               { return Fseek(pos, (short)f, 0); }
long sys_size(long f)
{
    long at = Fseek(0L, (short)f, 1), n = Fseek(0L, (short)f, 2);
    Fseek(at, (short)f, 0);
    return n;
}
int  sys_close(long f) { return (int)Fclose((short)f); }
void sys_date(long f, u16 time, u16 date)
{
    unsigned short d[2];
    if (!date) return;
    d[0] = time;
    d[1] = date;
    Fdatime((void *)d, (short)f, 1);
}
void sys_delete(const char *p) { Fdelete(p); }

static int drive_no(const char *p)      /* 0 A:, -1 none                 */
{
    static const char drives[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ123456";
    const char *d;
    int c = p[0] >= 'a' && p[0] <= 'z' ? p[0] - 32 : p[0];
    if (!c || p[1] != ':') return Dgetdrv();
    d = strchr(drives, c);
    return d ? (int)(d - drives) : -1;
}

int sys_exists(const char *path)
{
    char p[PATHMAX + 16];
    int n = (int)strlen(path), d;
    long a;
    if (!n || n >= (int)sizeof p) return 0;
    strcpy(p, path);
    while (n > 1 && p[n - 1] == '\\') p[--n] = 0;
    if (n == 2 && p[1] == ':') {                /* a drive itself        */
        d = drive_no(p);
        return d >= 0 && (Drvmap() & (1UL << d)) ? 2 : 0;
    }
    a = Fattrib(p, 0, 0);
    if (a < 0) return 0;
    return a & 0x10 ? 2 : 1;
}

int sys_mkdir(const char *p) { return (int)Dcreate(p); }

long sys_free(const char *path)
{
    unsigned long b[4];                 /* free, total, bytes, sectors   */
    int d = drive_no(path);
    if (d < 0 || Dfree((void *)b, d + 1) < 0) return -1;
    /* clusters of 512 bytes and more: no overflow, and near enough */
    return (long)(b[0] / 2 * (b[2] * b[3] / 512));
}

int sys_onfloppy(const char *path)
{
    int d = drive_no(path);
    return d == 0 || d == 1;
}

int sys_fullpath(const char *p) { return p[0] && p[1] == ':' && p[2] == '\\'; }
long sys_random(void) { return Random(); }
long sys_ms(void) { return (long)(clock() * 1000L / CLOCKS_PER_SEC); }

/* Dpathconf() says how long a name may be.  Plain TOS has no such call:
 * then, and for anything up to 12, names there are 8.3. */
int sys_namemax(const char *dir)
{
    char d[PATHMAX];
    size_t n = strlen(dir);
    long r;
    if (n >= sizeof d)
    {
        return 12;
    }
    strcpy(d, dir);
    if (n > 3 && d[n - 1] == '\\')
    {
        d[n - 1] = 0;
    }
    r = Dpathconf(d, 3);
    if (r < 13)
    {
        return 12;
    }
    return r > 255 ? 255 : (int)r;
}

/* A folder is read with Dopendir() and Dreaddir(), which give long names;
 * where there is no Dopendir() (plain TOS: EINVFN) with Fsfirst(), which
 * only ever gives 8.3 names. */
#define EINVFN (-32L)

static _DTA dta;
static long dirh;                       /* Dopendir()'s, or 0            */
static char dirpath[PATHMAX];           /* the folder, ending in '\'     */
static char dirext[8];

static int ext_is(const char *name)
{
    const char *e = strrchr(name, '.');
    const char *x = dirext;
    if (!e)
    {
        return 0;
    }
    for (e++; *e && *x; e++, x++)
    {
        if ((*e | 32) != (*x | 32))
        {
            return 0;
        }
    }
    return !*e && !*x;
}

static int dir_next_long(char *name)
{
    static char buf[4 + 256];
    char path[PATHMAX + 16];
    for (;;)
    {
        if (Dreaddir((short)sizeof buf, dirh, buf) != 0)
        {
            Dclosedir(dirh);
            dirh = 0;
            return 0;
        }
        if (!ext_is(buf + 4) || strlen(dirpath) + strlen(buf + 4) >= sizeof path)
        {
            continue;
        }
        strcpy(path, dirpath);
        strcat(path, buf + 4);
        if (sys_exists(path) == 1)      /* a file, not a folder          */
        {
            strcpy(name, buf + 4);
            return 1;
        }
    }
}

static int found(long r, _DTA *old, char *name)
{
    if (r == 0) {
        memcpy(name, dta.dta_name, 14);
        name[13] = 0;
    }
    Fsetdta(old);
    return r == 0;
}

int sys_dirfirst(const char *dir, const char *ext, char *name)
{
    char pat[PATHMAX + 16];
    _DTA *old;
    long r;
    size_t n;
    if (dirh)
    {
        Dclosedir(dirh);
        dirh = 0;
    }
    path_join(dirpath, dir, "");
    if (!dirpath[0] || strlen(ext) >= sizeof dirext)
    {
        return 0;
    }
    strcpy(dirext, ext);
    strcpy(pat, dirpath);
    n = strlen(pat);
    if (n > 3)
    {
        pat[n - 1] = 0;                 /* without the last '\'          */
    }
    r = Dopendir(pat, 0);
    if (r != EINVFN)
    {
        if ((r & 0xFF000000L) == 0xFF000000L)
        {
            return 0;                   /* an error                      */
        }
        dirh = r;
        return dir_next_long(name);
    }
    old = (_DTA *)Fgetdta();
    path_join(pat, dir, "*.");
    strcat(pat, ext);
    Fsetdta(&dta);
    return found(Fsfirst(pat, 0x01), old, name);
}

int sys_dirnext(char *name)
{
    _DTA *old;
    if (dirh)
    {
        return dir_next_long(name);
    }
    old = (_DTA *)Fgetdta();
    Fsetdta(&dta);
    return found(Fsnext(), old, name);
}
