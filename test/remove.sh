#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# Remove trapdoor in QEMU with no stick in: the chip is the first 64 blocks of a stock 1.0.5 dump with our loader
# installed in it, and must be the dump again afterwards, byte for byte. Needs what test/qemu.sh and test/package.sh need.
# usage: test/remove.sh <backup.raw> <loader-u-boot.bin> <monitor.bin> [output folder]
set -e
here=$(cd "$(dirname "$0")" && pwd)
out=${4:-/tmp/trapdoor-remove}
size=$((64 * 64 * 2176))
mkdir -p "$out"
sh "$here/../build.sh" "$out" -DQEMU > "$out/build.txt" 2>&1 || { cat "$out/build.txt"; exit 1; }
head -c $size "$1" > "$out/stock.bin"
cp "$out/stock.bin" "$out/chip.bin"
sh "$here/package.sh" "$1" "$2" "$3" "$out" > "$out/package.txt"
"$out/package" "$1" "$2" "$3" "$out/chip.bin" > /dev/null
cmp -s "$out/stock.bin" "$out/chip.bin" && { echo "FAILED: nothing was installed to begin with"; exit 1; }
rm -f "$out"/*.raw "$out"/*.png "$out"/ser.in "$out"/ser.out "$out/after.bin"
mkfifo "$out/ser.in" "$out/ser.out"
cat "$out/ser.out" > "$out/serial.txt" &
exec 3<> "$out/ser.in"
save() { echo "pmemsave 0x50000000 3686400 \"$out/$1.raw\""; sleep 1; }
said() { for i in $(seq 30); do grep -q "$1" "$out/serial.txt" && break; sleep 0.5; done; }
{
    sleep 6; printf 'power\r' >&3; sleep 10         # until it no longer looks for a stick
    save 1-start
    echo "sendkey ret"; sleep 1; save 2-tools       # Tools, all there is
    echo "sendkey ret"; said 'blocks to write'; sleep 1; save 3-asked
    echo "sendkey ret 1000"; sleep 2                # too short a hold
    echo "pmemsave 0x52000000 $size \"$out/short.bin\""; sleep 1
    echo "sendkey ret 4000"; said 'install: trapdoor removed'; sleep 1; save 4-done
    echo "pmemsave 0x52000000 $size \"$out/after.bin\""; sleep 1
    echo quit
} | timeout -s KILL 90 qemu-system-aarch64 -machine virt,highmem=off,virtualization=on -cpu cortex-a53 -m 512 \
    -display none -kernel "$out/trapdoor.elf" -serial "pipe:$out/ser" -monitor stdio -device qemu-xhci,id=x \
    -device usb-kbd,bus=x.0 -device loader,file="$out/chip.bin",addr=0x52000000,force-raw=on \
    -device loader,addr=0x51ff0000,data=64,data-len=4 > "$out/monitor.txt" 2>&1 || true
exec 3>&-
for f in "$out"/*.raw; do python3 -I "$here/png.py" "$f" "${f%.raw}.png"; rm "$f"; done
grep 'install:' "$out/serial.txt"
bad=0
cmp "$out/chip.bin" "$out/short.bin" || { echo "FAILED: written without the long hold"; bad=1; }
cmp "$out/stock.bin" "$out/after.bin" || { echo "FAILED: not stock again"; bad=1; }
grep -q 'put a USB stick in' "$out/serial.txt" && { echo "FAILED: it asked for a stick"; bad=1; }
[ $bad = 0 ] && echo "remove with no stick: ok"
exit $bad
