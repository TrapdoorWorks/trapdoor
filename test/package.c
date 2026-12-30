/* SPDX-License-Identifier: GPL-2.0-only
 * app/package.c on a PC against a backup: install into a copy of the first package's blocks, take it apart again, and
 * remove. usage: package <backup.raw> <loader> <monitor> [out: the backup with our package in it] */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "package.h"

void *thea_alloc(size_t n) { return malloc(n); }

static void die(const char *why) { puts(why); exit(1); }

static uint32_t load(const char *path, uint8_t *to, uint32_t room)
{
    FILE *f = fopen(path, "rb");
    if (!f)
        die("cannot open a file");
    uint32_t n = (uint32_t)fread(to, 1, room, f);
    fclose(f);
    return n;
}

static uint8_t first[PACKAGE_RAW], source[PACKAGE_RAW], made[PACKAGE_RAW];
static uint8_t package[STOCK_PACKAGE_MAX], again[STOCK_PACKAGE_MAX], loader[0xc0000], monitor[0x20000];
static uint8_t tags[PACKAGE_PAGES][8], tags2[PACKAGE_PAGES][8];

static int differing(const uint8_t *a, const uint8_t *b)
{
    int n = 0;
    for (int k = 0; k < PACKAGE_BLOCKS; k++)
        n += memcmp(a + (size_t)k * 64 * THEA_RAW176, b + (size_t)k * 64 * THEA_RAW176, 64 * THEA_RAW176) != 0;
    return n;
}

int main(int argc, char **argv)
{
    FILE *chip;
    const char *why;

    if (argc < 4 || !(chip = fopen(argv[1], "rb")))
        return 2;
    thea_nand_init();
    for (int c = 0; c < 2; c++) {
        if (fseek(chip, (long)(PACKAGE_FIRST + c * PACKAGE_BLOCKS) * 64 * THEA_RAW176, SEEK_SET) ||
            fread(c ? source : first, 1, PACKAGE_RAW, chip) != PACKAGE_RAW)
            die("short read");
    }
    fclose(chip);

    if ((why = package_read(source, package, tags)))
        die(why);
    printf("copy 2: stock %d, ours %d\n", package_is_stock(package), package_is_ours(package));

    /* remove: copy 2 encoded again must be what the chip has on copy 1 */
    memcpy(made, source, PACKAGE_RAW);
    package_encode(package, (const uint8_t (*)[8])tags, made);
    printf("remove gives copy 1 back: %d of %d blocks differ\n", differing(made, first), PACKAGE_BLOCKS);

    uint32_t ln = load(argv[2], loader, sizeof loader), mn = load(argv[3], monitor, sizeof monitor);
    if ((why = package_make(package, loader, ln, monitor, mn)))
        die(why);
    memcpy(made, source, PACKAGE_RAW);
    package_encode(package, (const uint8_t (*)[8])tags, made);
    printf("install: %d of %d blocks differ\n", differing(made, first), PACKAGE_BLOCKS);
    if ((why = package_read(made, again, tags2)))
        die(why);
    printf("installed: stock %d, ours %d, tags kept %d\n", package_is_stock(again), package_is_ours(again),
           !memcmp(tags, tags2, sizeof(uint8_t[8]) * (*(uint32_t *)(again + 0x24) / 2048)));
    uint32_t size = 0;
    const uint8_t *u = stock_item(again, "u-boot", &size);
    printf("loader in place %d, ", !memcmp(u + 0x1000, loader, ln));
    u = stock_item(again, "monitor", &size);
    printf("monitor in place %d\n", !memcmp(u, monitor, mn));
    printf("too large a loader: %s\n", package_make(again, loader, 0xc0000, monitor, mn));
    if (argc > 4) {
        FILE *f = fopen(argv[4], "r+b");
        if (!f || fseek(f, (long)PACKAGE_FIRST * 64 * THEA_RAW176, SEEK_SET) ||
            fwrite(made, 1, PACKAGE_RAW, f) != PACKAGE_RAW)
            die("cannot write the result");
        fclose(f);
    }
    return 0;
}
