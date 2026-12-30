#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# The flashing core's loop (boot/tf-a/new/plat/allwinner/common/thea_blink.S) in QEMU, its registers in ordinary memory:
# the lamp's bit is read eight times a second and its changes counted. Needs aarch64-linux-gnu-gcc and
# qemu-system-aarch64.     usage: test/blink.sh [work folder]
set -e
here=$(cd "$(dirname "$0")" && pwd)
out=${1:-/tmp/trapdoor-test}/blink
mkdir -p "$out"
hz=62500000     # this machine's counter
aarch64-linux-gnu-gcc -nostdlib -static -Wl,-Ttext=0x40100000 -Wl,-e,thea_blink -o "$out/blink.elf" \
    -DBLINK_DATA=0x41000000 -DBLINK_MODE=0x41000004 -DBLINK_LIT=0x41000008 -DBLINK_HZ=$hz \
    "$here/../boot/tf-a/new/plat/allwinner/common/thea_blink.S"
failed=0
run() {     # mode, fewest and most changes in 8 seconds
    changes=$({ sleep 1; for i in $(seq 64); do echo "xp /1wx 0x41000000"; sleep 0.125; done; echo quit; } |
        timeout -s KILL 30 qemu-system-aarch64 -machine virt -cpu cortex-a53 -m 64 -display none -monitor stdio \
            -serial null -kernel "$out/blink.elf" -device loader,addr=0x41000000,data=0x50,data-len=4 \
            -device loader,addr=0x41000004,data=$1,data-len=4 2>&1 |
        tr -d '\r' | awk '/^0*41000000: 0x/ { if (n++ && $2 != was) c++; was = $2
                                  if ($2 != "0x00000050" && $2 != "0x000000d0") other = 1 }
                          END { print (n == 64 && !other) ? c + 0 : -1 }')
    if [ "$changes" -ge "$2" ] && [ "$changes" -le "$3" ]; then r=ok; else r=FAIL; failed=1; fi
    echo "$r: mode $1: $changes changes in 8 s, $2 to $3 wanted; the other lamps untouched"
}
run 0 0 0
run 1 7 9
run 2 15 17
run 0xff 0 0
exit $failed
