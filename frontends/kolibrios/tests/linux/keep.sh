#!/bin/sh
# Compare partial updates with full ones. The browser needs -DCHECK_BOXES.
cd "$(dirname "$0")" || exit 1
U="sp3/index.html?startAutomatically=true&iterationCount=1&suites="
rm -f out/bx.*.part out/bx.*.full
for s in "$@"; do OUT=out/t.$s BOXES=out/bx.$s WIDE=600 ./jsrun.sh "$U$s" ${MS:-14000} 4000 >out/ck.$s 2>&1 & done; wait
for s in "$@"; do echo "== $s $(grep -c 'BOXES DIFFER' out/ck.$s) $(grep -o 'SCORE [0-9.]*' out/ck.$s)"
for i in $(seq ${N:-3}); do f=out/bx.$s.$i; [ -f $f.part ] && diff $f.part $f.full | grep "^[<>]" | sed 's/inside [^ ]*//' | cut -c1-${W:-150} | head -${L:-4}; done; done
