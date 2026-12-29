#!/bin/sh
# Make a stock KolibriOS floppy image that starts our program, and its disk.
# Usage: make-disk.sh FOLDER SIZE_MB [ARGUMENTS]
# FOLDER holds NETSURF, NETSURF.BIN and root/ (the read-only files).
# DEBUG=1 also opens the message board of KolibriOS. The network driver of the
# Eee PC 701 is added when build/ATL2.SYS and build/NETCFG exist.
set -e
P=$(cd "$(dirname "$0")/.." && pwd)
F=$(cd "$1" && pwd)
cp "$P/sys/boot.asm" "$F/"
python3 -I "$P/tools/make_archive.py" "$F/root" "$F/netsurf.dat"
docker run --rm -u "$(id -u):$(id -g)" -v "$P:$P" -w "$F" -e "A=$3" kolibri-tools sh -ec "
	fasm boot.asm $F/NETSURF > /dev/null
	cp $P/build/kolibri.img floppy.img
	mtype -i floppy.img ::/SETTINGS/AUTORUN.DAT | tr -d '\r' > autorun.old
	[ -z '$DEBUG' ] || sed -i 's,^#/SYS/DEVELOP/BOARD,/SYS/DEVELOP/BOARD,' autorun.old
	awk -v line=\"/HD0/1/NETSURF  \\\"\$A\\\"  0\" '/Hello, ASM|^###/ && !d { print line; d = 1 } { print }' autorun.old | sed 's/\$/\r/' > autorun.new
	mcopy -o -i floppy.img autorun.new ::/SETTINGS/AUTORUN.DAT
	if [ -f $P/build/ATL2.SYS ] && [ -f $P/build/NETCFG ]; then
		mcopy -o -i floppy.img $P/build/ATL2.SYS ::/DRIVERS/ATL2.SYS
		mcopy -o -i floppy.img $P/build/NETCFG ::/NETWORK/NETCFG
	fi
	sh $P/tools/make_disk.sh disk.img $2 NETSURF NETSURF.BIN netsurf.dat"
