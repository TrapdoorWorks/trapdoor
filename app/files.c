/* SPDX-License-Identifier: GPL-2.0-only
 * The owner's files off stock and onto the stick (extract.c says which), the NAND only read; and the check of the stick.
 * Each runs as one call, which lets the rest of the program have its turn through app_pump().
 */
#include <string.h>
#include "backup.h"
#include "extract.h"
#include "files.h"
#include "files_stick.h"
#include "nand.h"
#include "restore.h"
#include "stock_items.h"
#include "store_h6.h"
#include "support.h"
#include "thea_nand.h"
#include "usb_h6.h"

/* for the check: ordinary memory nobody else uses, as it is too large to be the program's own */
#define CLAIMED     ((uint8_t *)0x49000000UL)   /* H6_CHECK_ROOM, 32 MB */
#define CACHE       ((uint8_t *)0x4b000000UL)   /* H6_CHECK_CACHE, 16 MB */

static int wanted, doing, running, stop, changed, percent = -1;
static char status[96];
static struct thea_ftl *ftl;
static h6_check_t found;
static int to_show;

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

static void want(int what)
{
    if (!running && !wanted) {
        wanted = what;
        stop = 0;
        to_show = 0;
        percent = -1;
        say("starting", 0);
    }
}

void files_start(void)
{
    want(FILES_EXPORT);
}

void files_check(int repair)
{
    want(repair ? FILES_REPAIR : FILES_CHECK);
}

const h6_check_t *files_found(void)
{
    return to_show ? &found : 0;
}

void files_found_done(void)
{
    to_show = 0;
}

int files_doing(void)
{
    return running ? doing : FILES_NOTHING;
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

/* "1234 files", with "s" only when it is not one */
static char *put_count(char *to, uint32_t n, const char *what)
{
    char r[12];
    int k = 0;

    for (uint32_t x = n; k == 0 || x; x /= 10)
        r[k++] = (char)('0' + x % 10);
    while (k)
        *to++ = r[--k];
    *to++ = ' ';
    while (*what)
        *to++ = *what++;
    if (n != 1)
        *to++ = 's';
    *to = 0;
    return to;
}

static int check_progress(const h6_check_t *so_far, int at)
{
    static uint64_t said;
    uint64_t hz, now = ticks();

    __asm__ volatile("mrs %0, CNTFRQ_EL0" : "=r"(hz));
    if (now - said > hz / 4) {                  /* each time, the whole screen is drawn again */
        char text[64];
        put_count(text, so_far->files, "file");
        if (strcmp(text, status) || at != percent) {
            percent = at;
            say(text, 0);
        }
        said = now;
    }
    breathe();
    return stop;
}

static void check(int repair)
{
    static const h6_check_io_t io = { usb_h6_disk, usb_h6_disk_flush, check_progress, CLAIMED, CACHE };
    char text[64];
    const char *why;

    if (!usb_h6_disk_sectors()) {
        say("put a USB stick in first", 0);
        return;
    }
    why = repair ? h6_check_repair(&io, &found) : h6_check(&io, &found);
    percent = -1;
    if (repair)
        h6_store_changed();
    kprintf("check: %d files, %d folders; marked %d, lost %d, unmarked %d, too long %d, copies differ %d, count %d, serious %d\n",
            (int)found.files, (int)found.folders, found.marked, (int)found.lost, (int)found.unmarked, (int)found.trims,
            (int)found.differ, found.count_wrong, (int)found.serious);
    if (found.serious)
        kprintf("check: %s: %s\n", found.where[0] ? found.where : "the stick", found.what);
    if (found.serious || (!repair && !why && h6_check_wanted(&found))) {
        status[0] = 0;
        to_show = 1;
    } else if (why) {
        say(stop ? "stopped: nothing was changed" : why, 0);
    } else {
        put_count(text, found.files, "file");
        say(repair ? "the stick is repaired: " : "the stick is in order: ", text);
    }
}

void files_step(void)
{
    if (!wanted || running || backup_running() || restore_running())
        return;
    doing = wanted;
    wanted = 0;
    running = 1;
    changed = 1;
    if (doing == FILES_EXPORT)
        run();
    else
        check(doing == FILES_REPAIR);
    running = 0;
    changed = 1;
    kprintf("%s: %s\n", doing == FILES_EXPORT ? "files" : "check", status);
}
