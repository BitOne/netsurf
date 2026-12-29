#!/bin/sh
# Open one address in the browser that try.sh or make-disk.sh prepared.
# Usage: page.sh NAME ADDRESS SECONDS [PATTERN [ACTIONS]]
# Files of build/ns/acid are served at http://10.0.2.2:8000/. ACTIONS is a
# script that runs next to QEMU. Results: build/native/run/NAME/.
P=$(cd "$(dirname "$0")/.." && pwd)
B=$P/build/native/${BR:-br}
D=$P/build/native/run/${1:?name missing}
mkdir -p "$D"
cp -f "$B/floppy.img" "$D/"
ln -sf "$B/disk.img" "$D/disk.img"
{ echo "LOG=$D/log python3 -I $P/build/ns/serve.py 8000 ${ROOT:-$P/build/ns/acid} > /dev/null 2>&1 &"
  [ -n "$5" ] && cat "$5"; } > "$D/actions.sh"
sed "s~^/HD0/1/NETSURF.*~/HD0/1/NETSURF  \"$2\"  0\r~" "$B/autorun.new" > "$D/autorun.new"
docker run --rm -u "$(id -u):$(id -g)" -v "$P:$P" -w "$D" kolibri-tools \
	mcopy -o -i floppy.img autorun.new ::/SETTINGS/AUTORUN.DAT
EXTRA="-nodefaults $EXTRA" SNAPSHOT=1 sh "$P/scripts/run.sh" "$D" "$3" "${4:-exit code}"
