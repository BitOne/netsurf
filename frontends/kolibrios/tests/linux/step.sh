#!/bin/sh
# usage: step.sh NAME OLD FOLDERS... : build (LIBS=libcss for the library too), check, keep the binary as out/nsfb-NAME, run the tests and compare
cd "$(dirname "$0")" || exit 1
n=$1 o=$2; shift 2
nice ./b.sh $LIBS > out/b.log 2>&1
if grep -q "BUILD FAILED" out/b.log || grep -q "error:" libcss.log app.log; then
	grep -h "error:" libcss.log app.log | head -20; tail -2 out/b.log; exit 1
fi
sh check.sh 2>&1 | tail -3
cp netsurf/nsfb "out/nsfb-$n"
[ $# -gt 0 ] || exit 0
BIN=./out/nsfb-$n python3 -I wpt.py "$n" ${SHARDS:-3} "$@" 2>&1 | tail -${SHOW:-12}
python3 -I wptcmp.py "out/wpt-$o.txt" "out/wpt-$n.txt" | cut -c1-170
