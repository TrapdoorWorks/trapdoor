/*
 * SPDX-License-Identifier: GPL-2.0-only
 *
 * Check the stick's file system, and repair what a stick pulled out too early leaves: see check_h6.c
 */
#ifndef CHECK_H6_H
#define CHECK_H6_H

#include <stdint.h>
#include "write_h6.h"

typedef struct {
    uint32_t files, folders;
    int marked;                 /* "not ejected": nothing is written to such a stick */
    /* what the repair puts right */
    uint32_t lost;              /* clusters marked taken that no file has */
    uint32_t unmarked;          /* exFAT: clusters of files that are marked free */
    uint32_t trims;             /* files whose chain goes on after their end */
    uint32_t differ;            /* FAT32: sectors in which the copies of the table differ */
    int count_wrong;            /* FAT32: the count of free clusters */
    uint64_t lost_bytes;
    /* what it does not: then nothing at all is repaired */
    uint32_t serious;
    const char *what;           /* the first of them, */
    char where[200];            /* and the file or folder, "" when it is none */
} h6_check_t;

typedef struct {
    write_raw_t raw;
    int (*flush)(void);         /* as usb_h6_disk_flush(), or 0. What it returns does not matter: many sticks refuse */
    /* called often. percent: of the part at work now, or -1. Not 0: stop, which only the looking heeds */
    int (*progress)(const h6_check_t *so_far, int percent);
    uint8_t *claimed;           /* a bit for each cluster of the stick: H6_CHECK_ROOM is enough for any */
    uint8_t *cache;             /* H6_CHECK_CACHE, for the table; aligned to 64 bytes, as is claimed */
} h6_check_io_t;

#define H6_CHECK_ROOM       (32u << 20)
#define H6_CHECK_CACHE      (16u << 20)

/* only the marks, a few sectors: 1 if the stick was not ejected or has had errors, so that nothing would write to it; 0;
 * -1 when they could not be read */
int h6_check_marked(write_raw_t raw);

/* look, and write nothing. 0 and what was found, or why it could not be done */
const char *h6_check(const h6_check_io_t *io, h6_check_t *found);

/*
 * Look again, repair, look once more, and only when nothing is left take the mark away. 0: the stick is sound. found
 * is what there was. With anything serious nothing is written. A power cut on the way leaves the stick marked, and
 * nothing worse than it was. Afterwards call share_open() again and h6_store_changed()
 */
const char *h6_check_repair(const h6_check_io_t *io, h6_check_t *found);

/* is there something the repair would do? */
int h6_check_wanted(const h6_check_t *found);

#endif
