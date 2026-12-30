#!/bin/sh
# Build the NetSurf libraries. Runs in the kos-netsurf container.
# Usage: build-libs.sh SOURCES [LIBRARY...]
set -e
. "$(dirname "$0")/cpu.sh"
cd "$1"; shift
S=$PWD
export PREFIX=$S/prefix NSSHARED=$S/buildsystem CCACHE_DIR=$S/ccache
export PKG_CONFIG_PATH=$PREFIX/lib/pkgconfig PATH=/usr/lib/ccache/bin:$PREFIX/bin:$PATH
F="-m32 $MARCH -O2 -fno-pic -fno-pie $EXTRA_FLAGS"
export CFLAGS="$F -Wno-error" CXXFLAGS="$F"
[ $# -gt 0 ] || set -- buildsystem libwapcaplet libparserutils libnslog nsgenbind libnsbmp libnsgif \
  libnsutils libutf8proc libnsfb libnspsl librosprite libcss libhubbub libdom libsvgtiny
for l in "$@"; do
  [ "$l" = libnsfb ] && export CFLAGS="$CFLAGS -DNSFB_FASM"
  make -s -C "$l" install PREFIX="$PREFIX" VARIANT=release \
    WITH_EXPAT_BINDING=yes WITH_HUBBUB_BINDING=yes NSFB_KOLIBRI_AVAILABLE=yes -j"$(nproc)" > "$S/$l.log" 2>&1 || { tail -20 "$S/$l.log"; echo "FAIL $l"; exit 1; }
  if [ "$l" = libnsfb ]; then
    for f in plot/rows surface/kolibri; do
      o=$PREFIX/lib/nsfb_$(basename $f).o
      fasm "libnsfb/src/$f.asm" "$o" > "$S/fasm.log" || { cat "$S/fasm.log"; exit 1; }
      ar r "$PREFIX/lib/libnsfb.a" "$o"
    done
  fi
  echo "$l"
done
