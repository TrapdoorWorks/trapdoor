/* SPDX-License-Identifier: GPL-2.0-only
 * Stock's boot package ('sunxi-package': U-Boot, monitor, device tree, ...) and boot0, read from their places on the
 * NAND. Each carries a checksum, and only a copy whose sum is right is used. */
#include <string.h>
#include "stock_items.h"

#define STAMP           0x5f0a6c39u     /* stands where the sum is while it is made */
#define PPB             64
#define DATA            2048
#define PACKAGE_BLOCK   8               /* copies start every 10 blocks from here */
#define PACKAGE_COPIES  5
#define ITEM_FIRST      0x3c
#define ITEM_SIZE       0x170

static uint32_t word(const uint8_t *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static void put_word(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}

/* the sum of all words, with the stamp where the stored sum is */
uint32_t stock_sum(const uint8_t *p, uint32_t size, uint32_t at)
{
    uint32_t s = 0;

    for (uint32_t i = 0; i + 4 <= size; i += 4)
        s += i == at ? STAMP : word(p + i);
    return s;
}

static int read_package(stock_page_fn read, uint32_t row, uint8_t *to)
{
    if (read(row, to) || memcmp(to, "sunxi-package", 14))
        return -1;
    uint32_t size = word(to + 0x24);
    if (size < DATA || size > STOCK_PACKAGE_MAX || size % DATA)
        return -1;
    for (uint32_t i = 1; i < size / DATA; i++)
        if (read(row + i, to + (size_t)i * DATA))
            return -1;
    return stock_sum(to, size, 0x14) == word(to + 0x14) ? 0 : -1;
}

const uint8_t *stock_item(const uint8_t *package, const char *name, uint32_t *size)
{
    uint32_t n = word(package + 0x20), total = word(package + 0x24);

    for (uint32_t i = 0; i < n && i < 16; i++) {
        const uint8_t *r = package + ITEM_FIRST + i * ITEM_SIZE;
        size_t len = strlen(name);
        if (memcmp(r + 4, name, len + 1))
            continue;
        uint32_t off = word(r + 68), ln = word(r + 72);
        if (off > total || ln > total - off)
            return 0;
        *size = ln;
        return package + off;
    }
    return 0;
}

/* boot0 has 1 KB in each of 48 pages, and several copies; the third of a block pair is cut off by the next pair */
static int read_boot0(stock_page_fn read, uint8_t *to, uint8_t *page, int *copy)
{
    static const uint16_t starts[] = { 0, 48, 128, 176, 256, 304, 384, 432 };

    for (int c = 0; c < 8; c++) {
        int i;
        for (i = 0; i < 48; i++) {
            if (read(starts[c] + i, page))
                break;
            memcpy(to + i * 1024, page, 1024);
        }
        uint32_t size = word(to + 16);
        if (i < 48 || memcmp(to + 4, "eGON.BT0", 8) || size < 1024 || size > STOCK_BOOT0_MAX || size % 4)
            continue;
        if (stock_sum(to, size, 12) == word(to + 12)) {
            *copy = c;
            return 0;
        }
    }
    return -1;
}

/* mov r0, #0 ; bx lr */
static const uint8_t RETURN0[8] = { 0x00, 0x00, 0xa0, 0xe3, 0x1e, 0xff, 0x2f, 0xe1 };

/* NULL if this package is stock 1.0.5's: the items are there, with the instructions expected where we patch */
const char *stock_package_check(const uint8_t *package, struct stock_items *out)
{
    uint32_t uboot_size = 0, monitor_size = 0;

    out->uboot = stock_item(package, "u-boot", &uboot_size);
    out->monitor = stock_item(package, "monitor", &monitor_size);
    out->dtb = stock_item(package, "dtb", &out->dtb_size);
    out->soc_cfg = stock_item(package, "soc-cfg", &out->soc_cfg_size);
    out->scp = stock_item(package, "scp", &out->scp_size);
    if (!out->uboot || !out->monitor || !out->dtb || !out->soc_cfg || !out->scp)
        return "the boot package is not THE A1200's";

    /* the offsets of stock 1.0.5 (stock-fel/prepare.py) */
    const uint8_t *u = out->uboot, *m = out->monitor;
    if (uboot_size != STOCK_UBOOT_SIZE || word(u + 0x9010) != 0xe92d4038u || word(u + 0x7b34) != 0xe92d4008u
        || monitor_size != STOCK_MONITOR_SIZE || word(m + 0x7ec) != 0xb9000002u)
        return "only THE A1200 version 1.0.5 can be started";
    if (out->scp_size <= STOCK_SCP_SRAM || out->scp_size > STOCK_SCP_SRAM + STOCK_SCP_DRAM
        || out->dtb_size > 0x100000 || out->soc_cfg_size > 0x100000)
        return "the boot package is not THE A1200's";
    return 0;
}

const char *stock_items_read(stock_page_fn read, uint8_t *package, uint8_t *boot0, struct stock_items *out)
{
    static uint8_t page[DATA];
    const char *why = "no whole boot package on the NAND";
    int c;

    /* the first copy that is whole and is stock's: one of them may have been replaced by another boot loader */
    for (c = 0; c < PACKAGE_COPIES; c++) {
        if (read_package(read, (uint32_t)(PACKAGE_BLOCK + 10 * c) * PPB, package))
            continue;
        why = stock_package_check(package, out);
        if (!why)
            break;
    }
    if (why)
        return why;
    out->package_copy = c;

    if (read_boot0(read, boot0, page, &out->boot0_copy))
        return "no whole boot0 on the NAND";
    out->boot0 = boot0;

    /* two functions of U-Boot made to return at once, and the monitor's one write that hangs the bus */
    uint8_t *u = (uint8_t *)out->uboot, *m = (uint8_t *)out->monitor;

    memcpy(u + 0x9010, RETURN0, 8);             /* rewriting boot0 in the NAND */
    memcpy(u + 0x7b34, RETURN0, 8);             /* waiting for the helper processor */
    put_word(u + 12, stock_sum(u, STOCK_UBOOT_SIZE, 12));
    put_word(m + 0x7ec, 0xd503201fu);           /* nop */
    /* boot0's DRAM parameters go into the helper processor's firmware, as boot0 does it */
    memcpy((uint8_t *)out->scp + 0x4008, boot0 + 0x38, 0x80);
    return 0;
}

static struct thea_ftl ftl;

struct thea_ftl *stock_system_ftl(void)
{
    return &ftl;
}

const char *stock_system_check(thea_read_raw_fn read)
{
    static int opened;
    uint8_t magic[8];

    if (!opened) {
        if (thea_ftl_open(&ftl, read, 0, 0, THEA_SCAN_FOOTER))
            return "the NAND's file system cannot be read";
        opened = 1;
    }
    const struct thea_part *boot = thea_ftl_find_part(&ftl, "boot"), *root = thea_ftl_find_part(&ftl, "rootfs");
    if (!boot || !root || thea_ftl_read(&ftl, boot->offset, magic, 8) || memcmp(magic, "ANDROID!", 8))
        return "THE A1200 is not on the NAND";
    return 0;
}
