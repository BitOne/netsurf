"""Share of samples that contain given functions: phases.py SAMPLES PROGRAM FUNCTION..."""
import sys, io, contextlib
src = open('prof/report.py').read().split("own, all_ =")[0]
sys_argv, sys.argv = sys.argv, ['report.py', sys.argv[1], sys.argv[2]]
exec(src)
rows = [[name(int(x, 16)) for x in l.split()] for l in body.splitlines()]
print(len(rows), end=' ')
for f in sys_argv[3:]: print(f'{f} {sum(f in r for r in rows)}', end='  ')
print()
