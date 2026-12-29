#!/bin/sh
# Build, then run the page checks side by side. Usage: check.sh [LIB...]
cd "$(dirname "$0")" || exit 1
./b.sh "$@" || { echo "BUILD FAILED"; exit 1; }
LINES_MAX=60 ./pages.sh 14 acid3/log.html t/basic.html > out/check.pages 2>&1 &
sh acid2.sh > out/check.acid2 2>&1 &
./a3cmp.sh > out/check.a3 2>&1 &
wait
grep -a "SCORE\|^\"Test\|^\"Total\|^ok\|^not\|FAIL" out/check.pages | cut -c1-200
tail -1 out/check.acid2
cat out/check.a3
