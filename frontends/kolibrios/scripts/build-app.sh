#!/bin/sh
# Build NetSurf. Runs in the kos-netsurf container.
# Usage: build-app.sh SOURCES
set -e
. "$(dirname "$0")/cpu.sh"
cd "$1"
S=$PWD
export PREFIX=$S/prefix NSSHARED=$S/buildsystem CCACHE_DIR=$S/ccache
export PKG_CONFIG_PATH=$PREFIX/lib/pkgconfig PATH=/usr/lib/ccache/bin:$PREFIX/bin:$PATH
F="-m32 $MARCH -O2 -fno-pic -fno-pie $EXTRA_FLAGS"
export CFLAGS="$F -DNETSURF_FASM -Wno-error -I$PREFIX/include/libutf8proc -I$S/../native/media/include" CXXFLAGS="$F" LDFLAGS="-no-pie $EXTRA_LDFLAGS"
M=$S/../native/media/lib
ROWS=$S/../../sys/media_rows.asm
twice=$(grep -hoE '^(async )?(function[*]? |class |const |let )[A-Za-z_$][A-Za-z0-9_$]*' \
	netsurf/content/handlers/javascript/spidermonkey/prelude/*.js | awk '{print $NF}' | sort | uniq -d)
[ -z "$twice" ] || { echo "error: defined twice in the prelude: $twice"; exit 1; }
rm -f "$PREFIX/lib/libmediarows.a"
fasm "$ROWS" media_rows.o > fasm.log || { cat fasm.log; exit 1; }
ar rc "$PREFIX/lib/libmediarows.a" media_rows.o
export MEDIA_LIBS="$PREFIX/lib/libmediarows.a $M/libswresample.a $M/libavcodec.a $M/libavutil.a"
cat > netsurf/Makefile.config <<C
override NETSURF_FB_FONTLIB := freetype
override NETSURF_FB_FONTPATH := /usr/share/fonts/netsurf
override NETSURF_FB_RESPATH := \$\${HOME}/.netsurf/:\$\${NETSURFRES}:/usr/share/netsurf
override NETSURF_USE_LIBICONV_PLUG := YES
override NETSURF_USE_SPIDERMONKEY := YES
override NETSURF_USE_DUKTAPE := NO
override NETSURF_FB_FONT_SANS_SERIF := LiberationSans-Regular.ttf
override NETSURF_FB_FONT_SANS_SERIF_BOLD := LiberationSans-Bold.ttf
override NETSURF_FB_FONT_SANS_SERIF_ITALIC := LiberationSans-Italic.ttf
override NETSURF_FB_FONT_SANS_SERIF_ITALIC_BOLD := LiberationSans-BoldItalic.ttf
override NETSURF_FB_FONT_SERIF := LiberationSerif-Regular.ttf
override NETSURF_FB_FONT_SERIF_BOLD := LiberationSerif-Bold.ttf
override NETSURF_FB_FONT_SERIF_ITALIC := LiberationSerif-Italic.ttf
override NETSURF_FB_FONT_SERIF_ITALIC_BOLD := LiberationSerif-BoldItalic.ttf
override NETSURF_FB_FONT_MONOSPACE := LiberationMono-Regular.ttf
override NETSURF_FB_FONT_MONOSPACE_BOLD := LiberationMono-Bold.ttf
override NETSURF_FB_FONT_CURSIVE := LiberationSans-Italic.ttf
override NETSURF_FB_FONT_FANTASY := LiberationSans-Bold.ttf
C
make -C netsurf TARGET=framebuffer -j"$(nproc)" > app.log 2>&1 || { grep -E 'error|Error|undefined|[*]{3}' -A3 app.log | head -40; exit 1; }
grep -c warning app.log || true
ls -la netsurf/nsfb
