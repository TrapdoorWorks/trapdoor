/* SPDX-License-Identifier: GPL-2.0-only
 * See inflate.h. Written for this program after RFC 1951. */
#include <string.h>
#include "inflate.h"

#define QUICK   10

static int fill(struct inflate *s)
{
    if (s->at == s->have) {
        int n = s->in(s->ctx, s->buf, sizeof s->buf);
        if (n <= 0)
            return -1;
        s->at = 0;
        s->have = (uint32_t)n;
    }
    return 0;
}

/* at least n bits held (n <= 32), or as many as there are */
static void top_up(struct inflate *s, int n)
{
    while (s->held < n && !fill(s)) {
        s->bits |= (uint64_t)s->buf[s->at++] << s->held;
        s->held += 8;
    }
}

static uint32_t take(struct inflate *s, int n)
{
    top_up(s, n);
    if (s->held < n) {
        s->failed = 1;
        return 0;
    }
    uint32_t v = (uint32_t)(s->bits & ((1ULL << n) - 1));
    s->bits >>= n;
    s->held -= n;
    return v;
}

static int build(struct inflate_table *t, const uint8_t *length, int n)
{
    uint16_t offset[16];
    int left = 1;

    memset(t->count, 0, sizeof t->count);
    memset(t->quick, 0, sizeof t->quick);
    for (int i = 0; i < n; i++)
        t->count[length[i]]++;
    t->count[0] = 0;
    for (int len = 1; len < 16; len++) {
        left = left * 2 - t->count[len];
        if (left < 0)
            return -1;                  /* more codes than there are bits for */
    }
    offset[1] = 0;
    for (int len = 1; len < 15; len++)
        offset[len + 1] = (uint16_t)(offset[len] + t->count[len]);
    for (int i = 0; i < n; i++)
        if (length[i])
            t->symbol[offset[length[i]]++] = (uint16_t)i;

    uint32_t code = 0;
    int at = 0;
    for (int len = 1; len <= QUICK; len++, code <<= 1)
        for (int k = 0; k < t->count[len]; k++, code++, at++) {
            uint32_t back = 0;          /* the code as it arrives: its first bit lowest */
            for (int b = 0; b < len; b++)
                back |= ((code >> b) & 1) << (len - 1 - b);
            for (; back < (1u << QUICK); back += 1u << len)
                t->quick[back] = (uint16_t)(t->symbol[at] | len << 9);
        }
    return 0;
}

static int symbol(struct inflate *s, const struct inflate_table *t)
{
    top_up(s, 15);
    uint16_t e = t->quick[s->bits & ((1u << QUICK) - 1)];

    if (e && (e >> 9) <= s->held) {
        s->bits >>= e >> 9;
        s->held -= e >> 9;
        return e & 511;
    }
    int code = 0, first = 0, index = 0;
    for (int len = 1; len < 16; len++) {
        code |= (int)take(s, 1);
        if (s->failed)
            break;
        int count = t->count[len];
        if (code - first < count)
            return t->symbol[index + code - first];
        index += count;
        first = (first + count) << 1;
        code <<= 1;
    }
    s->failed = 1;
    return -1;
}

/* the window is full, or the stream has ended: what is new goes out */
static uint32_t crc_table[8][256];

static void flush(struct inflate *s, uint32_t *check, int wrap)
{
    uint32_t n = s->wpos - s->flushed;
    const uint8_t *p = s->window + (s->flushed & 32767);

    if (!n || s->failed)
        return;
    if (wrap == 2) {
        uint32_t c = ~*check;
        uint32_t i = 0;
        for (; i + 8 <= n; i += 8) {
            uint32_t a = c ^ ((uint32_t)p[i] | (uint32_t)p[i + 1] << 8 | (uint32_t)p[i + 2] << 16 | (uint32_t)p[i + 3] << 24);
            c = crc_table[7][a & 255] ^ crc_table[6][(a >> 8) & 255] ^ crc_table[5][(a >> 16) & 255] ^ crc_table[4][a >> 24]
                ^ crc_table[3][p[i + 4]] ^ crc_table[2][p[i + 5]] ^ crc_table[1][p[i + 6]] ^ crc_table[0][p[i + 7]];
        }
        for (; i < n; i++)
            c = crc_table[0][(c ^ p[i]) & 255] ^ (c >> 8);
        *check = ~c;
    } else {
        uint32_t a = *check & 0xffff, b = *check >> 16;
        for (uint32_t i = 0; i < n;) {
            uint32_t run = n - i < 5000 ? n - i : 5000;
            for (uint32_t end = i + run; i < end; i++)
                b += a += p[i];
            a %= 65521;
            b %= 65521;
        }
        *check = b << 16 | a;
    }
    if (s->out(s->ctx, p, n))
        s->failed = 1;
    s->flushed = s->wpos;
}

static void crc_init(void)
{
    if (crc_table[0][1])
        return;
    for (uint32_t i = 0; i < 256; i++) {
        uint32_t c = i;
        for (int k = 0; k < 8; k++)
            c = c & 1 ? 0xedb88320u ^ (c >> 1) : c >> 1;
        crc_table[0][i] = c;
    }
    for (int t = 1; t < 8; t++)
        for (int i = 0; i < 256; i++)
            crc_table[t][i] = crc_table[0][crc_table[t - 1][i] & 255] ^ (crc_table[t - 1][i] >> 8);
}

static void block_codes(struct inflate *s, int type)
{
    static const uint8_t order[19] = { 16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15 };
    uint8_t length[320];
    int nlit = 288, ndist = 30;

    if (type == 1) {
        for (int i = 0; i < 288; i++)
            length[i] = i < 144 ? 8 : i < 256 ? 9 : i < 280 ? 7 : 8;
        memset(length + 288, 5, 30);
    } else {
        nlit = (int)take(s, 5) + 257;
        ndist = (int)take(s, 5) + 1;
        int ncode = (int)take(s, 4) + 4;
        memset(length, 0, 19);
        for (int i = 0; i < ncode; i++)
            length[order[i]] = (uint8_t)take(s, 3);
        if (nlit > 286 || ndist > 30 || build(&s->lit, length, 19)) {
            s->failed = 1;
            return;
        }
        for (int i = 0; i < nlit + ndist && !s->failed;) {
            int v = symbol(s, &s->lit), repeat = 1, what = v;
            if (v == 16) {
                repeat = 3 + (int)take(s, 2);
                what = i ? length[i - 1] : -1;
            } else if (v == 17) {
                repeat = 3 + (int)take(s, 3);
                what = 0;
            } else if (v == 18) {
                repeat = 11 + (int)take(s, 7);
                what = 0;
            }
            if (what < 0 || v < 0 || i + repeat > nlit + ndist) {
                s->failed = 1;
                return;
            }
            while (repeat--)
                length[i++] = (uint8_t)what;
        }
    }
    if (build(&s->lit, length, nlit) || build(&s->dist, length + nlit, ndist))
        s->failed = 1;
}

int inflate_run(struct inflate *s, int wrap, inflate_in in, inflate_out out, void *ctx)
{
    static const uint16_t len_base[29] = { 3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67,
                                           83, 99, 115, 131, 163, 195, 227, 258 };
    static const uint8_t len_more[29] = { 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5,
                                          5, 5, 5, 0 };
    static const uint16_t dist_base[30] = { 1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513,
                                            769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577 };
    static const uint8_t dist_more[30] = { 0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10,
                                           11, 11, 12, 12, 13, 13 };
    uint32_t check = wrap == 1 ? 1 : 0;
    int last;

    crc_init();
    s->in = in;
    s->out = out;
    s->ctx = ctx;
    s->at = s->have = s->wpos = s->flushed = 0;
    s->bits = 0;
    s->held = s->failed = 0;

    if (wrap == 1) {
        uint32_t cmf = take(s, 8), flg = take(s, 8);
        if ((cmf & 15) != 8 || (cmf * 256 + flg) % 31 || (flg & 32))
            return -1;
    } else {
        if (take(s, 8) != 0x1f || take(s, 8) != 0x8b || take(s, 8) != 8)
            return -1;
        uint32_t flg = take(s, 8);
        take(s, 32);                    /* time */
        take(s, 16);                    /* extra flags, system */
        if (flg & 4)
            for (uint32_t n = take(s, 16); n && !s->failed; n--)
                take(s, 8);
        if (flg & 8)
            while (take(s, 8) && !s->failed)
                ;
        if (flg & 16)
            while (take(s, 8) && !s->failed)
                ;
        if (flg & 2)
            take(s, 16);
    }

    do {
        last = (int)take(s, 1);
        int type = (int)take(s, 2);
        if (s->failed || type == 3)
            return -1;
        if (type == 0) {
            take(s, s->held & 7);
            uint32_t n = take(s, 16);
            if ((take(s, 16) ^ 0xffff) != n)
                return -1;
            while (n-- && !s->failed) {
                s->window[s->wpos++ & 32767] = (uint8_t)take(s, 8);
                if (!(s->wpos & 32767))
                    flush(s, &check, wrap);
            }
            continue;
        }
        block_codes(s, type);
        while (!s->failed) {
            int v = symbol(s, &s->lit);
            if (v < 256) {
                if (v < 0)
                    break;
                s->window[s->wpos++ & 32767] = (uint8_t)v;
                if (!(s->wpos & 32767))
                    flush(s, &check, wrap);
                continue;
            }
            if (v == 256)
                break;
            if (v > 285) {
                s->failed = 1;
                break;
            }
            uint32_t len = len_base[v - 257] + take(s, len_more[v - 257]);
            int d = symbol(s, &s->dist);
            if (d < 0 || d > 29) {
                s->failed = 1;
                break;
            }
            uint32_t dist = dist_base[d] + take(s, dist_more[d]);
            if (dist > s->wpos) {
                s->failed = 1;
                break;
            }
            while (len--) {
                s->window[s->wpos & 32767] = s->window[(s->wpos - dist) & 32767];
                if (!(++s->wpos & 32767))
                    flush(s, &check, wrap);
            }
        }
    } while (!last && !s->failed);

    flush(s, &check, wrap);
    take(s, s->held & 7);
    if (wrap == 1) {
        uint32_t want = 0;
        for (int i = 0; i < 4; i++)
            want = want << 8 | take(s, 8);
        if (want != check)
            return -1;
    } else {
        uint32_t crc = take(s, 32), size = take(s, 32);
        if (crc != check || size != s->wpos)
            return -1;
    }
    return s->failed ? -1 : 0;
}
