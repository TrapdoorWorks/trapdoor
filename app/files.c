/* SPDX-License-Identifier: GPL-2.0-only
 * The owner's files off stock and onto the stick (extract.c says which). The NAND is only read. It runs as one call,
 * which lets the rest of the program have its turn through app_pump().
 */
#include <string.h>
#include "backup.h"
#include "extract.h"
#include "files.h"
#include "files_stick.h"
#include "nand.h"
#include "restore.h"
#include "stock_items.h"
#include "support.h"
#include "thea_nand.h"
#include "usb_h6.h"

static int wanted, running, stop, changed, percent = -1;
static char status[96];
static struct thea_ftl *ftl;

static void say(const char *a, const char *b)
{
    unsigned n = 0;

    while (*a && n < sizeof status - 1)
        status[n++] = *a++;
    while (b && *b && n < sizeof status - 1)
        status[n++] = *b++;
    status[n] = 0;
    changed = 1;
}

void files_start(void)
{
    if (!running && !wanted) {
        wanted = 1;
        percent = -1;
        say("starting", 0);
    }
}

void files_stop(void)
{
    stop = 1;
}

int files_running(void)
{
    return running;
}

int files_percent(void)
{
    return percent;
}

const char *files_status(void)
{
    return status;
}

void files_forget(void)
{
    if (!running && !wanted && status[0])
        status[0] = 0, changed = 1;
}

int files_changed(void)
{
    int was = changed;
    changed = 0;
    return was;
}

static uint64_t ticks(void)
{
    uint64_t t;
    __asm__ volatile("mrs %0, CNTPCT_EL0" : "=r"(t));
    return t;
}

/* the others' turn, fifty times a second at most */
static void breathe(void)
{
    static uint64_t last;
    uint64_t hz, now = ticks();

    __asm__ volatile("mrs %0, CNTFRQ_EL0" : "=r"(hz));
    if (now - last >= hz / 50) {
        last = now;
        app_pump();
    }
}

static int read_raw(void *ctx, uint32_t row, uint8_t *raw)
{
    (void)ctx;
    return nand_read(row, raw);
}

static int part_read(void *ctx, int which, uint64_t at, void *data, uint32_t count)
{
    const struct thea_part *p = thea_ftl_find_part(ftl, which ? "boot" : "rootfs");

    (void)ctx;
    breathe();
    if (stop || !p || at + count > p->size || thea_ftl_read(ftl, p->offset + at, data, count))
        return -1;
    return 0;
}

static int (*stick_write)(void *ctx, const void *data, uint32_t count);

static int write_and_breathe(void *ctx, const void *data, uint32_t count)
{
    breathe();
    return stop ? -1 : stick_write(ctx, data, count);
}

static void progress(void *ctx, const char *text, int done)
{
    (void)ctx;
    if (done != percent || strcmp(status, text)) {
        percent = done;
        say(text, 0);
    }
    breathe();
}

static void run(void)
{
    struct extract_io io = { 0, part_read, 0, 0, 0, progress };
    struct extract_tally t;
    const char *why;
    uint8_t id[8];

    if (!usb_h6_disk_sectors()) {
        say("put a USB stick in first", 0);
        return;
    }
    if ((why = nand_open(id))) {
        say(why, 0);
        return;
    }
    thea_nand_init();
    if ((why = stock_system_check(read_raw))) {
        say(why, 0);
        return;
    }
    ftl = stock_system_ftl();
    if (files_stick_open(&io, usb_h6_disk)) {
        say("stick: ", files_stick_why());
        return;
    }
    stick_write = io.write;
    io.write = write_and_breathe;
    kprintf("files: copying to the stick\n");
    why = extract_run(&io, &t);
    kprintf("files: %d copied, %d there already, %d lost: %s\n", t.copied, t.there, t.lost, why ? why : "done");
    usb_h6_disk_flush();
    percent = -1;
    if (stop)
        say("stopped: what was copied is on the stick", 0);
    else if (why && files_stick_why()[0])
        say("stick: ", files_stick_why());
    else if (why)
        say(why, 0);
    else if (!t.copied)
        say("they are all on the stick already", 0);
    else
        say("copied to TheA1200Export. they are yours: do not share them", 0);
}

void files_step(void)
{
    if (!wanted || running || backup_running() || restore_running())
        return;
    wanted = 0;
    stop = 0;
    running = 1;
    changed = 1;
    run();
    running = 0;
    changed = 1;
    kprintf("files: %s\n", status);
}
