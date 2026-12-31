#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# The pictures the web API sends, unpacked by Python. usage: test/png.sh [work folder]
set -e
here=$(cd "$(dirname "$0")" && pwd)
out=${1:-$(mktemp -d)}
mkdir -p "$out"
gcc -O1 -Wall -Wextra -Werror -fsanitize=address,undefined "$here/png.c" "$here/../app/png.c" -o "$out/png"
"$out/png" "$out"
python3 -I - "$out" << 'END'
import glob, struct, sys, zlib


def png(b):
    """rows of red, green, blue"""
    assert b[:8] == b'\x89PNG\r\n\x1a\n'
    at, packed = 8, b''
    while at < len(b):
        n, = struct.unpack('>I', b[at:at + 4])
        kind, part = b[at + 4:at + 8], b[at + 8:at + 8 + n]
        assert struct.unpack('>I', b[at + 8 + n:at + 12 + n])[0] == zlib.crc32(kind + part)
        if kind == b'IHDR':
            w, h = struct.unpack('>II', part[:8])
        packed += part if kind == b'IDAT' else b''
        at += 12 + n
    raw, above, out = zlib.decompress(packed), bytes(w * 3), []
    assert len(raw) == h * (1 + w * 3)
    for y in range(h):
        line = raw[y * (1 + w * 3):(y + 1) * (1 + w * 3)]
        assert line[0] == 2
        above = bytes((x + a) & 255 for x, a in zip(line[1:], above))
        out.append(above)
    return w, h, b''.join(out)


bad = 0
for f in sorted(glob.glob(sys.argv[1] + '/*.png')):
    b = open(f, 'rb').read()
    w, h, rgb = png(b)
    ok = rgb == open(f[:-3] + 'rgb', 'rb').read()
    bad += not ok
    print('ok  ' if ok else 'FAIL', f.split('/')[-1], '%dx%d' % (w, h), len(b), 'bytes')
sys.exit(bad != 0)
END
