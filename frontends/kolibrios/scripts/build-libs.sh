#!/bin/sh
# Build the NetSurf libraries. Runs in the kos-netsurf container.
# Usage: build-libs.sh SOURCES [LIBRARY...]
set -e
cd "$1"; shift
S=$PWD
export PREFIX=$S/prefix NSSHARED=$S/buildsystem CCACHE_DIR=$S/ccache
export PKG_CONFIG_PATH=$PREFIX/lib/pkgconfig PATH=/usr/lib/ccache/bin:$PREFIX/bin:$PATH
F="-m32 -march=pentium-m -O2 -fno-pic -fno-pie $EXTRA_FLAGS"
export CFLAGS="$F -Wno-error" CXXFLAGS="$F"
[ $# -gt 0 ] || set -- buildsystem libwapcaplet libparserutils libnslog nsgenbind libnsbmp libnsgif \
  libnsutils libutf8proc libnsfb libnspsl librosprite libcss libhubbub libdom libsvgtiny
for l in "$@"; do
  [ "$l" = libnsfb ] && export CFLAGS="$CFLAGS -DNSFB_FASM"
  make -s -C "$l" install PREFIX="$PREFIX" VARIANT=release \
    WITH_EXPAT_BINDING=yes WITH_HUBBUB_BINDING=yes -j"$(nproc)" > "$S/$l.log" 2>&1 || { tail -20 "$S/$l.log"; echo "FAIL $l"; exit 1; }
  if [ "$l" = libnsfb ]; then
    fasm libnsfb/src/plot/rows.asm "$PREFIX/lib/rows.o" > "$S/fasm.log" || { cat "$S/fasm.log"; exit 1; }
    ar r "$PREFIX/lib/libnsfb.a" "$PREFIX/lib/rows.o"
  fi
  echo "$l"
done
