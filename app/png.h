/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef PNG_H
#define PNG_H
#include <stdint.h>

/* the most bytes png_write() makes: 9 bits a byte at worst, and the parts around them */
#define PNG_MOST(w, h)  (((w) * 3u + 1) * (h) / 8 * 9 + 1024)
#define PNG_WIDEST      1280

/*
 * A picture of 0x00RRGGBB pixels as a PNG file, packed simply: a menu becomes a few per cent of its size.
 * Returns the file's length. out has room for PNG_MOST(w, h)
 */
uint32_t png_write(const uint32_t *pixels, uint32_t w, uint32_t h, uint8_t *out);
#endif
