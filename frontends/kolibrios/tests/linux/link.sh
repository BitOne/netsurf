#!/bin/sh
# Build the browser for tests and link it with our engine as build/native/PROGRAM.
# Usage: link.sh PROGRAM [LIB...]
n=$1; shift
cd "$(dirname "$0")" || exit 1
EXTRA_FLAGS="${EXTRA_FLAGS--fno-omit-frame-pointer}" ./b.sh "$@" || exit 1
../../scripts/in sh ../../scripts/linux.sh "$n" 2>&1 | grep -E "error|undefined" && exit 1
exit 0
