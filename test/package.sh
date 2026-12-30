#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# Run app/package.c on a backup.   usage: test/package.sh <backup.raw> <loader-u-boot.bin> <monitor.bin> [output folder]
here=$(cd "$(dirname "$0")/.." && pwd)
out=${4:-/tmp/trapdoor-package}
mkdir -p "$out"
gcc -O2 -Wall -I"$here/app" -I"$here/common/nand" "$here/test/package.c" "$here/app/package.c" "$here/app/stock_items.c" "$here/common/nand/thea_nand.c" -o "$out/package" || exit 1
"$out/package" "$1" "$2" "$3"
