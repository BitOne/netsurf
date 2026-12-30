#!/bin/sh
# Build SpiderMonkey as a static library. Run it in the container:
# scripts/in sh ../../scripts/build-engine.sh
# PROFILE=generate makes a version that counts what runs, PROFILE=use builds
# with these counts, which are in build/native/profile. See scripts/linux.sh.
# KolibriOS runs programs on one processor, so the assembler leaves out the
# lock prefixes. LOCKS=1 keeps them, for programs that run on Linux.
set -e
. "$(dirname "$0")/cpu.sh"
P=$(cd "$(dirname "$0")/.." && pwd)
FF=$P/build/native/src/ff
OBJ=$P/build/native/obj-js
export MOZBUILD_STATE_PATH=$P/build/native/state SHELL=/bin/sh
export MACH_BUILD_PYTHON_NATIVE_PACKAGE_SOURCE=none
export PATH=$PATH:/usr/lib/llvm22/bin
export CC=gcc CXX=g++ AR=ar RANLIB=ranlib NM=nm
FLAGS="-O2 $MARCH -mfpmath=sse -msse2 -mno-tls-direct-seg-refs"
FLAGS="$FLAGS -fno-stack-protector -ffunction-sections -fdata-sections"
[ -n "$LOCKS" ] || FLAGS="$FLAGS -Wa,-momit-lock-prefix=yes"
case $PROFILE in
generate) FLAGS="$FLAGS -fprofile-generate=$P/build/native/profile -fprofile-update=prefer-atomic" ;;
use) FLAGS="$FLAGS -fprofile-use=$P/build/native/profile -fprofile-correction -fprofile-partial-training -Wno-missing-profile -Wno-coverage-mismatch" ;;
esac
export CFLAGS=$FLAGS CXXFLAGS=$FLAGS
export RUSTFLAGS="-C target-cpu=$CPU_NAME -C relocation-model=static"
mkdir -p "$OBJ"
cd "$OBJ"
[ -f config.status ] && ./config.status >/dev/null || "$FF/js/src/configure" \
	--host=i586-alpine-linux-musl --target=i586-alpine-linux-musl \
	--prefix="$P/build/native/prefix" \
	--disable-shared-js --disable-js-shell --disable-tests \
	--disable-debug --disable-debug-symbols --disable-strip \
	--enable-optimize --enable-release --disable-jemalloc \
	--with-system-icu --with-system-zlib --enable-linker=bfd \
	--disable-spidermonkey-telemetry
make -j${JOBS:-6}

export CARGO_HOME=$OBJ/cargo MOZ_TOPOBJDIR=$OBJ
export RUSTFLAGS="$RUSTFLAGS -C panic=abort"
mkdir -p "$CARGO_HOME"
sed "/^#/d; /REPLACE_NAME/,\$d; s,\"third_party,\"$FF/third_party," \
	"$FF/.cargo/config.toml.in" > "$CARGO_HOME/config.toml"
cd "$FF/js/src/rust"
cargo build --release --frozen --lib --features icu4x \
	--target i586-alpine-linux-musl --target-dir "$OBJ/rust"

cd "$OBJ"
objects=$(find mfbt mozglue memory/mozalloc memory/build modules/fdlibm/src intl/components \
	third_party/fmt -name '*.o' ! -path '*interposers*')
rm -f libmozbase.a
ar rcs libmozbase.a $objects
ls -la libmozbase.a "$OBJ/rust/i586-alpine-linux-musl/release/"*.a
