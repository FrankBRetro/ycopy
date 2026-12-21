# YCOPY - floppy formatter, copier and imager for the Atari (TOS, MiNT, MagiC)
# Copyright (c) 2026 Francis C Bullen. MIT licence (see LICENSE).
#
#   make            build/YCOPY.PRG for any Atari (68000), and YCOPY.RSC
#   make rsc        the resource file again, after changing rsc/ (python3)
#   make test       the tests, on this machine (python3; and STREX's host
#                   build, from make in its folder, for the port)
#
# One version for every machine: the floppy is what takes the time, not the CPU.
# Needs m68k-atari-mint-gcc with mintlib and gemlib. Not with -mshort.

CROSS   ?= m68k-atari-mint-
HOSTCC  ?= cc
STREX   ?= ../STREX
CFLAGS   = -m68000 -Os -fomit-frame-pointer -Wall -Wno-pointer-sign -std=gnu99
CORE     = src/ygeom.c src/yimg.c src/yfat.c src/yjob.c src/ycmd.c src/rxsdk.c
SRCS     = src/ycopy.c src/ysys.c src/wdlg.c $(CORE)
HDRS     = src/ycopy.h src/ycrsc.h src/gemui.h src/job.h src/wdlg.h src/rexxst.h

.PHONY: all rsc test clean

all: build/YCOPY.PRG build/YCOPY.RSC

build/YCOPY.PRG: $(SRCS) $(HDRS)
	@mkdir -p build
	$(CROSS)gcc $(CFLAGS) -o $@ $(SRCS) -lgem
	$(CROSS)strip $@

build/YCOPY.RSC: rsc/ycopy.rsc
	@mkdir -p build
	cp $< $@

rsc:
	python3 rsc/mkrsc.py

build/yhost: tests/yhost.c $(CORE) src/ycopy.h src/rexxst.h
	@mkdir -p build
	$(HOSTCC) -O1 -g -Wall -std=gnu99 -D_GNU_SOURCE -o $@ tests/yhost.c $(CORE)

test: build/yhost
	sh tests/run.sh build/yhost $(STREX)/build

clean:
	rm -rf build
