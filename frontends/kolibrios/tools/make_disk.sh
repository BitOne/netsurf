#!/bin/sh
# Create a FAT32 disk image that holds the given files.
# Usage: make_disk.sh IMAGE SIZE_MB FILE...
image=$1; size=$2; shift 2
rm -f "$image"
truncate -s "${size}M" "$image"
printf 'n\np\n1\n2048\n\nt\nc\na\nw\n' | fdisk "$image" > /dev/null
mformat -i "$image@@1M" -F -c 64 -T $((size * 2048 - 2048)) -h 255 -s 63 -H 2048 ::
mcopy -i "$image@@1M" "$@" ::/
mdir -i "$image@@1M" ::/
