#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""app/scene.bin from the installer's picture, and app/splash.bin from the boot loader's.   usage: tools/mkscene.py <scene.raw.xz of trapdoor-linux's installer>

The 1920x1080 picture, scaled to 1280x720 and cut to 255 colours, as: a count of colours, that many times red, green,
blue, then pairs of (how many pixels, which colour)."""
import lzma, os, sys
from PIL import Image


def pack(source, name, blank=None):
    """blank: a rectangle painted in the colour just left of it"""
    big = Image.frombytes('RGB', (1920, 1080), lzma.open(source).read(), 'raw', 'BGRX')
    small = big.resize((1280, 720), Image.LANCZOS)
    if blank:
        small.paste(small.getpixel((blank[0] - 4, blank[1])), blank)
    small = small.quantize(255, dither=Image.Dither.NONE)
    pixels = small.tobytes()
    colours = max(pixels) + 1
    out = bytearray([colours]) + bytes(small.getpalette()[:colours * 3])
    at = 0
    while at < len(pixels):
        n = 1
        while n < 255 and at + n < len(pixels) and pixels[at + n] == pixels[at]:
            n += 1
        out += bytes((n, pixels[at]))
        at += n
    path = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'app', name)
    open(path, 'wb').write(out)
    print(name, len(out), 'bytes,', colours, 'colours')


pack(sys.argv[1], 'scene.bin')
# the boot loader's splash, without the word under TRAP DOOR: the name of what is starting goes there
splash = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'boot', 'u-boot', 'splash', 'splash.raw.xz')
pack(splash, 'splash.bin', (555, 272, 725, 308))
