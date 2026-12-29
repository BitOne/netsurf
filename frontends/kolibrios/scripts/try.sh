#!/bin/sh
# Link the browser, make the disk and start it in QEMU.
# Usage: try.sh ADDRESS SECONDS [PATTERN]
cd "$(dirname "$0")/.."
scripts/in sh ../../scripts/build-browser.sh br > build/native/br.log 2>&1 || { grep -v "in function" build/native/br.log | tail -20 | cut -c1-300; exit 1; }
grep changed build/native/br.log
sh scripts/make-disk.sh build/native/br 2200 "$1" > /dev/null
EXTRA="-nodefaults $EXTRA" sh scripts/run.sh build/native/br "$2" "${3:-exit code}"
head -c ${BYTES:-3500} build/native/br/serial.txt
