"""Show the deepest boxes that differ: boxdiff.py NAME [NUMBER] [CONTEXT]"""
import sys
n=sys.argv[1]; k=sys.argv[2] if len(sys.argv)>2 else '1'; c=int(sys.argv[3]) if len(sys.argv)>3 else 0
a,b=[open(f'out/bx.{n}.{k}.{x}',errors='replace').read().split('\n') for x in('part','full')]
print(len(a),len(b))
best=sorted((-int(x.split()[0]),i) for i,(x,y) in enumerate(zip(a,b)) if x!=y and x and y)
for _,i in best[:3]:
    for j in range(max(0,i-c),min(len(a),i+c+1)):
        print(' P' if a[j]!=b[j] else '  ',a[j][:200])
        if a[j]!=b[j]: print(' F',b[j][:200])
    print()
