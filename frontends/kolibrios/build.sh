#!/bin/sh
# Build the browser for a stock KolibriOS. Needs docker, git, curl, python3,
# rsync and patch.
# Usage: build.sh [ADDRESS]
# Environment: DEBUG=1 sends the log to COM1 and opens the message board.
# LOCKS=1 makes a program that is safe on several processors, see README.md.
set -e
cd "$(dirname "$0")"
B=$PWD/build
IMAGE=https://builds.kolibrios.org/en_US/data/data/kolibri.img
mkdir -p "$B"
docker build -q -t kolibri-tools docker/tools > /dev/null
docker build -q -t kos-netsurf docker/netsurf > /dev/null
docker build -q -t kos-native docker/native > /dev/null
docker build -q -t kos-qemu docker/qemu > /dev/null
[ -f "$B/kolibri.img" ] || curl -sSf -o "$B/kolibri.img" "$IMAGE"
sh scripts/fetch.sh "$B"
step() {
	echo "$1"
	shift
	"$@" > "$B/native/step.log" 2>&1 || { tail -20 "$B/native/step.log"; exit 1; }
}
step "C library" scripts/in env LOCKS="$LOCKS" sh ../../scripts/build-libc.sh
step "System part" scripts/in env SERIAL="$DEBUG" sh ../../scripts/build-sys.sh
step "Counts" sh scripts/counts.sh unpack
step "JavaScript engine" scripts/in env LOCKS="$LOCKS" PROFILE=use sh ../../scripts/build-engine.sh
step "Memory allocator" scripts/in env LOCKS="$LOCKS" sh ../../scripts/build-alloc.sh
step "Video and sound" scripts/in sh ../../scripts/build-media.sh
step "NetSurf libraries" build/ns/in sh ../../scripts/build-libs.sh "$B/ns"
step "NetSurf" build/ns/in sh ../../scripts/build-app.sh "$B/ns"
step "Optimised NetSurf" sh scripts/build-fast.sh use
step "Program" scripts/in sh ../../scripts/build-browser.sh br
step "Files" scripts/in sh ../../scripts/make-root.sh br
step "Disk" sh scripts/make-disk.sh "$B/native/br" 2200 "${1:-about:welcome}"
echo "Done: $B/native/br/floppy.img and $B/native/br/disk.img"
