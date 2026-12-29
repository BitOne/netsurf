#!/bin/sh
# Profile a page. usage: prof/run.sh NAME PATH MS [LINES]
cd "$(dirname "$0")/.." || exit 1
./in env BIN="$BIN" PROF_OUT=$PWD/out/$1.prof NSARGS="--enable_javascript=1" LIMIT=60 GDB="env LD_PRELOAD=$PWD/prof/prof.so" sh shot.sh "http://127.0.0.1:8000/$2" out/$1.png $3 > out/$1.exit 2>&1
echo "=== $1"; grep -h "log: S\|log: R" out/$1.png.log | cut -c1-200
python3 -I prof/report.py out/$1.prof "${BIN:-netsurf/nsfb}" ${4:-22}
