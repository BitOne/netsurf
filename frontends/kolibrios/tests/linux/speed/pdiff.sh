A=$1; B=$2; shift 2
i=0
for s; do for b in $A $B; do (rm -f out/sp.$b.$s.prof; CPUS=$i ./in env PROF_OUT=$PWD/out/sp.$b.$s.prof BIN=./out/nsfb-$b ROOT=$PWD/acid NSARGS="--enable_javascript=1" LIMIT=60 GDB="env LD_PRELOAD=$PWD/prof/prof.so" sh shot.sh "http://127.0.0.1:8000/sp3/index.html?startAutomatically=true&iterationCount=6&suites=$s" out/sp.$b.$s.png 13000 1000 700 </dev/null >/dev/null 2>&1; python3 -I prof/report.py out/sp.$b.$s.prof out/nsfb-$b 400 > out/sp.$b.$s.rep 2>&1; echo $s $b $(grep -a -o "GEOMEAN.*" out/sp.$b.$s.png.log | head -1)) & i=$((i+1)); [ $((i%4)) = 0 ] && { wait; i=0; }; done; done; wait
for s; do python3 - $s $A $B <<'P'
import sys
s,A,B=sys.argv[1:]
def rd(b):
    d={}
    for l in open(f'out/sp.{b}.{s}.rep').read().splitlines()[1:]:
        p=l.split('|')[0].split(None,1); d[p[1].strip()]=int(p[0])
    return d
a,w=rd(A),rd(B)
print(s,sum(a.values()),sum(w.values()))
for k in sorted(w,key=lambda k:a.get(k,0)-w[k])[:18]: print(f"{a.get(k,0):5}{w[k]:5} {k}")
P
done
