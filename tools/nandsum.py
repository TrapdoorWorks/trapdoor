#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""The sums the console's "nand sum" prints, taken from a backup file.   usage: nandsum.py <backup.raw> <block> [count]

Block and count are hexadecimal, as in the console."""
import sys, zlib

size = 64 * 2176
first = int(sys.argv[2], 16)
count = int(sys.argv[3], 16) if len(sys.argv) > 3 else 1
with open(sys.argv[1], 'rb') as f:
    f.seek(first * size)
    for b in range(first, first + count):
        print('block %4x: %08x' % (b, zlib.crc32(f.read(size))))
