/*
 * YCOPY - ycmd.c: the commands of the STREX port, YCOPY.1 (README.md has
 * the list).
 * Copyright (c) 2026 Francis C Bullen. MIT licence (see LICENSE).
 *
 * A command that uses a disk or an image for long is answered when the job
 * is done; the program, and other commands, go on meanwhile.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ycopy.h"

int yc_quit;
void (*yc_changed)(void);

static char error[120];
static void *ticket;                    /* the script waiting for the job */
static Image mnt;                       /* MOUNT                          */
static Fat   mfat;
static int   mounted;                   /* 1: an image, 2: with files     */
static char  mpath[PATHMAX];
static const char *mwhy;

static int up(int c) { return c >= 'a' && c <= 'z' ? c - 32 : c; }

static int same(const char *a, const char *b)
{
    while (*a && up((u8)*a) == up((u8)*b)) { a++; b++; }
    return !*a && !*b;
}

static long fail(long rc, const char *why)
{
    strncpy(error, why, sizeof error - 1);
    return rc;
}

/* the next word, or what is in quotes; NULL: no more */
static char *word(char **line)
{
    char *s = *line, *w, q = 0;
    while (*s == ' ' || *s == '\t') s++;
    if (!*s) { *line = s; return 0; }
    if (*s == '"' || *s == '\'') q = *s++;
    for (w = s; *s && (q ? *s != q : *s != ' ' && *s != '\t'); s++) ;
    if (*s) *s++ = 0;
    *line = s;
    return w;
}

static long say(RxsResult *res, const char *s) { rxs_set_result(res, s, -1); return 0; }

static int path_ok(const char *s) { return s && *s && strlen(s) < PATHMAX - 14 && sys_fullpath(s); }

static void unmount(void)
{
    if (mounted == 2) fat_close(&mfat);
    if (mounted) img_close(&mnt);
    mounted = 0;
}

static void info(char *d)               /* ST 80 9 2 DD TOS label        */
{
    char label[12];
    label[0] = 0;
    if (mounted == 2) fat_label(&mfat, label);
    sprintf(d, "%s %d %d %d %s %s %s", mnt.type == IMG_MSA ? "MSA" : "ST", mnt.g.tracks, mnt.g.spt,
            mnt.g.sides, geom_hd(&mnt.g) ? "HD" : "DD", mounted == 2 ? "TOS" : "OTHER", label);
}

static long mount(char *a, RxsResult *res)
{
    char t[80];
    const char *e;
    unmount();
    if (!path_ok(a)) return fail(RXS_RC_ERROR, "MOUNT needs an image's full path");
    e = img_open(&mnt, a);
    if (e) return fail(RXS_RC_ERROR, e);
    strcpy(mpath, a);
    mwhy = fat_open(&mfat, &mnt);
    mounted = mwhy ? 1 : 2;
    info(t);
    say(res, t);
    return 0;
}

/* results that grow */
static char *list;
static long  listlen, listmax;

static int add(const char *s)
{
    long n = (long)strlen(s);
    char *p;
    if (listlen + n + 2 > listmax) {
        p = realloc(list, (size_t)(listmax + 4096 + n));
        if (!p) return 0;
        list = p;
        listmax += 4096 + n;
    }
    if (listlen) list[listlen++] = '\n';
    strcpy(list + listlen, s);
    listlen += n;
    return 1;
}

static long give_list(RxsResult *res, int ok)
{
    if (ok) ok = rxs_set_result(res, list ? list : "", listlen);
    free(list);
    list = 0;
    listlen = listmax = 0;
    return ok ? 0 : fail(RXS_RC_ERROR, "Not enough memory");
}

static long list_files(RxsResult *res)
{
    static Walk w;
    char t[PATHMAX + 32];
    int r, ok = 1;
    if (!mounted) return fail(RXS_RC_ERROR, "No image is mounted");
    if (mounted == 1) return fail(RXS_RC_WARN, mwhy);
    walk_start(&w, &mfat);
    while (ok && (r = walk_next(&w)) != 0)
        if (r > 0) {
            if (w.d.attr & 0x10) sprintf(t, "%s%c", w.path, sys_sep);
            else sprintf(t, "%s %lu", w.path, (unsigned long)w.d.size);
            ok = add(t);
        }
    return give_list(res, ok);
}

static int cmp(const void *a, const void *b)
{
    return strcmp(*(char *const *)a, *(char *const *)b);
}

/* the images in a folder, sorted, a line each: STREX can't list a folder.
 * Names may be long, with spaces and several dots. */
#define MAXDIR 1000
static long dir_images(char *dir, RxsResult *res)
{
    static const char *const ext[] = { "ST", "MSA" };
    char name[256], **names;
    int i, r, n = 0, ok = 1;
    if (!path_ok(dir) || sys_exists(dir) != 2)
    {
        return fail(RXS_RC_ERROR, "No such folder (it needs a full path)");
    }
    names = malloc(MAXDIR * sizeof(char *));
    if (!names)
    {
        return fail(RXS_RC_ERROR, "Not enough memory");
    }
    for (i = 0; i < 2; i++)
    {
        for (r = sys_dirfirst(dir, ext[i], name); r; r = sys_dirnext(name))
        {
            if (n < MAXDIR && ok)
            {
                names[n] = malloc(strlen(name) + 1);
                if (names[n])
                {
                    strcpy(names[n++], name);
                }
                else
                {
                    ok = 0;
                }
            }
        }
    }
    qsort(names, (size_t)n, sizeof(char *), cmp);
    for (i = 0; ok && i < n; i++)
    {
        ok = add(names[i]);
    }
    for (i = 0; i < n; i++)
    {
        free(names[i]);
    }
    free(names);
    return give_list(res, ok);
}

static long start(Req *r, RxsResult *res)
{
    const char *e;
    if (job_busy()) return fail(RXS_RC_WARN, "YCopy is busy");
    ticket = rxs_defer(res);
    if (!ticket) return fail(RXS_RC_WARN, "Too many scripts are waiting");
    r->port = 1;
    e = job_start(r);
    if (e) {
        ticket = 0;                     /* answered now: not deferred    */
        return fail(RXS_RC_ERROR, e);
    }
    return RXS_DEFERRED;
}

int yc_waiting(void) { return ticket != 0; }

void yc_finished(RxsPort *p)
{
    void *t = ticket;
    if (!t) return;
    ticket = 0;
    if (job.rc) fail(0, job.text);
    /* a result only goes back with 0: RESULT after a warning is LASTRESULT */
    rxs_reply(p, t, job.rc, job.rc ? 0 : job.result, -1);
}

static int drive_of(const char *s)      /* A, A: or 0; -1                */
{
    int c = up((u8)s[0]);
    if (s[1] == ':' ? s[2] : s[1]) return -1;
    return c == 'A' ? 0 : c == 'B' ? 1 : -1;
}

static int number(const char *s)
{
    int v = 0;
    if (!s || !*s) return -1;
    for (; *s; s++) {
        if (*s < '0' || *s > '9' || v > 9999) return -1;
        v = v * 10 + *s - '0';
    }
    return v;
}

static long geometry(char *line, RxsResult *res)
{
    char t[40], *a = word(&line);
    Geom g;
    if (!a) {
        if (cfg.detect) return say(res, "AUTO");
        sprintf(t, "%d %d %d", cfg.g.tracks, cfg.g.spt, cfg.g.sides);
        return say(res, t);
    }
    if (same(a, "AUTO")) { cfg.detect = 1; return 0; }
    if (same(a, "DD") || same(a, "HD")) {
        g.tracks = 80;
        g.spt = same(a, "HD") ? 18 : 9;
        g.sides = 2;
    } else {
        g.tracks = number(a);
        g.spt = number(word(&line));
        g.sides = number(word(&line));
    }
    if (!geom_ok(&g)) return fail(RXS_RC_ERROR, "GEOMETRY takes AUTO, DD, HD, or tracks sectors sides");
    cfg.g = g;
    cfg.detect = 0;
    return 0;
}

static long onoff(int *v, char *a, RxsResult *res)
{
    if (!a) return say(res, *v ? "ON" : "OFF");
    if (same(a, "ON")) *v = 1;
    else if (same(a, "OFF")) *v = 0;
    else return fail(RXS_RC_ERROR, "It is ON or OFF");
    return 0;
}

static long folder(char *d, char *a, RxsResult *res)
{
    if (!a) return say(res, d);
    if (!path_ok(a) || sys_exists(a) != 2) return fail(RXS_RC_ERROR, "No such folder (it needs a full path)");
    if (sys_onfloppy(a)) return fail(RXS_RC_ERROR, "It must be on a hard disk");
    path_join(d, a, "");
    return 0;
}

static long batch(char *line, RxsResult *res)
{
    char t[PATHMAX + 16], *dir = word(&line), *name = word(&line), *type = word(&line);
    int kind = IMG_ST;
    long rc;
    if (!dir) {
        if (!cfg.bdir[0]) return fail(RXS_RC_WARN, "No batch has been set up");
        batch_path(t);
        return say(res, t);
    }
    if (type && !same(type, "ST") && !same(type, "MSA"))
        return fail(RXS_RC_ERROR, "An image is ST or MSA");
    if (type && same(type, "MSA")) kind = IMG_MSA;
    if (name && !batch_name(name)) return fail(RXS_RC_ERROR, "A batch's name is 1 to 5 letters and digits");
    rc = folder(cfg.bdir, dir, res);
    if (rc) return rc;
    cfg.btype = kind;
    cfg.bnext = 1;
    return 0;
}

static long status(RxsResult *res)
{
    static const char *const wait[] = { "", " SOURCE", " DEST", " NEXT", " MORE" };
    char t[200];
    long pc = job.total > 0 ? job.done * 100 / job.total : 0;
    if (!job_busy()) return say(res, "IDLE");
    sprintf(t, "%s %ld%s%s", job_verb(), pc, job.wait ? " WAITING" : "", wait[job.wait]);
    return say(res, t);
}

void yc_init(void) { strcpy(error, ""); }

long yc_command(void *user, char *line, RxsResult *res)
{
    char *cmd, *a, *b;
    long rc = 0;
    static Req r;
    (void)user;
    cmd = word(&line);
    if (!cmd) return fail(RXS_RC_FATAL, "Unknown command");
    memset(&r, 0, sizeof r);
    r.dev = r.dev2 = cfg.drive;

    /* asked at any time */
    if (same(cmd, "STATUS")) return status(res);
    if (same(cmd, "ERROR") || same(cmd, "LASTERROR")) return say(res, error);
    if (same(cmd, "LASTRESULT")) return say(res, job.result);
    if (same(cmd, "TEXT")) return say(res, job.text);
    if (same(cmd, "BADSECTORS")) { char t[12]; sprintf(t, "%d", job.bad); return say(res, t); }
    if (same(cmd, "VERSION")) return say(res, "YCopy " YC_VERSION);
    if (same(cmd, "STOP")) {
        if (!job_busy()) return fail(RXS_RC_WARN, "Nothing to stop");
        job_stop();
        return 0;
    }
    if (same(cmd, "CONTINUE")) {
        if (!job_busy() || !job.wait) return fail(RXS_RC_WARN, "It isn't waiting");
        job_answer(1);
        return 0;
    }
    if (same(cmd, "QUIT")) {
        if (job_busy()) return fail(RXS_RC_WARN, "YCopy is busy: STOP it first");
        unmount();
        yc_quit = 1;
        return 0;
    }
    if (same(cmd, "DIR")) return dir_images(word(&line), res);
    if (same(cmd, "MOUNT")) {
        a = word(&line);
        if (a) return mount(a, res);
        return mounted ? say(res, mpath) : fail(RXS_RC_WARN, "No image is mounted");
    }
    if (same(cmd, "UNMOUNT")) { unmount(); return 0; }
    if (same(cmd, "INFO")) {
        char t[80];
        if (!mounted) return fail(RXS_RC_ERROR, "No image is mounted");
        info(t);
        return say(res, t);
    }
    if (same(cmd, "LIST")) return list_files(res);

    if (job_busy()) return fail(RXS_RC_WARN, "YCopy is busy");

    /* settings */
    if (same(cmd, "DRIVE")) {
        a = word(&line);
        if (!a) return say(res, cfg.drive ? "B" : "A");
        if (drive_of(a) < 0 || !(fl_drives() >> drive_of(a) & 1)) return fail(RXS_RC_ERROR, "No such drive");
        cfg.drive = drive_of(a);
    }
    else if (same(cmd, "GEOMETRY")) rc = geometry(line, res);
    else if (same(cmd, "VERIFY")) rc = onoff(&cfg.verify, word(&line), res);
    else if (same(cmd, "FORMATWRITE")) rc = onoff(&cfg.fmtwrite, word(&line), res);
    else if (same(cmd, "NEWSERIAL")) rc = onoff(&cfg.newserial, word(&line), res);
    else if (same(cmd, "OVERWRITE")) rc = onoff(&cfg.overwrite, word(&line), res);
    else if (same(cmd, "WORKDIR")) rc = folder(cfg.work, word(&line), res);
    else if (same(cmd, "BATCH")) rc = batch(line, res);
    else if (same(cmd, "NUMBER")) {
        char t[12];
        a = word(&line);
        if (!a) { sprintf(t, "%d", cfg.bnext); return say(res, t); }
        if (number(a) < 1) return fail(RXS_RC_ERROR, "Not a number");
        cfg.bnext = number(a);
    }
    /* disks and images */
    else if (same(cmd, "DETECT")) { r.kind = J_DETECT; return start(&r, res); }
    else if (same(cmd, "FORMAT")) {
        a = word(&line);
        if (a && strlen(a) > 11) return fail(RXS_RC_ERROR, "A label has up to 11 characters");
        strcpy(cfg.label, a ? a : "");
        r.kind = J_FORMAT;
        return start(&r, res);
    } else if (same(cmd, "READ") || same(cmd, "WRITE")) {
        a = word(&line);
        if (!path_ok(a)) return fail(RXS_RC_ERROR, "It needs an image's full path");
        r.kind = same(cmd, "READ") ? J_READ : J_WRITE;
        strcpy(r.kind == J_READ ? r.dst : r.src, a);
        return start(&r, res);
    } else if (same(cmd, "COPY")) {
        a = word(&line);
        b = word(&line);
        if (a) r.dev = r.dev2 = drive_of(a);
        if (b) r.dev2 = drive_of(b);
        if (r.dev < 0 || r.dev2 < 0) return fail(RXS_RC_ERROR, "No such drive");
        r.kind = J_COPY;
        return start(&r, res);
    } else if (same(cmd, "NEXT")) {
        r.kind = J_BATCH;
        return start(&r, res);
    } else if (same(cmd, "CONVERT")) {
        a = word(&line);
        b = word(&line);
        if (!path_ok(a) || !path_ok(b)) return fail(RXS_RC_ERROR, "CONVERT needs two full paths");
        r.kind = J_CONVERT;
        strcpy(r.src, a);
        strcpy(r.dst, b);
        return start(&r, res);
    } else if (same(cmd, "EXTRACT")) {
        a = word(&line);
        b = word(&line);
        if (!b) {                       /* the mounted image             */
            if (!mounted) return fail(RXS_RC_ERROR, "No image is mounted");
            b = a;
            a = mpath;
        }
        if (!path_ok(a) || !path_ok(b)) return fail(RXS_RC_ERROR, "EXTRACT needs a folder's full path");
        r.kind = J_EXTRACT;
        strcpy(r.src, a);
        strcpy(r.dst, b);
        return start(&r, res);
    } else return fail(RXS_RC_FATAL, "Unknown command");
    if (!rc && yc_changed) yc_changed();
    return rc;
}
