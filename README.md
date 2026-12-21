# YCopy 0.7

Formats and copies floppy disks, and makes and writes `.ST` and `.MSA`
images of them, on Atari ST, STE, TT and Falcon machines running TOS,
MiNT/MultiTOS or MagiC. It has a [STREX](https://github.com/FrankBRetro/STREX)
port, `YCOPY.1`.

Copyright (c) 2026 Francis C Bullen. MIT licence (see `LICENSE`).

Put `YCOPY.PRG` and `YCOPY.RSC` in one folder on the hard disk. The screen
must be 640 dots wide (medium or high resolution, or better).

## Using it

At the top are pop-up menus for the drive and the disk's layout. Under them
are the icons:

| Icon | |
|---|---|
| Read | saves the disk as `.ST` or `.MSA`: the name you type decides |
| Write | writes an image to a disk |
| Copy | reads the disk to a `.ST` image in the working folder, then writes it to as many disks as you like. The image is deleted at the end |
| Batch | saves a pile of disks as numbered images |
| Format | an empty TOS disk that PCs read too; it asks for the layout and a label |
| Extract | the files in an image of a TOS disk, into a folder with the image's name |
| Convert | `.ST` to `.MSA` or back |
| Stop | ends what is going on (also Esc, Undo or Control-K) |

An image dropped on `YCOPY.PRG` can be written to a disk or extracted.

**The layout.** *Auto-detect* believes the boot sector when the last sector
and track it speaks of can be read. For other disks it tries sectors, sides
and tracks. The other choices are used as they are; *Other...* takes any
numbers. *Detect layout* in the Disk menu only looks.

**The Options menu** has ticks for these. *Format as it writes* formats each
track just before it is written. *Verify* reads back what was written. *New
serial no. on copies* gives copies a number of their own, which TOS needs to
tell two disks apart; a boot sector that runs a program is left as it is.
*Replace without asking* is for images that are there already.

**The progress bar** is green while a disk is read and blue while one is
written (dark grey with 4 colours), and the arrow by it points out of the disk or into it. A red part
(hatched in mono) has sectors that couldn't be read after 3 tries. They are
zeros in the image.

**Working folder** (File menu) is where Copy disk keeps its image: at
first, YCopy's own. A disk is never held in memory, so 1 MB machines can
copy 1.44M disks. Write protect your originals. If the original is still in
the drive when YCopy is about to write, it says so and asks again.

### Batch backup

Click the folder to choose where, and give a name of up to 5 characters and the first number: `DISK`
gives `DISK001.ST`, `DISK002.ST`... Put a disk in and press Return, and so on;
Finish ends it. Numbers that are taken are passed over. `YCBATCH.LOG` in the
folder has a line for each disk: its layout, label and errors, and whether
it is the same as the one before.

With *Auto-feed* there is no key to press: YCopy looks at the drive every
few seconds. TOS waits a second or more for an empty drive each time, and
nothing else runs then, so it is off at first.

## Multitasking

No dialog or question stops anything: they are all windows, apart from the
AES's file selector. The disk is worked on a side of a track at a time from
the event loop, and later after a key or a click. Each piece is one XBIOS
call, though, and TOS doesn't let go of the machine during one: about 0.2 s
to read or write, and 0.5 s to format. Under MiNT and MagiC the drive is
locked (`Dlock`) meanwhile, so other programs can't get at a half written disk.

## What it takes from the AES

YCopy uses what the AES has: 3D objects, pop-up menus (`menu_popup`), check
boxes and round buttons of its own (MagiC, XaAES), and an iconify gadget
(AES 4.1, MagiC): the small window goes on working, with the percentage as
its title. With an older AES it draws pop-up menus, check boxes and round
buttons itself, so it looks much the same on TOS 1. The icons are in colour
with 16 colours or more; medium resolution's
4 do with red, green and dot patterns for the shades between.

## Limits

- High density needs a machine with an HD drive and controller: TOS says so
  in its `_FDC` cookie. Reading is tried anyway.
- TOS can format 8 to 10 sectors, and 13 to 20 on HD disks. It can't do 11
  (or 21). Disks like that are read, and written with *Format as it writes*
  off, to a disk that has the layout already.
- Copy protected disks (odd sector sizes or numbers) need a tool that reads
  raw tracks.

## The STREX port

`REXXD.PRG` must be running. Paths are full ones, in quotes if they have
spaces. Commands that use a disk or an image for long are answered when they
are done. **From a script, `FORMAT`, `WRITE` and `COPY` don't ask first.**

| Command | |
|---|---|
| `DRIVE [A\|B]` | the drive to use |
| `GEOMETRY [AUTO\|DD\|HD\|tracks sectors sides]` | the layout; `FORMAT` needs one that isn't `AUTO`, or uses the last one chosen |
| `VERIFY`, `FORMATWRITE`, `NEWSERIAL`, `OVERWRITE` `[ON\|OFF]` | the Options menu's settings |
| `WORKDIR [folder]` | for `COPY` |
| `DETECT` | `RESULT`: `80 9 2 DD TOS` (tracks sectors sides density, `TOS` or `OTHER`) |
| `FORMAT [label]` | |
| `READ file` | the disk to an image; `RESULT` is its path |
| `WRITE file` | an image to the disk |
| `COPY [from [to]]` | `COPY A B`, or one drive: then it waits for the other disk |
| `BATCH folder [name] [ST\|MSA]`, `NUMBER [n]` | sets up a batch. `BATCH` alone: the next image's path |
| `NEXT` | reads the disk that is in as the batch's next image |
| `DIR folder` | the `.ST` and `.MSA` images in a folder, a line each |
| `MOUNT file` | opens an image. `RESULT` as `INFO` |
| `INFO` | `ST 80 9 2 DD TOS LABEL` (or `MSA`, `HD`, `OTHER`) |
| `LIST` | the mounted image's files: path and size, a line each. Folders end in `\` |
| `EXTRACT folder` | the mounted image's files. `RESULT`: files, folders, left out |
| `EXTRACT file folder` | the same without `MOUNT` |
| `UNMOUNT` | |
| `CONVERT from to` | |
| `STATUS` | `IDLE`, or `READ 45`, `COPY 100 WAITING DEST`... |
| `CONTINUE`, `STOP` | the disk has been changed; end the job |
| `TEXT`, `BADSECTORS` | the status line; how many couldn't be read |
| `LASTRESULT`, `ERROR` | the last job's result, also after `RC` 5; why the last command failed |
| `VERSION`, `QUIT` | |

`RC` is 0; 5 for done but with bad sectors or files left out, or not
possible now (busy); 10 failed; 20 not a command. `MOUNT` opens an image
inside YCopy: it doesn't make a drive letter.

### Scripts

`strex/YCEXTR.REX` goes through a folder of images. It mounts each one and,
when it is a TOS disk, extracts it into a folder with its name:

```
RX YCEXTR C:\IMAGES D:\WORK
```

`strex/YCBATCH.REX` saves disks one after another, as a start for scripts that
do something with each.

## Building

```
make            # build/YCOPY.PRG (68000, for every machine) and YCOPY.RSC
make all-cpu    # also YCOPY030.PRG, YCOPY040.PRG and YCOPYCF.PRG
make rsc        # the resource file, after changing rsc/
make test       # tests on this machine; the port's use ../STREX/build
```

It needs `m68k-atari-mint-gcc`, mintlib and GEMlib; the resource file and
the tests need python3.

| File | |
|---|---|
| `src/ycopy.c` | the program: windows, menus, event loop |
| `src/yjob.c` | the jobs, in steps |
| `src/ysys.c` | XBIOS and GEMDOS |
| `src/yimg.c`, `yfat.c`, `ygeom.c` | images; the files in them; layouts and boot sectors |
| `src/ycmd.c` | the port's commands |
| `src/wdlg.c` | dialogs in windows, from FArchive |
| `src/rxsdk.c`, `rexxst.h` | STREX's SDK, copied from STREX |
| `rsc/mkrsc.py`, `rsc/lang/en.txt` | make `ycopy.rsc` and `src/ycrsc.h`; a translation is another `lang` file |
| `tests/` | the engine and the port with made-up disks, off the Atari |
