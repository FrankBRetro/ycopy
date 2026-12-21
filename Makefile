# YCOPY - floppy formatter, copier and imager for the Atari (TOS, MiNT, MagiC)
# Copyright (c) 2026 Francis C Bullen. MIT licence (see LICENSE).
#
#   make            build/YCOPY.PRG for any Atari (68000), and YCOPY.RSC
#   make all-cpu    also YCOPY030.PRG, YCOPY040.PRG and YCOPYCF.PRG
#   make rsc        the resource file again, after changing rsc/ (python3)
#   make test       the tests, on this machine (python3; and STREX's host
#                   build, from make in its folder, for the port)
#
# Needs m68k-atari-mint-gcc with mintlib and gemlib. Not with -mshort.

CROSS   ?= m68k-atari-mint-
HOSTCC  ?= cc
STREX   ?= ../STREX
CFLAGS   = -Os -fomit-frame-pointer -Wall -Wno-pointer-sign -std=gnu99
CORE     = src/ygeom.c src/yimg.c src/yfat.c src/yjob.c src/ycmd.c src/rxsdk.c
SRCS     = src/ycopy.c src/ysys.c src/wdlg.c $(CORE)
HDRS     = src/ycopy.h src/ycrsc.h src/gemui.h src/job.h src/wdlg.h src/rexxst.h

.PHONY: all all-cpu rsc test clean

all: build/YCOPY.PRG build/YCOPY.RSC

all-cpu: all build/YCOPY030.PRG build/YCOPY040.PRG build/YCOPYCF.PRG

build/YCOPY.PRG:    CPU = -m68000
build/YCOPY030.PRG: CPU = -m68030 -msoft-float
build/YCOPY040.PRG: CPU = -m68040
build/YCOPYCF.PRG:  CPU = -mcpu=5475

build/%.PRG: $(SRCS) $(HDRS)
	@mkdir -p build
	$(CROSS)gcc $(CPU) $(CFLAGS) -o $@ $(SRCS) -lgem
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
