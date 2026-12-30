#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# Run app/stock_items.c on a backup.   usage: test/stock_items.sh <backup.raw> <output folder> [folder to compare with]
here=$(cd "$(dirname "$0")/.." && pwd)
mkdir -p "$2"
gcc -O2 -Wall -I"$here/app" -I"$here/common/nand" "$here/test/stock_items.c" "$here/app/stock_items.c" "$here/common/nand/thea_nand.c" -o "$2/stock_items" || exit 1
"$2/stock_items" "$1" "$2" || exit 1
if [ -n "$3" ]; then
    for f in stock-u-boot.bin monitor-nodma.bin stock-dtb.bin soc-cfg.bin scp-sram.bin scp-dram.bin; do
        if cmp -s "$2/$f" "$3/$f"; then echo "$f: the same"; else echo "$f: DIFFERS, $(cmp -l "$2/$f" "$3/$f" 2>/dev/null | wc -l) bytes"; fi
    done
fi
