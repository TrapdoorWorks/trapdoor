/* SPDX-License-Identifier: GPL-2.0-only
 * app/apps.c on a PC against a FAT image: prints what it would list. */
#include <stdint.h>
#include <stdio.h>
#include "apps.h"
#include "share_h6.h"

static FILE *stick;

static int sectors(uint32_t lba, uint32_t count, void *data)
{
    return fseek(stick, (long)lba * 512, SEEK_SET) || fread(data, 512, count, stick) != count ? -1 : 0;
}

int main(int argc, char **argv)
{
    static struct app apps[APPS_MOST];

    if (argc != 2 || !(stick = fopen(argv[1], "rb")) || share_open(sectors))
        return 2;
    int n = apps_read(apps, APPS_MOST);
    for (int i = 0; i < n; i++)
        printf("%s|%s|%s|%s|%s%s\n", apps[i].folder, apps[i].name, apps[i].kernel, apps[i].initrd, apps[i].args,
               apps[i].wired ? "|wired" : "");
    return 0;
}
