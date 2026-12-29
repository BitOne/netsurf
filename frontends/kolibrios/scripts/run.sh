#!/bin/sh
# Run a program folder made by make-disk.sh in QEMU.
# Usage: run.sh FOLDER SECONDS [PATTERN]
P=$(cd "$(dirname "$0")/.." && pwd)
F=$(cd "$1" && pwd)
exec docker run --rm --device /dev/kvm --group-add "$(stat -c %g /dev/kvm)" -u "$(id -u)" \
	-e MEMORY="${MEMORY:-2048}" -e CPU -e NIC -e EXTRA -e SNAPSHOT -v "$P:$P" kos-qemu \
	sh "$P/tools/run_qemu.sh" "$F" "$2" "$3"
