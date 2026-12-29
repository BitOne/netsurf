"""Compare SUITE lines of two logs: spcmp.py NATIVE FIREFOX"""
import sys, re, statistics as st, math
def load(f):
    d = {}
    for n, t in re.findall(rb'SUITE (\S+) ([\d.]+)', open(f, 'rb').read()):
        d.setdefault(n.decode(), []).append(float(t))
    return {k: st.median(v) for k, v in d.items()}, {k: len(v) for k, v in d.items()}
(a, na), (b, nb) = load(sys.argv[1]), load(sys.argv[2])
for k in a:
    if k in b: print(f'{k:46}{a[k]:8.0f}{b[k]:8.0f}{a[k] / b[k]:6.2f}  {na[k]} {nb[k]}')
g = lambda d: math.exp(sum(math.log(d[k]) for k in a if k in b) / sum(k in b for k in a))
print(f'geomean {g(a):.1f} {g(b):.1f}  score {1000 / g(a):.1f} {1000 / g(b):.1f}')
