#!/bin/sh
# Link NetSurf and SpiderMonkey into one KolibriOS program.
# Usage: scripts/in sh ../../scripts/build-browser.sh OUTPUT_FOLDER
# Needs build-libc.sh, build-sys.sh, build-engine.sh, build-alloc.sh and
# build-fast.sh. PLAIN=1 takes the objects of build/ns instead, which are ready
# sooner after a change but slower.
set -e
. "$(dirname "$0")/cpu.sh"
P=$(cd "$(dirname "$0")/.." && pwd)
W=$P/build/native
N=$P/build/ns
O=$1
mkdir -p "$O"
U=/usr/lib
for l in psl brotlidec brotlicommon; do
	[ -f "$W/lto/$l.o" ] && continue
	mkdir -p "$W/lto"
	gcc -r -nostdlib -flinker-output=nolto-rel -O2 -fno-pic -no-pie \
		-mno-tls-direct-seg-refs -o "$W/lto/$l.o" \
		-Wl,--whole-archive $U/lib$l.a
done
if [ -n "$PLAIN" ]; then
	objects="$(find "$N/netsurf/build/Linux-framebuffer" -name '*.o' \
		! -path '*duktape*' ! -name 'duktape*' ! -name '*dukky*')
		--whole-archive $N/prefix/lib/libnsfb.a --no-whole-archive
		$(ls "$N"/prefix/lib/*.a | grep -v libnsfb.a)"
else
	objects=$P/build/fast/browser.o
fi
g++ -O1 -fno-inline $MARCH -fno-pic -fno-pie -fno-stack-protector -mno-tls-direct-seg-refs \
	-c -o "$W/sys/once.o" "$P/sys/once.cpp"
sh "$P/scripts/link-program.sh" "$O" "$W/sys/once.o" "$W/sys/string.o" \
	"$W/alloc/mozjemalloc.o" "$W/alloc/Mutex.o" $objects \
	"$W/${ENGINE:-obj-js}/js/src/build/libjs_static.a" \
	"$W/${ENGINE:-obj-js}/libmozbase.a" "$W/${ENGINE:-obj-js}/rust/i586-alpine-linux-musl/release/libjsrust.a" \
	"$W/media/lib/libswresample.a" \
	"$W/media/lib/libavcodec.a" "$W/media/lib/libavutil.a" \
	$U/libicui18n.a $U/libicuuc.a $U/libicudata.a \
	$U/libcurl.a $U/libssl.a $U/libcrypto.a $U/libcares.a $U/libnghttp2.a \
	$U/libidn2.a $U/libunistring.a "$W/lto/psl.o" $U/libzstd.a \
	"$W/lto/brotlidec.o" "$W/lto/brotlicommon.o" $U/libbz2.a \
	$U/libfreetype.a $U/libpng16.a $U/libjpeg.a $U/libwebp.a $U/libsharpyuv.a \
	$U/libexpat.a $U/libz.a
ls -la "$O"
