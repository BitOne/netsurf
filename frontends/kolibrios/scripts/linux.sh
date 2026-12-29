#!/bin/sh
# Link the browser for Linux with our own engine and memory allocator.
# Usage: scripts/in sh ../../scripts/linux.sh PROGRAM
# FAST=1 takes the browser part of build-fast.sh. ENGINE is the folder of the
# engine in build/native. The default is obj-js.lock: an engine that was made
# with LOCKS=1, then renamed. The allocator needs LOCKS=1 SUFFIX=.linux.
# With the counting engine (build-engine.sh with PROFILE=generate), each run of
# the program adds counts to build/native/profile.
set -e
P=$(cd "$(dirname "$0")/.." && pwd)
W=$P/build/native
N=$P/build/ns
J=$W/${ENGINE:-obj-js.lock}
objects=$(find "$N/netsurf/build/Linux-framebuffer" -name '*.o' \
	! -path '*duktape*' ! -name 'duktape*' ! -name '*dukky*')
case $ENGINE in
*gen) extra=-fprofile-generate ;;
*) extra="${ALLOC:-$W/alloc/mozjemalloc.linux.o $W/alloc/Mutex.linux.o}" ;;
esac
libs="-Wl,--whole-archive $N/prefix/lib/libnsfb.a -Wl,--no-whole-archive -Wl,--start-group
	$(ls "$N"/prefix/lib/*.a | grep -v libnsfb.a) -Wl,--end-group"
if [ -n "$FAST" ]; then
	objects=$P/build/fast/browser.o
	libs=
fi
g++ -no-pie -rdynamic -o "$1" "$W/sys/string.o" $objects $extra \
	$libs \
	"$J/js/src/build/libjs_static.a" \
	"$W/media/lib/libswresample.a" \
	"$W/media/lib/libavcodec.a" "$W/media/lib/libavutil.a" \
	"$J/libmozbase.a" "$J/rust/i586-alpine-linux-musl/release/libjsrust.a" \
	-licui18n -licuuc -licudata -lcurl -lssl -lcrypto -lpsl -lfreetype \
	-lpng16 -ljpeg -lwebp -lexpat -lz $EXTRA
