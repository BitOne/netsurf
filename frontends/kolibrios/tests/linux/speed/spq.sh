i=0
for b in $1; do for s in $2; do
(CPUS=$i ROOT=$PWD/acid OUT=out/spq.$b.$s BIN=./out/nsfb-$b ./jsrun.sh "sp3/index.html?startAutomatically=true&iterationCount=${N:-3}&suites=$s" ${MS:-15000} 1000 > out/spq.$b.$s.txt 2>&1; echo "$b $s $(grep -o 'GEOMEAN.*' out/spq.$b.$s.txt | head -1 | cut -c1-40)") &
i=$((i+1)); [ $((i%4)) = 0 ] && { wait; i=0; }
done; done; wait
