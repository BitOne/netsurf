"""Show the hot instructions of a function: lines.py SAMPLES PROGRAM FUNCTION (program at a fixed address)"""
import collections, subprocess, sys
body = open(sys.argv[1]).read().partition('--\n')[2]
syms = [l.split() for l in subprocess.run(['nm', '-nS', '--defined-only', sys.argv[2]], capture_output=True, text=True).stdout.splitlines()]
a, n = next((int(s[0], 16), int(s[1], 16)) for s in syms if len(s) == 4 and s[3] == sys.argv[3])
hits = collections.Counter(int(l.split()[0], 16) for l in body.splitlines() if l)
code = subprocess.run(['objdump', '-d', '--no-show-raw-insn', f'--start-address={a}', f'--stop-address={a + n}', sys.argv[2]], capture_output=True, text=True).stdout
for l in code.splitlines():
    p = l.split(':', 1)
    try:
        print(f'{hits.get(int(p[0], 16), 0) or "":>5} {l}')
    except ValueError:
        pass
