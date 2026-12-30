/* SPDX-License-Identifier: GPL-2.0-only
 * app/extract.c on a PC, reading a backup instead of the chip and writing into a folder, or, when the second name ends
 * in .img, onto that FAT32 or exFAT image the way trapdoor writes a stick (app/files_stick.c). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include "extract.h"
#include "thea_nand.h"
#include "files_stick.h"

static FILE *chip, *out;
static struct thea_ftl ftl;
static const char *top;
static char path[512];
static FILE *stick;

static int sectors(uint32_t lba, uint32_t count, void *data, int write)
{
    if (fseek(stick, (long)lba * 512, SEEK_SET))
        return -1;
    return (write ? fwrite(data, 512, count, stick) : fread(data, 512, count, stick)) == count ? 0 : -1;
}

void *thea_alloc(size_t n) { return malloc(n); }

static int raw(void *ctx, uint32_t row, uint8_t *to)
{
    (void)ctx;
    return fseek(chip, (long)row * THEA_RAW176, SEEK_SET) || fread(to, 1, THEA_RAW176, chip) != THEA_RAW176;
}

static int part_read(void *ctx, int which, uint64_t at, void *data, uint32_t n)
{
    const struct thea_part *p = thea_ftl_find_part(&ftl, which ? "boot" : "rootfs");
    (void)ctx;
    return !p || at + n > p->size || thea_ftl_read(&ftl, p->offset + at, data, n) ? -1 : 0;
}

static int begin(void *ctx, const char *folder, const char *name)
{
    struct stat st;
    (void)ctx;
    snprintf(path, sizeof path, "%s/%s", top, folder);
    mkdir(path, 0777);
    snprintf(path, sizeof path, "%s/%s/%s", top, folder, name);
    if (!stat(path, &st))
        return 0;
    out = fopen(path, "wb");
    return out ? 1 : -1;
}

static int put(void *ctx, const void *d, uint32_t n) { (void)ctx; return fwrite(d, 1, n, out) == n ? 0 : -1; }
static int end(void *ctx, int good) { (void)ctx; if (!good) printf("LOST %s\n", path); return fclose(out) ? -1 : 0; }
static void say(void *ctx, const char *t, int percent) { (void)ctx; (void)t; (void)percent; }

int main(int argc, char **argv)
{
    struct extract_io io = { 0, part_read, begin, put, end, say };
    struct extract_tally t;

    if (argc != 3 || !(chip = fopen(argv[1], "rb")))
        return 2;
    top = argv[2];
    size_t n = strlen(top);
    if (n > 4 && !strcmp(top + n - 4, ".img")) {
        if (!(stick = fopen(top, "r+b")) || files_stick_open(&io, sectors)) {
            printf("stick: %s\n", files_stick_why());
            return 2;
        }
    } else {
        mkdir(top, 0777);
    }
    thea_nand_init();
    if (thea_ftl_open(&ftl, raw, 0, 0, THEA_SCAN_FOOTER))
        return 2;
    const char *why = extract_run(&io, &t);
    printf("%d copied, %d there already, %d lost: %s\n", t.copied, t.there, t.lost, why ? why : "done");
    if (why && stick)
        printf("stick: %s\n", files_stick_why());
    return why != 0;
}
