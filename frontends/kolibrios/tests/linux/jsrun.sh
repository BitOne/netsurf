#!/bin/sh
# Show what a test page writes to the log. usage: jsrun.sh PATH [MS] [LINES]
cd "$(dirname "$0")" || exit 1
ROOT=${ROOT:-$PWD/../wpt/src}
./in env ROOT="$ROOT" JSOPT="$JSOPT" BIN="$BIN" BOXES="$BOXES" NSARGS="--enable_javascript=1 $NSARGS" GDB="$GDB" LIMIT="$LIMIT" sh shot.sh "http://127.0.0.1:8000/$1" "${OUT:-out/t}.png" "${2:-2500}" 2>&1 | grep -v "^exit 0"
grep -v "lwc_iterator\|^\[.*LWP" "${OUT:-out/t}.png".log | head -"${3:-60}" | cut -c1-${WIDE:-400}
