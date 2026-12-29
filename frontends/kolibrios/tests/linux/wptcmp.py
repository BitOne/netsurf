"""Show the tests whose result changed. usage: wptcmp.py BEFORE AFTER"""
import sys
a, b = ({l.split()[1]: l.split(None, 2) for l in open(f)} for f in sys.argv[1:3])
worse = [t for t in b if t in a and a[t][0] == 'pass' and b[t][0] != 'pass']
better = [t for t in b if t in a and a[t][0] != 'pass' and b[t][0] == 'pass']
print(len(worse), 'worse', len(better), 'better')
for t in worse:
    print('-', b[t][0], t, (b[t][2:] or [''])[0].strip()[:150])
