#!/bin/sh
# Run test pages side by side, each in its own container, and show their logs.
# usage: pages.sh MAXSECONDS PATH...
cd "$(dirname "$0")" || exit 1
max=$1; shift
for p in "$@"; do ./in sh jt/one.sh "$p" "$(echo "$p" | tr '/.' '__')" "$max" & done
wait
for p in "$@"; do echo "== $p"; grep -v "lwc_iterator" "out/$(echo "$p" | tr '/.' '__').log" | sed 's/^js: log: //' | cut -c1-300 | head -"${LINES_MAX:-90}"; done
