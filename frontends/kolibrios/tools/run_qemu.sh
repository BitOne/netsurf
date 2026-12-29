#!/bin/sh
# Boot KolibriOS in QEMU with a floppy image and a disk image.
# Usage: run_qemu.sh WORKDIR SECONDS [PATTERN]
# Stops when PATTERN appears in serial.txt or after SECONDS, then writes
# shot.png. An optional script "$WORKDIR/actions.sh" runs in the background.
cd "$1" || exit 1
rm -f serial.txt mon.sock
: > serial.txt
qemu-system-i386 -enable-kvm -cpu ${CPU:-host} -machine pc,hpet=on -m "${MEMORY:-3072}" -display none -vga std \
  -drive file=floppy.img,format=raw,if=floppy -boot a \
  -drive file=disk.img,format=raw,if=ide,cache=unsafe${SNAPSHOT:+,snapshot=on} -rtc base=utc \
  -serial file:serial.txt -monitor unix:mon.sock,server,nowait \
  -netdev user,id=n -device "${NIC:-rtl8139},netdev=n" ${EXTRA} &
QEMU=$!
[ -f actions.sh ] && sh actions.sh &
i=0
while [ $i -lt $(($2 * 5)) ] && kill -0 $QEMU 2>/dev/null; do
  [ -n "$3" ] && grep -aqE "$3" serial.txt && break
  sleep 0.2
  i=$((i + 1))
done
echo "stopped after $((i / 5)) s"
echo "screendump shot.ppm" | socat - unix:mon.sock > /dev/null
sleep 0.5
pnmtopng shot.ppm > shot.png 2>/dev/null
echo quit | socat - unix:mon.sock > /dev/null 2>&1
wait $QEMU
