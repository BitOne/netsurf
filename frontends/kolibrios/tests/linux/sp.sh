#!/bin/sh
# Run apps of Speedometer one per container, four at a time. usage: sp.sh ITERATIONS MS APP...
cd "$(dirname "$0")" || exit 1
n=$1 ms=$2; shift 2
mkdir -p out/sp
one() {
	./in env NSARGS="--enable_javascript=1" LIMIT=60 sh shot.sh "http://127.0.0.1:8000/sp3/index.html?startAutomatically=true&iterationCount=$1&suites=$3" out/sp/$3.png $2 > out/sp/$3.exit 2>&1
	echo "== $3 $(grep -h "log: SUITE" out/sp/$3.png.log | tail -1 | cut -c1-200) $(tail -1 out/sp/$3.exit)"
	grep "js: " out/sp/$3.png.log | grep -v "log: S" | cut -c1-220 | sort | uniq -c | head -4
}
i=0
for a in "$@"; do
	one $n $ms "$a" > out/sp/$a.txt &
	i=$((i+1)); [ $((i % 4)) = 0 ] && wait
done
wait
for a in "$@"; do cat out/sp/$a.txt; done
