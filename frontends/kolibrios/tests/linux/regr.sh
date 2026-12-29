#!/bin/sh
# usage: regr.sh NAME BIN : run all CSS folders in parts, results in out/wpt-NAME-N.txt
cd "$(dirname "$0")" || exit 1
export BIN=$2
python3 -I - "$1" <<'P' > out/dbg/parts.txt
import collections
n = collections.Counter(l.split(' ')[1].split('/')[2] for l in open('out/dbg/base.txt'))
parts = []
for f, c in n.most_common():
    p = next((p for p in parts if p[0] + c <= 2600), None)
    if p is None:
        parts.append([0]); p = parts[-1]
    p[0] += c; p.append('css/' + f)
for p in parts: print(*p[1:])
P
i=0
while read -r folders; do
	i=$((i + 1))
	python3 -I wpt.py "$1-$i" "${SHARDS:-4}" $folders < /dev/null > "out/dbg/$1-$i.log" 2>&1
done < out/dbg/parts.txt
cat out/wpt-$1-[0-9]*.txt > "out/wpt-$1.txt"
python3 -I wptcmp.py out/wpt-now.txt "out/wpt-$1.txt" > "out/dbg/$1.cmp"
