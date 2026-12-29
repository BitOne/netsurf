#!/bin/sh
# Take the Acid2 picture, cut out the page and compare it with the reference.
here=$(cd "$(dirname "$0")" && pwd)
cd "$here" || exit 1
./in env NSARGS="$NSARGS" sh shot.sh "http://127.0.0.1:8000/acid2/test.html#top" out/a2.png 3000
python3 cmp.py out/a2.png acid/acid2/reference.png "${1:-72}" "${2:-138}" out/x.png
