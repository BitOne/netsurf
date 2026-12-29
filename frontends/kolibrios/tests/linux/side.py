"""Make one sheet with tests and their references. usage: side.py OUT.png W H TEST..."""
import html.parser, os, re, subprocess, sys
from concurrent.futures import ThreadPoolExecutor
HERE = os.path.dirname(os.path.realpath(__file__))
ROOT = os.path.realpath(HERE + '/../wpt/src')
out, w, h = sys.argv[1], sys.argv[2], sys.argv[3]


def shot(job):
    url, name = job
    env = ['env', 'BIN=./netsurf/nsfb', 'ROOT=' + ROOT, 'NSARGS=--enable_javascript=1', 'LIMIT=60']
    subprocess.run([HERE + '/in'] + env + ['sh', 'shot.sh', 'http://127.0.0.1:8000' + url, name, '2500', w, h], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, cwd=HERE)


jobs = []
for i, t in enumerate(sys.argv[4:]):
    text = open(ROOT + t, errors='replace').read()
    ref = re.search(r'<link[^>]*rel=["\']?match["\']?[^>]*>', text)
    if ref is None:
        print("no reference:", t)
        continue
    href = re.search(r'href=["\']?([^"\' >]+)', ref.group(0)).group(1)
    href = href if href.startswith('/') else os.path.normpath(os.path.dirname(t) + '/' + href)
    jobs += [(t, 'out/side-%d-a.png' % i), (href, 'out/side-%d-b.png' % i)]
with ThreadPoolExecutor(5) as pool:
    list(pool.map(shot, jobs))
subprocess.run(['montage'] + [j[1] for j in jobs] + ['-tile', '4x', '-geometry', '+4+4', '-background', '#f0f', out], cwd=HERE)
