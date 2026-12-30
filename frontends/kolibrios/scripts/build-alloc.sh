#!/bin/sh
# Compile the memory allocator of Firefox (mozjemalloc) for the native browser.
# Usage: scripts/in sh ../../scripts/build-alloc.sh
# Needs build-engine.sh. The files go to build/native/alloc. LOCKS=1
# keeps the lock prefixes, see build-engine.sh. SUFFIX is added to the names.
set -e
. "$(dirname "$0")/cpu.sh"
cd "$(dirname "$0")/../build/native"
D=src/ff
mkdir -p alloc
OMIT=-Wa,-momit-lock-prefix=yes
[ -z "$LOCKS" ] || OMIT=
sed 's/^#define DIRTY_MAX_DEFAULT .*/#define DIRTY_MAX_DEFAULT (1U << 12)/' \
	$D/memory/build/mozjemalloc.cpp > alloc/mozjemalloc.cpp
cp $D/memory/build/Mutex.cpp alloc/
python3 ../../scripts/fast-mutex.py $D/memory/build/Mutex.h alloc/Mutex.h
for f in mozjemalloc Mutex; do
	g++ -std=gnu++20 -O2 $MARCH -fno-pic -fno-pie \
		-mno-tls-direct-seg-refs -fno-exceptions -fno-rtti -fno-stack-protector \
		-DPTHREAD_MUTEX_ADAPTIVE_NP=PTHREAD_MUTEX_NORMAL \
		-DPTHREAD_ADAPTIVE_MUTEX_INITIALIZER_NP=PTHREAD_MUTEX_INITIALIZER \
		-DMOZ_MEMORY=1 -DMOZ_MEMORY_IMPL -DMOZ_HAS_MOZGLUE -DIMPL_MFBT -DNDEBUG \
		-include obj-js/js/src/js-confdefs.h -Iobj-js/dist/include \
		-I$D/memory/build -I$D/mfbt -w \
		$OMIT -c alloc/$f.cpp -o alloc/$f$SUFFIX.o
done
