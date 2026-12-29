#!/bin/sh
# Build the browser and show only problems.
cd "$(dirname "$0")" || exit 1
for lib in "$@"; do ./in env EXTRA_FLAGS="$EXTRA_FLAGS" sh ../../scripts/build-libs.sh "$PWD" "$lib" 2>&1 | grep -E "error|warning:" ; done
./in env EXTRA_FLAGS="$EXTRA_FLAGS" sh ../../scripts/build-app.sh "$PWD" 2>&1 | grep -v COMPILE | tail -1
grep -E -A4 "error:|undefined ref|warning:" app.log | grep -v "missing initializer\|JSClass\|^  *1[24][06] \|^  *| ^$" | head -40
! grep -q "error:\|Error [0-9]\|undefined ref" app.log
