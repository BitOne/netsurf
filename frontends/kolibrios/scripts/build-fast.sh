#!/bin/sh
# Build the browser part (NetSurf and its libraries) as one optimised object.
# Usage: build-fast.sh [plain|generate|use]
# The sources are copied from build/ns to build/fast. "generate" makes a
# version that counts what runs, "use" builds with these counts, which are in
# build/fast/profile. The result is build/fast/browser.o.
set -e
. "$(dirname "$0")/cpu.sh"
L=
P=$(cd "$(dirname "$0")/.." && pwd)
F=$P/build/fast
mkdir -p "$F"
rsync -a --delete --exclude /out --exclude /ccache --exclude /jt --exclude /acid \
	--exclude /profile --exclude /browser.o --exclude 'build-*' --exclude '*.log' \
	--exclude /netsurf/build --exclude /netsurf/nsfb --exclude /prefix \
	"$P/build/ns/" "$F/"
rsync -a "$P/build/ns/prefix" "$F/"
grep -rl "$P/build/ns/" "$F/prefix/lib/pkgconfig" | xargs -r sed -i "s|$P/build/ns/|$F/|g"
find "$F" -maxdepth 2 -type d -name 'build-*' -prune -exec rm -r {} +
[ ! -d "$F/netsurf/build" ] || rm -r "$F/netsurf/build"
X="-mno-tls-direct-seg-refs -fno-stack-protector"
case ${1:-plain} in
generate)
	X="$X -fprofile-generate=$F/profile -fprofile-update=single"
	L=-fprofile-generate ;;
use) X="$X -flto -ffat-lto-objects -fprofile-use=$F/profile -fprofile-correction -fprofile-partial-training -Wno-missing-profile -Wno-coverage-mismatch" ;;
*) X="$X -flto -ffat-lto-objects" ;;
esac
run() {
	docker run --rm -i --init -u "$(id -u):$(id -g)" -e HOME=/tmp -e TARGET_CPU -v "$P:$P" -w "$F" "$@"
}
run -e EXTRA_FLAGS="$X" kos-netsurf sh "$P/scripts/build-libs.sh" "$F" \
	libwapcaplet libparserutils libnslog libnsbmp libnsgif libnsutils \
	libutf8proc libnsfb libnspsl librosprite libcss libhubbub libdom libsvgtiny > "$F/libs.log" 2>&1
run -e EXTRA_FLAGS="$X" -e EXTRA_LDFLAGS="$L" kos-netsurf sh "$P/scripts/build-app.sh" "$F" > "$F/make.log" 2>&1
run kos-native sh -ec "
	objects=\$(find netsurf/build/Linux-framebuffer -name '*.o' ! -path '*duktape*' ! -name 'duktape*' ! -name '*dukky*')
	case ${1:-plain} in
	generate) ld -m elf_i386 -r -o browser.o \$objects --whole-archive prefix/lib/*.a ;;
	*) g++ -m32 -r -nostdlib -flinker-output=nolto-rel -flto=6 -flto-partition=one -O2 $MARCH -fno-pic -no-pie \
		-o browser.o \$objects -Wl,--whole-archive prefix/lib/*.a ;;
	esac
	ls -la browser.o"
