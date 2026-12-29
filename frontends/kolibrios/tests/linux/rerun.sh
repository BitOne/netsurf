#!/bin/sh
# usage: rerun.sh OLD NEW BIN : run what got worse from out/wpt-OLD.txt to out/wpt-NEW.txt again, alone, and print what still fails
cd "$(dirname "$0")" || exit 1
L=$(python3 -I wptcmp.py "out/wpt-$1.txt" "out/wpt-$2.txt" | grep '^-' | cut -d' ' -f3 | sort -u | sed 's,^/,,')
[ -n "$L" ] || exit 0
BIN=$3 python3 -I wpt.py "$2-again" ${SHARDS:-2} $L > /dev/null
grep -v '^pass' "out/wpt-$2-again.txt" | cut -c1-200
