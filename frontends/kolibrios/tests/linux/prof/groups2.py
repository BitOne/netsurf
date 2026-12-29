"""Share of the time per part of the browser: groups2.py SAMPLES PROGRAM"""
import collections, glob, io, contextlib, re, subprocess, sys
part = {}
def kind(o):
    b = o.split('/')[-1]
    if 'libcss' in o or b.startswith(('select', 'css', 'internal', 'utils_css')): return 'style'
    if 'libdom' in o or 'libhubbub' in o: return 'DOM'
    if 'spidermonkey' in o: return 'script glue'
    if re.search(r'layout|flex|grid|table|font|linebreak|columns|harfbuzz|text|box_(size|over)', b): return 'layout and text'
    if re.search(r'redraw|path|plot|framebuffer|nsfb|bitmap|shadow|paint', o): return 'drawing'
    if re.search(r'box|animation|interpolate|xml|value|dump', b): return 'boxes, svg, transitions'
    return 'other browser'
objs = glob.glob('netsurf/build/Linux-framebuffer/**/*.o', recursive=True) + [a for a in glob.glob('prefix/lib/*.a')]
for o in objs:
    for l in subprocess.run(['nm', '-AC', '--defined-only', o], capture_output=True, text=True).stdout.splitlines():
        p = l.split(' ', 2)
        if len(p) == 3 and p[1] in 'tT':
            part.setdefault(p[2].split('(')[0][-70:], kind(p[0].rsplit(':', 1)[0]))
src = open('prof/report.py').read().split('own, all_ =')[0]
exec(src)
c = collections.Counter(); mem = collections.Counter(); n = 0
for l in body.splitlines():
    r = [name(int(x, 16)).split('.')[0] if 'js::' not in name(int(x, 16)) else 'js::' for x in l.split()]
    if not r: continue
    n += 1
    f = r[0]
    if re.search(r'arena|alloc|^free$|Mutex|pthread_mutex|RedBlack|memcpy|memset|memcmp|printf|fwrit|fputs|qsort|str(len|cmp|ncmp|cspn|casecmp|ncasecmp)|tolower|sift|lwc_|cycle|locking|lockfile|_init|_fini', f):
        g = next((part[x] for x in r[1:] if x in part and not x.startswith('lwc')), None) or 'other'
        mem[g] += 1
        c[g] += 1
    else:
        c[part.get(f, 'script engine' if 'js' in f.lower() or f == 'script code' else 'other')] += 1
print(n)
for k, v in c.most_common(): print(f'{100*v/n:5.1f}%  {k:26} of which memory and string helpers {100*mem[k]/n:4.1f}%')
