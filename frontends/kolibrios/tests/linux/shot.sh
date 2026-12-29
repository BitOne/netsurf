#!/bin/sh
# usage: shot.sh URL OUT.png [MS] [W] [H]
cd "$(dirname "$0")" || exit 1
mkdir -p run/res; cp -ruL netsurf/frontends/framebuffer/res/. run/res/
export NETSURFRES=$PWD/run/res NSFB_SHOT=/tmp/s.ppm NSFB_SHOT_AFTER=${3:-3000}
export HOME=/tmp; mkdir -p /tmp/.netsurf; for i in $PWD/run/res/*; do ln -sf $i /tmp/.netsurf/; done
python3 -I $PWD/serve.py 8000 ${ROOT:-$PWD/acid} & sleep 0.5
timeout ${LIMIT:-100} $GDB ${BIN:-./netsurf/nsfb} $NSARGS -f shot -w ${4:-1000} -h ${5:-760} "$1" > "$2.log" 2>&1; echo "exit $?"
python3 -I png.py /tmp/s.ppm "$2"
