#!/bin/sh
# Get the sources that the port needs. NetSurf itself is copied from this
# repository each time. The other folders are left alone when they exist.
# Usage: fetch.sh BUILD_FOLDER
set -e
P=$(cd "$(dirname "$0")/.." && pwd)
B=${1:?folder missing}
mkdir -p "$B/ns" "$B/native/dl" "$B/native/src"
get() {
	[ -f "$B/native/dl/$2" ] || curl -sSfL -o "$B/native/dl/$2" "$1/$2"
	echo "$3  $B/native/dl/$2" | sha256sum -c --quiet
}
while read -r owner name commit; do
	d=$B/ns/$name
	[ -d "$d" ] && continue
	git clone -q "https://github.com/$owner/$name.git" "$d"
	git -C "$d" checkout -q "$commit"
done < "$P/sources.txt"
rsync -a --exclude /.git --exclude /build --exclude /nsfb \
	--exclude /Makefile.config --exclude /frontends/kolibrios \
	"$P/../../" "$B/ns/netsurf/"
cp -r "$P/tests/linux/." "$B/ns/"
get https://musl.libc.org/releases musl-1.2.6.tar.gz \
	d585fd3b613c66151fc3249e8ed44f77020cb5e6c1e635a616d3f9f82460512a
get https://archive.mozilla.org/pub/firefox/releases/140.17.0esr/source \
	firefox-140.17.0esr.source.tar.xz \
	4d6ed3b18b2069c55bab12d8ba95da6013ac0b036d8a031df8b9f39a25d05c33
mkdir -p "$B/native/dl/ffmpeg"
get https://ffmpeg.org/releases ffmpeg-8.1.4.tar.xz \
	8155bdaf6640bfcec206d543a152832d1737a225eb64edf7d9e4f912f0f04bac
[ -d "$B/native/dl/ffmpeg/ffmpeg-8.1.4" ] ||
	tar -xJf "$B/native/dl/ffmpeg-8.1.4.tar.xz" -C "$B/native/dl/ffmpeg"
if [ ! -d "$B/native/src/ff" ]; then
	mkdir -p "$B/native/src/ff.new"
	tar -xJf "$B/native/dl/firefox-140.17.0esr.source.tar.xz" --strip-components=1 \
		-C "$B/native/src/ff.new"
	patch -s -p1 -d "$B/native/src/ff.new" < "$P/patches/firefox.patch"
	mv "$B/native/src/ff.new" "$B/native/src/ff"
fi
get https://github.com/harfbuzz/harfbuzz/releases/download/15.2.0 \
	harfbuzz-15.2.0.tar.xz \
	e2ec49090744383cdbe7df808c1cedaafba06a97be8dc4211fe546ba585f12cb
if [ ! -d "$B/ns/harfbuzz" ]; then
	mkdir -p "$B/ns/harfbuzz"
	tar -xJf "$B/native/dl/harfbuzz-15.2.0.tar.xz" --strip-components=1 \
		-C "$B/ns/harfbuzz" harfbuzz-15.2.0/src harfbuzz-15.2.0/COPYING
	cp "$P/harfbuzz/config-override.h" "$B/ns/harfbuzz/"
fi
