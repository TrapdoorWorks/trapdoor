/* SPDX-License-Identifier: GPL-2.0-or-later
 *
 * See png.h. Each line is written as what differs from the line above, and packed with deflate's fixed codes; the only
 * repeats looked for are of the pixel before, which is what flat areas are.
 */
#include "png.h"

static uint32_t crc_table[256];

static struct {
    uint8_t *at;
    uint32_t bits, held;
} z;

static void bits(uint32_t v, uint32_t n)        /* the lowest first */
{
    z.held |= v << z.bits;
    for (z.bits += n; z.bits >= 8; z.bits -= 8, z.held >>= 8)
        *z.at++ = (uint8_t)z.held;
}

static void code(uint32_t v, uint32_t n)        /* a Huffman code: its highest bit first */
{
    uint32_t r = 0;

    for (uint32_t i = 0; i < n; i++)
        r |= (v >> i & 1) << (n - 1 - i);
    bits(r, n);
}

static void symbol(uint32_t s)
{
    if (s < 144)
        code(0x30 + s, 8);
    else if (s < 256)
        code(0x190 + s - 144, 9);
    else if (s < 280)
        code(s - 256, 7);
    else
        code(0xc0 + s - 280, 8);
}

/* length bytes (3 to 258) as those 3 back */
static void repeat(uint32_t length)
{
    uint32_t n = length - 3, extra = 0;

    if (length == 258) {
        symbol(285);
    } else if (n < 8) {
        symbol(257 + n);
    } else {
        while (n >> (extra + 3))
            extra++;
        symbol(257 + extra * 4 + (n >> extra));
        bits(n & ((1u << extra) - 1), extra);
    }
    code(2, 5);
}

static uint8_t *big(uint8_t *p, uint32_t v)
{
    for (int shift = 24; shift >= 0; shift -= 8)
        *p++ = (uint8_t)(v >> shift);
    return p;
}

static uint8_t *name(uint8_t *p, const char *s)
{
    while (*s)
        *p++ = (uint8_t)*s++;
    return p;
}

/* the check after a part that began (its name) at from */
static uint8_t *end(const uint8_t *from, uint8_t *p)
{
    uint32_t c = 0xffffffffu;

    for (const uint8_t *q = from; q < p; q++)
        c = crc_table[(c ^ *q) & 255] ^ c >> 8;
    return big(p, ~c);
}

uint32_t png_write(const uint32_t *pixels, uint32_t w, uint32_t h, uint8_t *out)
{
    static uint8_t line[1 + PNG_WIDEST * 3];
    static const uint8_t head[8] = { 0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n' };
    uint32_t a = 1, b = 0, wide = 1 + w * 3;
    uint8_t *p = out, *from;

    for (uint32_t i = 0; i < 256; i++) {
        uint32_t c = i;
        for (int k = 0; k < 8; k++)
            c = c & 1 ? 0xedb88320u ^ c >> 1 : c >> 1;
        crc_table[i] = c;
    }
    for (int i = 0; i < 8; i++)
        *p++ = head[i];
    p = big(p, 13);
    from = p;
    p = big(big(name(p, "IHDR"), w), h);
    *p++ = 8;                                   /* bits, then red, green, blue */
    *p++ = 2;
    *p++ = 0;
    *p++ = 0;
    *p++ = 0;
    p = end(from, p);

    uint8_t *length = p;
    from = p + 4;
    p = name(from, "IDAT");
    *p++ = 0x78;
    *p++ = 0x01;
    z.at = p;
    z.bits = z.held = 0;
    bits(1, 1);                                 /* the only block, with the fixed codes */
    bits(1, 2);
    line[0] = 2;                                /* less the line above */
    for (uint32_t y = 0; y < h; y++, pixels += w) {
        for (uint32_t x = 0; x < w; x++) {
            uint32_t v = pixels[x], above = y ? pixels[(int64_t)x - w] : 0;
            line[1 + x * 3] = (uint8_t)((v >> 16) - (above >> 16));
            line[2 + x * 3] = (uint8_t)((v >> 8) - (above >> 8));
            line[3 + x * 3] = (uint8_t)(v - above);
        }
        for (uint32_t i = 0; i < wide; i++) {
            a += line[i];
            a -= a >= 65521 ? 65521 : 0;
            b += a;
            b -= b >= 65521 ? 65521 : 0;
        }
        for (uint32_t i = 0; i < wide;) {
            uint32_t n = 0;
            while (i >= 4 && n < 258 && i + n < wide && line[i + n] == line[i + n - 3])
                n++;
            if (n >= 3) {
                repeat(n);
                i += n;
            } else {
                symbol(line[i++]);
            }
        }
    }
    symbol(256);
    if (z.bits)
        bits(0, 8 - z.bits);
    p = big(z.at, b << 16 | a);
    big(length, (uint32_t)(p - from) - 4);
    p = end(from, p);
    p = big(p, 0);
    from = p;
    p = end(from, name(p, "IEND"));
    return (uint32_t)(p - out);
}
