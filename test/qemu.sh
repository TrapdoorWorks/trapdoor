#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# Run the menu in QEMU with a USB hub, keyboard and mouse, press keys, and save pictures of the screen.
# Needs aarch64-linux-gnu-gcc, qemu-system-aarch64 and python3.     usage: test/qemu.sh [output folder]
set -e
here=$(cd "$(dirname "$0")" && pwd)
out=${1:-/tmp/trapdoor-test}
mkdir -p "$out"
sh "$here/../build.sh" "$out" -DQEMU > /dev/null 2>&1 || sh "$here/../build.sh" "$out" -DQEMU
rm -f "$out"/*.raw "$out"/*.png "$out/serial.txt"
save() { echo "pmemsave 0x50000000 3686400 \"$out/$1.raw\""; sleep 1; }
{
    sleep 6
    save 1-start
    echo "sendkey down"; sleep 1
    echo "sendkey down"; sleep 1
    echo "sendkey ret"; sleep 1
    save 2-keys
    echo "mouse_move 0 -40"; sleep 1
    echo "mouse_move 0 100"; sleep 1
    echo "mouse_move 0 -50"; sleep 1
    echo "mouse_button 1"; sleep 1
    echo "mouse_button 0"; sleep 1
    save 3-mouse
    echo quit
} | timeout -s KILL 60 qemu-system-aarch64 -machine virt,highmem=off,virtualization=on -cpu cortex-a53 -m 512 \
    -display none -kernel "$out/trapdoor.elf" -serial "file:$out/serial.txt" -monitor stdio \
    -device qemu-xhci,id=x -device usb-hub,bus=x.0,port=1 \
    -device usb-kbd,bus=x.0,port=1.2 -device usb-mouse,bus=x.0,port=1.3 > "$out/monitor.txt" 2>&1 || true
cat "$out/serial.txt"
for f in "$out"/*.raw; do python3 -I "$here/png.py" "$f" "${f%.raw}.png"; done
ls "$out"/*.png
