/*
 * YCOPY - ycopy.c: YCOPY.PRG, the windows, menus and event loop.
 * Copyright (c) 2026 Francis C Bullen. MIT licence (see LICENSE).
 *
 * Nothing here waits for the user or for a disk: dialogs and questions are
 * windows (wdlg.c), and a job (yjob.c) gets one step, a side of a track,
 * whenever the event loop finds nothing else to do.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <mint/osbind.h>
#include "gemui.h"
#include "wdlg.h"
#include "job.h"
#include "ycopy.h"
#include "ycrsc.h"

#ifndef FL3DIND
#define FL3DIND 0x0200
#endif

long _stksize = 32 * 1024L;

int   cell_w, cell_h, aes_3d, aes_xbutton;
GRECT desk;

static short     apid;
static int       planes, quitting;
static OBJECT   *menu;
static WDIALOG  *mainw, *batchw, *aboutw, *layoutw, *formatw;
static RxsPort  *port;
static char      app[PATHMAX];          /* the program's folder          */
static char      lastdir[PATHMAX];      /* the file selector's           */
static Req       req;                   /* what a question is about      */
static int       asked;                 /* the job.wait being asked      */
static int       shown_busy = -1, shown_pc = -1;
static int       lit[SEGS];             /* the progress bar as drawn     */

/* ---- the program's folder ----------------------------------------------- */

void job_app_dir(char *dir) { strcpy(dir, app); }

static void find_app(void)
{
    char cmd[PATHMAX], tail[128], *s;
    cmd[0] = 0;
    if (shel_read(cmd, tail) && (s = strrchr(cmd, '\\')) != 0 && cmd[1] == ':') {
        s[1] = 0;
        strcpy(app, cmd);
        return;
    }
    app[0] = (char)('A' + Dgetdrv());
    app[1] = ':';
    if (Dgetpath(app + 2, 0) < 0) app[2] = 0;
    if (app[strlen(app) - 1] != '\\') strcat(app, "\\");
}

/* ---- settings: YCOPY.INF ------------------------------------------------- */

static const struct { const char *key; int *v; int max; } ints[] = {
    { "drive", &cfg.drive, 1 }, { "detect", &cfg.detect, 1 }, { "tracks", &cfg.g.tracks, MAXTRK },
    { "sectors", &cfg.g.spt, MAXSPT }, { "sides", &cfg.g.sides, 2 }, { "verify", &cfg.verify, 1 },
    { "format", &cfg.fmtwrite, 1 }, { "serial", &cfg.newserial, 1 }, { "replace", &cfg.overwrite, 1 },
    { "type", &cfg.btype, IMG_MSA }, { "auto", &cfg.bauto, 1 }, { 0, 0, 0 }
};

static void settings_load(void)
{
    static char b[1400];
    char path[PATHMAX + 16], *s, *e, *v;
    long f, n;
    int i, k;
    strcpy(path, app);
    strcat(path, "YCOPY.INF");
    f = sys_open(path);
    if (f < 0) return;
    n = sys_read(f, b, sizeof b - 1);
    sys_close(f);
    if (n <= 0) return;
    b[n] = 0;
    for (s = b; *s; s = e) {
        for (e = s; *e && *e != '\r' && *e != '\n'; e++) ;
        while (*e == '\r' || *e == '\n') *e++ = 0;
        v = strchr(s, ' ');
        if (!v) continue;
        *v++ = 0;
        for (i = 0; ints[i].key; i++)
            if (!strcmp(ints[i].key, s)) {
                k = atoi(v);
                if (k >= 0 && k <= ints[i].max) *ints[i].v = k;
            }
        if (strlen(v) >= PATHMAX) continue;
        if (!strcmp(s, "work")) strcpy(cfg.work, v);
        if (!strcmp(s, "batchdir")) strcpy(cfg.bdir, v);
        if (!strcmp(s, "batchname")) batch_name(v);
    }
    if (!geom_ok(&cfg.g)) { cfg.g.tracks = 80; cfg.g.spt = 9; cfg.g.sides = 2; }
    if (cfg.btype == IMG_NONE) cfg.btype = IMG_ST;
}

static int settings_save(void)
{
    static char b[1400];
    char path[PATHMAX + 16];
    long f, n;
    int i, ok;
    b[0] = 0;
    for (i = 0; ints[i].key; i++) sprintf(b + strlen(b), "%s %d\r\n", ints[i].key, *ints[i].v);
    sprintf(b + strlen(b), "work %s\r\nbatchdir %s\r\nbatchname %s\r\n", cfg.work, cfg.bdir, cfg.bname);
    strcpy(path, app);
    strcat(path, "YCOPY.INF");
    f = sys_create(path);
    if (f < 0) return 0;
    n = (long)strlen(b);
    ok = sys_write(f, b, n) == n;
    return sys_close(f) == 0 && ok;
}

/* ---- the main window ------------------------------------------------------ */

static void text_obj(WDIALOG *d, int obj, const char *s, int max)
{
    char *t = wd_text(d, obj);
    if (!strncmp(t, s, (size_t)max) && (int)strlen(t) <= max) return;
    strncpy(t, s, (size_t)max);
    t[max] = 0;
    wd_redraw_obj(d, obj);
}

static void set_state(WDIALOG *d, int obj, int bit, int on)
{
    OBJECT *o = &wd_tree(d)[obj];
    int was = o->ob_state;
    if (on) o->ob_state |= bit;
    else o->ob_state &= ~bit;
    if (o->ob_state != was) wd_redraw_obj(d, obj);
}

static void set_field(WDIALOG *d, int obj, const char *s)
{
    if (!strcmp(wd_field(d, obj), s)) return;
    wd_set_field(d, obj, s);
    wd_redraw_obj(d, obj);
}

static void set_number(WDIALOG *d, int obj, int v)
{
    char t[12];
    sprintf(t, "%d", v);
    set_field(d, obj, t);
}

/* A picture button, dimmed with everything in it */
static void set_dim(WDIALOG *d, int obj, int on)
{
    OBJECT *t = wd_tree(d);
    int i;
    if (((t[obj].ob_state & DISABLED) != 0) == (on != 0)) return;
    for (i = t[obj].ob_head; i > 0 && i != obj; i = t[i].ob_next)
        if (on) t[i].ob_state |= DISABLED;
        else t[i].ob_state &= ~DISABLED;
    set_state(d, obj, DISABLED, on);
}

/* ---- colours --------------------------------------------------------------- */

/* The icons are pictures of one colour each, made for 16 colours.  In mono
 * only the black ones are shown.  With 4 colours (medium resolution: white,
 * black, red and green) the others are mapped, some as every other dot. */
static void icon_colours(OBJECT *t)
{
    static const struct { short from, to; unsigned short even, odd; } map[] = {
        { 4, 2, 0xFFFF, 0xFFFF },       /* blue: red                     */
        { 6, 3, 0xAAAA, 0x5555 },       /* yellow: light green           */
        { 8, 1, 0x8888, 0x2222 }        /* grey: a few black dots        */
    };
    BITBLK *b;
    unsigned short *p;
    int i, k, x, y;
    if (planes >= 4) return;
    for (i = 0; ; i++) {
        if (t[i].ob_type == G_IMAGE) {
            b = (BITBLK *)t[i].ob_spec.index;
            if (planes < 2) {
                if (b->bi_color != 1) t[i].ob_flags |= HIDETREE;
            } else for (k = 0; k < 3; k++) {
                if (b->bi_color != map[k].from) continue;
                b->bi_color = map[k].to;
                p = (unsigned short *)b->bi_pdata;
                for (y = 0; y < b->bi_hl; y++)
                    for (x = 0; x < b->bi_wb / 2; x++) *p++ &= y & 1 ? map[k].odd : map[k].even;
                break;
            }
        }
        if (t[i].ob_flags & LASTOB) break;
    }
}

static void panel(OBJECT *t, int obj, int y, int h)
{
    t[obj].ob_x = cell_w;
    t[obj].ob_y = y;
    t[obj].ob_width = t[0].ob_width - 2 * cell_w;
    t[obj].ob_height = h;
    t[obj].ob_spec.index = 0x00FF1170L;
    t[obj].ob_flags &= ~(HIDETREE | 0x0600);
}

/* A 3D AES has its grey, with 16 colours.  Without it the windows get one:
 * light grey, or light green with white panels when there are only 4. */
static void window_colours(int tree, OBJECT *t)
{
    int y, m = cell_h / 4 + 2;
    if (planes >= 4) {
        if (!aes_3d) t[0].ob_spec.index = 0x00021178L;
        return;
    }
    if (planes < 2) return;
    t[0].ob_spec.index = 0x00021143L;
    t[0].ob_flags &= ~0x0600;
    if (tree == T_MAIN) {               /* above the icons, and below    */
        panel(t, 1, m, t[M_READ].ob_y - 4 - m);
        y = t[M_READ].ob_y + t[M_READ].ob_height + 5;
        panel(t, 2, y, t[0].ob_height - m - y);
    } else panel(t, 1, m, t[0].ob_height - 2 * m);
}

static void colour_setup(void)          /* once, before any window       */
{
    static const unsigned char trees[] = { T_MAIN, T_LAYOUT, T_FORMAT, T_BATCH, T_ABOUT };
    static const unsigned char alert[] = { 2, 3, 2 };   /* !, ?, stop   */
    OBJECT *t;
    unsigned i;
    for (i = 0; i < sizeof trees; i++) {
        t = rs_dialog(trees[i]);
        icon_colours(t);
        window_colours(trees[i], t);
    }
    icon_colours(rs_tree(T_ICONIFY));
    t = rs_dialog(T_ALERT);
    if (planes >= 4 && !aes_3d) t[A_ROOT].ob_spec.index = 0x00021178L;
    if (planes == 2 || planes == 3) {
        t[A_ROOT].ob_spec.index = 0x00021143L;
        t[A_ROOT].ob_flags &= ~0x0600;
        t[A_PANEL].ob_flags &= ~(HIDETREE | 0x0600);
        t[A_PANEL].ob_spec.index = 0x00FF1170L;
    }
    if (planes >= 2)
        for (i = 0; i < 3; i++) ((BITBLK *)t[A_NOTE + i].ob_spec.index)->bi_color = alert[i];
}

/* ---- the pop-up menus' buttons ------------------------------------------- */

/* text, and the arrow at the right that says there is more */
static void pop_text(WDIALOG *d, int obj, const char *s)
{
    char t[48];
    int w = wd_tree(d)[obj].ob_width / cell_w;
    if (w > 46) w = 46;
    sprintf(t, " %-*.*s\002 ", w - 3, w - 3, s);
    set_field(d, obj, t);
}

static const Geom layouts[] = { { 80, 9, 1 }, { 80, 9, 2 }, { 80, 10, 2 }, { 82, 10, 2 }, { 80, 18, 2 } };
static const short layname[] = { S_LA_360, S_LA_720, S_LA_800, S_LA_820, S_LA_144 };
#define NLAY 5

static int which_layout(void)           /* NLAY: none of them            */
{
    int i;
    for (i = 0; i < NLAY; i++)
        if (cfg.g.tracks == layouts[i].tracks && cfg.g.spt == layouts[i].spt && cfg.g.sides == layouts[i].sides) break;
    return i;
}

static void show_layout(WDIALOG *d, int obj, int detect)
{
    char t[60];
    int i = which_layout();
    if (detect) strcpy(t, rs(S_LA_AUTO));
    else if (i < NLAY) strcpy(t, rs(layname[i]));
    else rsf(t, sizeof t, S_LA_THIS, (long)geom_units(&cfg.g) * cfg.g.spt / 2, cfg.g.tracks, cfg.g.spt, cfg.g.sides);
    pop_text(d, obj, t);
}

static void cfg_to_window(void)         /* and to the Options menu       */
{
    if (!mainw) return;
    pop_text(mainw, M_DRIVE, cfg.drive ? "B:" : "A:");
    show_layout(mainw, M_LAYOUT, cfg.detect);
    if (formatw) show_layout(formatw, FO_LAYOUT, 0);
    menu_icheck(menu, MI_FMT, cfg.fmtwrite);
    menu_icheck(menu, MI_VERIFY, cfg.verify);
    menu_icheck(menu, MI_SERIAL, cfg.newserial);
    menu_icheck(menu, MI_OVER, cfg.overwrite);
}

static int layout_exit(WDIALOG *d, int obj)
{
    Geom g;
    if (obj == LA_OK) {
        g.tracks = atoi(wd_field(d, LA_TRACKS));
        g.spt = atoi(wd_field(d, LA_SECTORS));
        g.sides = wd_checked(d, LA_SIDE1) ? 1 : 2;
        if (!geom_ok(&g) || job_busy()) { alert_rs(job_busy() ? S_AL_NOACT : S_AL_GEOM); return 0; }
        cfg.g = g;
        if (!formatw) cfg.detect = 0;
        cfg_to_window();
    }
    layoutw = 0;
    return 1;
}

static void layout_open(void)
{
    if (layoutw) return;
    layoutw = wd_open(T_LAYOUT, rs(S_WT_LAYOUT), LA_TRACKS, layout_exit, 0, 0);
    if (!layoutw) return;
    set_number(layoutw, LA_TRACKS, cfg.g.tracks);
    set_number(layoutw, LA_SECTORS, cfg.g.spt);
    wd_check(layoutw, LA_SIDE1, cfg.g.sides == 1);
    wd_check(layoutw, LA_SIDE2, cfg.g.sides == 2);
}

/* the layouts; with Auto-detect first in the main window */
static void pop_layout(WDIALOG *d, int obj, int withauto)
{
    const char *item[NLAY + 2];
    int i, n = 0, cur = which_layout() + withauto;
    if (withauto) item[n++] = rs(S_LA_AUTO);
    for (i = 0; i < NLAY; i++) item[n++] = rs(layname[i]);
    item[n++] = rs(S_LA_OTHER);
    if (withauto && cfg.detect) cur = 0;
    i = wd_popup(d, obj, item, n, cur, 0);
    if (i < 0) return;
    if (withauto && i == 0) cfg.detect = 1;
    else if (i == n - 1) { layout_open(); return; }
    else {
        cfg.g = layouts[i - withauto];
        if (withauto) cfg.detect = 0;
    }
    cfg_to_window();
}

static void pop_drive(void)
{
    static const char *const item[] = { "A:", "B:" };
    int i = wd_popup(mainw, M_DRIVE, item, 2, cfg.drive, (unsigned)~fl_drives() & 3);
    if (i < 0) return;
    cfg.drive = i;
    cfg_to_window();
}

static void say(const char *s) { if (mainw) text_obj(mainw, M_TEXT, s, 70); }

/* The progress bar: SEGS segments, green while a disk is read and blue while
 * one is written (dark grey, a pattern, with 4 colours).  One with sectors that couldn't be
 * read is red (hatched in two colours).  Only what changes is drawn. */
static long seg_colour(int what)        /* 1 good, 2 bad                 */
{
    if (what == 2) return planes > 1 ? 0x00001172L : 0x00001131L;
    if (planes < 2) return 0x00001171L;
    return job.dir != 2 ? 0x00001173L : planes >= 4 ? 0x00001174L : 0x00001151L;
}

static void bar_setup(void)
{
    OBJECT *t = wd_tree(mainw);
    int i;
    for (i = 0; i < SEGS; i++) {        /* not grey: undo wdlg.c's 3D    */
        t[M_SEG + i].ob_flags = HIDETREE;
        lit[i] = 0;
    }
    if (planes == 2 || planes == 3) {   /* a light green trough          */
        t[M_BAR].ob_spec.index = 0x00FF1123L;
        t[M_BAR].ob_flags &= ~0x0600;
    } else if (aes_3d) {                /* sunken                        */
        t[M_BAR].ob_flags |= FL3DIND;
        t[M_BAR].ob_flags &= ~0x0400;
        t[M_BAR].ob_state |= SELECTED;
    }
}

static void show_obj(int obj, int on)   /* of the main window            */
{
    OBJECT *o = &wd_tree(mainw)[obj];
    if (!(o->ob_flags & HIDETREE) == (on != 0)) return;
    o->ob_flags ^= HIDETREE;
    wd_redraw_obj(mainw, obj);
}

static void progress(void)
{
    OBJECT *t = wd_tree(mainw);
    char s[8];
    long c;
    int i, want, n = job.total > 0 ? (int)(job.done * SEGS / job.total) : 0;
    for (i = 0; i < SEGS; i++) {
        want = job.badseg[i] && (i <= n) ? 2 : i < n ? 1 : 0;
        c = want ? seg_colour(want) : 0;
        if (want == lit[i] && (!want || t[M_SEG + i].ob_spec.index == c)) continue;
        lit[i] = want;
        if (want) {
            t[M_SEG + i].ob_spec.index = c;
            t[M_SEG + i].ob_flags &= ~HIDETREE;
        } else t[M_SEG + i].ob_flags |= HIDETREE;
        wd_redraw_obj(mainw, M_SEG + i);
    }
    show_obj(M_READING, job_busy() && !job.wait && job.dir == 1);
    show_obj(M_WRITING, job_busy() && !job.wait && job.dir == 2);
    if (job.total > 0) sprintf(s, "%3d%%", (int)(job.done * 100 / job.total));
    else s[0] = 0;
    text_obj(mainw, M_PERCENT, s, 5);
    /* iconified, the title has it */
    i = wd_iconic(mainw) && job_busy() && job.total > 0 ? (int)(job.done * 100 / job.total) : -1;
    if (i != shown_pc) {
        shown_pc = i;
        if (i >= 0) wd_title(mainw, s);
        else wd_title(mainw, " YCopy ");
    }
}

/* ---- questions ------------------------------------------------------------- */

static const char *base(const char *p)
{
    const char *s = strrchr(p, '\\');
    return s ? s + 1 : p;
}

/* a name short enough for an alert's line (24): the start, "..", and the
 * end, so the extension still shows */
static const char *shown(const char *path)
{
    static char t[2][25];
    static int k;
    const char *n = base(path);
    size_t len = strlen(n);
    k ^= 1;
    if (len <= 24)
    {
        strcpy(t[k], n);
    }
    else
    {
        memcpy(t[k], n, 13);
        strcpy(t[k] + 13, "..");
        strcpy(t[k] + 15, n + len - 9);
    }
    return t[k];
}

static const char *letter(int dev) { return dev ? "B" : "A"; }

static void notice(const char *s)       /* any text as an alert          */
{
    char t[200], *d = t, *line;
    int room = 32, w;
    strcpy(d, "[1][");
    d += 4;
    line = d;
    while (*s && d < t + 150) {
        for (w = 0; s[w] && s[w] != ' '; w++) ;
        if (d > line && d - line + 1 + w > room) { *d++ = '|'; line = d; }
        else if (d > line) *d++ = ' ';
        for (; w > 0 && d < t + 180; w--, s++) *d++ = *s == '|' || *s == '[' || *s == ']' ? '/' : *s;
        while (*s == ' ') s++;
    }
    strcpy(d, "][ OK ]");
    alert_show(1, t, 0, 0, 0);
}

static void begin(void)                 /* req                           */
{
    const char *e;
    asked = W_NONE;
    e = job_start(&req);
    if (e) notice(e);
    else if (mainw) say(job.text);
}

static void if_first(int b, void *ctx) { (void)ctx; if (b == 1) begin(); }

static void if_replace(int b, void *ctx)
{
    (void)ctx;
    if (b != 1) return;
    req.force = 1;
    begin();
}

static void new_req(int kind)
{
    memset(&req, 0, sizeof req);
    req.kind = kind;
    req.dev = req.dev2 = cfg.drive;
}

/* the job waits for another disk: ask, in a window */
static void answer(int b, void *ctx)
{
    (void)ctx;
    if (b == 0) return;                 /* the window was taken away     */
    asked = W_NONE;
    job_answer(b == 1);
}

static void ask_wait(void)
{
    if (!job_busy() || asked == job.wait) return;
    if (asked) wd_forget(&job);
    asked = job.wait;
    switch (job.wait) {
    case W_DEST: alert_ask(1, answer, 0, &job, S_AL_DEST, letter(job.dev)); break;
    case W_MORE: alert_ask(2, answer, 0, &job, S_AL_MORE); break;
    case W_NEXT: if (!cfg.bauto) alert_ask(1, answer, 0, &job, S_AL_NEXT, base(job.next)); break;
    }
}

/* Files were made or changed on these drives: the desktop is told, so its
 * windows show them (SH_WDRAW, word 3 the drive, 0 for A:).  Only where it
 * runs beside YCopy. */
#define SH_WDRAW 72

static void tell_desktop(void)
{
    unsigned long bits = job.drives;
    short m[8];
    int d;
    job.drives = 0;
    if (!bits || aes_global[1] == 1 || apid == 0)
    {
        return;
    }
    for (d = 0; d < 32; d++)
    {
        if (bits >> d & 1)
        {
            memset(m, 0, sizeof m);
            m[0] = SH_WDRAW;
            m[1] = apid;
            m[3] = (short)d;
            appl_write(0, 16, m);
        }
    }
}

/* yjob.c: a job has ended */
static void finished(void)
{
    if (asked) { asked = W_NONE; wd_forget(&job); }
    if (mainw) { say(job.text); progress(); }
    tell_desktop();
    if (job.rc >= RXS_RC_ERROR && !yc_waiting()) notice(job.text);
    yc_finished(port);
}

/* ---- files -------------------------------------------------------------------- */

/* path gets the whole path; 0 when cancelled.  This is the AES's own. */
static int choose(int title, const char *mask, char *path, const char *name0)
{
    static char p[PATHMAX + 32];
    char name[256], *s;                 /* long names: 256, as the path */
    short b = 0, ok;
    path_join(p, lastdir[0] ? lastdir : app, mask);
    strcpy(name, name0);
    ok = aes_global[0] >= 0x0140 ? fsel_exinput(p, name, &b, (char *)rs(title)) : fsel_input(p, name, &b);
    if (!ok || !b) return 0;
    s = strrchr(p, '\\');
    if (!s) return 0;
    s[1] = 0;
    if (strlen(p) + strlen(name) >= PATHMAX - 14) return 0;
    strcpy(lastdir, p);
    strcpy(path, p);
    strcat(path, name);
    return 1;
}

static int choose_folder(int title, char *path)
{
    if (!choose(title, "*.*", path, "")) return 0;
    strrchr(path, '\\')[1] = 0;
    return 1;
}

static int choose_new(int title, char *path, const char *name)
{
    if (!choose(title, "*.*", path, name) || !base(path)[0]) return 0;
    if (!strchr(base(path), '.')) strcat(path, ".ST");
    if (img_type(path)) return 1;
    alert_rs(S_AL_EXT);
    return 0;
}

static void start_new(void)             /* req.dst may be there          */
{
    if (sys_exists(req.dst) == 1 && !cfg.overwrite)
        alert_ask(2, if_replace, 0, 0, S_AL_OVER, shown(req.dst));
    else begin();
}

/* ---- the commands ---------------------------------------------------------------- */

static void ask_write(const char *path)
{
    new_req(J_WRITE);
    strcpy(req.src, path);
    alert_ask(2, if_first, 0, 0, S_AL_WRITE, shown(path), letter(cfg.drive));
}

/* the image's name without its extension, for a folder or a file in dir:
 * as it is where the drive takes long names, else 8.3 (letters, digits,
 * _ and -; never NAME~1) */
static void name_for(char *d, const char *image, const char *dir)
{
    const char *n = base(image), *e = strrchr(n, '.');
    size_t len = e && e > n ? (size_t)(e - n) : strlen(n);
    int max = sys_namemax(dir), k = 0;
    if (max > 12)
    {
        if (len > 64)
        {
            len = 64;
        }
        memcpy(d, n, len);
        d[len] = 0;
        return;
    }
    for (; len > 0 && k < 8; n++, len--)
    {
        if ((*n >= 'A' && *n <= 'Z') || (*n >= 'a' && *n <= 'z') || (*n >= '0' && *n <= '9') ||
            *n == '_' || *n == '-')
        {
            d[k++] = *n;
        }
    }
    if (!k)
    {
        strcpy(d, "DISK");
        return;
    }
    d[k] = 0;
}

static void extract(const char *path)
{
    char name[68];
    new_req(J_EXTRACT);
    strcpy(req.src, path);
    if (!choose_folder(S_FS_INTO, req.dst)) return;
    /* into a folder with the image's name there */
    name_for(name, path, req.dst);
    if (strlen(req.dst) + strlen(name) + 2 >= PATHMAX) return;
    strcat(req.dst, name);
    strcat(req.dst, "\\");
    begin();
}

static void batch_show(WDIALOG *d)
{
    char p[PATHMAX + 16], t[60];
    if (!cfg.bdir[0]) {
        text_obj(d, BA_PATH, rs(S_BT_NONE), 44);
        return;
    }
    text_obj(d, BA_PATH, cfg.bdir, 44);
    batch_path(p);
    rsf(t, sizeof t, S_BT_FIRST, base(p));
    text_obj(d, BA_FIRST, t, 44);
}

static void batch_get(WDIALOG *d)
{
    if (!batch_name(wd_field(d, BA_NAME))) batch_name("DISK");
    cfg.bnext = atoi(wd_field(d, BA_FROM));
    if (cfg.bnext < 1) cfg.bnext = 1;
    cfg.btype = wd_checked(d, BA_MSA) ? IMG_MSA : IMG_ST;
    cfg.bauto = wd_checked(d, BA_AUTO);
}

/* the first image's name, as the window has it now (Cancel forgets it) */
static void batch_preview(void)
{
    static Cfg keep;
    if (!batchw || job_busy()) return;
    keep = cfg;
    batch_get(batchw);
    batch_show(batchw);
    cfg = keep;
}

static int batch_exit(WDIALOG *d, int obj)
{
    char dir[PATHMAX];
    if (obj == BA_FOLDER || (obj == BA_OK && !cfg.bdir[0])) {
        if (job_busy()) { alert_rs(S_AL_NOACT); return 0; }
        if (!choose_folder(S_FS_BATCH, dir)) return 0;
        strcpy(cfg.bdir, dir);
        batch_get(d);
        batch_show(d);
        if (obj == BA_FOLDER) return 0;
    }
    if (obj == BA_OK) {
        if (job_busy()) { alert_rs(S_AL_NOACT); return 0; }
        batch_get(d);
        new_req(J_BATCH);
        begin();
    }
    batchw = 0;
    return 1;
}

static void batch_open(void)
{
    if (batchw) return;
    batchw = wd_open(T_BATCH, rs(S_WT_BATCH), BA_NAME, batch_exit, 0, 0);
    if (!batchw) return;
    set_field(batchw, BA_NAME, cfg.bname);
    set_number(batchw, BA_FROM, cfg.bnext);
    wd_check(batchw, BA_ST, cfg.btype != IMG_MSA);
    wd_check(batchw, BA_MSA, cfg.btype == IMG_MSA);
    wd_check(batchw, BA_AUTO, cfg.bauto);
    batch_show(batchw);
}

static int format_exit(WDIALOG *d, int obj)
{
    if (obj == FO_LAYOUT) { pop_layout(d, obj, 0); return 0; }
    if (obj == FO_OK) {
        if (job_busy()) { alert_rs(S_AL_NOACT); return 0; }
        strncpy(cfg.label, wd_field(d, FO_LABEL), 11);
        cfg.label[11] = 0;
        new_req(J_FORMAT);
        begin();
    }
    formatw = 0;
    return 1;
}

static void format_open(void)
{
    char t[40];
    if (formatw) return;
    sprintf(t, "%s%s: ", rs(S_WT_FORMAT), letter(cfg.drive));
    formatw = wd_open(T_FORMAT, t, FO_LABEL, format_exit, 0, 0);
    if (!formatw) return;
    set_field(formatw, FO_LABEL, cfg.label);
    show_layout(formatw, FO_LAYOUT, 0);
}

static int about_exit(WDIALOG *d, int obj) { (void)d; (void)obj; aboutw = 0; return 1; }

static void about_open(void)
{
    if (aboutw) return;
    aboutw = wd_open(T_ABOUT, rs(S_WT_ABOUT), 0, about_exit, 0, 0);
    if (aboutw) text_obj(aboutw, AB_VER, "YCopy " YC_VERSION, 40);
}

static void if_quit(int b, void *ctx)
{
    (void)ctx;
    if (b != 1) return;
    job_stop();
    quitting = 1;
}

static void quit(void)
{
    if (job_busy()) alert_ask(2, if_quit, 0, 0, S_AL_QUIT);
    else quitting = 1;
}

static void command(int c)              /* a button of the main window   */
{
    char path[PATHMAX], t[100];
    if (c == M_STOP) { if (job_busy()) job_stop(); return; }
    if (job_busy()) { alert_rs(S_AL_NOACT); return; }
    switch (c) {
    case M_DRIVE:
        pop_drive();
        break;
    case M_LAYOUT:
        pop_layout(mainw, M_LAYOUT, 1);
        break;
    case M_READ:
        new_req(J_READ);
        if (choose_new(S_FS_READ, req.dst, "DISK.ST")) start_new();
        break;
    case M_WRITE:
        if (choose(S_FS_WRITE, "*.*", path, "") && base(path)[0]) ask_write(path);
        break;
    case M_COPY:
        new_req(J_COPY);
        begin();
        break;
    case M_BATCH:
        batch_open();
        break;
    case M_FORMAT:
        format_open();
        break;
    case M_EXTRACT:
        if (choose(S_FS_EXTRACT, "*.*", path, "") && base(path)[0]) extract(path);
        break;
    case M_CONVERT:
        new_req(J_CONVERT);
        if (!choose(S_FS_CONVERT, "*.*", req.src, "") || !base(req.src)[0]) break;
        strcpy(path, req.src);          /* the other kind, beside it     */
        strrchr(path, '\\')[1] = 0;
        name_for(t, req.src, path);
        strcat(t, img_type(req.src) == IMG_MSA ? ".ST" : ".MSA");
        if (choose_new(S_FS_TO, req.dst, t)) start_new();
        break;
    }
}

static void toggle(int *v)              /* in the Options menu           */
{
    if (job_busy()) return;
    *v = !*v;
    cfg_to_window();
}

static void menu_command(int item)
{
    char path[PATHMAX], t[100];
    switch (item) {
    case MI_ABOUT:   about_open(); break;
    case MI_WORK:
        if (choose_folder(S_FS_WORK, path)) {
            strcpy(cfg.work, path);
            rsf(t, sizeof t, S_ST_WORK, path);
            if (!job_busy()) say(t);
        }
        break;
    case MI_SAVE:
        if (!settings_save()) alert_rs(S_AL_SAVE);
        else if (!job_busy()) say(rs(S_ST_SAVED));
        break;
    case MI_QUIT:    quit(); break;
    case MI_DETECT:
        if (job_busy()) break;
        new_req(J_DETECT);
        begin();
        break;
    case MI_LAYOUT:  if (!job_busy()) layout_open(); break;
    case MI_FMT:     toggle(&cfg.fmtwrite); break;
    case MI_VERIFY:  toggle(&cfg.verify); break;
    case MI_SERIAL:  toggle(&cfg.newserial); break;
    case MI_OVER:    toggle(&cfg.overwrite); break;
    case MI_READ:    command(M_READ); break;
    case MI_WRITE:   command(M_WRITE); break;
    case MI_COPY:    command(M_COPY); break;
    case MI_BATCH:   command(M_BATCH); break;
    case MI_FORMAT:  command(M_FORMAT); break;
    case MI_STOP:    command(M_STOP); break;
    case MI_EXTRACT: command(M_EXTRACT); break;
    case MI_CONVERT: command(M_CONVERT); break;
    }
}

static int main_exit(WDIALOG *d, int obj)
{
    (void)d;
    if (obj < 0) quit();
    else command(obj);
    return 0;
}

/* menus and buttons for what can be done now, and the disk's layout */
static void show_state(void)
{
    static const unsigned char b[] = { M_READ, M_WRITE, M_COPY, M_BATCH, M_FORMAT, M_EXTRACT, M_CONVERT };
    static const unsigned char m[] = { MI_DETECT, MI_LAYOUT, MI_READ, MI_WRITE, MI_COPY, MI_BATCH, MI_FORMAT,
                                       MI_EXTRACT, MI_CONVERT, MI_FMT, MI_VERIFY, MI_SERIAL, MI_OVER };
    static int known = -1;
    static Geom g;
    unsigned i;
    int busy = job_busy();
    char t[80];
    if (busy != shown_busy) {
        shown_busy = busy;
        for (i = 0; i < sizeof b; i++) set_dim(mainw, b[i], busy);
        set_dim(mainw, M_STOP, !busy);
        set_state(mainw, M_DRIVE, DISABLED, busy);
        set_state(mainw, M_LAYOUT, DISABLED, busy);
        for (i = 0; i < sizeof m; i++) menu_ienable(menu, m[i], !busy);
        menu_ienable(menu, MI_STOP, busy);
    }
    if (known != job.known || memcmp(&g, &job.g, sizeof g)) {
        known = job.known;
        g = job.g;
        if (known) rsf(t, sizeof t, S_IN_DISK, g.tracks, g.spt, g.sides, geom_hd(&g) ? "HD" : "DD");
        else strcpy(t, rs(S_IN_NONE));
        text_obj(mainw, M_INFO, t, 60);
    }
    batch_preview();
    tell_desktop();                     /* a batch: after each disk      */
    progress();
    if (busy) say(job.text);
}

static void if_image(int b, void *ctx)
{
    char *path = ctx;
    if (b == 1) ask_write(path);
    else if (b == 2) extract(path);
}

/* ---- events ------------------------------------------------------------------------- */

static void message(short *msg)
{
    if (rxs_message(port, msg)) return;
    if (msg[0] == MN_SELECTED) {
        menu_command(msg[4]);
        menu_tnormal(menu, msg[3], 1);
        return;
    }
    if (msg[0] == AP_TERM) { if (job_busy()) job_stop(); quitting = 1; return; }
    wd_message(msg);
}

static void key(int ks, int k)
{
    if (wd_key(ks, k)) return;
    if (!(ks & K_CTRL)) return;
    switch ((k & 0xFF) | 0x60) {        /* ^S is 19: 's'                 */
    case 's': menu_command(MI_SAVE); break;
    case 'q': menu_command(MI_QUIT); break;
    case 'd': menu_command(MI_DETECT); break;
    case 'l': menu_command(MI_LAYOUT); break;
    case 'r': menu_command(MI_READ); break;
    case 'w': menu_command(MI_WRITE); break;
    case 'y': menu_command(MI_COPY); break;
    case 'b': menu_command(MI_BATCH); break;
    case 'f': menu_command(MI_FORMAT); break;
    case 'k': menu_command(MI_STOP); break;
    case 'e': menu_command(MI_EXTRACT); break;
    case 't': menu_command(MI_CONVERT); break;
    }
}

/* A step of the job is only done when there was nothing else, and later
 * after a key, a click or a message: moving windows and typing stay quick
 * while a disk turns.  Between steps, other programs run. */
#define GAP     10L                     /* ms between steps              */
#define POLITE  250L                    /* after the user did something  */

static void loop(void)
{
    short msg[8], mx, my, mb, ks, k, clicks, ev;
    long wait = GAP, more;
    while (!quitting) {
        if (rxs_pending(port)) wait = 0;
        ev = evnt_multi(MU_MESAG | MU_KEYBD | MU_BUTTON | MU_TIMER,
                        0x102, 3, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
                        msg, job_busy() ? wait : 1000L, &mx, &my, &mb, &ks, &k, &clicks);
        if (ev & MU_MESAG) message(msg);
        if (ev & MU_BUTTON) wd_button(wind_find(mx, my), mx, my, clicks);
        if (ev & MU_KEYBD) key(ks, k);
        rxs_idle(port);
        wait = ev & (MU_KEYBD | MU_BUTTON) ? POLITE : GAP;
        if (job_busy() && !(ev & (MU_MESAG | MU_KEYBD | MU_BUTTON))) {
            more = job_step();
            if (more > wait) wait = more;
        }
        if (yc_quit) break;
        show_state();
        ask_wait();
    }
}

/* ---- the program ----------------------------------------------------------------------- */

static int aes_draws(int what)          /* 0: 3D objects, 1: round buttons */
{
    short a = 0, b = 0, c = 0, d = 0;
    if (aes_global[0] >= 0x0400 || appl_find("?AGI") >= 0)
        if (appl_getinfo(13, &a, &b, &c, &d)) return what ? (d & 4) != 0 : a != 0;
    return !what && aes_global[0] >= 0x0340;
}

static void work_default(void)          /* the program's, or the first hard disk */
{
    if (cfg.work[0] && sys_exists(cfg.work) == 2) return;
    strcpy(cfg.work, app);
    if (sys_onfloppy(app)) strcpy(cfg.work, sys_exists("C:\\") ? "C:\\" : "");
}

int main(int argc, char **argv)
{
    static short in[11], out[57];
    static char given[PATHMAX];
    short vh, d1, d2, d3, d4;
    int i;

    apid = appl_init();
    if (apid < 0) return 1;
    vh = graf_handle(&d1, &d2, &d3, &d4);
    cell_w = d1;
    cell_h = d2;
    for (i = 0; i < 10; i++) in[i] = 1;
    in[10] = 2;
    v_opnvwk(in, &vh, out);
    if (vh) {
        vq_extnd(vh, 1, out);
        planes = out[4];
        v_clsvwk(vh);
    }
    wind_get_grect(0, WF_WORKXYWH, &desk);
    if (desk.g_w < 600) {
        form_alert(1, "[1][YCopy needs a screen that is|640 dots wide: medium or high|resolution.][ Quit ]");
        appl_exit();
        return 1;
    }
    aes_3d = aes_draws(0);
    aes_xbutton = aes_draws(1);
    find_app();
    cfg_default();
    settings_load();
    work_default();
    if (!(fl_drives() >> cfg.drive & 1)) cfg.drive = 0;

    if (!rsc_open("YCOPY", LANG_EN)) {
        form_alert(1, "[3][YCOPY.RSC is missing. It goes|in the same folder as YCOPY.PRG.][ Quit ]");
        appl_exit();
        return 1;
    }
    wd_alert_tree = T_ALERT;
    wd_popup_tree = T_POPUP;
    colour_setup();
    wd_app_title = " YCopy ";
    /* AES 4: AP_TERM is understood (bit 0), and long names from the file
     * selector are fine (bit 8).  Not before: TOS 1.04 and 2.06 would
     * start a program of that name when YCopy quits. */
    if (aes_global[0] >= 0x0400)
    {
        shel_write(9, 0x0101, 0, 0, 0);
    }
    if (aes_global[1] != 1) menu_register(apid, "  YCopy");
    menu = rs_tree(T_MENU);
    mainw = wd_open_icon(T_MAIN, " YCopy ", 0, main_exit, T_ICONIFY);
    if (!mainw) {
        form_alert(1, "[3][There is no window or memory|left for YCopy.][ Quit ]");
        appl_exit();
        return 1;
    }
    menu_bar(menu, 1);
    graf_mouse(ARROW, 0);
    bar_setup();
    cfg_to_window();
    say(rs(S_ST_READY));

    job_finished = finished;
    yc_changed = cfg_to_window;
    yc_init();
    port = rxs_open("YCOPY", apid, yc_command, 0);      /* YCOPY.1       */
    if (argc > 1 && strlen(argv[1]) < PATHMAX - 14 && img_type(argv[1])) {
        strcpy(given, argv[1]);         /* an image dropped on the icon  */
        alert_ask(2, if_image, given, 0, S_AL_IMAGE, shown(given));
    }

    loop();

    if (job_busy()) job_stop();
    rxs_close(port);
    wd_close_all();
    menu_bar(menu, 0);
    rsrc_free();
    appl_exit();
    return 0;
}
