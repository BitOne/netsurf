#!/bin/sh
# Build the system part of the C library, build/native/sys/kos.o, and the memory
# functions, build/native/sys/string.o.
# With SERIAL=1 the log goes to the first serial port instead of the board.
# Usage: scripts/in sh ../../scripts/build-sys.sh
set -e
. "$(dirname "$0")/cpu.sh"
P=$(cd "$(dirname "$0")/.." && pwd)
O=$P/build/native/sys
mkdir -p "$O"
FLAGS="-O2 -g0 -std=gnu11 -ffreestanding -fno-pic -fno-pie -mgeneral-regs-only
	-fno-stack-protector -fno-builtin -fno-strict-aliasing -fcf-protection=none
	-fno-asynchronous-unwind-tables -fno-omit-frame-pointer -Wall
	-Wno-unused-parameter -DNATIVE ${SERIAL:+-DSERIAL}"
for f in util zone memory thread fs random store io sound net main; do
	gcc $FLAGS -c -o "$O/$f.o" "$P/sys/$f.c" &
done
gcc -c -o "$O/start.o" "$P/sys/start.S"
gcc -O2 $MARCH -mfpmath=sse -msse2 -fno-pic -fno-pie -fno-stack-protector \
	-fno-builtin -fno-tree-loop-distribute-patterns -c -o "$O/string.o" "$P/sys/string.c"
wait
cd "$O"
rm -f kos.o
ld -m elf_i386 -r -o all.o start.o util.o zone.o memory.o thread.o fs.o random.o store.o io.o sound.o net.o main.o
objcopy --keep-global-symbol=kos_start --keep-global-symbol=__kos_syscall \
	--keep-global-symbol=__kos_set_tls all.o kos.o
nm kos.o | grep " U " || true
