/* SPDX-License-Identifier: GPL-2.0-only
 * Deflate, as in RFC 1951, with zlib's and gzip's wrappings (RFC 1950, 1952). Plain C, no memory of its own beyond the
 * struct: what stock's squashfs images and save states are packed with. */
#ifndef INFLATE_H
#define INFLATE_H
#include <stdint.h>

/* more packed bytes: up to max of them into buf; how many, or 0 at the end, or -1 */
typedef int (*inflate_in)(void *ctx, uint8_t *buf, uint32_t max);
/* unpacked bytes, in order: 0, or -1 to stop */
typedef int (*inflate_out)(void *ctx, const uint8_t *data, uint32_t n);

struct inflate_table {              /* a canonical Huffman code: a quick table for short codes, counts for the long */
    uint16_t quick[1 << 10];        /* symbol | length << 9, 0 where the code is longer */
    uint16_t count[16], symbol[288];
};

struct inflate {
    inflate_in in;
    inflate_out out;
    void *ctx;
    uint8_t buf[4096];
    uint32_t at, have;
    uint64_t bits;
    int held;
    uint8_t window[32768];
    uint32_t wpos, flushed;         /* bytes made, and bytes given out */
    struct inflate_table lit, dist;
    int failed;
};

/* wrap: 1 zlib, 2 gzip. 0 when the stream ended well (gzip's length and CRC, zlib's Adler-32 are checked), else -1 */
int inflate_run(struct inflate *s, int wrap, inflate_in in, inflate_out out, void *ctx);
#endif
