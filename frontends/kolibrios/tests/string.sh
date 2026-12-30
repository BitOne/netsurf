#!/bin/sh
# Test the memory functions. Usage: scripts/in sh ../../tests/string.sh
set -e
P=$(cd "$(dirname "$0")/../.." && pwd)
W=$P/build/native
T=$(mktemp -d)
F="-O2 -march=pentium4 -mtune=generic -mfpmath=sse -msse2 -fno-pic -fno-pie -fno-stack-protector"
cd "$T"
gcc $F -fno-builtin -fno-tree-loop-distribute-patterns -c "$P/sys/string.c" -o new.o
objcopy --prefix-symbols=new_ new.o
gcc $F -w -c "$W/src/musl-kos/src/string/i386/memcpy.s" -o cpy.o
gcc $F -w -c "$W/src/musl-kos/src/string/i386/memset.s" -o set.o
gcc $F -w -c "$W/src/musl-kos/src/string/memcmp.c" -o cmp.o
for f in cpy set cmp; do objcopy --prefix-symbols=old_ $f.o; done
gcc $F -no-pie -o t "$P/tests/string.c" new.o cpy.o set.o cmp.o
./t
