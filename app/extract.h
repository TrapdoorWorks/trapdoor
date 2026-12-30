/* SPDX-License-Identifier: GPL-2.0-only
 * The owner's files off the stock system: Kickstarts, disk images, built-in games, and stock's kernel and ramdisk.
 * Plain C with nothing of the hardware in it, so that test/extract.sh can run it on a PC against a backup. */
#ifndef EXTRACT_H
#define EXTRACT_H
#include <stdint.h>

struct extract_io {
    void *ctx;
    /* bytes of stock's "rootfs" (which 0) or "boot" (which 1) partition: 0, or -1 */
    int (*read)(void *ctx, int which, uint64_t offset, void *data, uint32_t count);
    /* a new file folder/name: 1 go on, 0 it is there already and is left alone, -1 trouble */
    int (*begin)(void *ctx, const char *folder, const char *name);
    int (*write)(void *ctx, const void *data, uint32_t count);        /* 0, or -1 (also: stop) */
    int (*end)(void *ctx, int good);                                  /* 0, or -1 */
    void (*say)(void *ctx, const char *text, int percent);            /* what is going on; percent -1: none */
};

struct extract_tally {
    int copied, there, lost;        /* files written, left as they were, not copied */
};

/* NULL when everything wanted was copied (or was there), else why not */
const char *extract_run(const struct extract_io *io, struct extract_tally *tally);
#endif
