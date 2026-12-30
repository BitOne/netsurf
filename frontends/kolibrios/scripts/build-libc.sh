#!/bin/sh
# Build musl so that it calls the KolibriOS system part (sys) directly
# instead of the Linux kernel. Run it in the container:
# scripts/in sh ../../scripts/build-libc.sh
# LOCKS=1 keeps the lock prefixes, see build-engine.sh.
set -e
. "$(dirname "$0")/cpu.sh"
P=$(cd "$(dirname "$0")/.." && pwd)
W=$P/build/native
SRC=$W/src/musl-kos
[ -d "$SRC" ] || {
	mkdir -p "$W/src/unpack"
	tar xzf "$W/dl/musl-1.2.6.tar.gz" -C "$W/src/unpack"
	mv "$W/src/unpack/musl-1.2.6" "$SRC"
	cd "$SRC"
	sed -i 's/int \$128/call __kos_syscall/' src/process/i386/vfork.s \
		src/internal/i386/defsysinfo.s src/signal/i386/restore.s \
		src/thread/i386/*.s
	sed -i 's/"int \$128"/"call __kos_syscall"/; s/"call \*%%gs:16"/"call __kos_syscall"/' \
		arch/i386/syscall_arch.h
	sed -i 's/%%gs:0/%%fs:0/' arch/i386/pthread_arch.h
	sed -i 's/%gs:4,%edx/%fs:0,%edx ; mov 4(%edx),%edx/' src/thread/i386/tls.s
	sed -i 's/%gs:0/%fs:0/g; s/%gs:/%fs:/g' src/ldso/i386/tlsdesc.s
	printf '%s\n' .text '.global __set_thread_area' \
		'.hidden __set_thread_area' \
		'.type   __set_thread_area,@function' '__set_thread_area:' \
		'	jmp __kos_set_tls' > src/thread/i386/__set_thread_area.s
}
mkdir -p "$W/obj-libc"
cd "$W/obj-libc"
OMIT=-Wa,-momit-lock-prefix=yes
[ -z "$LOCKS" ] || OMIT=
[ -f omit ] && [ "$(cat omit)" = "$OMIT" ] || rm -rf obj config.mak
echo "$OMIT" > omit
[ -f config.mak ] || CC=gcc AR=ar RANLIB=ranlib CFLAGS="-O2 $MARCH -mno-tls-direct-seg-refs \
	-fno-stack-protector -fno-pic -fno-pie -ffunction-sections -fdata-sections \
	$OMIT" \
	"$SRC/configure" --target=i386 --disable-shared --prefix="$W/libc"
make -j7 >/dev/null
make install >/dev/null
ls -la "$W/libc/lib"
grep -rl 'int \$128\|gs:' "$SRC/src" "$SRC/arch/i386" | grep -v "x32\|x86_64" || true
