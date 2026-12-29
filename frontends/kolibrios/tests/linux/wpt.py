"""Run web platform tests. usage: wpt.py NAME SHARDS FOLDER..."""
import html.parser, json, os, re, subprocess, sys, threading, time
HERE = os.path.dirname(os.path.realpath(__file__))
ROOT = os.path.realpath(HERE + '/../wpt/src')
name, shards = sys.argv[1], int(sys.argv[2])
tests = []


class Links(html.parser.HTMLParser):
    def __init__(self):
        super().__init__()
        self.refs, self.fuzzy = [], ''

    def handle_starttag(self, tag, attrs):
        a = dict(attrs)
        if tag == 'link' and a.get('rel') in ('match', 'mismatch') and a.get('href'):
            self.refs.append((a['rel'], a['href']))
        if tag == 'meta' and a.get('name') == 'fuzzy':
            self.fuzzy = a.get('content') or ''


for folder in sys.argv[3:]:
    single = os.path.isfile(ROOT + '/' + folder)
    for at, dirs, files in [(ROOT + '/' + os.path.dirname(folder), [], [os.path.basename(folder)])] if single else os.walk(ROOT + '/' + folder):
        dirs[:] = sorted(d for d in dirs if d not in ('support', 'reference', 'resources', 'tools'))
        for f in sorted(files):
            if not f.endswith(('.html', '.htm')) or re.search(r'-ref\.|-manual\.|\.sub\.|\.https\.|-notref|crash', f):
                continue
            text = open(at + '/' + f, errors='replace').read()
            url = '/' + os.path.relpath(at + '/' + f, ROOT)
            if 'testdriver.js' in text:
                continue
            if re.search(r'src=[^>]*testharness\.js', text):
                tests.append({'test': url, 'folder': folder})
                continue
            p = Links()
            p.feed(text)
            if not p.refs:
                continue
            rel, href = p.refs[0]
            ref = os.path.normpath(os.path.join(os.path.dirname(url), href)) if href[0] != '/' else href
            m = re.findall(r'(\d+)(?:-(\d+))?', p.fuzzy.split(':')[-1])
            top = [int(b or a) for a, b in m][:2] if len(m) >= 2 else [0, 0]
            tests.append({'test': url, 'ref': ref, 'rel': rel, 'fuzzy': top, 'folder': folder})
result = {}


def shard(k):
    mine = tests[k::shards]
    path = f'/_run/{name}-{k}.json'
    json.dump(mine, open(ROOT + path, 'w'))
    start = 0
    while start < len(mine):
        cmd = [HERE + '/in', 'env', 'BIN=' + os.environ.get('BIN', ''), 'ROOT=' + ROOT, 'GDB=' + os.environ.get('GDB', ''), 'NSFB_MARK=1', 'NSARGS=--enable_javascript=1', 'LIMIT=900', 'sh', 'shot.sh',
               f'http://127.0.0.1:8000/_run/run.html?list={path}&from={start}', f'out/wpt-{name}-{k}.png', '890000', '840', '670']
        log = HERE + f'/out/wpt-{name}-{k}.png.log'
        if os.path.exists(log):
            open(log, 'w').close()
        proc = subprocess.Popen(cmd, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, stdin=subprocess.DEVNULL)
        at, seen, quiet, ended = start - 1, 0, time.time(), False
        while True:
            over = proc.poll() is not None
            data = open(log, errors='replace').read() if os.path.exists(log) else ''
            for line in data[seen:data.rfind('\n') + 1].splitlines():
                if (m := re.search(r'js: log: AT (\d+)', line)):
                    at, quiet = int(m[1]), time.time()
                elif (m := re.match(r'CMP (\d+) (\d+) (\d+)', line)):
                    t = mine[int(m[1])]
                    same = int(m[2]) == 0 or (int(m[3]) <= t['fuzzy'][0] and int(m[2]) <= t['fuzzy'][1])
                    ok = same == (t['rel'] == 'match')
                    result[t['test']] = ('pass' if ok else 'fail', f'{m[2]} pixels, {m[3]}')
                elif (m := re.search(r'js: log: HAR (\d+) (\S+) ?(\d*) ?(.*)', line)):
                    t = mine[int(m[1])]
                    result[t['test']] = ('timeout', '') if m[2] == 'timeout' else ('pass' if m[2] == m[3] != '0' else 'fail', f'{m[2]}/{m[3]} {m[4]}')
                elif 'js: log: END' in line:
                    ended = True
            seen = data.rfind('\n') + 1
            if over or ended or time.time() - quiet > float(os.environ.get('QUIET', 40)):
                break
            time.sleep(0.2)
        if not ended and not over or ended:
            pid = subprocess.run(['docker', 'ps', '-q', '--no-trunc'], capture_output=True, text=True).stdout.split()
            for c in pid:
                if f'list={path}' in subprocess.run(['docker', 'inspect', '-f', '{{.Args}}', c], capture_output=True, text=True).stdout:
                    subprocess.run(['docker', 'kill', c], capture_output=True)
            proc.wait()
        if ended:
            break
        if 0 <= at < len(mine):
            result[mine[at]['test']] = ('crash' if over else 'hang', '')
            if over:
                open(HERE + f'/out/crash-{name}-{k}-{at}.log', 'w').write(mine[at]['test'] + '\n' + open(log, errors='replace').read()[-60000:])
        start = max(at, start) + 1


threads = [threading.Thread(target=shard, args=(k,)) for k in range(shards)]
[t.start() for t in threads]
[t.join() for t in threads]
with open(HERE + f'/out/wpt-{name}.txt', 'w') as out:
    for t in tests:
        r = result.get(t['test'], ('missing', ''))
        print(r[0], t['test'], r[1], file=out)
for folder in sys.argv[3:]:
    for kind in ('ref', None):
        rows = [result.get(t['test'], ('missing',))[0] for t in tests if t['folder'] == folder and ('ref' in t) == bool(kind)]
        if rows:
            print(f"{folder:28} {'pictures' if kind else 'scripted':9} {rows.count('pass'):4} of {len(rows):4}  " + ' '.join(f'{k} {rows.count(k)}' for k in sorted(set(rows) - {'pass', 'fail'})))
