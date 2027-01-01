#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# Damage small FAT32 and exFAT images and check and repair them with common/stick/check_h6.c; fsck judges the result.
# Needs gcc, python3, dosfstools, and for exFAT exfatprogs.   usage: test/check.sh [work folder]
set -e
here=$(cd "$(dirname "$0")/.." && pwd)
w=${1:-$(mktemp -d)}
mkdir -p "$w"
gcc -O1 -g -Wall -Wextra -fsanitize=address,undefined -fno-sanitize-recover=all -I"$here/test/host" -I"$here/common" -I"$here/common/stick" \
    "$here/test/check.c" "$here"/common/stick/*.c -o "$w/check"
kinds="fat1 fat8"
truncate -s 36M "$w/fat1.good"; mkfs.vfat -F 32 -s 1 "$w/fat1.good" > /dev/null
truncate -s 270M "$w/fat8.good"; mkfs.vfat -F 32 -s 8 "$w/fat8.good" > /dev/null
if command -v mkfs.exfat > /dev/null; then
    kinds="$kinds exfat"
    truncate -s 40M "$w/exfat.good"; mkfs.exfat -c 4K "$w/exfat.good" > /dev/null
else
    echo "exfat: no mkfs.exfat, not tried"
fi
for k in $kinds; do
    "$w/check" "$w/$k.good" fill 1
    (python3 -I "$here/test/check.py" "$w/check" "$w" $k > "$w/$k.log" 2>&1; echo $? > "$w/$k.end") &
done
wait
bad=0
for k in $kinds; do
    tail -n 25 "$w/$k.log"
    [ "$(cat "$w/$k.end")" = 0 ] || bad=1
done
[ $# -gt 0 ] || rm -rf "$w"
exit $bad
