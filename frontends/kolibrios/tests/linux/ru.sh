#!/bin/sh
# List the rules of an element of a live site. usage: ru.sh NUMBER SELECTOR FILTER PARENTS
S=$(python3 - "$2" "$3" "$4" <<'P'
import sys
t=open('out/dbg/rules.js').read()
sel,filt,up=sys.argv[1:4]
print(t.replace('SEL',sel.replace('"','\\"')).replace('FILTER',filt).replace('UP',up))
P
)
sh dbg.sh "$1" "$S" 20000
