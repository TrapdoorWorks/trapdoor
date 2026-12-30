#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# Run the menu in QEMU with a USB hub, keyboard and mouse, press keys, and save pictures of the screen.
# Needs aarch64-linux-gnu-gcc, qemu-system-aarch64 and python3.     usage: test/qemu.sh [output folder]
set -e
here=$(cd "$(dirname "$0")" && pwd)
out=${1:-/tmp/trapdoor-test}
mkdir -p "$out"
sh "$here/../build.sh" "$out" -DQEMU > /dev/null 2>&1 || sh "$here/../build.sh" "$out" -DQEMU
rm -f "$out"/*.raw "$out"/*.png "$out/serial.txt" "$out"/ser.in "$out"/ser.out
# the serial port is a pair of pipes, so that commands can be typed to the monitor
mkfifo "$out/ser.in" "$out/ser.out"
cat "$out/ser.out" > "$out/serial.txt" &
exec 3<> "$out/ser.in"
type_() { printf '%s\r' "$1" >&3; sleep 1; }
save() { echo "pmemsave 0x50000000 3686400 \"$out/$1.raw\""; sleep 1; }
{
    sleep 6
    save 0-off                      # dark until the power button, here the console command for it
    echo "sendkey ret"; sleep 1
    type_ power
    save 1-start
    echo "sendkey ret"; sleep 1     # "Trapdoor", first here since there is no stock to offer: not built yet
    save 2-keys
    echo "sendkey down"; sleep 1
    echo "sendkey ret"; sleep 1     # "Setup"
    echo "mouse_move 0 -40"; sleep 1
    echo "mouse_move 0 100"; sleep 1
    echo "mouse_move 0 -50"; sleep 1
    echo "mouse_button 1"; sleep 1
    echo "mouse_button 0"; sleep 1
    save 3-mouse
    for k in down down down down down up ret; do echo "sendkey $k"; sleep 0.4; done; sleep 1     # "Console"
    for k in h e l p ret; do echo "sendkey $k"; sleep 0.3; done; sleep 1
    save 5-console
    type_ help
    type_ info
    type_ usb
    type_ "md 45000000 8"
    type_ "mw 49000000 1234abcd"
    type_ "md 49000000 1"
    type_ "md 7000000000 1"
    type_ info
    type_ crash
    type_ info
    type_ "md 7000000000 1"
    type_ info
    save 4-crash
    echo quit
} | timeout -s KILL 75 qemu-system-aarch64 -machine virt,highmem=off,virtualization=on -cpu cortex-a53 -m 512 \
    -display none -kernel "$out/trapdoor.elf" -serial "pipe:$out/ser" -monitor stdio \
    -device qemu-xhci,id=x -device usb-hub,bus=x.0,port=1 \
    -device usb-kbd,bus=x.0,port=1.2 -device usb-mouse,bus=x.0,port=1.3 > "$out/monitor.txt" 2>&1 || true
wait
cat "$out/serial.txt"
for f in "$out"/*.raw; do python3 -I "$here/png.py" "$f" "${f%.raw}.png"; done
ls "$out"/*.png
