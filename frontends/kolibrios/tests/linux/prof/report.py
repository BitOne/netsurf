"""Show where the samples of prof.so fall. usage: report.py SAMPLES PROGRAM [LINES]"""
import bisect, collections, os, subprocess, sys
head, _, body = open(sys.argv[1]).read().partition('--\n')
base, end = None, 0
libs, tables = [], {}


def table(path, dynamic):
    out = subprocess.run(['nm', '-nC', '--defined-only'] + dynamic + [path], capture_output=True, text=True).stdout
    syms = []
    for l in out.splitlines():
        p = l.split(' ', 2)
        if p[1] in 'tTwWi' and not p[2].startswith('.L'):
            syms.append((int(p[0], 16), p[2].split('(')[0][-70:]))
    return [x[0] for x in syms], [x[1] for x in syms]


first = {}
for l in head.splitlines():
    r, *_, n = l.split()
    a, b = (int(x, 16) for x in r.split('-'))
    if n.split('/')[-1].startswith(('nsfb', 'fast-train')):
        base = a if base is None else base
        end = max(end, b)
    else:
        n = n.split('/')[-1]
        first.setdefault(n, a)
        libs.append((a, b, n))
        if n not in tables:
            tables[n] = table('out/lib/musl.debug', []) if 'musl' in n and os.path.exists('out/lib/musl.debug') else table('out/lib/' + n, ['-D']) if os.path.exists('out/lib/' + n) else ([], [])
keys, names = table(sys.argv[2], [])
PIE = open(sys.argv[2], 'rb').read(18)[16] == 3


def name(x):
    if base <= x < end:
        return names[bisect.bisect(keys, x - (base if PIE else 0)) - 1]
    for a, b, n in libs:
        if a <= x < b:
            k, m = tables[n]
            i = bisect.bisect(k, x - first[n]) - 1
            return n[:8] + ':' + m[i] if i >= 0 else n
    return 'script code'


def show(target):
    c = collections.Counter()
    for r in rows:
        for i, n in enumerate(r):
            if n == target:
                c[' < '.join(r[i + 1:i + 6])] += 1
                break
    print('-- callers of', target)
    for k, v in c.most_common(8):
        print(f'{v:6} {k:.230}')


own, all_ = collections.Counter(), collections.Counter()
rows = [[name(int(x, 16)) for x in l.split()] for l in body.splitlines()]
for r in rows:
    if r:
        own[r[0]] += 1
        for n in set(r):
            all_[n] += 1
n = int(sys.argv[3]) if len(sys.argv) > 3 else 25
print(len(rows), 'samples')
for (a, x), (b, y) in zip(own.most_common(n), all_.most_common(n)):
    print(f'{x:6} {a:52.52} | {y:6} {b:.52}')
for t in sys.argv[4:]:
    show(t)
