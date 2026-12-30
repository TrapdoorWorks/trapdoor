/* SPDX-License-Identifier: GPL-2.0-only
 *
 * Copying a stick's data. The USB buffer is not cached, so every load from it goes to memory: a byte at a time that was
 * half of a comparison's five minutes. Where both ends are on 8 bytes, 64 go at a time.
 */
#ifndef COPY_H6_H
#define COPY_H6_H

#include <stddef.h>
#include <stdint.h>

static inline void h6_copy(void *to, const void *from, size_t n)
{
    uint8_t *t = to;
    const uint8_t *f = from;

    if (!(((uintptr_t)t | (uintptr_t)f) & 7)) {
        uint64_t a, b, c, d;
        for (; n >= 64; n -= 64)
            __asm__ volatile("ldp %2, %3, [%1], #16; ldp %4, %5, [%1], #16; stp %2, %3, [%0], #16; stp %4, %5, [%0], #16;"
                             "ldp %2, %3, [%1], #16; ldp %4, %5, [%1], #16; stp %2, %3, [%0], #16; stp %4, %5, [%0], #16"
                             : "+r"(t), "+r"(f), "=&r"(a), "=&r"(b), "=&r"(c), "=&r"(d) :: "memory");
    }
    while (n--)
        *t++ = *f++;
}

#endif
