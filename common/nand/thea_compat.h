/* SPDX-License-Identifier: Dual MIT/GPL
 * What thea_nand.c needs of its surroundings, here with no C library: main.c has the string functions, and memory is
 * handed out from a fixed stretch of DRAM and never taken back (only the file system map asks for any). */
#ifndef THEA_COMPAT_H
#define THEA_COMPAT_H
#include <stddef.h>
#include <string.h>
void *thea_alloc(size_t n);
#define THEA_ALLOC(n)  thea_alloc(n)
#define THEA_FREE(p)   ((void)(p))
#define THEA_POP8(x)   __builtin_popcount(x)
#endif
