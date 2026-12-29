# Usage: dbg.sh NUMBER|URL SCRIPT [MS]
case $1 in [0-9]*) u=$(sed -n ${1}p ../top/list.txt); n=$1;; *) u=$1; n=u;; esac
./in env NSJS="$2" BIN=./out/nsfb-dbg LIMIT=100 NSARGS="--enable_javascript=1" sh shot.sh "$u" out/d$n.png ${3:-18000} 1000 700 </dev/null >/dev/null 2>&1
grep -a -A200 "DBG " out/d$n.png.log | grep -v "WARN netsurf" | cut -c1-${W:-400} | head -${L:-60}
