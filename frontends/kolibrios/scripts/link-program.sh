#!/bin/sh
# Link objects into a KolibriOS program.
# Usage: link-program.sh OUTPUT_FOLDER OBJECT_OR_LIBRARY...
# Makes boot.inc for the loader NETSURF and the packed NETSURF.BIN in
# OUTPUT_FOLDER.
set -e
P=$(cd "$(dirname "$0")/.." && pwd)
W=$P/build/native
O=$1; shift
mkdir -p "$O"
L=$W/libc/lib
GCC=$(dirname "$(gcc -print-libgcc-file-name)")
ld -m elf_i386 -static -no-pie -e kos_start -Ttext-segment=0x10000 \
	-z noexecstack -z norelro -z max-page-size=4096 --eh-frame-hdr --gc-sections \
	--no-warn-rwx-segments --wrap abort -Map "$O/link.map" -o "$O/program.elf" \
	"$L/crt1.o" "$L/crti.o" "$GCC/crtbeginT.o" "$W/sys/kos.o" -L"$L" \
	--start-group "$@" /usr/lib/libstdc++.a "$GCC/libgcc.a" "$GCC/libgcc_eh.a" \
	"$L/libc.a" --end-group "$GCC/crtend.o" "$L/crtn.o"
python3 "$P/scripts/link.py" "$O/program.elf" "$O"
gcc -O2 -o "$W/pack" "$P/tools/pack.c"
"$W/pack" "$O/NETSURF.BIN" "$O/packed"
mv "$O/packed" "$O/NETSURF.BIN"
echo "PACKED_SIZE = $(wc -c < "$O/NETSURF.BIN")" >> "$O/boot.inc"
