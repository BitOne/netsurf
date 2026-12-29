#!/bin/sh
# Build all libraries and the browser again from nothing. EXTRA_FLAGS are added.
cd "$(dirname "$0")" || exit 1
L="libwapcaplet libparserutils libnslog libnsbmp libnsgif libnsutils libutf8proc libnsfb libnspsl librosprite libcss libhubbub libdom libsvgtiny"
exec ./in env EXTRA_FLAGS="$EXTRA_FLAGS" sh -c '
export PREFIX=$PWD/prefix NSSHARED=$PWD/buildsystem PATH=/usr/lib/ccache/bin:$PWD/prefix/bin:$PATH PKG_CONFIG_PATH=$PWD/prefix/lib/pkgconfig
for l in '"$L"'; do make -s -C $l clean PREFIX=$PREFIX VARIANT=release WITH_EXPAT_BINDING=yes WITH_HUBBUB_BINDING=yes >/dev/null 2>&1; done
make -s -C netsurf TARGET=framebuffer clean > /dev/null 2>&1
sh ../../scripts/build-libs.sh $PWD '"$L"' | tr "\n" " "
sh ../../scripts/build-app.sh $PWD | tail -2'
