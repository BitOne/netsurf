# Profile the slow cases. usage: profs.sh BUILD NAMES...
b=$1; shift
prof() { ./in env PROF_OUT=$PWD/out/$1.prof BIN=./out/nsfb-$b ROOT=$2 NSARGS="--enable_javascript=1" LIMIT=70 GDB="env LD_PRELOAD=$PWD/prof/prof.so" sh shot.sh "$3" out/$1.png $4 1000 700 </dev/null >/dev/null 2>&1; }
B="http://127.0.0.1:8000"; S="$B/sp3/index.html?startAutomatically=true&iterationCount=6&suites="
for n in ${@:-pw pn pl pc}; do case $n in
pw) prof pw $PWD/../bench/site "$B/wiki/index.html" 14000 ;;
pn) prof pn $PWD/acid "${S}NewsSite-Next" 25000 ;;
pl) prof pl $PWD/acid "${S}TodoMVC-Lit-Complex-DOM,TodoMVC-Svelte-Complex-DOM,TodoMVC-Preact-Complex-DOM,TodoMVC-WebComponents" 25000 ;;
pc) prof pc $PWD/acid "${S}Charts-chartjs,Perf-Dashboard" 25000 ;;
pb) prof pb $PWD/acid "${S}TodoMVC-WebComponents-Complex-DOM" 20000 ;;
pv) prof pv $PWD/acid "${S}TodoMVC-Svelte-Complex-DOM,TodoMVC-Preact-Complex-DOM" 20000 ;;
esac & done; wait
for n in ${@:-pw pn pl pc}; do echo "=== $n"; python3 -I prof/report.py out/$n.prof out/nsfb-$b ${L:-16} 2>&1 | cut -c1-110; done
