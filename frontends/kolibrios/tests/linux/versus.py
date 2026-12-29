"""Compare our results with the public ones of Firefox and Chrome. usage: versus.py out/wpt-NAME.txt... [-l FOLDER]"""
import json, os, sys
HERE = os.path.dirname(os.path.realpath(__file__))
other = {b: json.load(open(f'{HERE}/../wpt/fyi/{b}.json')) for b in ('firefox', 'chrome')}


def good(b, test):
    """Whether a browser passes all parts of a test, None if it was not run."""
    r = other[b].get(test)
    if r is None:
        return None
    status, (ok, total) = r['s'], r['c']
    return status in ('P', 'O') and ok == total


names, show = sys.argv[1:], None
if '-l' in names:
    show = names[names.index('-l') + 1]
    names = names[:names.index('-l')]
mine = {}
for n in names:
    for line in open(n):
        p = line.rstrip('\n').split(' ', 2)
        mine[p[1]] = (p[0], p[2] if len(p) > 2 else '')
rows = {}
for t, (r, why) in mine.items():
    f, c = good('firefox', t), good('chrome', t)
    if f is None and c is None:
        continue
    row = rows.setdefault('/'.join(t.split('/')[1:3]), [0] * 6)
    ok = r == 'pass'
    row[0] += 1
    row[1] += ok
    row[2] += bool(f)
    row[3] += bool(c)
    row[4] += bool(f and c)
    row[5] += bool(f and c and ok)
    if show and show in t and f and c and not ok:
        print(r, t, why[:150])
if not show:
    rows['total'] = [sum(r[i] for r in rows.values()) for i in range(6)]
    print(f"{'folder':28}{'tests':>7}{'ours':>7}{'Firefox':>9}{'Chrome':>8}{'both':>7}{'ours of both':>14}")
    for k, r in rows.items():
        print(f"{k:28}{r[0]:7}{r[1]:7}{r[2]:9}{r[3]:8}{r[4]:7}{r[5]:9} {100 * r[5] // max(r[4], 1):3}%")
