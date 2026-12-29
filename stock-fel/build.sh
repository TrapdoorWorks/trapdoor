#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# Put together what start.cmd pushes.   usage: stock-fel/build.sh <folder with stock's items> [work dir of boot/build.sh]
# boot/build.sh must have run first. Writes to out/stock-fel; nothing is written to any machine.
set -e
here=$(dirname "$(readlink -f "$0")")
stock=$(readlink -f "${1:?give the folder with the stock items}")
W=$(readlink -f "${2:-$here/../work}")/boot
out=$here/../out/stock-fel
CROSS_COMPILE=${CROSS_COMPILE:-aarch64-linux-gnu-}
python3 -I "$here/prepare.py" "$stock" "$out"
cp "$here/stock.its" "$here/start.cmd" "$out/"
cp "$W/u-boot/u-boot.dtb" "$out/spl-dtb.dtb"
cd "$out"
head -c 16 /dev/zero > dummy.bin
head -c 1024 /dev/zero > zero.bin
${CROSS_COMPILE}gcc -c -DBL31_FILE='"zero.bin"' "$here/stub.S" -o stub.o
${CROSS_COMPILE}objcopy -O binary --only-section=.text stub.o stub.bin
"$W/u-boot/tools/mkimage" -f stock.its stock.itb > /dev/null
{ head -c 32768 "$W/out/u-boot-fel.bin"; cat stock.itb; } > u-boot-stock-fel.bin
echo "made $out: copy sunxi-fel.exe there and run start.cmd"
