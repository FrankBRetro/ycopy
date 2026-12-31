/*
 * wdlg.c - the resource file, and dialogs and alerts in windows of their
 * own, shared by FView, FConv, FArchive and YCopy (this copy: from FArchive).
 * Copyright (c) 2026 Francis C Bullen. MIT licence (see LICENSE).
 *
 * Nothing here waits for the user: a dialog or an alert is a window like
 * any other, the event loop hands its events here (wd_message,
 * wd_button, wd_key) and the answer comes back through a callback.
 * So pictures keep loading, printing goes on and windows can be moved
 * while a question is open - the programs' own multitasking keeps going.
 * Only when the AES has no window left does an alert fall back to
 * form_alert.
 *
 * Editable fields use objc_edit, and only while the dialog is the top
 * window (the cursor is drawn by XOR, which must not land on a window
 * that covers the field).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <osbind.h>
#include "gemui.h"
#include "wdlg.h"
#include "job.h"

#ifndef CHECKED
#define CHECKED 0x0004
#endif
#ifndef WHITEBAK
#define WHITEBAK 0x0040
#endif
#ifndef FL3DBAK
#define FL3DIND 0x0200
#define FL3DBAK 0x0400
#endif
#define FL3DACT 0x0600

/* the ALERT tree of both resource files (rsc/mkrsc.py alert_tree) */
enum { A_ROOT = 0, A_PANEL, A_NOTE, A_QUEST, A_STOP, A_L1, A_B1 = A_L1 + 5, A_NOBJ = A_B1 + 3 };

/* ------------------------------------------------------ resource file */

static int rsc_loaded;

/* NAME.RSC, or name.rsc on a file system that minds the case */
static int try_load(const char *dir, const char *base, const char *suffix)
{
    char path[300], *p;
    sprintf(path, "%s%s%s.RSC", dir, base, suffix);
    if (Fattrib(path, 0, 0) < 0) {
        for (p = path + strlen(dir); *p; p++)
            if (*p >= 'A' && *p <= 'Z')
                *p += 'a' - 'A';
        if (Fattrib(path, 0, 0) < 0)
            return 0;
    }
    return rsrc_load(path) != 0;
}

int rsc_open(const char *base, int lang)
{
    static const char *suffix[LANG_N] = { "", "DE", "FR", "IT", "ES", "CZ" };
    char dir[256], path[300];
    job_app_dir(dir);
    if (lang > 0 && lang < LANG_N && try_load(dir, base, suffix[lang])) {
        rsc_loaded = 1;
        return 1;
    }
    if (try_load(dir, base, "")) {
        rsc_loaded = 1;
        return 1;
    }
    /* the AES's own search (current folder, PATH) as a last resort */
    sprintf(path, "%s.RSC", base);
    if (rsrc_load(path)) {
        rsc_loaded = 1;
        return 1;
    }
    return 0;
}

OBJECT *rs_tree(int tree)
{
    OBJECT *t = 0;
    rsrc_gaddr(R_TREE, tree, &t);
    return t;
}

const char *rs(int id)
{
    char **pp = 0;
    if (!rsc_loaded || !rsrc_gaddr(R_FRSTR, id, &pp) || !pp || !*pp)
        return "";
    return *pp;
}

int rsf(char *buf, int size, int id, ...)
{
    va_list ap;
    int n;
    va_start(ap, id);
    n = vsnprintf(buf, size, rs(id), ap);
    va_end(ap);
    return n;
}

/* the object's parent: the sibling chain ends at it */
static int obj_parent(const OBJECT *t, int obj)
{
    int i = obj;
    while (i > 0) {
        int nx = t[i].ob_next;
        if (nx < 0)
            return 0;
        if (t[nx].ob_tail == i)
            return nx;
        i = nx;
    }
    return 0;
}

/* a button for on and off, or one of a few */
static int is_toggle(const OBJECT *o)
{
    return o->ob_type == G_BUTTON && (o->ob_flags & SELECTABLE) &&
           !(o->ob_flags & (EXIT | TOUCHEXIT | DEFAULT));
}

static int tree_count(const OBJECT *t)
{
    int n = 0;
    while (!(t[n].ob_flags & LASTOB))
        n++;
    return n + 1;
}

/* The trees come from rsrc_load in pixels already. Then, the same way on
 * every AES:
 * - on/off and radio buttons (SELECTABLE, not EXIT) become MagiC-style
 *   check boxes and round radio buttons where the AES draws them
 *   (appl_getinfo 13: MagiC 3 and later, XaAES): MagiC puts the text 3
 *   characters in, so they get a character wider and the rest of the row
 *   moves along by one and a half (mkrsc.py allows for this);
 * - other buttons get a little air above and below;
 * - rows get up to 2 more pixels each on a 16-pixel font, so neighbouring
 *   buttons' borders don't touch, as long as the dialog still fits.    */
static void tree_3d(OBJECT *t, int n);

void tree_finish(OBJECT *t)
{
    int n = tree_count(t), i, k, rows, extra, right = 0;
    rows = cell_h ? t[0].ob_height / cell_h : 1;
    extra = cell_h >= 16 ? 2 : 0;
    while (extra && t[0].ob_height + rows * extra + 48 > desk.g_h)
        extra--;
    for (i = 1; i < n; i++) {
        OBJECT *o = &t[i];
        if (o->ob_type == G_BUTTON && aes_xbutton && (o->ob_flags & SELECTABLE) &&
            !(o->ob_flags & (EXIT | TOUCHEXIT | DEFAULT))) {
            /* WHITEBAK: on a white dialog only; on a 3D one (grey) the
               button takes the dialog's background (FL3DBAK, tree_3d) */
            o->ob_state = (o->ob_state & 0x00FF) | (aes_3d ? 0 : WHITEBAK) | 0xFF00;
            for (k = 1; k < n; k++)
                if (obj_parent(t, k) == obj_parent(t, i) &&
                    t[k].ob_y / cell_h == o->ob_y / cell_h && t[k].ob_x > o->ob_x)
                    t[k].ob_x += cell_w + cell_w / 2;
            o->ob_width += cell_w;
        } else if (o->ob_type == G_BUTTON && o->ob_height > 4) {
            o->ob_y += 2;
            o->ob_height -= 2;
        }
    }
    for (i = 1; i < n; i++) {
        OBJECT *o = &t[i];
        if (obj_parent(t, i) == 0)      /* what is in a box stays as it is */
            o->ob_y += (o->ob_y / cell_h) * extra;
        if (o->ob_x + o->ob_width > right)
            right = o->ob_x + o->ob_width;
    }
    t[0].ob_height += rows * extra;
    if (t[0].ob_width < right + cell_w)
        t[0].ob_width = right + cell_w;
    if (aes_3d)
        tree_3d(t, n);
}

/* TOS 4 (and other AESes that say so in appl_getinfo 13) draw objects in
 * 3D, in their own grey, if asked to:
 * - exit buttons: FL3DACT (they push in);
 * - on/off and radio buttons: FL3DIND (they light up), unless they are
 *   already the AES's own check boxes and round buttons: those FL3DBAK,
 *   on the dialog's background (not WHITEBAK, which is white);
 * - the dialog, its boxes and text: FL3DBAK, on a hollow white fill, which
 *   the AES then draws in its background colour;
 * - fields to type in stay white, as on the TOS 4 desktop.             */
static void tree_3d(OBJECT *t, int n)
{
    int i;
    for (i = 0; i < n; i++) {
        OBJECT *o = &t[i];
        switch (o->ob_type & 0xFF) {
        case G_BUTTON:
            if (o->ob_flags & (EXIT | TOUCHEXIT | DEFAULT))
                o->ob_flags |= FL3DACT;
            else if ((o->ob_flags & SELECTABLE) && (o->ob_state & 0xFF00) != 0xFF00)
                o->ob_flags |= FL3DIND;
            else if (o->ob_flags & SELECTABLE)
                o->ob_flags |= FL3DBAK;      /* the AES's check box / round button */
            break;
        case G_BOX: case G_IBOX: case G_BOXCHAR:
            o->ob_spec.index &= ~0x007FL;    /* hollow, white inside */
            o->ob_flags |= o->ob_flags & (EXIT | TOUCHEXIT) ? FL3DACT : FL3DBAK;
            break;
        case G_TEXT: case G_BOXTEXT:
            if (o->ob_spec.tedinfo)
                o->ob_spec.tedinfo->te_color &= ~0x007F;
            o->ob_flags |= o->ob_flags & (EXIT | TOUCHEXIT) ? FL3DACT : FL3DBAK;
            break;
        case G_STRING:
            o->ob_flags |= FL3DBAK;
            break;
        }
    }
}

/* trees used as dialogs are finished once */
static unsigned char finished[32];

OBJECT *rs_dialog(int tree)
{
    OBJECT *t = rs_tree(tree);
    if (t && tree >= 0 && tree < 32 && !finished[tree]) {
        tree_finish(t);
        finished[tree] = 1;
    }
    return t;
}

void tree_place(OBJECT *t, int handle)
{
    GRECT wk;
    wind_get_grect(handle, WF_WORKXYWH, &wk);
    t[0].ob_x = wk.g_x + 3;
    t[0].ob_y = wk.g_y + 3;
}

static int is_top(int handle)
{
    short top = 0, d;
    wind_get(0, WF_TOP, &top, &d, &d, &d);
    return top == handle;
}

/* --------------------------------------------- non-modal dialog windows */

#define NSBUF 8

struct WDIALOG {
    WDIALOG     *next;
    int       handle;
    OBJECT   *t;
    int       n;
    TEDINFO  *ted;
    int       nted;
    char      sbuf[NSBUF][96];
    int       sobj[NSBUF];
    int       edit;            /* field with the cursor, 0 = none     */
    short     eidx;
    int       cursor;          /* the XOR cursor is on the screen     */
    WD_EXIT fn;
    void     *owner, *ctx;
    char      title[64];
    int       incb, dead;      /* in its callback; closed meanwhile   */
    unsigned char *mark;       /* pictures of check boxes: which are on */
    int      *pict;            /* and their objects                   */
    int       icon, iconic;    /* its tree when iconified; it is now  */
    /* alerts */
    ALERT_FN  afn;
    int       nbut;
};

/* Check boxes and round buttons for AESes without them: pictures, 16 dots
 * high, or 8 for screens with 8-line text (640x200's dots are tall). */
static const unsigned short pic_data[2][4][16] = { {
    { 0x0000, 0x7FFC, 0x4004, 0x4004, 0x4004, 0x4004, 0x4004, 0x4004,
      0x4004, 0x4004, 0x4004, 0x4004, 0x4004, 0x7FFC, 0x0000, 0x0000 },
    { 0x0000, 0x7FFC, 0x4004, 0x5014, 0x5834, 0x4C64, 0x46C4, 0x4384,
      0x4384, 0x46C4, 0x4C64, 0x5834, 0x5014, 0x7FFC, 0x0000, 0x0000 },
    { 0x0000, 0x07C0, 0x1830, 0x2008, 0x2008, 0x4004, 0x4004, 0x4004,
      0x4004, 0x4004, 0x2008, 0x2008, 0x1830, 0x07C0, 0x0000, 0x0000 },
    { 0x0000, 0x07C0, 0x1830, 0x2008, 0x2388, 0x47C4, 0x4FE4, 0x4FE4,
      0x4FE4, 0x47C4, 0x2388, 0x2008, 0x1830, 0x07C0, 0x0000, 0x0000 } }, {
    { 0x7FFC, 0x4004, 0x4004, 0x4004, 0x4004, 0x4004, 0x7FFC, 0x0000 },
    { 0x7FFC, 0x5834, 0x4C64, 0x4384, 0x4C64, 0x5834, 0x7FFC, 0x0000 },
    { 0x0FE0, 0x3018, 0x600C, 0x600C, 0x600C, 0x3018, 0x0FE0, 0x0000 },
    { 0x0FE0, 0x3018, 0x67CC, 0x6FEC, 0x67CC, 0x3018, 0x0FE0, 0x0000 } } };
static BITBLK pic[4];           /* box, ticked box, round, round and on */

static void pic_setup(void)
{
    int i, low = cell_h < 14;
    for (i = 0; i < 4; i++) {
        pic[i].bi_pdata = (void *)pic_data[low][i];
        pic[i].bi_wb = 2;
        pic[i].bi_hl = low ? 8 : 16;
        pic[i].bi_x = pic[i].bi_y = 0;
        pic[i].bi_color = 1;
    }
}

static WDIALOG *dlgs;
static int ndlg;

static WDIALOG *find(int handle)
{
    WDIALOG *d;
    for (d = dlgs; d; d = d->next)
        if (d->handle == handle && !d->dead)
            return d;
    return 0;
}

int wd_find(int handle) { return handle > 0 && find(handle) != 0; }

static void cur_off(WDIALOG *d)
{
    if (d->cursor) {
        objc_edit(d->t, d->edit, 0, &d->eidx, ED_END);
        d->cursor = 0;
    }
}

static void cur_on(WDIALOG *d)
{
    if (d->edit > 0 && !d->cursor) {
        objc_edit(d->t, d->edit, 0, &d->eidx, ED_INIT);
        d->cursor = 1;
    }
}

/* draw the tree through the window's rectangle list, inside area */
static void draw(WDIALOG *d, const GRECT *area)
{
    GRECT r, a, wk;
    int top = is_top(d->handle);
    OBJECT *t = d->iconic ? rs_dialog(d->icon) : d->t, edge;
    if (!t)
        return;
    wind_get_grect(d->handle, WF_WORKXYWH, &wk);
    a = area ? *area : wk;
    edge = t[0];                    /* the window is 3 dots larger on each side: as the dialog, but without its frame */
    edge.ob_next = edge.ob_head = edge.ob_tail = -1;
    edge.ob_type = G_BOX;
    edge.ob_flags |= LASTOB;
    edge.ob_state &= ~(OUTLINED | SHADOWED);
    edge.ob_spec.index &= ~0xff0000L;
    edge.ob_x = wk.g_x;
    edge.ob_y = wk.g_y;
    edge.ob_width = wk.g_w;
    edge.ob_height = wk.g_h;
    if (d->iconic) {                /* the icon in the middle of its window */
        t[0].ob_x = wk.g_x;
        t[0].ob_y = wk.g_y;
        t[0].ob_width = wk.g_w;
        t[0].ob_height = wk.g_h;
        t[1].ob_x = (wk.g_w - t[1].ob_width) / 2;
        t[1].ob_y = (wk.g_h - t[1].ob_height) / 2;
    } else
        tree_place(d->t, d->handle);
    wind_update(BEG_UPDATE);
    graf_mouse(M_OFF, 0);
    if (d->cursor) {
        if (top)
            cur_off(d);
        else {
            d->cursor = 0;          /* can't XOR it away: redraw it all */
            a = wk;
        }
    }
    wind_get_grect(d->handle, WF_FIRSTXYWH, &r);
    while (r.g_w && r.g_h) {
        if (rc_intersect(&a, &r) && rc_intersect(&desk, &r)) {
            if (!d->iconic)
                objc_draw_grect(&edge, 0, 0, &r);
            objc_draw_grect(t, 0, 8, &r);
        }
        wind_get_grect(d->handle, WF_NEXTXYWH, &r);
    }
    if (top && !d->iconic)
        cur_on(d);
    graf_mouse(M_ON, 0);
    wind_update(END_UPDATE);
}

void wd_redraw_obj(WDIALOG *d, int obj)
{
    GRECT r;
    short x, y;
    if (!d || d->handle <= 0 || d->iconic)
        return;
    tree_place(d->t, d->handle);
    objc_offset(d->t, obj, &x, &y);
    r.g_x = x - 3;
    r.g_y = y - 3;
    r.g_w = d->t[obj].ob_width + 6;
    r.g_h = d->t[obj].ob_height + 6;
    draw(d, &r);
}

/* a text object's own buffer: as long as the resource gives it (at
   least 16, even, for the AES) */
static int ted_room(const TEDINFO *te)
{
    int r = te->te_txtlen > 16 ? te->te_txtlen : 16;
    return (r + 1) & ~1;
}

/* the tree copied, no window yet */
static WDIALOG *wd_create(int tree, const char *title, int first_edit, WD_EXIT fn,
                         void *owner, void *ctx)
{
    OBJECT *src = rs_dialog(tree);
    WDIALOG *d;
    int n, i, k, np = 0;
    long tl, pl = 0;
    if (!src)
        return 0;
    n = tree_count(src);
    for (i = 0; i < n && !aes_xbutton; i++)
        if (is_toggle(&src[i])) {
            np++;
            pl += (long)strlen(src[i].ob_spec.free_string) + 4;
        }
    for (i = k = 0, tl = 0; i < n; i++)
        if (src[i].ob_type == G_FTEXT || src[i].ob_type == G_FBOXTEXT ||
            src[i].ob_type == G_TEXT || src[i].ob_type == G_BOXTEXT) {
            k++;
            tl += ted_room(src[i].ob_spec.tedinfo);
        }
    d = calloc(1, sizeof(WDIALOG) + (n + np) * sizeof(OBJECT) + k * sizeof(TEDINFO) +
                  (np ? n * (sizeof(int) + 1L) + sizeof(int) : 0) + tl + pl);
    if (!d)
        return 0;
    d->t = (OBJECT *)(d + 1);
    d->ted = (TEDINFO *)(d->t + n + np);
    memcpy(d->t, src, n * sizeof(OBJECT));
    d->n = n;
    /* own copies of the text objects, so two of a kind can be open */
    {
        char *buf = (char *)(d->ted + k);
        for (i = k = 0; i < n; i++) {
            OBJECT *o = &d->t[i];
            if (o->ob_type == G_FTEXT || o->ob_type == G_FBOXTEXT ||
                o->ob_type == G_TEXT || o->ob_type == G_BOXTEXT) {
                int room = ted_room(src[i].ob_spec.tedinfo);
                d->ted[k] = *src[i].ob_spec.tedinfo;
                strncpy(buf, d->ted[k].te_ptext, room - 1);
                d->ted[k].te_ptext = buf;
                if (!(o->ob_flags & EDITABLE))      /* else as long as its template */
                    d->ted[k].te_txtlen = room;
                o->ob_spec.tedinfo = &d->ted[k];
                buf += room;
                k++;
            }
        }
        d->nted = k;
        if (np) {
            /* a button to switch becomes its text, with a picture in it */
            char *s;
            pic_setup();
            buf += (sizeof(int) - ((long)buf & (sizeof(int) - 1))) & (sizeof(int) - 1);
            d->pict = (int *)buf;
            d->mark = (unsigned char *)(d->pict + n);
            s = (char *)d->mark + n;
            for (i = 0, k = n; i < n; i++) {
                OBJECT *o = &d->t[i], *p = &d->t[k];
                if (!is_toggle(&src[i]))
                    continue;
                strcpy(s, "   ");
                strcat(s, o->ob_spec.free_string);
                o->ob_spec.free_string = s;
                o->ob_type = G_STRING;
                o->ob_flags = (o->ob_flags & ~FL3DACT) | (aes_3d ? FL3DBAK : 0);
                o->ob_width = (short)(strlen(s) * cell_w);
                o->ob_height = cell_h;
                s += strlen(s) + 1;
                d->mark[i] = (o->ob_state & SELECTED) != 0;
                o->ob_state &= ~SELECTED;
                o->ob_head = o->ob_tail = (short)k;
                p->ob_next = (short)i;
                p->ob_head = p->ob_tail = -1;
                p->ob_type = G_IMAGE;
                p->ob_width = 16;
                p->ob_height = pic[0].bi_hl;
                p->ob_spec.index = (long)&pic[(o->ob_flags & RBUTTON ? 2 : 0) + d->mark[i]];
                d->pict[i] = k++;
            }
            d->t[n - 1].ob_flags &= ~LASTOB;
            d->t[k - 1].ob_flags |= LASTOB;
        }
    }
    for (i = 0; i < NSBUF; i++)
        d->sobj[i] = -1;
    d->edit = first_edit;
    d->icon = -1;
    d->fn = fn;
    d->owner = owner;
    d->ctx = ctx;
    snprintf(d->title, sizeof d->title, "%s", title ? title : "");
    d->next = dlgs;
    dlgs = d;
    ndlg++;
    return d;
}

static int iconify_next;       /* wd_open_icon(): the gadget too     */

/* a window the size of the tree, centred (a little lower for each one
   already open); 0 if the AES has none left (d is then freed)        */
static int wd_show(WDIALOG *d)
{
    int gadgets = NAME | MOVER | CLOSER | (iconify_next ? 0x4000 /* SMALLER */ : 0);
    GRECT wk, r;
    wk.g_x = wk.g_y = 0;
    wk.g_w = d->t[0].ob_width + 6;
    wk.g_h = d->t[0].ob_height + 6;
    wind_calc_grect(WC_BORDER, gadgets, &wk, &r);
    r.g_x = desk.g_x + (desk.g_w - r.g_w) / 2 + (ndlg - 1) * cell_w * 2;
    r.g_y = desk.g_y + (desk.g_h - r.g_h) / 3 + (ndlg - 1) * cell_h;
    if (r.g_x + r.g_w > desk.g_x + desk.g_w) r.g_x = desk.g_x + desk.g_w - r.g_w;
    if (r.g_y + r.g_h > desk.g_y + desk.g_h) r.g_y = desk.g_y + desk.g_h - r.g_h;
    if (r.g_x < desk.g_x) r.g_x = desk.g_x;
    if (r.g_y < desk.g_y) r.g_y = desk.g_y;
    d->handle = wind_create_grect(gadgets, &r);
    if (d->handle <= 0) {
        d->handle = 0;
        wd_close(d);
        return 0;
    }
    wind_set_str(d->handle, WF_NAME, d->title);
    wind_open_grect(d->handle, &r);
    return 1;
}

WDIALOG *wd_open(int tree, const char *title, int first_edit, WD_EXIT fn,
                void *owner, void *ctx)
{
    WDIALOG *d = wd_create(tree, title, first_edit, fn, owner, ctx);
    return d && wd_show(d) ? d : 0;
}

/* AES 4.1 and up, or what appl_getinfo says */
static int can_iconify(void)
{
    short a = 0, b = 0, c = 0, e = 0;
    if (aes_global[0] >= 0x0410)
        return 1;
    if (aes_global[0] < 0x0400 && appl_find("?AGI") < 0)
        return 0;
    return appl_getinfo(11, &a, &b, &c, &e) && (a & 0x80);
}

WDIALOG *wd_open_icon(int tree, const char *title, int first_edit, WD_EXIT fn, int icon)
{
    WDIALOG *d;
    iconify_next = can_iconify();
    d = wd_open(tree, title, first_edit, fn, 0, 0);
    if (d && iconify_next)
        d->icon = icon;
    iconify_next = 0;
    return d;
}

int wd_iconic(WDIALOG *d) { return d->iconic; }

void wd_title(WDIALOG *d, const char *title)
{
    if (d->handle <= 0 || !strcmp(d->title, title))
        return;
    snprintf(d->title, sizeof d->title, "%s", title);
    wind_set_str(d->handle, WF_NAME, d->title);
}

/* ------------------------------------------------------ pop-up menus */

int wd_popup_tree = -1;

#define MAXPOP 10

static int has_popup(void)             /* menu_popup()                  */
{
    short a = 0, b = 0, c = 0, e = 0;
    if ((aes_global[0] >= 0x0400 || appl_find("?AGI") >= 0) && appl_getinfo(9, &a, &b, &c, &e))
        return b != 0;
    return aes_global[0] >= 0x0330;
}

static void pop_mark(OBJECT *t, int i, int on)
{
    GRECT r;
    objc_offset(t, i, &r.g_x, &r.g_y);
    r.g_w = t[i].ob_width;
    r.g_h = t[i].ob_height;
    if (on) t[i].ob_state |= SELECTED;
    else t[i].ob_state &= ~SELECTED;
    graf_mouse(M_OFF, 0);
    objc_draw_grect(t, i, 0, &r);
    graf_mouse(M_ON, 0);
}

/* for TOS before 3.3: press, drag and let go, or click and click */
static int pop_own(OBJECT *t)
{
    GRECT r;
    short mx, my, mb, ks;
    int hi = 0, it, held = 1, ticks = 0, sel = 0;
    r.g_x = t[0].ob_x - 1;
    r.g_y = t[0].ob_y - 1;
    r.g_w = t[0].ob_width + 4;
    r.g_h = t[0].ob_height + 4;
    wind_update(BEG_UPDATE);
    wind_update(BEG_MCTRL);
    graf_mouse(M_OFF, 0);
    objc_draw_grect(t, 0, 8, &r);
    graf_mouse(M_ON, 0);
    for (;;) {
        graf_mkstate(&mx, &my, &mb, &ks);
        it = objc_find(t, 0, 8, mx, my);
        if (it <= 0 || (t[it].ob_state & DISABLED))
            it = 0;
        if (it != hi) {
            if (hi) pop_mark(t, hi, 0);
            if (it) pop_mark(t, it, 1);
            if (hi) ticks += 20;                /* it was dragged        */
            hi = it;
        }
        if (held && !(mb & 1)) {
            held = 0;
            if (ticks >= 20) { sel = hi; break; }
        } else if (!held && (mb & 1)) {
            sel = hi;
            while (mb & 1) { evnt_timer(10L); graf_mkstate(&mx, &my, &mb, &ks); }
            break;
        }
        ticks++;
        evnt_timer(20L);
    }
    if (hi) t[hi].ob_state &= ~SELECTED;
    form_dial(FMD_FINISH, 0, 0, 0, 0, r.g_x, r.g_y, r.g_w, r.g_h);
    wind_update(END_MCTRL);
    wind_update(END_UPDATE);
    return sel;
}

int wd_popup(WDIALOG *d, int obj, const char *const *items, int n, int cur, unsigned off)
{
    static char text[MAXPOP][48];
    OBJECT *t = rs_tree(wd_popup_tree);
    short x, y;
    int i, w = d->t[obj].ob_width / cell_w - 1, sel, first = cur >= 0 ? cur : 0;
    if (!t || n > MAXPOP)
        return -1;
    for (i = 0; i < n; i++)
        if ((int)strlen(items[i]) + 3 > w)
            w = (int)strlen(items[i]) + 3;
    if (w > 46)
        w = 46;
    for (i = 0; i < MAXPOP; i++) {
        OBJECT *o = &t[i + 1];
        sprintf(text[i], "  %-*.*s", w - 2, w - 2, i < n ? items[i] : "");
        o->ob_spec.free_string = text[i];
        o->ob_x = 0;
        o->ob_y = i * cell_h;
        o->ob_width = w * cell_w;
        o->ob_height = cell_h;
        o->ob_state = (i == cur ? CHECKED : 0) | (off >> i & 1 ? DISABLED : 0);
        o->ob_next = i + 1 < n ? i + 2 : 0;
        if (i >= n) o->ob_flags |= HIDETREE;
        else o->ob_flags &= ~HIDETREE;
    }
    t[0].ob_tail = n;
    t[0].ob_width = w * cell_w;
    t[0].ob_height = n * cell_h;
    tree_place(d->t, d->handle);
    objc_offset(d->t, obj, &x, &y);
    if (has_popup()) {
        MENU in, out;
        in.mn_tree = t;
        in.mn_menu = 0;
        in.mn_item = first + 1;
        in.mn_scroll = 0;
        in.mn_keystate = 0;
        out = in;
        sel = menu_popup(&in, x, y, &out) ? out.mn_item : 0;
    } else {
        t[0].ob_x = x;
        t[0].ob_y = y - first * cell_h;
        if (t[0].ob_x + t[0].ob_width + 3 > desk.g_x + desk.g_w)
            t[0].ob_x = desk.g_x + desk.g_w - t[0].ob_width - 3;
        if (t[0].ob_y + t[0].ob_height + 3 > desk.g_y + desk.g_h)
            t[0].ob_y = desk.g_y + desk.g_h - t[0].ob_height - 3;
        if (t[0].ob_y <= desk.g_y)
            t[0].ob_y = desk.g_y + 1;
        sel = pop_own(t);
    }
    if (sel < 1 || sel > n || (off >> (sel - 1) & 1))
        return -1;
    return sel - 1;
}

OBJECT *wd_tree(WDIALOG *d) { return d->t; }
void *wd_ctx(WDIALOG *d) { return d->ctx; }

int wd_checked(WDIALOG *d, int obj)
{
    if (d->pict && d->pict[obj])
        return d->mark[obj];
    return (d->t[obj].ob_state & SELECTED) != 0;
}

void wd_check(WDIALOG *d, int obj, int on)
{
    OBJECT *o = &d->t[obj];
    on = on != 0;
    if (wd_checked(d, obj) == on)
        return;
    if (d->pict && d->pict[obj]) {
        d->mark[obj] = (unsigned char)on;
        d->t[d->pict[obj]].ob_spec.index = (long)&pic[(o->ob_flags & RBUTTON ? 2 : 0) + on];
    } else if (on)
        o->ob_state |= SELECTED;
    else
        o->ob_state &= ~SELECTED;
    wd_redraw_obj(d, obj);
}

char *wd_text(WDIALOG *d, int obj)
{
    int i;
    for (i = 0; i < NSBUF; i++)
        if (d->sobj[i] == obj)
            return d->sbuf[i];
    for (i = 0; i < NSBUF; i++)
        if (d->sobj[i] < 0) {
            d->sobj[i] = obj;
            d->sbuf[i][0] = 0;
            d->t[obj].ob_spec.free_string = d->sbuf[i];
            return d->sbuf[i];
        }
    return d->sbuf[NSBUF - 1];
}

void wd_set_field(WDIALOG *d, int obj, const char *s)
{
    TEDINFO *te = d->t[obj].ob_spec.tedinfo;
    int max = te->te_txtlen - 1;
    strncpy(te->te_ptext, s, max);
    te->te_ptext[max] = 0;
}

const char *wd_field(WDIALOG *d, int obj)
{
    return d->t[obj].ob_spec.tedinfo->te_ptext;
}

static void unlink_free(WDIALOG *d)
{
    WDIALOG **pp;
    for (pp = &dlgs; *pp; pp = &(*pp)->next)
        if (*pp == d) {
            *pp = d->next;
            break;
        }
    ndlg--;
    free(d);
}

void wd_close(WDIALOG *d)
{
    if (!d || d->dead)
        return;
    if (d->handle > 0) {
        wind_close(d->handle);
        wind_delete(d->handle);
        d->handle = 0;
    }
    d->dead = 1;
    if (!d->incb)
        unlink_free(d);
}

void wd_forget(void *owner)
{
    WDIALOG *d, *nx;
    if (!owner)
        return;
    for (d = dlgs; d; d = nx) {
        nx = d->next;
        if (d->owner == owner && !d->dead) {
            ALERT_FN fn = d->afn;
            void *ctx = d->ctx;
            d->afn = 0;
            wd_close(d);             /* frees d */
            if (fn)
                fn(0, ctx);          /* 0: dropped, free what it holds */
        }
    }
}

void wd_close_all(void)
{
    WDIALOG *d, *nx;
    for (d = dlgs; d; d = nx) {
        nx = d->next;
        wd_close(d);
    }
}

/* an exit button was chosen */
static void choose(WDIALOG *d, int obj)
{
    int close, push = 1;
    if (d->incb)                   /* still answering (a job polls events) */
        return;
    if (obj > 0 && (d->t[obj].ob_flags & TOUCHEXIT))
        push = 0;                  /* a pop-up opens over it: no blinking */
    if (obj > 0 && push) {
        d->t[obj].ob_state |= SELECTED;
        wd_redraw_obj(d, obj);
    }
    d->incb = 1;
    close = d->fn ? d->fn(d, obj) : 1;
    d->incb = 0;
    if (d->dead) {                 /* closed while answering */
        unlink_free(d);
        return;
    }
    if (close)
        wd_close(d);
    else if (obj > 0 && push) {
        d->t[obj].ob_state &= ~SELECTED;
        wd_redraw_obj(d, obj);
    }
}

static int find_flag(WDIALOG *d, int flag, int not)
{
    int i;
    for (i = 1; i < d->n; i++)
        if ((d->t[i].ob_flags & flag) && !(d->t[i].ob_flags & not) &&
            !(d->t[i].ob_flags & HIDETREE))
            return i;
    return -1;
}

/* the button that cancels: an exit button that isn't the default one,
   the last of them (alerts: the last button)                          */
static int cancel_obj(WDIALOG *d)
{
    int i, c = -1;
    for (i = 1; i < d->n; i++)
        if ((d->t[i].ob_flags & EXIT) && !(d->t[i].ob_flags & (DEFAULT | HIDETREE)))
            c = i;
    return c;
}

int wd_message(const short *msg)
{
    WDIALOG *d;
    if (msg[0] < WM_REDRAW || msg[0] > 40 || !(d = find(msg[3])))
        return 0;
    switch (msg[0]) {
    case WM_REDRAW:
        draw(d, (const GRECT *)&msg[4]);
        break;
    case WM_TOPPED:
        wind_set(d->handle, WF_TOP, 0, 0, 0, 0);
        if (d->edit > 0) {
            tree_place(d->t, d->handle);
            wind_update(BEG_UPDATE);
            cur_on(d);
            wind_update(END_UPDATE);
        }
        break;
    case WM_CLOSED:
        choose(d, -1);
        break;
    case WM_MOVED: {
        GRECT r = *(const GRECT *)&msg[4];
        if (d->cursor && is_top(d->handle)) {
            tree_place(d->t, d->handle);
            wind_update(BEG_UPDATE);
            cur_off(d);
            wind_update(END_UPDATE);
        }
        d->cursor = 0;
        wind_set_grect(d->handle, WF_CURRXYWH, &r);
        tree_place(d->t, d->handle);
        if (is_top(d->handle) && d->edit > 0) {
            wind_update(BEG_UPDATE);
            cur_on(d);
            wind_update(END_UPDATE);
        }
        break;
    }
    case 34: case 36:                            /* WM_(ALL)ICONIFY */
        if (d->icon < 0 || d->iconic)
            break;
        d->iconic = 1;
        wind_set_grect(d->handle, 26 /* WF_ICONIFY */, (const GRECT *)&msg[4]);
        break;
    case 35:                                     /* WM_UNICONIFY */
        if (!d->iconic)
            break;
        d->iconic = 0;
        wind_set_grect(d->handle, 27 /* WF_UNICONIFY */, (const GRECT *)&msg[4]);
        break;
    case 33:                                     /* WM_BOTTOMED */
        if (d->cursor && is_top(d->handle)) {
            tree_place(d->t, d->handle);
            wind_update(BEG_UPDATE);
            cur_off(d);
            wind_update(END_UPDATE);
        }
        wind_set(d->handle, WF_BOTTOM, 0, 0, 0, 0);
        break;
    }
    return 1;
}

int wd_button(int handle, int mx, int my, int clicks)
{
    WDIALOG *d = find(handle);
    OBJECT *o;
    int obj;
    (void)clicks;
    if (!d)
        return 0;
    if (d->incb)                       /* busy with its answer: wait */
        return 1;
    if (!is_top(handle)) {                       /* MagiC: clicks behind */
        wind_set(handle, WF_TOP, 0, 0, 0, 0);
        return 1;
    }
    tree_place(d->t, d->handle);
    if (d->iconic)
        return 1;
    obj = objc_find(d->t, 0, 8, mx, my);
    /* a picture in a button is the button */
    while (obj > 0 && !(d->t[obj].ob_flags & (SELECTABLE | EDITABLE)))
        obj = obj_parent(d->t, obj);
    if (obj <= 0)
        return 1;
    o = &d->t[obj];
    if (o->ob_flags & EDITABLE) {
        wind_update(BEG_UPDATE);
        cur_off(d);
        d->edit = obj;
        cur_on(d);
        wind_update(END_UPDATE);
        return 1;
    }
    if (!(o->ob_flags & SELECTABLE) || (o->ob_state & DISABLED))
        return 1;
    if (o->ob_flags & TOUCHEXIT)
        choose(d, obj);
    else if (o->ob_flags & EXIT) {
        int in;
        wind_update(BEG_UPDATE);
        wind_update(BEG_MCTRL);
        in = graf_watchbox(d->t, obj, SELECTED, 0);
        wind_update(END_MCTRL);
        wind_update(END_UPDATE);
        if (in)
            choose(d, obj);
        else {
            o->ob_state &= ~SELECTED;
            wd_redraw_obj(d, obj);
        }
    } else if (o->ob_flags & RBUTTON) {
        /* radio: the other radio buttons of the same parent go off */
        int i, par = obj_parent(d->t, obj);
        for (i = d->t[par].ob_head; i > 0 && i != par; i = d->t[i].ob_next)
            if (i != obj && (d->t[i].ob_flags & RBUTTON))
                wd_check(d, i, 0);
        wd_check(d, obj, 1);
    } else
        wd_check(d, obj, !wd_checked(d, obj));
    return 1;
}

int wd_key(int ks, int key)
{
    short top = 0, dd;
    WDIALOG *d;
    int scan = (key >> 8) & 0xFF, asc = key & 0xFF, obj;
    wind_get(0, WF_TOP, &top, &dd, &dd, &dd);
    if (!(d = find(top)))
        return 0;
    if (d->incb)
        return 1;
    if (ks & (K_CTRL | K_ALT))
        return 0;                       /* menu shortcuts still work */
    if (asc == 13 || scan == 0x72) {                 /* Return, Enter */
        if ((obj = find_flag(d, DEFAULT, 0)) > 0)
            choose(d, obj);
        return 1;
    }
    if (scan == 0x61 || (asc == 27 && d->edit <= 0)) {   /* Undo, Esc */
        if (d->nbut > 0)                 /* an alert: its last button */
            choose(d, A_B1 + d->nbut - 1);
        else if ((obj = cancel_obj(d)) > 0)
            choose(d, obj);
        return 1;
    }
    if (d->edit > 0) {
        tree_place(d->t, d->handle);
        wind_update(BEG_UPDATE);
        cur_on(d);
        if (asc == 9 || scan == 0x50 || scan == 0x48) {   /* next field */
            int i, n = d->n, back = scan == 0x48 || (ks & 3 && asc == 9), next = d->edit;
            for (i = 1; i < n; i++) {
                next = back ? (next > 1 ? next - 1 : n - 1) : (next < n - 1 ? next + 1 : 1);
                if ((d->t[next].ob_flags & EDITABLE) && !(d->t[next].ob_flags & HIDETREE))
                    break;
            }
            cur_off(d);
            d->edit = next;
            cur_on(d);
        } else
            objc_edit(d->t, d->edit, key, &d->eidx, ED_CHAR);
        wind_update(END_UPDATE);
    }
    return 1;
}

/* ------------------------------------------------------- alert windows */


int  wd_alert_tree = -1;            /* T_ALERT of the program's file */
const char *wd_app_title = "";      /* " FView " etc.                */

/* the window goes first, then the answer is acted on (which may take
   a while: saving, printing)                                         */
static int alert_exit(WDIALOG *d, int obj)
{
    int b = obj < 0 ? d->nbut : obj - A_B1 + 1;
    ALERT_FN fn = d->afn;
    void *ctx = d->ctx;
    d->afn = 0;
    wd_close(d);
    if (fn)
        fn(b, ctx);
    return 1;
}

/* split "[n][a|b][x|y]" */
static int alert_parse(const char *s, int *icon, char lines[5][48], int *nl,
                       char buts[3][24], int *nb)
{
    const char *p;
    int k = 0, n = 0;
    *nl = *nb = 0;
    if (s[0] != '[' || s[2] != ']' || s[3] != '[')
        return 0;
    *icon = s[1] - '0';
    for (p = s + 4; *p && *p != ']'; p++) {
        if (*p == '|') {
            lines[*nl][n] = 0;
            if (++*nl >= 5) return 0;
            n = 0;
        } else if (n < 47)
            lines[*nl][n++] = *p;
    }
    lines[(*nl)++][n] = 0;
    if (*p != ']' || p[1] != '[')
        return 0;
    for (p += 2, n = 0; *p && *p != ']'; p++) {
        if (*p == '|') {
            buts[k][n] = 0;
            if (++k >= 3) return 0;
            n = 0;
        } else if (n < 23)
            buts[k][n++] = *p;
    }
    buts[k][n] = 0;
    *nb = k + 1;
    return 1;
}

static void form_fallback(int def, const char *alert, ALERT_FN fn, void *ctx)
{
    int b = form_alert(def, (char *)alert);
    if (fn)
        fn(b, ctx);
}

void alert_show(int def, const char *alert, ALERT_FN fn, void *ctx, void *owner)
{
    char lines[5][48], buts[3][24];
    int icon = 0, nl, nb, i, maxl = 0, maxb = 0, tx, bw, tot, w, th, by;
    WDIALOG *d = 0;
    OBJECT *t;
    if (wd_alert_tree >= 0 && alert_parse(alert, &icon, lines, &nl, buts, &nb))
        d = wd_create(wd_alert_tree, wd_app_title, 0, alert_exit, owner, ctx);
    if (!d) {
        form_fallback(def, alert, fn, ctx);
        return;
    }
    d->afn = fn;
    d->nbut = nb;
    t = d->t;
    for (i = 0; i < nl; i++)
        if ((int)strlen(lines[i]) > maxl) maxl = (int)strlen(lines[i]);
    for (i = 0; i < nb; i++)
        if ((int)strlen(buts[i]) > maxb) maxb = (int)strlen(buts[i]);
    /* laid out in pixels like the AES's own alerts */
    for (i = A_NOTE; i <= A_STOP; i++)
        t[i].ob_flags |= HIDETREE;
    if (icon >= 1 && icon <= 3) {
        t[A_NOTE + icon - 1].ob_flags &= ~HIDETREE;
        t[A_NOTE + icon - 1].ob_x = 2 * cell_w;
        t[A_NOTE + icon - 1].ob_y = cell_h;
    }
    tx = (icon >= 1 && icon <= 3) ? 4 * cell_w + 32 : 2 * cell_w;
    for (i = 0; i < 5; i++) {
        OBJECT *o = &t[A_L1 + i];
        if (i < nl) {
            strcpy(wd_text(d, A_L1 + i), lines[i]);
            o->ob_x = tx;
            o->ob_y = cell_h + i * cell_h;
            o->ob_width = (int)strlen(lines[i]) * cell_w;
            o->ob_height = cell_h;
        } else
            o->ob_flags |= HIDETREE;
    }
    th = nl * cell_h;
    if (icon >= 1 && icon <= 3 && th < 32)
        th = 32;
    bw = (maxb + 2) * cell_w;
    tot = nb * bw + (nb - 1) * 2 * cell_w;
    w = tx + maxl * cell_w + 2 * cell_w;
    if (w < tot + 4 * cell_w)
        w = tot + 4 * cell_w;
    by = cell_h + th + cell_h;
    for (i = 0; i < 3; i++) {
        OBJECT *o = &t[A_B1 + i];
        if (i < nb) {
            strcpy(wd_text(d, A_B1 + i), buts[i]);
            o->ob_x = (w - tot) / 2 + i * (bw + 2 * cell_w);
            o->ob_y = by;
            o->ob_width = bw;
            o->ob_height = cell_h;
            o->ob_flags = (o->ob_flags & ~(DEFAULT | HIDETREE)) | SELECTABLE | EXIT |
                          (i + 1 == def ? DEFAULT : 0) | (aes_3d ? FL3DACT : 0);
        } else
            o->ob_flags |= HIDETREE;
    }
    t[0].ob_width = w;
    t[0].ob_height = by + cell_h + cell_h;
    if (!(t[A_PANEL].ob_flags & HIDETREE)) {    /* white, on a coloured root */
        t[A_PANEL].ob_x = cell_w;
        t[A_PANEL].ob_y = cell_h / 4 + 2;
        t[A_PANEL].ob_width = w - 2 * cell_w;
        t[A_PANEL].ob_height = t[0].ob_height - 2 * t[A_PANEL].ob_y;
    }
    if (aes_3d && (t[A_PANEL].ob_flags & HIDETREE))
        t[0].ob_flags |= FL3DBAK;
    if (!wd_show(d))                        /* no window: the AES's own */
        form_fallback(def, alert, fn, ctx);
}

void alertf(const char *fmt, ...)
{
    char buf[400];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    alert_show(1, buf, 0, 0, 0);
}

void alert_rs(int id, ...)
{
    char buf[400];
    va_list ap;
    va_start(ap, id);
    vsnprintf(buf, sizeof buf, rs(id), ap);
    va_end(ap);
    alert_show(1, buf, 0, 0, 0);
}

void alert_ask(int def, ALERT_FN fn, void *ctx, void *owner, int id, ...)
{
    char buf[400];
    va_list ap;
    va_start(ap, id);
    vsnprintf(buf, sizeof buf, rs(id), ap);
    va_end(ap);
    alert_show(def, buf, fn, ctx, owner);
}
