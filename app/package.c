/* SPDX-License-Identifier: GPL-2.0-only
 * The boot package ('sunxi-package') as raw pages: see package.h and docs/install.md. boot0 takes a copy only if the
 * sum of its words is the one at +0x14; the items' places come from the table in its header and are kept. */
#include <string.h>
#include "package.h"

#define DATA        2048
#define UBOOT_PAD   0x1000u     /* boot0 writes flags here; our U-Boot is linked behind it */

static uint32_t word(const uint8_t *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

const char *package_read(const uint8_t *raw, uint8_t *package, uint8_t (*tags)[8])
{
    static uint8_t plain[THEA_RAW176];
    uint32_t pages = 1, size = 0;

    for (uint32_t k = 0; k < pages; k++) {
        if (thea_page_decode176(raw + (size_t)k * THEA_RAW176, k % 64, plain) == THEA_PAGE_BAD_ECC)
            return "a page of the boot package cannot be read";
        memcpy(package + (size_t)k * DATA, plain, DATA);
        memcpy(tags[k], plain + DATA, 8);
        if (!k) {
            if (memcmp(package, "sunxi-package", 14))
                return "there is no boot package there";
            size = word(package + 0x24);
            if (size < DATA || size > STOCK_PACKAGE_MAX || size % DATA || size / DATA > PACKAGE_PAGES)
                return "the boot package has no size that fits";
            pages = size / DATA;
        }
    }
    return stock_sum(package, size, 0x14) == word(package + 0x14) ? 0 : "the boot package's sum is wrong";
}

int package_is_stock(const uint8_t *package)
{
    struct stock_items items;

    return !stock_package_check(package, &items);
}

int package_is_ours(const uint8_t *package)
{
    uint32_t size = 0;
    const uint8_t *u = stock_item(package, "u-boot", &size);

    if (!u || size <= UBOOT_PAD)
        return 0;
    for (uint32_t i = 0; i < UBOOT_PAD; i++)
        if (u[i])
            return 0;
    return 1;
}

const char *package_make(uint8_t *package, const uint8_t *loader, uint32_t loader_size, const uint8_t *monitor,
                         uint32_t monitor_size)
{
    uint32_t uboot_size = 0, slot = 0, scp_size = 0;
    uint8_t *u = (uint8_t *)stock_item(package, "u-boot", &uboot_size);
    uint8_t *m = (uint8_t *)stock_item(package, "monitor", &slot);
    uint8_t *s = (uint8_t *)stock_item(package, "scp", &scp_size);

    if (!u || !m || !s)
        return "the boot package lacks an item";
    if (!loader_size || uboot_size < UBOOT_PAD || loader_size > uboot_size - UBOOT_PAD)
        return "the boot loader does not fit";
    if (!monitor_size || monitor_size > slot)
        return "the monitor does not fit";
    memset(u, 0, uboot_size);
    memcpy(u + UBOOT_PAD, loader, loader_size);
    memset(m, 0, slot);
    memcpy(m, monitor, monitor_size);
    memset(s, 0, scp_size);             /* stock's helper firmware is not wanted with our BL31 */

    uint32_t sum = stock_sum(package, word(package + 0x24), 0x14);
    for (int i = 0; i < 4; i++)
        package[0x14 + i] = (uint8_t)(sum >> (8 * i));
    return 0;
}

void package_encode(const uint8_t *package, const uint8_t (*tags)[8], uint8_t *raw)
{
    uint32_t pages = word(package + 0x24) / DATA;

    for (uint32_t k = 0; k < pages; k++)
        thea_page_encode176(package + (size_t)k * DATA, tags[k], k % 64, raw + (size_t)k * THEA_RAW176);
}
