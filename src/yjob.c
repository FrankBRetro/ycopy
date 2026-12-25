/*
 * YCOPY - yjob.c: the jobs, in small steps so that the program (and every
 * other one) goes on working.
 * Copyright (c) 2026 Francis C Bullen. MIT licence (see LICENSE).
 *
 * job_step() does one floppy operation - a side of a track at most - and
 * returns.  A disk is never held in memory: it goes straight to or from an
 * image on the hard disk, and a copy goes through a .ST image there.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ycopy.h"

Cfg cfg;
Job job;
void (*job_finished)(void);

/* what the next step does */
enum { S_DETECT = 1, S_OPEN, S_READ, S_SECTOR, S_FORMAT, S_BLANK, S_START, S_WRITE,
       S_VERIFY, S_CONVERT, S_WALK, S_FILE, S_WAIT };
/* how far finding the layout has got */
enum { D_BOOT = 1, D_LASTSEC, D_LASTTRK, D_SIDE, D_SPT, D_SPTUP, D_SPTDOWN,
       D_TRK79, D_TRK39, D_TRKUP, D_TRKDOWN };

#define TRIES 3

static u32  lastsum;                    /* the batch's disk before this  */
static char lastname[PATHMAX + 16];

static struct {
    int   step, after, det, unit, tries, sec, dev;
    int   tosdone, floppy;              /* detecting; dev is locked      */
    Geom  g;
    Req   r;
    u8   *buf;                          /* a side, in ST RAM             */
    Image im, out;
    int   imopen, outopen;
    char  tmp[PATHMAX + 16];            /* the copy's image              */
    int   warned;                       /* the original was still in     */
    int   notsub;                       /* it isn't ours to delete       */
    u32   sum;                          /* batch: same disk again?       */
    unsigned long touch;                /* drives written to so far      */
    int   polled, away;                 /* batch: the drive was empty    */
    u8    boot[SEC];
    /* extracting */
    Fat   fat;
    Walk  walk;
    int   fatopen, files, dirs, skipped;
    long  file;
    int   clus, csec;
    u32   left;
    char  path[PATHMAX + 16];
} z;

/* a drive's files are to change: the desktop is told when the job ends */
static void touch(const char *path)
{
    int c = path[0] >= 'a' && path[0] <= 'z' ? path[0] - 32 : path[0];
    if (path[1] == ':' && c >= 'A' && c <= 'Z')
    {
        z.touch |= 1UL << (c - 'A');
    }
}

static void touch_floppy(int dev)
{
    z.touch |= 1UL << dev;
}

static void touched(void)               /* to the program                */
{
    job.drives |= z.touch;
    z.touch = 0;
}

static long sectors(void) { return (long)geom_units(&z.g) * z.g.spt; }

void path_join(char *d, const char *dir, const char *name)
{
    size_t n = strlen(dir);
    if (n + strlen(name) + 2 > PATHMAX) { *d = 0; return; }
    memmove(d, dir, n + 1);
    if (n && d[n - 1] != sys_sep) { d[n++] = sys_sep; d[n] = 0; }
    strcat(d, name);
}

void cfg_default(void)
{
    memset(&cfg, 0, sizeof cfg);
    cfg.detect = cfg.verify = cfg.fmtwrite = cfg.newserial = 1;
    cfg.g.tracks = 80;
    cfg.g.spt = 9;
    cfg.g.sides = 2;
    strcpy(cfg.bname, "DISK");
    cfg.btype = IMG_ST;
    cfg.bnext = 1;
}

int batch_name(const char *s)
{
    char n[9];
    int i, c;
    for (i = 0; s[i]; i++) {
        c = (u8)s[i];
        if (c >= 'a' && c <= 'z') c -= 32;
        if (i >= 5 || !((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-')) return 0;
        n[i] = (char)c;
    }
    if (!i) return 0;
    n[i] = 0;
    strcpy(cfg.bname, n);
    return 1;
}

/* names are 8.3: five letters and three digits; past 999, fewer letters */
void batch_path(char *path)
{
    char n[16], num[12];
    sprintf(num, "%03d", cfg.bnext);
    strcpy(n, cfg.bname);
    if (strlen(n) + strlen(num) > 8) n[8 - strlen(num)] = 0;
    strcat(n, num);
    strcat(n, cfg.btype == IMG_MSA ? ".MSA" : ".ST");
    path_join(path, cfg.bdir, n);
}

const char *job_verb(void)
{
    static const char *const v[] = { "IDLE", "DETECT", "READ", "WRITE", "COPY", "FORMAT",
                                     "BATCH", "CONVERT", "EXTRACT" };
    return v[job.kind];
}

/* ---- ending ------------------------------------------------------------- */

static void drive(int on)               /* take or give back z.dev       */
{
    if (on == z.floppy) return;
    z.floppy = on;
    fl_lock(z.dev, on);
}

static void close_all(void)
{
    drive(0);
    if (z.file >= 0) { sys_close(z.file); sys_delete(z.path); z.file = -1; }
    if (z.fatopen) fat_close(&z.fat);
    if (z.imopen) img_close(&z.im);
    if (z.outopen) {                    /* only half of an image         */
        img_close(&z.out);
        sys_delete(z.tmp);
    }
    if (z.notsub == 0 && z.tmp[0] && z.r.kind == J_COPY) sys_delete(z.tmp);
    z.fatopen = z.imopen = z.outopen = 0;
}

static void end(int rc, const char *text)
{
    char keep[140];
    strncpy(keep, text, sizeof keep - 1);
    keep[sizeof keep - 1] = 0;
    close_all();
    touched();
    strcpy(job.text, keep);
    job.rc = rc;
    job.wait = W_NONE;
    if (rc >= RXS_RC_ERROR) job.result[0] = 0;
    else if (job.total && rc == 0) job.done = job.total;
    z.step = 0;
    if (job_finished) job_finished();
    job.kind = J_NONE;
}

static const char *why(int e, const char *what)
{
    static char s[100];
    if (e == FL_PROTECT) return "The disk is write protected";
    if (e == FL_NOTREADY) return "There is no disk in the drive";
    sprintf(s, "Track %d, side %d can't be %s", z.unit / z.g.sides, z.unit % z.g.sides, what);
    return s;
}

static void bad_here(int n)
{
    long at = job.total > 0 ? job.done * SEGS / job.total : 0;
    job.bad += n;
    if (at >= SEGS) at = SEGS - 1;
    job.badseg[at] = 1;
}

static const char *badtext(void)
{
    static char s[60];
    if (!job.bad) return "no errors";
    sprintf(s, "%d sector%s couldn't be read", job.bad, job.bad == 1 ? "" : "s");
    return s;
}

static void geom_known(int tos)
{
    job.g = z.g;
    job.known = 1;
    job.tos = tos;
}

/* ---- finding a disk's layout --------------------------------------------- */

static int can_read(int t, int s, int sec)
{
    return fl_read(z.dev, t, s, sec, 1, z.buf) == 0;
}

static void detect_begin(int after)
{
    z.step = S_DETECT;
    z.det = D_BOOT;
    job.dir = 1;
    z.after = after;
    z.tries = 0;
    strcpy(job.text, "Finding the disk's layout");
}

static void batch_note(const char *text);
static void ask_next(void);

static void detect_fail(const char *text)
{
    if (z.r.kind == J_BATCH) batch_note(text);
    else end(RXS_RC_ERROR, text);
}

/* The boot sector's word is taken for it when the last sector and the last
 * track it speaks of can be read; else sectors are tried. */
static void step_detect(void)
{
    Bpb b;
    Geom g;
    int e, ok;
    switch (z.det) {
    case D_BOOT:
        e = fl_read(z.dev, 0, 0, 1, 1, z.buf);
        if (e) {
            if (++z.tries < TRIES) return;
            /* told the layout: the rest may be readable all the same */
            if (!cfg.detect && z.after && can_read(1, 0, 1)) { z.g = cfg.g; z.tosdone = 0; break; }
            detect_fail("There is no disk in the drive, or it isn't formatted");
            return;
        }
        memcpy(z.boot, z.buf, SEC);
        z.g.spt = 9;
        z.g.sides = 2;
        z.g.tracks = 80;
        z.tosdone = 0;
        if (!cfg.detect && z.after != 0) {
            z.g = cfg.g;
            break;
        }
        bpb_get(z.buf, &b);
        z.det = D_SPT;
        if (bpb_geom(&b, &g)) { z.g = g; z.det = D_LASTSEC; }
        return;
    case D_LASTSEC:
        z.det = can_read(0, z.g.sides - 1, z.g.spt) ? D_LASTTRK : D_SPT;
        return;
    case D_LASTTRK:
        if (can_read(z.g.tracks - 1, 0, 1)) { z.tosdone = 1; break; }
        z.det = D_SPT;
        return;
    case D_SPT:
        z.g.spt = 9;
        ok = can_read(0, 0, 9);
        z.det = ok ? D_SPTUP : D_SPTDOWN;
        return;
    case D_SPTUP:
        if (z.g.spt < MAXSPT && can_read(0, 0, z.g.spt + 1)) { z.g.spt++; return; }
        z.det = D_SIDE;
        return;
    case D_SPTDOWN:
        if (--z.g.spt > 1 && !can_read(0, 0, z.g.spt)) return;
        z.det = D_SIDE;
        return;
    case D_SIDE:
        z.g.sides = can_read(0, 1, 1) ? 2 : 1;
        z.det = D_TRK79;
        return;
    case D_TRK79:
        z.g.tracks = 80;
        z.det = can_read(79, 0, 1) ? D_TRKUP : D_TRK39;
        return;
    case D_TRK39:
        z.g.tracks = 79;
        z.det = D_TRKDOWN;
        if (can_read(39, 0, 1) && !can_read(45, 0, 1)) { z.g.tracks = 40; z.det = D_TRKUP; }
        return;
    case D_TRKUP:
        if (z.g.tracks < 84 && can_read(z.g.tracks, 0, 1)) { z.g.tracks++; return; }
        break;
    case D_TRKDOWN:
        if (z.g.tracks > 1 && !can_read(z.g.tracks - 1, 0, 1)) { z.g.tracks--; return; }
        break;
    }
    geom_known(z.tosdone);
    z.unit = 0;
    z.tries = 0;
    if (z.after) { z.step = z.after; return; }
    sprintf(job.result, "%d %d %d %s %s", z.g.tracks, z.g.spt, z.g.sides,
            geom_hd(&z.g) ? "HD" : "DD", z.tosdone ? "TOS" : "OTHER");
    sprintf(job.text, "%d tracks, %d sectors, %d side%s%s", z.g.tracks, z.g.spt, z.g.sides,
            z.g.sides == 1 ? "" : "s", z.tosdone ? "" : " (not a TOS disk)");
    end(0, job.text);
}

/* ---- disk to image -------------------------------------------------------- */

static int room_for(const char *path, long kb)
{
    long f = sys_free(path);
    return f < 0 || f >= kb;
}

static void step_open(void)
{
    const char *e;
    int type = z.r.kind == J_COPY ? IMG_ST : z.r.kind == J_BATCH ? cfg.btype : img_type(z.tmp);
    job.total = geom_units(&z.g);
    job.done = 0;
    job.dir = 1;
    job.bad = 0;
    memset(job.badseg, 0, sizeof job.badseg);
    if (type == IMG_ST && !room_for(z.tmp, sectors() / 2 + 8)) {
        end(RXS_RC_ERROR, "There isn't room on the hard disk for the image");
        return;
    }
    touch(z.tmp);
    e = img_create(&z.out, z.tmp, type, &z.g);
    if (e) { end(RXS_RC_ERROR, e); return; }
    z.outopen = 1;
    z.unit = z.tries = 0;
    z.sum = 0;
    z.step = S_READ;
}

static void batch_done(void);

static void read_done(void)
{
    const char *e;
    z.outopen = 0;
    e = img_close(&z.out);
    if (e) { sys_delete(z.tmp); end(RXS_RC_ERROR, e); return; }
    if (z.r.kind == J_BATCH) { batch_done(); return; }
    if (z.r.kind == J_COPY) {
        z.r.src[0] = 0;
        if (z.r.dev2 != z.r.dev) {
            drive(0);
            z.dev = z.r.dev2;
            drive(1);
            z.step = S_START;
            return;
        }
        job.wait = W_DEST;
        z.step = S_WAIT;
        sprintf(job.text, "Read, %s. Put in the disk to write to", badtext());
        return;
    }
    strcpy(job.result, z.tmp);
    sprintf(job.text, "Image made: %d tracks, %d sectors, %d side%s, %s", z.g.tracks, z.g.spt,
            z.g.sides, z.g.sides == 1 ? "" : "s", badtext());
    end(job.bad ? RXS_RC_WARN : 0, job.text);
}

static void unit_read(void)             /* z.buf has it: to the image    */
{
    const char *e;
    long i, n = (long)z.g.spt * SEC;
    for (i = 0; i < n; i++) z.sum = (z.sum << 1 | z.sum >> 31) ^ z.buf[i];
    e = img_write(&z.out, z.buf);
    if (e) { end(RXS_RC_ERROR, e); return; }
    z.unit++;
    z.tries = 0;
    job.done = z.unit;
    z.step = S_READ;
    if (z.unit >= geom_units(&z.g)) read_done();
}

static void step_read(void)
{
    int e;
    sprintf(job.text, "Reading track %d, side %d", z.unit / z.g.sides, z.unit % z.g.sides);
    e = fl_read(z.dev, z.unit / z.g.sides, z.unit % z.g.sides, 1, z.g.spt, z.buf);
    if (!e) { unit_read(); return; }
    z.step = S_SECTOR;                  /* save what can be saved        */
    z.sec = 1;
    z.tries = 0;
}

static void step_sector(void)
{
    u8 *p = z.buf + (z.sec - 1L) * SEC;
    sprintf(job.text, "Trying track %d, side %d, sector %d again", z.unit / z.g.sides,
            z.unit % z.g.sides, z.sec);
    if (fl_read(z.dev, z.unit / z.g.sides, z.unit % z.g.sides, z.sec, 1, p)) {
        if (++z.tries < TRIES) return;
        memset(p, 0, SEC);
        bad_here(1);
    }
    z.tries = 0;
    if (++z.sec > z.g.spt) unit_read();
}

/* ---- image to disk, and formatting ---------------------------------------- */

/* the disk that was read, or one just like it, is still in the drive */
static int still_in(void)
{
    static u8 b[TRKMAX];
    if (img_read(&z.im, 0, b)) return 0;
    if (fl_read(z.dev, 0, 0, 1, z.g.spt, z.buf)) return 0;
    return !memcmp(b, z.buf, (size_t)z.g.spt * SEC);
}

static void step_start(void)            /* an image is to be written     */
{
    const char *e;
    const char *from = z.r.kind == J_COPY ? z.tmp : z.r.src;
    if (!z.imopen) {
        e = img_open(&z.im, from);
        if (e) { end(RXS_RC_ERROR, e); return; }
        z.imopen = 1;
    }
    z.g = z.im.g;
    geom_known(1);
    if (cfg.fmtwrite && !geom_canformat(&z.g)) {
        end(RXS_RC_ERROR, "TOS can't format this layout: use a ready formatted disk, Format off");
        return;
    }
    if (geom_hd(&z.g) && cfg.fmtwrite && !fl_hd()) {
        end(RXS_RC_ERROR, "This machine's floppy controller doesn't do high density");
        return;
    }
    if (z.r.kind == J_COPY && z.r.dev == z.r.dev2 && !z.warned && still_in()) {
        z.warned = 1;                   /* a second yes is believed      */
        job.wait = W_DEST;
        z.step = S_WAIT;
        strcpy(job.text, "That looks like the original! Change disks, then go on");
        return;
    }
    z.warned = 0;
    job.dir = 2;
    touch_floppy(z.dev);
    job.total = geom_units(&z.g);
    job.done = 0;
    if (z.r.kind != J_COPY) { job.bad = 0; memset(job.badseg, 0, sizeof job.badseg); }
    z.unit = z.tries = 0;
    z.step = cfg.fmtwrite ? S_FORMAT : S_WRITE;
    if (!cfg.fmtwrite && !fl_locked(z.dev)) {
        /* TOS tells disks apart by their serial numbers, so an image of
         * the disk it knows would go unnoticed: show it another first */
        int r;
        geom_blank(&z.g, "", sys_random(), 0, z.buf);
        for (r = 0; r < TRIES; r++) if (!fl_write(z.dev, 0, 0, 1, 1, z.buf)) break;
        if (r < TRIES) fl_touch(z.dev);
    }
}

static void write_done(void);

static void unit_done(void)
{
    z.unit++;
    z.tries = 0;
    job.done = z.unit;
    if (z.unit < geom_units(&z.g)) {
        z.step = z.r.kind == J_FORMAT || cfg.fmtwrite ? S_FORMAT : S_WRITE;
        return;
    }
    if (z.r.kind == J_FORMAT) { z.step = S_BLANK; z.unit = 0; return; }
    write_done();
}

static void failed(int e, const char *what)
{
    if (e != FL_PROTECT && ++z.tries < TRIES) return;
    bad_here(0);
    if (z.r.kind == J_COPY && !z.r.port) {      /* the image is still good */
        sprintf(job.text, "%.70s. Try another disk?", why(e, what));
        job.wait = W_DEST;
        z.step = S_WAIT;
        return;
    }
    end(RXS_RC_ERROR, why(e, what));
}

static void step_format(void)
{
    int e, skew = geom_hd(&z.g) ? 4 : 2;
    sprintf(job.text, "Formatting track %d, side %d", z.unit / z.g.sides, z.unit % z.g.sides);
    e = fl_format(z.dev, z.unit / z.g.sides, z.unit % z.g.sides, z.g.spt, z.unit * skew % z.g.spt);
    if (e) { failed(e, "formatted"); return; }
    z.tries = 0;
    if (z.r.kind == J_FORMAT) unit_done();
    else z.step = S_WRITE;
}

static void step_write(void)
{
    const char *m;
    int e;
    sprintf(job.text, "Writing track %d, side %d", z.unit / z.g.sides, z.unit % z.g.sides);
    m = img_read(&z.im, z.unit, z.buf);
    if (m) { end(RXS_RC_ERROR, m); return; }
    if (z.unit == 0 && z.r.kind == J_COPY && cfg.newserial) boot_serial(z.buf, sys_random());
    e = fl_write(z.dev, z.unit / z.g.sides, z.unit % z.g.sides, 1, z.g.spt, z.buf);
    if (e) { failed(e, "written"); return; }
    if (cfg.verify) z.step = S_VERIFY;
    else unit_done();
}

static void step_verify(void)
{
    int e;
    sprintf(job.text, "Checking track %d, side %d", z.unit / z.g.sides, z.unit % z.g.sides);
    e = fl_verify(z.dev, z.unit / z.g.sides, z.unit % z.g.sides, z.g.spt);
    if (!e) { unit_done(); return; }
    z.step = S_WRITE;                   /* write it again                */
    failed(e, "written without errors");
}

static void write_done(void)
{
    if (z.r.kind == J_COPY) {
        job.disks++;
        sprintf(job.text, "Copy %d made, %s", job.disks, badtext());
        if (!z.r.port) { job.wait = W_MORE; z.step = S_WAIT; return; }
        end(job.bad ? RXS_RC_WARN : 0, job.text);
        return;
    }
    end(0, "The disk is written");
}

static void step_blank(void)            /* FATs and directory            */
{
    int e;
    static long serial;
    if (z.unit == 0 && z.tries == 0) serial = sys_random();
    strcpy(job.text, "Writing the directory");
    if (z.unit >= geom_units(&z.g) || !geom_blank(&z.g, cfg.label, serial, z.unit, z.buf)) {
        long kb = sectors() / 2;
        z.unit = 0;
        sprintf(job.text, "Formatted: %d tracks, %d sectors, %d side%s, %ldK", z.g.tracks, z.g.spt,
                z.g.sides, z.g.sides == 1 ? "" : "s", kb);
        end(0, job.text);
        return;
    }
    e = fl_write(z.dev, z.unit / z.g.sides, z.unit % z.g.sides, 1, z.g.spt, z.buf);
    if (!e) e = fl_verify(z.dev, z.unit / z.g.sides, z.unit % z.g.sides, z.g.spt);
    if (e) { failed(e, "written"); return; }
    z.unit++;
    z.tries = 0;
}

/* ---- a collection, disk after disk ----------------------------------------- */

static void ask_next(void)
{
    while (batch_path(job.next), sys_exists(job.next) && cfg.bnext < 9999) cfg.bnext++;
    job.wait = W_NEXT;
    z.step = S_WAIT;
    z.polled = 0;
    z.away = job.disks == 0;
    drive(0);
}

static void batch_log(const char *text)
{
    char path[PATHMAX + 16], line[PATHMAX + 200];
    const char *n = strrchr(job.next, sys_sep);
    long f;
    path_join(path, cfg.bdir, "YCBATCH.LOG");
    f = sys_append(path);
    if (f < 0) return;
    snprintf(line, sizeof line, "%-12.40s %.180s\r\n", n ? n + 1 : job.next, text);
    sys_write(f, line, (long)strlen(line));
    sys_close(f);
}

/* this disk didn't work: say so, and wait for another */
static void batch_note(const char *text)
{
    char t[100];
    strncpy(t, text, 99);
    t[99] = 0;
    if (z.r.port) { end(RXS_RC_ERROR, t); return; }
    ask_next();
    strcpy(job.text, t);
}

static void batch_done(void)
{
    Image im;
    Fat f;
    char label[12], t[200];
    label[0] = 0;
    if (!img_open(&im, z.tmp)) {
        if (!fat_open(&f, &im)) { fat_label(&f, label); fat_close(&f); }
        img_close(&im);
    }
    job.disks++;
    sprintf(t, "%d/%d/%d  %-11s  %s", z.g.tracks, z.g.spt, z.g.sides, label, badtext());
    if (lastname[0] && z.sum == lastsum) {
        const char *n = strrchr(lastname, sys_sep);
        sprintf(t + strlen(t), ", the same as %.20s", n ? n + 1 : lastname);
    }
    batch_log(t);
    lastsum = z.sum;
    strcpy(lastname, z.tmp);
    strcpy(job.result, z.tmp);
    cfg.bnext++;
    touched();                          /* each disk, not just the last  */
    if (z.r.port) {
        sprintf(job.text, "Disk saved, %s", badtext());
        end(job.bad ? RXS_RC_WARN : 0, job.text);
        return;
    }
    ask_next();                         /* (which leaves job.bad)        */
    sprintf(job.text, "%d disk%s saved. Last: %.11s%s%s", job.disks, job.disks == 1 ? "" : "s",
            label, *label ? ", " : "", badtext());
}

static void batch_go(void)
{
    job.wait = W_NONE;
    z.dev = z.r.dev;
    drive(1);
    strcpy(z.tmp, job.next);
    job.done = job.total = 0;
    job.bad = 0;
    memset(job.badseg, 0, sizeof job.badseg);
    detect_begin(S_OPEN);
}

/* Changing disks without a key: a look at the drive now and then.  The
 * next one is in when the drive was empty in between, or its boot sector
 * is another. */
static long batch_poll(void)
{
    int e;
    if (!cfg.bauto) return 500;
    e = fl_read(z.dev, 0, 0, 1, 1, z.buf);
    if (e) { z.away = 1; return 1500; }
    if (!z.away && !memcmp(z.boot, z.buf, SEC)) return 2500;
    batch_go();
    return 0;
}

/* ---- images only ------------------------------------------------------------- */

static void step_convert(void)
{
    const char *e;
    sprintf(job.text, "Converting track %d, side %d", z.unit / z.g.sides, z.unit % z.g.sides);
    e = img_read(&z.im, z.unit, z.buf);
    if (!e) e = img_write(&z.out, z.buf);
    if (e) { end(RXS_RC_ERROR, e); return; }
    job.done = ++z.unit;
    if (z.unit < geom_units(&z.g)) return;
    z.outopen = 0;
    e = img_close(&z.out);
    if (e) { sys_delete(z.tmp); end(RXS_RC_ERROR, e); return; }
    strcpy(job.result, z.tmp);
    end(0, "Converted");
}

static void step_walk(void)
{
    int r = walk_next(&z.walk);
    if (r == 0) {
        sprintf(job.result, "%d %d %d", z.files, z.dirs, z.skipped);
        sprintf(job.text, "%d file%s, %d folder%s extracted", z.files, z.files == 1 ? "" : "s",
                z.dirs, z.dirs == 1 ? "" : "s");
        if (z.skipped) sprintf(job.text + strlen(job.text), ", %d damaged or left out", z.skipped);
        job.done = job.total;
        end(z.skipped ? RXS_RC_WARN : 0, job.text);
        return;
    }
    if (r < 0) { z.skipped++; return; }
    path_join(z.path, z.r.dst, z.walk.path);
    if (!z.path[0]) { z.skipped++; return; }
    sprintf(job.text, "Extracting %.80s", z.walk.path);
    if (z.walk.d.attr & 0x10) {
        r = sys_exists(z.path);
        if (r == 2 || (r == 0 && !sys_mkdir(z.path))) z.dirs++;
        else z.skipped++;
        return;
    }
    r = sys_exists(z.path);
    if (r == 2 || (r == 1 && !cfg.overwrite && !z.r.force)) { z.skipped++; return; }
    z.file = sys_create(z.path);
    if (z.file < 0) { z.skipped++; return; }
    z.clus = z.walk.d.clus;
    z.csec = 0;
    z.left = z.walk.d.size;
    z.sec = z.fat.clusters;             /* a chain can't be longer       */
    z.step = S_FILE;
}

static void step_file(void)             /* some sectors of it            */
{
    const u8 *p;
    long n;
    int i;
    for (i = 0; i < 18 && z.left; i++) {
        if (z.csec >= z.fat.b.spc) {
            z.csec = 0;
            z.clus = --z.sec > 0 ? fat_next(&z.fat, z.clus) : 0;
        }
        p = z.clus ? fat_sector(&z.fat, fat_first(&z.fat, z.clus) + z.csec) : 0;
        if (!p) {                       /* the file's chain is broken    */
            z.skipped++;
            sys_date(z.file, z.walk.d.time, z.walk.d.date);
            sys_close(z.file);
            z.file = -1;
            z.step = S_WALK;
            return;
        }
        n = z.left < SEC ? (long)z.left : SEC;
        if (sys_write(z.file, p, n) != n) {
            end(RXS_RC_ERROR, "A file can't be written (disk full?)");
            return;
        }
        z.left -= (u32)n;
        z.csec++;
        if (job.done < job.total) job.done++;
    }
    if (z.left) return;
    sys_date(z.file, z.walk.d.time, z.walk.d.date);
    n = sys_close(z.file);
    z.file = -1;
    if (n) { end(RXS_RC_ERROR, "A file can't be written (disk full?)"); return; }
    z.files++;
    z.step = S_WALK;
}

/* folders that aren't there yet are made, as far up as needed */
static int make_path(const char *path)
{
    char p[PATHMAX];
    char *s;
    strcpy(p, path);
    for (s = p + 1; *s; s++)
        if (*s == sys_sep && s[-1] != ':') {
            *s = 0;
            if (!sys_exists(p)) sys_mkdir(p);
            *s = sys_sep;
        }
    if (s > p + 1 && s[-1] == sys_sep && !(s == p + 3 && p[1] == ':')) s[-1] = 0;
    if (!sys_exists(p)) sys_mkdir(p);
    return sys_exists(p) == 2;
}

/* ---- starting ----------------------------------------------------------------- */

static const char *start_extract(void)
{
    const char *e = img_open(&z.im, z.r.src);
    int i;
    if (e) return e;
    z.imopen = 1;
    e = fat_open(&z.fat, &z.im);
    if (e) return e;
    z.fatopen = 1;
    touch(z.r.dst);
    if (!make_path(z.r.dst)) return "The folder can't be made";
    walk_start(&z.walk, &z.fat);
    z.g = z.im.g;
    geom_known(1);
    for (i = 2; i < z.fat.clusters + 2; i++) {          /* what is used  */
        long o = i + (i >> 1);
        if (o + 1 < (long)z.fat.b.spf * SEC) {
            int v = z.fat.fat[o] | z.fat.fat[o + 1] << 8;
            if (i & 1 ? v >> 4 : v & 0xFFF) job.total += z.fat.b.spc;
        }
    }
    if (!job.total) job.total = 1;
    z.step = S_WALK;
    return 0;
}

static const char *start_convert(void)
{
    const char *e = img_open(&z.im, z.r.src);
    if (e) return e;
    z.imopen = 1;
    z.g = z.im.g;
    geom_known(1);
    if (img_type(z.r.dst) == IMG_ST && !room_for(z.r.dst, sectors() / 2 + 8))
        return "There isn't room for the image";
    touch(z.r.dst);
    e = img_create(&z.out, z.r.dst, img_type(z.r.dst), &z.g);
    if (e) return e;
    z.outopen = 1;
    strcpy(z.tmp, z.r.dst);
    job.total = geom_units(&z.g);
    z.step = S_CONVERT;
    return 0;
}

static const char *begin(void)
{
    int i, hasdrive = z.r.kind != J_CONVERT && z.r.kind != J_EXTRACT;
    if (hasdrive) {
        if (!(fl_drives() >> z.r.dev & 1) || (z.r.kind == J_COPY && !(fl_drives() >> z.r.dev2 & 1)))
            return "There is no such floppy drive";
        z.dev = z.r.dev;
    }
    z.buf = fl_buf();
    if (!z.buf) return "Not enough memory";
    if ((z.r.kind == J_READ || z.r.kind == J_CONVERT)) {
        if (!img_type(z.r.dst)) return "The image's name must end in .ST or .MSA";
        if (sys_exists(z.r.dst) == 2) return "That is a folder";
        if (sys_exists(z.r.dst) && !z.r.force && !cfg.overwrite) return "There is a file with that name";
        if (z.r.kind == J_READ && sys_onfloppy(z.r.dst)) return "The image must go on a hard disk";
        if (z.r.kind == J_CONVERT && !strcmp(z.r.src, z.r.dst)) return "The two images are the same file";
    }
    if (hasdrive && z.r.kind != J_DETECT && !cfg.detect && (z.r.kind == J_READ || z.r.kind == J_COPY || z.r.kind == J_BATCH) &&
        !geom_ok(&cfg.g)) return "Tracks must be 1 to 86, and sectors 1 to 22";
    switch (z.r.kind) {
    case J_DETECT:
        drive(1);
        detect_begin(0);
        return 0;
    case J_READ:
        strcpy(z.tmp, z.r.dst);
        drive(1);
        detect_begin(S_OPEN);
        return 0;
    case J_COPY:
        if (!cfg.work[0] || sys_exists(cfg.work) != 2) return "Set a working folder first";
        if (sys_onfloppy(cfg.work)) return "The working folder must be on a hard disk";
        for (i = 0; i < 1000; i++) {
            char n[16];
            sprintf(n, "YCOPY%03d.ST", i);
            path_join(z.tmp, cfg.work, n);
            if (!sys_exists(z.tmp)) break;
        }
        if (i == 1000) { z.notsub = 1; return "The working folder is full of old copies (YCOPY*.ST)"; }
        drive(1);
        detect_begin(S_OPEN);
        return 0;
    case J_WRITE: {
        const char *e = img_open(&z.im, z.r.src);
        if (e) return e;
        z.imopen = 1;
        drive(1);
        z.step = S_START;
        return 0;
    }
    case J_FORMAT:
        z.g = cfg.g;
        if (!geom_ok(&z.g) || z.g.tracks < 30) return "Tracks must be 30 to 86, and sectors 1 to 22";
        if (z.g.spt < 8) return "A TOS disk needs 8 sectors or more";
        if (!geom_canformat(&z.g)) return "TOS formats 8 to 10 sectors, or 13 to 20 on HD disks";
        if (geom_hd(&z.g) && !fl_hd()) return "This machine's floppy controller doesn't do high density";
        geom_known(1);
        job.total = geom_units(&z.g);
        job.dir = 2;
        touch_floppy(z.dev);
        drive(1);
        z.step = S_FORMAT;
        return 0;
    case J_BATCH:
        if (!cfg.bdir[0] || sys_exists(cfg.bdir) != 2) return "Choose a folder for the images first";
        if (sys_onfloppy(cfg.bdir)) return "The images must go on a hard disk";
        ask_next();
        if (z.r.port) batch_go();
        else strcpy(job.text, "Put in the first disk");
        return 0;
    case J_CONVERT: return start_convert();
    case J_EXTRACT: return start_extract();
    }
    return "?";
}

const char *job_start(const Req *r)
{
    const char *e;
    if (job_busy()) return "YCopy is busy";
    memset(&job, 0, sizeof job);
    memset(&z, 0, sizeof z);
    z.file = -1;
    z.r = *r;
    job.kind = r->kind;
    job.dev = r->kind == J_COPY ? r->dev2 : r->dev;
    e = begin();
    if (!e) return 0;
    if (z.step == 0 && r->kind == J_COPY) z.tmp[0] = 0;
    close_all();
    job.kind = J_NONE;
    return e;
}

long job_step(void)
{
    if (!job_busy()) return -1;
    switch (z.step) {
    case S_DETECT:  step_detect(); break;
    case S_OPEN:    step_open(); break;
    case S_READ:    step_read(); break;
    case S_SECTOR:  step_sector(); break;
    case S_FORMAT:  step_format(); break;
    case S_BLANK:   step_blank(); break;
    case S_START:   step_start(); break;
    case S_WRITE:   step_write(); break;
    case S_VERIFY:  step_verify(); break;
    case S_CONVERT: step_convert(); break;
    case S_WALK:    step_walk(); break;
    case S_FILE:    step_file(); break;
    case S_WAIT:    return job.wait == W_NEXT ? batch_poll() : 500;
    }
    return 0;
}

void job_answer(int yes)
{
    int w = job.wait;
    if (!job_busy() || w == W_NONE) return;
    if (!yes) { job_stop(); return; }
    job.wait = W_NONE;
    if (w == W_NEXT) batch_go();
    else if (w == W_MORE) {
        job.wait = W_DEST;
        strcpy(job.text, "Put in the next disk to write to");
    } else z.step = S_START;
}

void job_stop(void)
{
    char t[60];
    if (!job_busy()) return;
    if (job.wait == W_NEXT && job.disks) {
        sprintf(t, "%d disk%s saved", job.disks, job.disks == 1 ? "" : "s");
        end(0, t);
    } else if (job.wait == W_MORE) {
        sprintf(t, "%d cop%s made", job.disks, job.disks == 1 ? "y" : "ies");
        end(job.bad ? RXS_RC_WARN : 0, t);
    } else end(RXS_RC_WARN, "Stopped");
}
