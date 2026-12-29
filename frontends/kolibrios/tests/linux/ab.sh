#!/bin/sh
# Time an app with two programs, two runs of each, each run on its own fast core.
# Usage: ab.sh APP PROGRAM1 PROGRAM2
s=$1; shift
c=0
for n in 1 2; do
	for b; do
		CPUS=$c BIN=$b OUT=out/ab.$n.$(basename $b).$s ./jsrun.sh "sp3/index.html?startAutomatically=true&iterationCount=10&suites=$s" ${MS:-9000} 1000 > out/ab.$n.$(basename $b).$s.txt &
		c=$((c + 1))
	done
done
wait
for b; do
	printf '%-44s %-10s' $s $(basename $b)
	for n in 1 2; do grep -o 'GEOMEAN.*' out/ab.$n.$(basename $b).$s.txt | cut -c9-14 | tr '\n' ' '; done
	echo
done
