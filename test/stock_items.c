/* SPDX-License-Identifier: GPL-2.0-only
 * stock_items.c on a PC, reading a backup instead of the chip; writes what stock-fel/prepare.py makes. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "stock_items.h"
#include "thea_nand.h"

static FILE *chip;
void *thea_alloc(size_t n) { return malloc(n); }        /* thea_nand.c asks for it; unused here */

static int read_page(uint32_t row, uint8_t *data)
{
    static uint8_t raw[THEA_RAW176], plain[THEA_RAW176];

    if (fseek(chip, (long)row * THEA_RAW176, SEEK_SET) || fread(raw, 1, sizeof raw, chip) != sizeof raw)
        return -1;
    /* boot0's pages carry no parity: the decode "fails" and leaves them descrambled, and boot0's own sum judges them */
    int n = thea_page_decode176(raw, row % 64, plain);
    memcpy(data, plain, 2048);
    return n == -1 && row >= 8 * 64 ? -1 : 0;
}

static int read_raw(void *ctx, uint32_t row, uint8_t *raw)
{
    (void)ctx;
    return fseek(chip, (long)row * THEA_RAW176, SEEK_SET) || fread(raw, 1, THEA_RAW176, chip) != THEA_RAW176;
}

static void save(const char *dir, const char *name, const void *p, size_t n)
{
    char path[512];
    snprintf(path, sizeof path, "%s/%s", dir, name);
    FILE *f = fopen(path, "wb");
    fwrite(p, 1, n, f);
    fclose(f);
}

int main(int argc, char **argv)
{
    static uint8_t package[STOCK_PACKAGE_MAX], boot0[STOCK_BOOT0_MAX], dram[STOCK_SCP_DRAM];
    struct stock_items s;

    if (argc != 3 || !(chip = fopen(argv[1], "rb")))
        return 2;
    thea_nand_init();
    const char *why = stock_system_check(read_raw);
    if (why) {
        puts(why);
        return 1;
    }
    puts("stock's system is there");
    why = stock_items_read(read_page, package, boot0, &s);
    if (why) {
        puts(why);
        return 1;
    }
    printf("boot package copy %d, boot0 copy %d\n", s.package_copy, s.boot0_copy);
    memcpy(dram, s.scp + STOCK_SCP_SRAM, s.scp_size - STOCK_SCP_SRAM);
    save(argv[2], "stock-u-boot.bin", s.uboot, STOCK_UBOOT_SIZE);
    save(argv[2], "monitor-nodma.bin", s.monitor, STOCK_MONITOR_SIZE);
    save(argv[2], "stock-dtb.bin", s.dtb, s.dtb_size);
    save(argv[2], "soc-cfg.bin", s.soc_cfg, s.soc_cfg_size);
    save(argv[2], "scp-sram.bin", s.scp, STOCK_SCP_SRAM);
    save(argv[2], "scp-dram.bin", dram, sizeof dram);
    return 0;
}
