#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""A 1280x720 XRGB8888 memory dump as a PNG.   usage: png.py <raw> <png>"""
import struct, sys, zlib

W, H = 1280, 720
raw = open(sys.argv[1], 'rb').read()
rows = b''
for y in range(H):
    line = raw[y * W * 4:(y + 1) * W * 4]
    rgb = bytearray(W * 3)
    rgb[0::3], rgb[1::3], rgb[2::3] = line[2::4], line[1::4], line[0::4]
    rows += b'\0' + bytes(rgb)

def chunk(kind, data):
    return struct.pack('>I', len(data)) + kind + data + struct.pack('>I', zlib.crc32(kind + data))

open(sys.argv[2], 'wb').write(b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', W, H, 8, 2, 0, 0, 0))
                              + chunk(b'IDAT', zlib.compress(rows)) + chunk(b'IEND', b''))
