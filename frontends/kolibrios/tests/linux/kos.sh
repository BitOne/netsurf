#!/bin/sh
# Run the benchmarks on KolibriOS. Usage: kos.sh NAME BR [PAGE] [SECONDS]
# Prints the median time of each part.
cd "$(dirname "$0")/../.." || exit 1
D=build/native/run/$1; mkdir -p $D; rm -f $D/log
BR=$2 MEMORY=${MEMORY:-2048} sh scripts/page.sh $1 "http://10.0.2.2:8000/${3:-sp15.html}" ${4:-150} "${PATTERN:-SCORE}" > $D/out.txt 2>&1
grep -c . $D/log
