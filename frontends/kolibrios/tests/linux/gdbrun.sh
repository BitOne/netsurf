#!/bin/sh
# Run a test page under the debugger and show the crash. usage: gdbrun.sh PATH [MS] [FRAMES]
cd "$(dirname "$0")" || exit 1
GDB="gdb -q -batch -ex run -ex bt --args" LIMIT=100 ./jsrun.sh "$1" "${2:-9000}" 100000 | grep "^#\|SIG\|js: \|Assert" | cut -c1-230 | head -"${3:-30}"
