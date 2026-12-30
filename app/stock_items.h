/* SPDX-License-Identifier: GPL-2.0-only
 * What it takes to start stock, taken out of the machine's own NAND and made ready: nothing here touches hardware, so
 * it also builds on a PC, where test/stock_items.sh holds it against a backup. */
#ifndef STOCK_ITEMS_H
#define STOCK_ITEMS_H
#include <stdint.h>
#include "thea_nand.h"

#define STOCK_PACKAGE_MAX   0x200000u
#define STOCK_BOOT0_MAX     0xc000u
#define STOCK_UBOOT_SIZE    0xc0000u    /* what stock-fel/stub.S copies */
#define STOCK_MONITOR_SIZE  0xc2dcu
#define STOCK_SCP_SRAM      0x18000u
#define STOCK_SCP_DRAM      0x4000u

/* one page of the chip, descrambled and repaired: its 2048 data bytes; 0, or -1 */
typedef int (*stock_page_fn)(uint32_t row, uint8_t *data);

struct stock_items {
    const uint8_t *uboot, *monitor, *dtb, *soc_cfg, *scp, *boot0;   /* inside the two buffers */
    uint32_t dtb_size, soc_cfg_size, scp_size;
    int package_copy, boot0_copy;
};

/* the pieces of the above that Install works with: the sum boot0 checks (with the sum's own place at byte `at`), an
 * item of a package by name, and whether a package is stock 1.0.5's (fills the items), NULL or why not */
uint32_t stock_sum(const uint8_t *p, uint32_t size, uint32_t at);
const uint8_t *stock_item(const uint8_t *package, const char *name, uint32_t *size);
const char *stock_package_check(const uint8_t *package, struct stock_items *out);

/* Fill the two buffers (STOCK_PACKAGE_MAX and STOCK_BOOT0_MAX bytes) from the chip, check them and patch U-Boot and
 * the monitor in place. NULL, or why stock cannot be started. */
const char *stock_items_read(stock_page_fn read, uint8_t *package, uint8_t *boot0, struct stock_items *out);
/* Stock's system itself, behind its flash layer: the partition table, and an Android boot image at the start of
 * "boot". NULL, or why not. A boot package can outlive the system, and stock's U-Boot must not be let loose on a NAND
 * that holds something else: it erases blocks by itself. The flash layer's map is kept, and made only once. */
const char *stock_system_check(thea_read_raw_fn read);
/* the flash layer stock_system_check() opened; only after it has said NULL */
struct thea_ftl *stock_system_ftl(void);
#endif
