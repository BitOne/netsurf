# Profile only the measured steps of apps. usage: part.sh BUILD PART APP... (PART: 1 script, 2 update, 3 both; env L lines)
b=$1; p=$2; shift 2
for a in "$@"; do ./in env PROF_PART=$p PROF_OUT=$PWD/out/part.$a.$p BIN=./out/nsfb-$b ROOT=$PWD/acid NSARGS="--enable_javascript=1" LIMIT=50 GDB="env LD_PRELOAD=$PWD/prof/prof.so" sh shot.sh "http://127.0.0.1:8000/sp3p/index.html?startAutomatically=true&iterationCount=${N:-12}&suites=$a" out/part.$a.$p.png ${MS:-22000} 1000 700 </dev/null >/dev/null 2>&1 & done; wait
for a in "$@"; do echo "=== $a part $p"; python3 -I prof/report.py out/part.$a.$p out/nsfb-$b ${L:-24} 2>&1 | cut -c1-110; done
