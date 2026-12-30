/* SPDX-License-Identifier: GPL-2.0-only
 * common/copy_h6.h for tests on a PC, which cannot take its AArch64 instructions. */
#ifndef COPY_H6_H
#define COPY_H6_H
#include <string.h>
static inline void h6_copy(void *to, const void *from, size_t n) { memcpy(to, from, n); }
#endif
