/* SPDX-License-Identifier: GPL-2.0-only
 * The boot package as it lies on the NAND, taken apart and put together for Install: nothing here touches hardware, so
 * it also builds on a PC, where test/package.sh holds it against a backup. */
#ifndef PACKAGE_H
#define PACKAGE_H
#include <stdint.h>
#include "stock_items.h"

#define PACKAGE_FIRST   8               /* the block of the first copy, the one Install changes */
#define PACKAGE_BLOCKS  10              /* and from one copy to the next */
#define PACKAGE_COPIES  5
#define PACKAGE_PAGES   (PACKAGE_BLOCKS * 64)
#define PACKAGE_RAW     ((uint32_t)PACKAGE_PAGES * THEA_RAW176)

/* The package on a copy's 10 raw blocks, repaired, into package (STOCK_PACKAGE_MAX) with each page's tag: NULL if it is
 * whole, or why not. Call thea_nand_init() first. */
const char *package_read(const uint8_t *raw, uint8_t *package, uint8_t (*tags)[8]);
/* stock 1.0.5's, or one Install made (the u-boot item begins with 4 KB of zeros) */
int package_is_stock(const uint8_t *package);
int package_is_ours(const uint8_t *package);
/* put our boot loader and monitor in a stock package, in place, and set its sum: NULL, or why not */
const char *package_make(uint8_t *package, const uint8_t *loader, uint32_t loader_size, const uint8_t *monitor,
                         uint32_t monitor_size);
/* encode the package's pages into raw, which holds the copy it came from: pages behind the package stay */
void package_encode(const uint8_t *package, const uint8_t (*tags)[8], uint8_t *raw);
#endif
