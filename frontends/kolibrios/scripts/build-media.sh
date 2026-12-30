#!/bin/sh
# Compile the parts of FFmpeg that play H.264 video and AAC sound.
# Usage: scripts/in sh ../../scripts/build-media.sh
# The source is unpacked in build/native/dl/ffmpeg/ffmpeg-8.1.4. The libraries go
# to build/native/media and work for the KolibriOS and for the Linux build.
set -e
. "$(dirname "$0")/cpu.sh"
W=$(cd "$(dirname "$0")/../build/native" && pwd)
S=$W/dl/ffmpeg/ffmpeg-8.1.4
mkdir -p "$W/obj-media" "$W/media"
cd "$W/obj-media"
[ -f config.h ] || "$S/configure" --prefix="$W/media" --disable-all \
	--disable-everything --disable-autodetect --disable-doc \
	--disable-debug --disable-network --disable-runtime-cpudetect \
	--disable-avx --disable-sse3 --disable-ssse3 \
	--enable-avcodec --enable-swresample \
	--enable-decoder=h264 --enable-decoder=aac \
	--enable-static --disable-shared --disable-pic --enable-pthreads \
	--arch=i686 --cpu=$CPU_NAME --enable-x86asm \
	--extra-cflags="$MARCH -fno-pic -fno-pie -fno-stack-protector -mno-tls-direct-seg-refs" \
	--extra-ldflags="-no-pie"
make -j"${JOBS:-4}" > make.log 2>&1 || { tail -20 make.log; exit 1; }
make install > install.log 2>&1
ls -la "$W"/media/lib/*.a
grep -E "HAVE_(SSE2|SSSE3|AVX)(_EXTERNAL)? |CONFIG_(H264|AAC)_DECODER" config.h config_components.h
