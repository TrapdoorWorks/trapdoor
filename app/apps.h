/* SPDX-License-Identifier: GPL-2.0-only
 * The apps on a stick: trapdoor/apps/<folder>/app.txt (docs/apps.md). Plain C, the stick behind share_h6.c, so that
 * test/apps.sh can run it on a PC against a FAT image. */
#ifndef APPS_H
#define APPS_H

#define APPS_MOST   16
#define APP_NAME    40          /* characters of a name that are kept */

struct app {
    char folder[64], name[APP_NAME + 1], args[256];
    char kernel[200], initrd[200], dtb[200];      /* from the stick's top: app.txt gives them from the app's folder */
    int wired;                                    /* network=wired: it has no Wi-Fi */
};

/* Read them, after share_open(): how many, in the order of their folders' names. A folder is left out when its app.txt
 * has no name or no kernel, or the kernel is not in the folder. */
int apps_read(struct app *apps, int most);
#endif
