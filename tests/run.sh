#!/bin/sh
# Copyright (c) 2026 Francis C Bullen. MIT licence (see LICENSE).
# YCopy's tests: the engine, then the port and YCEXTR.REX with STREX's own
# RX and REXXD.
#   sh tests/run.sh build/yhost ../STREX/build
H=$(cd "$(dirname "$1")" && pwd)/$(basename "$1")
T=$(cd "$(dirname "$0")" && pwd)
W=$(mktemp -d /tmp/ycopy.XXXXXX)
RD=; YH=
trap 'kill $RD $YH 2>/dev/null; rm -rf "$W"' EXIT
mkdir "$W/unit" "$W/fuzz"
"$H" unit "$W/unit" || { echo "FAIL: engine"; exit 1; }
python3 "$T/mkimg.py" "$W" || exit 1
"$H" fuzz "$W/fuzz" "$W/img/GAMES 1.ST" || { echo "FAIL: fuzz"; exit 1; }
if [ ! -x "$2/rx" ] || [ ! -x "$2/rexxd" ]; then
    echo "port: not tested, no $2/rx and rexxd (make in STREX)"; exit 0
fi
B=$(cd "$2" && pwd)
STREX_DIR=$W/s; export STREX_DIR
mkdir "$W/s" "$W/p"
cd "$W" || exit 1
"$B/rexxd" & RD=$!
n=0; while [ ! -S "$W/s/REXXD" ] && [ $n -lt 50 ]; do sleep 0.1; n=$((n+1)); done
"$H" port "$W/img/GAMES 1.ST" > "$W/name" & YH=$!
n=0; while [ ! -s "$W/name" ] && [ $n -lt 50 ]; do sleep 0.1; n=$((n+1)); done
"$B/rx" "$T/../strex/YCEXTR.REX" "$W/img" "$W/work" > "$W/out" 2>&1 < /dev/null
cat "$W/out"
diff -r "$W/want" "$W/work" && echo "YCEXTR: passed" || { echo "FAIL: YCEXTR"; exit 1; }
printf '\n\nQ\n' | "$B/rx" "$T/../strex/YCBATCH.REX" "$W/p" pile msa > "$W/out" 2>&1
[ -s "$W/p/PILE001.MSA" ] && [ -s "$W/p/PILE002.MSA" ] && [ ! -e "$W/p/PILE003.MSA" ] && echo "YCBATCH: passed" ||
    { cat "$W/out"; echo "FAIL: YCBATCH"; exit 1; }
"$B/rx" "$T/port.rex" "$W/p" > "$W/out" 2>&1 < /dev/null
if diff "$T/port.exp" "$W/out"; then echo "port: passed"; else echo "FAIL: port"; exit 1; fi
