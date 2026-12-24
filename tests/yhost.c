/*
 * YCOPY - tests/yhost.c: YCopy's engine and port off the Atari, with
 * floppies made up in memory.
 * Copyright (c) 2026 Francis C Bullen. MIT licence (see LICENSE).
 *
 *   yhost unit DIR      the engine's tests, with files in DIR
 *   yhost fuzz DIR IMG  opens and extracts damaged copies of IMG
 *   yhost port IMG      the port, with a disk made from IMG in drive A
 */
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include "../src/ycopy.h"

const char sys_sep = '/';

/* ---- floppies ------------------------------------------------------------- */

typedef struct {
    int in, protect;
    int spt[90][2];                     /* 0: not formatted              */
    u8  bad[90][2][MAXSPT + 1];
    u8  d[90][2][TRKMAX];
} Disk;
static Disk *drv[2];
static int reads, longest, hdok = 1, fmterr;

int fl_drives(void) { return 3; }
int fl_hd(void) { return hdok; }
void *fl_buf(void) { static u8 b[FL_BUF]; return b; }
void fl_lock(int dev, int on) { (void)dev; (void)on; }
int fl_locked(int dev) { (void)dev; return 0; }
void fl_touch(int dev) { (void)dev; }
int fl_read(int dev, int t, int s, int sec, int n, void *buf)
{
    Disk *d = drv[dev];
    reads++;
    if (n > longest) longest = n;
    if (!d || !d->in) return FL_NOTREADY;
    for (; n > 0; n--, sec++, buf = (u8 *)buf + SEC) {
        if (t >= 86 || sec > d->spt[t][s] || d->bad[t][s][sec]) return -8;
        memcpy(buf, d->d[t][s] + (sec - 1) * SEC, SEC);
    }
    return 0;
}
int fl_write(int dev, int t, int s, int sec, int n, const void *buf)
{
    Disk *d = drv[dev];
    if (!d || !d->in) return FL_NOTREADY;
    if (d->protect) return FL_PROTECT;
    if (t >= 86 || sec + n - 1 > d->spt[t][s]) return -8;
    memcpy(d->d[t][s] + (sec - 1) * SEC, buf, (size_t)n * SEC);
    return 0;
}
int fl_verify(int dev, int t, int s, int spt) { static u8 b[TRKMAX]; return fl_read(dev, t, s, 1, spt, b); }
int fl_format(int dev, int t, int s, int spt, int shift)
{
    Disk *d = drv[dev];
    if (!d || !d->in) return FL_NOTREADY;
    if (d->protect) return FL_PROTECT;
    if (fmterr || t >= 86 || shift < 0 || shift >= spt) return -16;
    d->spt[t][s] = spt;
    memset(d->bad[t][s], 0, sizeof d->bad[t][s]);
    memset(d->d[t][s], 0xE5, TRKMAX);
    return 0;
}

static Disk *disk(int tracks, int spt, int sides)       /* full of noise */
{
    Disk *d = calloc(1, sizeof *d);
    int t, s, i;
    d->in = 1;
    for (t = 0; t < tracks; t++) for (s = 0; s < sides; s++) {
        d->spt[t][s] = spt;
        for (i = 0; i < spt * SEC; i++) d->d[t][s][i] = (u8)(i % 700 < 300 ? t : rand() >> 5);
    }
    return d;
}

/* ---- files ----------------------------------------------------------------- */

static FILE *fs[64];
static long slot(FILE *f)
{
    int i;
    if (!f) return -33;
    for (i = 1; i < 64; i++) if (!fs[i]) { fs[i] = f; return i; }
    abort();
}
long sys_open(const char *p) { struct stat st; if (stat(p, &st) || S_ISDIR(st.st_mode)) return -33; return slot(fopen(p, "rb")); }
long sys_create(const char *p) { return slot(fopen(p, "wb")); }
long sys_append(const char *p) { return slot(fopen(p, "ab")); }
long sys_read(long f, void *p, long n) { return (long)fread(p, 1, (size_t)n, fs[f]); }
long sys_write(long f, const void *p, long n) { return (long)fwrite(p, 1, (size_t)n, fs[f]); }
long sys_seek(long f, long pos) { return fseek(fs[f], pos, SEEK_SET) ? -1 : pos; }
long sys_size(long f) { long a = ftell(fs[f]), n; fseek(fs[f], 0, SEEK_END); n = ftell(fs[f]); fseek(fs[f], a, SEEK_SET); return n; }
int sys_close(long f) { int r = fclose(fs[f]); fs[f] = 0; return r; }
void sys_date(long f, u16 t, u16 d) { (void)f; (void)t; (void)d; }
void sys_delete(const char *p) { unlink(p); }
int sys_exists(const char *p) { struct stat st; return stat(p, &st) ? 0 : S_ISDIR(st.st_mode) ? 2 : 1; }
int sys_mkdir(const char *p) { return mkdir(p, 0777); }
long sys_free(const char *p) { (void)p; return -1; }
int sys_onfloppy(const char *p) { return !strncmp(p, "/A/", 3); }
int sys_fullpath(const char *p) { return p[0] == '/'; }
int sys_namemax(const char *d) { (void)d; return 255; }
long sys_random(void) { return rand() & 0xFFFFFF; }
long sys_ms(void) { return clock() * 1000L / CLOCKS_PER_SEC; }

static DIR *dd;
static char want[8];
int sys_dirnext(char *name)
{
    struct dirent *e;
    const char *x;
    while (dd && (e = readdir(dd)))
        if ((x = strrchr(e->d_name, '.')) && !strcasecmp(x + 1, want)) { strcpy(name, e->d_name); return 1; }
    if (dd) closedir(dd);
    dd = 0;
    return 0;
}
int sys_dirfirst(const char *dir, const char *ext, char *name)
{
    if (dd) closedir(dd);
    dd = opendir(dir);
    strcpy(want, ext);
    return sys_dirnext(name);
}

/* ---- the tests --------------------------------------------------------------- */

static int bad, checks;
#define CHECK(c) do { checks++; if (!(c)) { bad++; printf("FAIL %s:%d: %s (%s)\n", __func__, __LINE__, #c, job.text); } } while (0)

static char base[200];
static int lastrc;
static void finished(void) { lastrc = job.rc; }
static char *in(const char *n) { static char p[4][300]; static int i; i = (i + 1) & 3; sprintf(p[i], "%s/%s", base, n); return p[i]; }

static const char *go(int kind, const char *src, const char *dst)
{
    Req r;
    const char *e;
    memset(&r, 0, sizeof r);
    r.kind = kind;
    if (src) strcpy(r.src, src);
    if (dst) strcpy(r.dst, dst);
    lastrc = -1;
    e = job_start(&r);
    return e;
}
static void run(void) { long n = 0; while (job_busy() && !job.wait && n++ < 2000000) job_step(); }

static int disk_is(Disk *d, const char *path)
{
    Image m;
    u8 b[TRKMAX];
    int u, ok = 1;
    if (img_open(&m, path)) return 0;
    for (u = 0; u < geom_units(&m.g) && ok; u++) {
        if (img_read(&m, u, b)) ok = 0;
        else ok = !memcmp(b, d->d[u / m.g.sides][u % m.g.sides], (size_t)m.g.spt * SEC);
    }
    img_close(&m);
    return ok;
}

static void t_format(void)
{
    static const Geom gs[] = { { 80, 9, 2 }, { 80, 18, 2 }, { 82, 10, 2 }, { 80, 9, 1 }, { 40, 9, 1 }, { 84, 20, 2 }, { 86, 10, 1 } };
    unsigned i;
    Image m;
    Fat f;
    char l[12];
    for (i = 0; i < sizeof gs / sizeof *gs; i++) {
        drv[0] = disk(1, 5, 1);
        cfg_default();
        cfg.g = gs[i];
        strcpy(cfg.label, "my disk");
        CHECK(!go(J_FORMAT, 0, 0));
        run();
        CHECK(lastrc == 0 && job.done == job.total);
        CHECK(!go(J_DETECT, 0, 0));
        run();
        CHECK(lastrc == 0 && job.tos && !memcmp(&job.g, &gs[i], sizeof(Geom)));
        unlink(in("f.st"));
        CHECK(!go(J_READ, 0, in("f.st")));
        run();
        CHECK(lastrc == 0 && disk_is(drv[0], in("f.st")));
        CHECK(!img_open(&m, in("f.st")));
        CHECK(!memcmp(&m.g, &gs[i], sizeof(Geom)));
        CHECK(!fat_open(&f, &m));
        fat_label(&f, l);
        CHECK(!strcmp(l, "MY DISK"));
        CHECK(f.b.spf * SEC * 2 / 3 >= f.clusters + 2);
        fat_close(&f);
        img_close(&m);
        free(drv[0]);
    }
    drv[0] = disk(1, 9, 1);
    cfg.g.spt = 11; cfg.g.tracks = 80;
    CHECK(go(J_FORMAT, 0, 0) != 0);
    cfg.g.spt = 18; hdok = 0;
    CHECK(go(J_FORMAT, 0, 0) != 0);
    hdok = 1;
    cfg.g.spt = 9; drv[0]->protect = 1;
    CHECK(!go(J_FORMAT, 0, 0));
    run();
    CHECK(lastrc == RXS_RC_ERROR && strstr(job.text, "protected"));
    drv[0]->protect = 0; fmterr = 1;
    CHECK(!go(J_FORMAT, 0, 0));
    run();
    CHECK(lastrc == RXS_RC_ERROR);
    fmterr = 0;
    free(drv[0]);
}

static void t_images(void)              /* noise in every layout, both ways */
{
    static const Geom gs[] = { { 80, 9, 2 }, { 82, 11, 2 }, { 80, 18, 2 }, { 80, 10, 1 }, { 40, 9, 2 }, { 81, 21, 2 }, { 80, 8, 2 } };
    unsigned i;
    Disk *d;
    for (i = 0; i < sizeof gs / sizeof *gs; i++) {
        cfg_default();
        cfg.overwrite = 1;
        d = drv[0] = disk(gs[i].tracks, gs[i].spt, gs[i].sides);
        CHECK(!go(J_READ, 0, in("a.st"))); run();
        CHECK(lastrc == 0 && !memcmp(&job.g, &gs[i], sizeof(Geom)));
        CHECK(!go(J_READ, 0, in("a.msa"))); run();
        CHECK(lastrc == 0 && disk_is(d, in("a.msa")));
        CHECK(!go(J_CONVERT, in("a.msa"), in("b.st"))); run();
        CHECK(lastrc == 0);
        CHECK(!go(J_CONVERT, in("a.st"), in("b.msa"))); run();
        CHECK(lastrc == 0);
        if (gs[i].tracks == 40) { free(d); continue; }   /* a size alone says 80 tracks, 1 side */
        CHECK(disk_is(d, in("a.st")) && disk_is(d, in("b.st")) && disk_is(d, in("b.msa")));
        drv[0] = disk(86, gs[i].spt, 2);
        cfg.fmtwrite = geom_canformat(&gs[i]);
        CHECK(!go(J_WRITE, in("b.msa"), 0)); run();
        CHECK(lastrc == 0 && disk_is(drv[0], in("a.st")));
        free(drv[0]);
        free(d);
    }
}

static void t_copy(void)
{
    Disk *a = disk(80, 9, 2), *b = disk(0, 0, 0), *c = disk(0, 0, 0);
    cfg_default();
    geom_blank(&cfg.g, "x", 0x123456, 0, a->d[0][0]);
    CHECK(go(J_COPY, 0, 0) != 0);               /* no working folder    */
    strcpy(cfg.work, base);
    drv[0] = a;
    CHECK(!go(J_COPY, 0, 0)); run();
    CHECK(job.wait == W_DEST);
    CHECK(sys_exists(in("YCOPY000.ST")) == 1 && disk_is(a, in("YCOPY000.ST")));
    job_answer(1); run();                       /* the original still in */
    CHECK(job.wait == W_DEST && strstr(job.text, "original"));
    c->protect = 1;
    drv[0] = c;
    job_answer(1); run();
    CHECK(job.wait == W_DEST);                  /* asks for another     */
    drv[0] = b;
    job_answer(1); run();
    CHECK(job.wait == W_MORE && job.disks == 1);
    CHECK(memcmp(a->d[0][0] + 8, b->d[0][0] + 8, 3) != 0);      /* its own serial number */
    memcpy(b->d[0][0] + 8, a->d[0][0] + 8, 3);
    CHECK(disk_is(b, in("YCOPY000.ST")));
    job_answer(1);
    CHECK(job.wait == W_DEST);
    c->protect = 0;
    drv[0] = c;
    job_answer(1); run();
    CHECK(job.wait == W_MORE && job.disks == 2);
    job_answer(0);
    CHECK(!job_busy() && lastrc == 0 && !sys_exists(in("YCOPY000.ST")));
    /* from A to B needs no change */
    { Req r; memset(&r, 0, sizeof r); r.kind = J_COPY; r.dev2 = 1; r.port = 1; drv[0] = a; drv[1] = b;
      memset(b->spt, 0, sizeof b->spt); CHECK(!job_start(&r)); run(); CHECK(lastrc == 0 && b->spt[79][1] == 9); }
    /* stopped half way */
    CHECK(!go(J_COPY, 0, 0)); while (job.done < 20) job_step();
    job_stop();
    CHECK(lastrc == RXS_RC_WARN && !sys_exists(in("YCOPY000.ST")));
    CHECK(!go(J_READ, 0, in("half.st"))); while (job.done < 20) job_step();
    job_stop();
    CHECK(!sys_exists(in("half.st")));
    free(a); free(b); free(c);
    drv[1] = 0;
}

static void t_bad(void)
{
    Disk *d = disk(80, 9, 2);
    cfg_default();
    geom_blank(&cfg.g, "x", 1, 0, d->d[0][0]);
    d->bad[40][1][3] = d->bad[40][1][4] = d->bad[79][1][9] = 1;
    drv[0] = d;
    unlink(in("bad.st"));
    CHECK(!go(J_READ, 0, in("bad.st"))); run();
    CHECK(lastrc == RXS_RC_WARN && job.bad == 3 && job.badseg[81 * SEGS / 160] && job.badseg[SEGS - 1]);
    memset(d->d[40][1] + 2 * SEC, 0, 2 * SEC);
    memset(d->d[79][1] + 8 * SEC, 0, SEC);
    CHECK(disk_is(d, in("bad.st")));
    CHECK(go(J_READ, 0, in("bad.st")) != 0);    /* it is there already  */
    d->in = 0;
    CHECK(!go(J_READ, 0, in("none.st"))); run();
    CHECK(lastrc == RXS_RC_ERROR && !sys_exists(in("none.st")));
    /* an unreadable boot sector, and told the layout */
    d->in = 1; d->bad[0][0][1] = 1; cfg.detect = 0;
    CHECK(!go(J_READ, 0, in("nb.st"))); run();
    CHECK(lastrc == RXS_RC_WARN && job.bad == 4);
    free(d);
}

static void t_batch(void)
{
    Disk *d[3];
    int i;
    cfg_default();
    CHECK(go(J_BATCH, 0, 0) != 0);
    mkdir(in("batch"), 0777);
    path_join(cfg.bdir, in("batch"), "");
    CHECK(batch_name("games") && !batch_name("toolong") && !batch_name("a b") && !strcmp(cfg.bname, "GAMES"));
    for (i = 0; i < 3; i++) d[i] = disk(80, 9 + i, 2);
    drv[0] = d[0];
    CHECK(!go(J_BATCH, 0, 0));
    CHECK(job.wait == W_NEXT);
    job_answer(1); run();
    CHECK(job.wait == W_NEXT && job.disks == 1 && disk_is(d[0], in("batch/GAMES001.ST")));
    d[0]->in = 0;
    job_answer(1); run();                       /* an empty drive       */
    CHECK(job.wait == W_NEXT && job.disks == 1);
    drv[0] = d[1];
    job_answer(1); run();
    CHECK(job.disks == 2 && disk_is(d[1], in("batch/GAMES002.ST")));
    /* fed without a key */
    cfg.bauto = 1;
    for (i = 0; i < 5; i++) job_step();
    CHECK(job.wait == W_NEXT);                  /* the same one still in */
    drv[0] = 0; job_step(); job_step();
    CHECK(job.wait == W_NEXT);
    drv[0] = d[2]; job_step(); run();
    CHECK(job.wait == W_NEXT && job.disks == 3 && disk_is(d[2], in("batch/GAMES003.ST")));
    job_answer(0);
    CHECK(!job_busy() && lastrc == 0 && cfg.bnext == 4 && sys_exists(in("batch/YCBATCH.LOG")));
    cfg.bnext = 1;                              /* never over old ones  */
    CHECK(!go(J_BATCH, 0, 0) && strstr(job.next, "GAMES004.ST"));
    job_stop();
    for (i = 0; i < 3; i++) free(d[i]);
}

static void t_msa(void)
{
    static u8 a[TRKMAX], p[TRKMAX + 64], b[TRKMAX];
    int i, k;
    long n;
    for (i = 0; i < 3000; i++) {
        int len = (1 + rand() % MAXSPT) * SEC;
        for (k = 0; k < len; ) { int run = 1 + rand() % (i % 60 + 1), v = rand() % 3 ? rand() & 255 : 0xE5; while (run-- && k < len) a[k++] = (u8)v; }
        n = msa_pack(a, len, p);
        CHECK(n <= len);
        if (n < len) CHECK(msa_unpack(p, n, b, len) && !memcmp(a, b, (size_t)len));
    }
}

static void fuzz(const char *from)
{
    static u8 o[900000], c[900000];
    FILE *f = fopen(from, "rb");
    long n = (long)fread(o, 1, sizeof o, f);
    int i, k, ok = 0;
    fclose(f);
    cfg_default();
    cfg.overwrite = 1;
    for (i = 0; i < 400; i++) {
        memcpy(c, o, (size_t)n);
        for (k = rand() % 40; k >= 0; k--) c[rand() % 4 ? rand() % (18 * SEC) : rand() % n] = (u8)rand();
        f = fopen(in("fz.img"), "wb"); fwrite(c, 1, (size_t)(rand() % 8 ? n : rand() % n), f); fclose(f);
        if (!go(J_EXTRACT, in("fz.img"), in("fz"))) { ok++; run(); CHECK(!job_busy()); }
    }
    printf("fuzz: %d of 400 opened\n", ok);
}

int main(int argc, char **argv)
{
    job_finished = finished;
    if (argc >= 3) snprintf(base, sizeof base, "%s", argv[2]);
    if (argc == 3 && !strcmp(argv[1], "unit")) {
        t_msa(); t_format(); t_images(); t_copy(); t_bad(); t_batch();
        printf("%d checks, %d failed\n", checks, bad);
        return bad != 0;
    }
    if (argc == 4 && !strcmp(argv[1], "fuzz")) { fuzz(argv[3]); return bad != 0; }
    if (argc == 3 && !strcmp(argv[1], "port")) {
        RxsPort *p;
        extern void port_done(void);
        cfg_default();
        drv[0] = disk(0, 0, 0);
        if (go(J_WRITE, argv[2], 0)) return 1;
        run();
        p = rxs_open("YCOPY", 0, yc_command, 0);
        if (!p || !rxs_name(p)[0]) { fprintf(stderr, "yhost: no port\n"); return 1; }
        puts(rxs_name(p));
        fflush(stdout);
        yc_init();
        while (!yc_quit) {
            rxs_poll(p, job_busy() ? 0 : 200);
            if (job_busy()) { job_step(); if (!job_busy()) yc_finished(p); }
            else if (yc_waiting()) yc_finished(p);
        }
        rxs_close(p);
        return 0;
    }
    return 2;
}
