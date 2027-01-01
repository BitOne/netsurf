#!/bin/sh
# Collect the read-only files of the browser in FOLDER/root.
# Usage: scripts/in sh ../../scripts/make-root.sh FOLDER
set -e
P=$(cd "$(dirname "$0")/.." && pwd)
R=${1:?folder missing}/root
rm -rf "$R"
mkdir -p "$R/etc/ssl/certs" "$R/home" "$R/usr/share/netsurf" "$R/usr/share/fonts/netsurf"
cp -rL "$P/build/ns/netsurf/frontends/framebuffer/res/." "$R/usr/share/netsurf/"
rm -rf "$R/usr/share/netsurf/fonts"
for f in LiberationSans LiberationSerif LiberationMono; do
	cp -L /usr/share/fonts/netsurf/$f-*.ttf "$R/usr/share/fonts/netsurf/"
done
cp -L /usr/share/fonts/netsurf/DejaVuSans.ttf "$R/usr/share/fonts/netsurf/"
cp /etc/ssl/certs/ca-certificates.crt "$R/etc/ssl/certs/"
ln -s certs/ca-certificates.crt "$R/etc/ssl/cert.pem"
icu=$(ls /usr/share/icu/*/icudt*.dat)
mkdir -p "$R$(dirname "$icu")"
cp "$icu" "$R$icu"
cat > "$R/etc/netsurf.conf" <<C
HOME=/home
LANG=en_US.UTF-8
PATH=/
/netsurf
--enable_javascript=1
--disc_cache_path=/cache
--disc_cache_size=134217728
--memory_cache_size=67108864
-f
kolibri
-w
1000
-h
700
C
