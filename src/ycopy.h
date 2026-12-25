/*
 * YCOPY - ycopy.h: shared by the disk engine, the port and the GEM program.
 * Copyright (c) 2026 Francis C Bullen. MIT licence (see LICENSE).
 *
 * Everything but ysys.c, ycopy.c and wdlg.c also builds off the Atari, for
 * tests/ (there a floppy is a made-up one, tests/yhost.c).
 */
#ifndef YCOPY_H
#define YCOPY_H
#include "rexxst.h"

typedef unsigned char  u8;
typedef unsigned short u16;
typedef unsigned int   u32;

#define YC_VERSION  "0.7"
#define PATHMAX     256
#define SEC         512
#define MAXSPT      22
#define MAXTRK      86
#define TRKMAX      (MAXSPT * SEC)

/* ---- the machine: ysys.c, or tests/yhost.c ----------------------------- */

#define FL_NOTREADY (-2)
#define FL_PROTECT  (-13)

int   fl_drives(void);                  /* a bit for each floppy drive   */
int   fl_hd(void);                      /* 1: the controller does HD     */
void *fl_buf(void);                     /* ST RAM, for a track (FL_BUF)  */
#define FL_BUF 28672L
/* 0, or a TOS error; sectors count from 1, and are all on one side      */
int   fl_read(int dev, int t, int s, int sec, int n, void *buf);
int   fl_write(int dev, int t, int s, int sec, int n, const void *buf);
int   fl_verify(int dev, int t, int s, int spt);
int   fl_format(int dev, int t, int s, int spt, int shift);
void  fl_lock(int dev, int on);         /* keep other programs off it    */
int   fl_locked(int dev);               /* 1: the lock works here        */
void  fl_touch(int dev);                /* make GEMDOS look at the disk  */

long  sys_open(const char *path);       /* < 0: error                    */
long  sys_create(const char *path);
long  sys_append(const char *path);     /* made if it isn't there        */
long  sys_read(long f, void *p, long n);
long  sys_write(long f, const void *p, long n);
long  sys_seek(long f, long pos);
long  sys_size(long f);
int   sys_close(long f);
void  sys_date(long f, u16 time, u16 date);
void  sys_delete(const char *path);
int   sys_exists(const char *path);     /* 0 no, 1 a file, 2 a folder    */
int   sys_mkdir(const char *path);      /* 0: made                       */
long  sys_free(const char *path);       /* KB on its drive, < 0: unknown */
int   sys_onfloppy(const char *path);   /* path is on A: or B:           */
int   sys_fullpath(const char *path);
int   sys_namemax(const char *dir);      /* longest name there: 12 on TOS */
long  sys_random(void);
long  sys_ms(void);
/* files in a folder, one at a time, with long names where the drive has
 * them; only those ending in .EXT (any case; ext without the '.') */
int   sys_dirfirst(const char *dir, const char *ext, char *name);
int   sys_dirnext(char *name);
extern const char sys_sep;              /* '\\' or '/'                   */

/* ---- ygeom.c: disk layouts and boot sectors ---------------------------- */

typedef struct { int tracks, spt, sides; } Geom;
typedef struct {
    int  bps, spc, res, nfat, ndir, media, spf, spt, sides;
    long total;
} Bpb;

void bpb_get(const u8 *boot, Bpb *b);
int  bpb_geom(const Bpb *b, Geom *g);           /* 1: it makes sense     */
int  geom_ok(const Geom *g);
int  geom_canformat(const Geom *g);             /* XBIOS can lay it out  */
int  geom_fromsize(long bytes, Geom *g);
#define geom_hd(g) ((g)->spt > 12)
#define geom_units(g) ((g)->tracks * (g)->sides)
/* the sectors of an empty TOS disk: fills one side of a track, buf; 0
 * when there is nothing (more) to write */
int  geom_blank(const Geom *g, const char *label, long serial, int unit, u8 *buf);
int  boot_exec(const u8 *boot);                 /* 1: executable         */
void boot_serial(u8 *boot, long serial);        /* not if executable     */

/* ---- yimg.c: .ST and .MSA files ---------------------------------------- */

enum { IMG_NONE = 0, IMG_ST, IMG_MSA };
typedef struct {
    int   type, writing;
    Geom  g;
    long  f;
    long *idx;                          /* where each MSA track starts   */
    u8   *pack;
    int   unit;                         /* writing: the next one         */
} Image;
/* these give NULL, or what's wrong */
const char *img_open(Image *m, const char *path);
const char *img_create(Image *m, const char *path, int type, const Geom *g);
const char *img_read(Image *m, int unit, u8 *buf);
const char *img_write(Image *m, const u8 *buf);         /* in order      */
const char *img_close(Image *m);
int  img_type(const char *path);        /* from its extension            */
long msa_pack(const u8 *src, long n, u8 *dst);  /* n when it won't pack  */
int  msa_unpack(const u8 *src, long n, u8 *dst, long want);     /* 1: ok */

/* ---- yfat.c: the files on a TOS disk image ----------------------------- */

typedef struct {
    Image *im;
    Bpb    b;
    u8    *fat, *trk;
    int    have;                        /* the side in trk               */
    long   root, data;
    int    clusters;
} Fat;
typedef struct { char name[13]; u8 attr; u16 time, date, clus; u32 size; } Dent;
#define MAXDEPTH 12
typedef struct { u16 clus; int idx, left; int pathlen; } Level;
typedef struct { Fat *f; Level lv[MAXDEPTH]; int depth; char path[PATHMAX]; Dent d;
                 u8 seen[512]; } Walk;    /* folders been to        */

const char *fat_open(Fat *f, Image *im);        /* or why it's no TOS disk */
void fat_close(Fat *f);
void fat_label(Fat *f, char *label);            /* 12 bytes              */
const u8 *fat_sector(Fat *f, long sec);         /* NULL: can't be read   */
int  fat_next(Fat *f, int clus);                /* 0: that was the last  */
#define fat_first(f, c) ((f)->data + ((c) - 2L) * (f)->b.spc)
void walk_start(Walk *w, Fat *f);
/* the next file or folder; path is from the disk's root, with sys_sep.
 * 0: no more, 1: w->d, -1: something damaged was left out */
int  walk_next(Walk *w);

/* ---- yjob.c: one job at a time, in small steps -------------------------- */

enum { J_NONE = 0, J_DETECT, J_READ, J_WRITE, J_COPY, J_FORMAT, J_BATCH, J_CONVERT, J_EXTRACT };
enum { W_NONE = 0, W_SOURCE, W_DEST, W_NEXT, W_MORE };  /* what it waits for */

typedef struct {
    int  drive;                         /* 0 A:, 1 B:                    */
    int  detect;                        /* find the layout by itself     */
    Geom g;                             /* else this one                 */
    int  verify, fmtwrite, newserial, overwrite;
    char label[12];
    char work[PATHMAX];                 /* for copies: ends in sys_sep   */
    char bdir[PATHMAX], bname[9];       /* batch                         */
    int  btype, bnext, bauto;
} Cfg;
extern Cfg cfg;

typedef struct {
    int  kind, dev, dev2;
    char src[PATHMAX], dst[PATHMAX];
    int  force;                         /* replace dst                   */
    int  port;                          /* from a script: no questions
                                           but to change disks           */
} Req;

#define SEGS 40                         /* the progress bar's segments   */
typedef struct {
    int  kind, wait;
    int  dev;                           /* the drive to write to         */
    int  dir;                           /* a disk: 1 read, 2 written     */
    unsigned long drives;               /* changed: a bit each, A: is 0;
                                           the program clears them      */
    long done, total;
    int  bad;                           /* sectors that can't be read    */
    u8   badseg[SEGS];
    char text[140];                     /* for the status line           */
    char result[PATHMAX + 40];          /* at the end                    */
    char next[PATHMAX + 16];            /* batch: the next image         */
    int  disks;                         /* batch, copy: done so far      */
    int  rc;                            /* RXS_RC_*                      */
    Geom g;
    int  known, tos;                    /* g is set; it has a BPB        */
} Job;
extern Job job;

void cfg_default(void);
const char *job_start(const Req *r);    /* NULL, or what's wrong         */
long job_step(void);                    /* ms to leave before the next   */
void job_answer(int yes);               /* to job.wait                   */
void job_stop(void);
#define job_busy() (job.kind != J_NONE)
const char *job_verb(void);
extern void (*job_finished)(void);      /* called at the end; job.kind is
                                           still set                     */
void batch_path(char *path);            /* the next image of the batch   */
int  batch_name(const char *s);         /* sets cfg.bname; 0: not a name */
void path_join(char *d, const char *dir, const char *name);

/* ---- ycmd.c: the port --------------------------------------------------- */

extern int yc_quit;
void yc_init(void);
long yc_command(void *user, char *line, RxsResult *res);
void yc_finished(RxsPort *p);           /* answers the script            */
int  yc_waiting(void);                  /* a script waits for the job    */
extern void (*yc_changed)(void);        /* a command changed cfg         */

#endif
