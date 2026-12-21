/* gemui.h - what wdlg.c needs from the program (YCopy's own, short)
 * Copyright (c) 2026 Francis C Bullen. MIT licence (see LICENSE). */
#ifndef GEMUI_H
#define GEMUI_H

#define __GEMLIB_OLDNAMES 1             /* SELECTED, LASTOB, ...         */
#include <gem.h>
#include <gemx.h>

extern int   cell_w, cell_h;            /* the system font               */
extern GRECT desk;
extern int   aes_3d;                    /* the AES draws 3D objects      */

#endif
