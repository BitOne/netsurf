"""Split samples: split.py SAMPLES PROGRAM GROUP=NAME,NAME...

A sample goes to the first group that has one of its functions in the stack.
"""
import collections, sys
groups = [(g.split('=')[0], set(g.split('=')[1].split(','))) for g in sys.argv[3:]]
real, sys.argv = sys.argv, [sys.argv[0], sys.argv[1], sys.argv[2], '0']
import contextlib, io, os
sys.path.insert(0, os.path.dirname(os.path.abspath(real[0])))
with contextlib.redirect_stdout(io.StringIO()):
    import report
count, own = collections.Counter(), collections.defaultdict(collections.Counter)
for r in report.rows:
    s = set(r)
    g = next((g for g, n in groups if s & n), 'other')
    count[g] += 1
    own[g][r[0]] += 1
for g, n in count.most_common():
    print(f'{n:6} {100 * n / len(report.rows):5.1f}%  {g:12}', ', '.join(f'{k[:40]} {v}' for k, v in own[g].most_common(7)))
