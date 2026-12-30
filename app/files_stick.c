/* SPDX-License-Identifier: GPL-2.0-only
 * See files_stick.h. */
#include <string.h>
#include "files_stick.h"
#include "share_h6.h"

#define TOP "TheA1200Export"

static write_raw_t disk;
static h6_job_t job;
static char why[64], path[200];

const char *files_stick_why(void)
{
    return why;
}

static int disk_read(uint32_t lba, uint32_t count, void *data)
{
    return disk(lba, count, data, 0);
}

static void add(const char *s)
{
    size_t n = strlen(path);

    while (*s && n < sizeof path - 1)
        path[n++] = *s++;
    path[n] = 0;
}

static int folder(const char *p)
{
    return h6_make_dir(disk, p, why, sizeof why);
}

static int begin(void *ctx, const char *in, const char *name)
{
    share_entry_t root, found;

    (void)ctx;
    path[0] = 0;
    add(TOP "/");
    add(in);
    if (folder(path))
        return -1;
    add("/");
    add(name);
    /* a file made here gets its name only when it is complete, so one that is there is whole */
    int r = -1;
    if (!share_open(disk_read)) {
        share_root(&root);
        r = share_lookup(&root, path, &found);
    }
    if (r) {
        if (r < 0)
            memcpy(why, "cannot read the stick", sizeof "cannot read the stick");
        return r < 0 ? -1 : 0;
    }
    return h6_stream_begin(&job, disk, path, why, sizeof why) ? -1 : 1;
}

static int put(void *ctx, const void *data, uint32_t count)
{
    (void)ctx;
    return h6_stream_write(&job, data, count, why, sizeof why);
}

static int end(void *ctx, int good)
{
    (void)ctx;
    if (good)
        return h6_stream_end(&job, why, sizeof why);
    h6_job_cancel(&job);
    return 0;
}

int files_stick_open(struct extract_io *io, write_raw_t raw)
{
    disk = raw;
    why[0] = 0;
    io->begin = begin;
    io->write = put;
    io->end = end;
    return folder(TOP) ? -1 : 0;
}
