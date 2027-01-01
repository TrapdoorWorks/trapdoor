/* SPDX-License-Identifier: GPL-2.0-only
 *
 * Install and Remove (docs/install.md). Only blocks 8 to 17 are ever written: the first copy of stock's boot package,
 * which boot0 takes first. What goes there is made from one of the other copies on the NAND, which must hold stock
 * 1.0.5's package: with our loader and monitor from the stick in it, or, to remove, as it is. Block 8 is erased first
 * and written last, so that a copy half written has no package in it and boot0 takes the next one.
 *
 * Install also wants a backup of this machine on the stick: whole by its sum, and with the same other four copies.
 */
#include <string.h>
#include "install.h"
#include "backup.h"
#include "backup_int.h"
#include "console.h"
#include "nand.h"
#include "package.h"
#include "restore.h"
#include "sha256.h"
#include "share_h6.h"
#include "support.h"
#include "usb_h6.h"

#define BLOCK_RAW   (NAND_PPB * NAND_PAGE)
#define BOOT        "trapdoor/boot/"

static enum { IDLE, ASKED, SOURCE, CURRENT, FILES, FIND, HASH, DIFFER, READY, WRITE } state;
static int removing, percent, planned = -1;
static uint32_t at, copy, backup, todo, done;
static uint8_t need[PACKAGE_BLOCKS];
/* too large to be the program's own: in memory of their own, 0x47000000 to 0x48000000, which nothing else uses */
#define AREA            0x47000000UL
#define source          ((uint8_t *)AREA)                   /* the stock copy, then what is to be written */
#define current         ((uint8_t *)(AREA + 0x200000UL))    /* what blocks 8 to 17 hold */
#define package         ((uint8_t *)(AREA + 0x400000UL))
#define now             ((uint8_t *)(AREA + 0x600000UL))    /* the package those blocks hold */
#define loader          ((uint8_t *)(AREA + 0x800000UL))
#define monitor         ((uint8_t *)(AREA + 0x900000UL))
#define LOADER_ROOM     0xc0000u
#define MONITOR_ROOM    0x20000u
static uint8_t tags[PACKAGE_PAGES][8], now_tags[PACKAGE_PAGES][8];
static uint32_t loader_size, monitor_size;
static uint8_t block[BLOCK_RAW] __attribute__((aligned(16)));
static char wanted_sum[65];
static sha256_t sha;

static void say(const char *text, int log)
{
    backup_show(text, 0);
    if (log)
        kprintf("install: %s\n", text);
}

static void stop(const char *why)
{
    char s[96];
    int n = 0;

    for (const char *p = "FAILED: "; *p;)
        s[n++] = *p++;
    while (*why && n < 95)
        s[n++] = *why++;
    s[n] = 0;
    state = IDLE;
    planned = -1;
    say(s, 1);
}

static int stick_read(uint32_t lba, uint32_t count, void *data)
{
    return usb_h6_disk(lba, count, data, 0);
}

static int stick_file(const char *path, share_entry_t *file)
{
    share_entry_t root;

    share_root(&root);
    return share_lookup(&root, path, file) == 1 && !file->directory;
}

/* a whole file from the stick: its size, or 0 */
static uint32_t stick_load(const char *path, void *to, uint32_t room)
{
    share_entry_t file;

    if (!stick_file(path, &file) || !file.size || file.size > room ||
        share_read(&file, 0, to, (uint32_t)file.size) != (int32_t)file.size)
        return 0;
    return (uint32_t)file.size;
}

/* is this data's sum the one loader.sha256 has for name? */
static int summed(const char *sums, const char *name, const void *data, uint32_t size)
{
    uint8_t digest[32];
    char hex[65];
    sha256_t s;

    sha256_start(&s);
    sha256_add(&s, data, size);
    sha256_end(&s, digest);
    backup_hex(hex, digest, 32);
    size_t len = strlen(name);
    for (const char *line = sums; *line; line++) {
        if (!memcmp(line, hex, 64)) {
            const char *p = line + 64;
            while (*p == ' ' || *p == '*')
                p++;
            if (!memcmp(p, name, len))
                return 1;
        }
    }
    return 0;
}

/* what the stick must have: the two pieces for the NAND, checked, and what the loader will run */
static const char *files(void)
{
    static char sums[512];
    share_entry_t file;

    if (!usb_h6_disk_sectors() || share_open(stick_read))
        return "put the stick with trapdoor/boot in";
    uint32_t n = stick_load(BOOT "loader.sha256", sums, sizeof sums - 1);
    sums[n] = 0;
    loader_size = stick_load(BOOT "loader-u-boot.bin", loader, LOADER_ROOM);
    monitor_size = stick_load(BOOT "monitor.bin", monitor, MONITOR_ROOM);
    if (!n || !loader_size || !monitor_size)
        return "the stick lacks the files to install";
    if (!summed(sums, "loader-u-boot.bin", loader, loader_size) || !summed(sums, "monitor.bin", monitor, monitor_size))
        return "the files to install are damaged";
    if (!stick_file(BOOT "boot.txt", &file) || !stick_file(BOOT "u-boot.bin", &file) ||
        !stick_file(BOOT "trapdoor.bin", &file))
        return "the stick lacks what the loader runs";
    return 0;
}

/* one raw block of the chip, repaired */
static int chip_block(uint32_t b, uint8_t *to)
{
    for (unsigned p = 0; p < NAND_PPB; p++)
        if (backup_chip_page(b, p, to + p * NAND_PAGE))
            return -1;
    return 0;
}

/* do the other four copies in the open backup match the chip's? */
static int backup_block_same(uint32_t b)
{
    static uint8_t chip[BLOCK_RAW] __attribute__((aligned(16)));

    return backup_file_block(b, block) && !chip_block(b, chip) && !memcmp(block, chip, BLOCK_RAW);
}

/* the backup in hand does not do: the next, or give up */
static void next_backup(void)
{
    backup++;
    at = 0;
    state = FIND;
}

static void plan(void)
{
    char s[64];
    int n = 0;

    todo = 0;
    for (int k = 0; k < PACKAGE_BLOCKS; k++) {
        need[k] = memcmp(source + (size_t)k * BLOCK_RAW, current + (size_t)k * BLOCK_RAW, BLOCK_RAW) != 0;
        todo += need[k];
    }
    if (!todo) {
        state = IDLE;
        say(removing ? "stock is there already: nothing to remove" : "this is installed already", 1);
        return;
    }
    if (todo > 9)
        s[n++] = '1';
    s[n++] = (char)('0' + todo % 10);
    for (const char *p = " blocks to write. nothing written yet"; *p;)
        s[n++] = *p++;
    s[n] = 0;
    planned = (int)todo;
    state = READY;
    say(s, 1);
}

static void step_source(void)
{
    static const char *why;
    uint32_t first = PACKAGE_FIRST + copy * PACKAGE_BLOCKS;

    if (at < PACKAGE_BLOCKS) {
        if (backup_chip_marked(first + at) || chip_block(first + at, source + (size_t)at * BLOCK_RAW)) {
            why = "no copy of stock's boot package is left";
            at = PACKAGE_BLOCKS + 1;
        } else {
            at++;
        }
        percent = (int)at * 2;
        return;
    }
    if (at == PACKAGE_BLOCKS) {
        why = package_read(source, package, tags);
        if (!why && !package_is_stock(package))
            why = "only THE A1200 version 1.0.5 is supported";
        if (!why) {
            kprintf("install: stock 1.0.5's package is in copy %d\n", (int)copy + 1);
            state = CURRENT;
            at = 0;
            return;
        }
    }
    if (++copy == PACKAGE_COPIES)
        stop(why);
    at = 0;
}

/* blocks 8 to 17 may hold stock 1.0.5, a loader of ours, or a package that was left half written: nothing else */
static void step_current(void)
{
    if (at < PACKAGE_BLOCKS) {
        if (backup_chip_marked(PACKAGE_FIRST + at)) {
            stop("one of blocks 8 to 17 is marked bad");
            return;
        }
        /* a page that cannot be read stays as something that will be seen to differ */
        for (unsigned p = 0; p < NAND_PPB; p++) {
            uint8_t *to = current + ((size_t)at * NAND_PPB + p) * NAND_PAGE;
            if (backup_chip_page(PACKAGE_FIRST + at, p, to))
                memset(to, 0, NAND_PAGE);
        }
        at++;
        percent = 20 + (int)at;
        return;
    }
    if (!package_read(current, now, now_tags) && !package_is_stock(now) && !package_is_ours(now)) {
        stop("blocks 8 to 17 hold something unknown");
        return;
    }
    state = removing ? DIFFER : FILES;
}

/* a backup of this machine: the other four copies the same as on the chip, then the whole file by its sum */
static void step_find(void)
{
    if (backup >= (uint32_t)backup_count()) {
        stop("no good backup of this machine: make one");
        return;
    }
    if (!at && backup_open((int)backup, wanted_sum)) {
        next_backup();
        return;
    }
    if (at < 4 * PACKAGE_BLOCKS) {
        if (!backup_block_same(PACKAGE_FIRST + PACKAGE_BLOCKS + at)) {
            next_backup();
            return;
        }
        at++;
        percent = 30 + (int)at / 4;
        return;
    }
    sha256_start(&sha);
    state = HASH;
    at = 0;
    say("checking the backup", 1);
}

static void step_hash(void)
{
    uint32_t blocks = nand_blocks();

    if (at < blocks) {
        if (!backup_file_block(at, block)) {
            next_backup();
            return;
        }
        sha256_add(&sha, block, BLOCK_RAW);
        at++;
        percent = 40 + (int)(at * 60 / blocks);
        return;
    }
    uint8_t digest[32];
    char sum[65];
    sha256_end(&sha, digest);
    backup_hex(sum, digest, 32);
    if (strcmp(sum, wanted_sum)) {
        kprintf("install: a backup on the stick is damaged\n");
        next_backup();
        return;
    }
    state = DIFFER;
}

static void step_differ(void)
{
    if (!removing) {
        const char *why = package_make(package, loader, loader_size, monitor, monitor_size);
        if (why) {
            stop(why);
            return;
        }
    }
    package_encode(package, (const uint8_t (*)[8])tags, source);
    plan();
}

/* blocks in the order 8 erased, 9 to 17 written, 8 written */
static void step_write(void)
{
    if (at < PACKAGE_BLOCKS) {
        uint32_t k = (at + 1) % PACKAGE_BLOCKS;
        if (!at && (backup_chip_marked(PACKAGE_FIRST) || nand_erase(PACKAGE_FIRST))) {
            stop("block 8 cannot be erased");
            return;
        }
        if (!at)
            need[0] = 1;                    /* it has just been erased */
        if (need[k]) {
            if (backup_chip_marked(PACKAGE_FIRST + k) ||
                restore_write_block(PACKAGE_FIRST + k, source + (size_t)k * BLOCK_RAW)) {
                stop("a block does not take the data: try again");
                return;
            }
            kprintf("install: block %d written\n", (int)(PACKAGE_FIRST + k));
            done++;
        }
        at++;
        percent = (int)at * 10;
        return;
    }
    state = IDLE;
    for (int k = 0; k < PACKAGE_BLOCKS; k++)
        for (unsigned p = 0; p < NAND_PPB; p++) {
            uint8_t *to = current + ((size_t)k * NAND_PPB + p) * NAND_PAGE;
            if (backup_chip_page(PACKAGE_FIRST + k, p, to))
                memset(to, 0, NAND_PAGE);
        }
    if (package_read(current, now, now_tags) || (removing ? !package_is_stock(now) : !package_is_ours(now))) {
        stop("what was written does not read back");
        return;
    }
    say(removing ? "trapdoor removed: stock starts as before" : "installed. unplug to start from the NAND", 1);
}

int install_holds_ours(void)
{
    if (state != IDLE || nand_blocks() < PACKAGE_FIRST + PACKAGE_BLOCKS)
        return 0;
    for (uint32_t k = 0; k < PACKAGE_BLOCKS; k++)
        for (unsigned p = 0; p < NAND_PPB; p++) {
            uint8_t *to = current + ((size_t)k * NAND_PPB + p) * NAND_PAGE;
            if (backup_chip_page(PACKAGE_FIRST + k, p, to))
                memset(to, 0, NAND_PAGE);
        }
    return !package_read(current, now, now_tags) && package_is_ours(now);
}

void install_request(int remove)
{
    if (state == READY)
        state = IDLE;
    if (state == IDLE && !backup_running()) {
        removing = remove;
        planned = -1;
        percent = 0;
        state = ASKED;
        if (!remove)
            backup_list();                  /* removing needs nothing from a stick, nor one to be in */
        say("checking", 0);
    }
}

void install_confirm(void)
{
    if (state == READY && planned > 0) {
        state = WRITE;
        planned = -1;
        at = done = 0;
        percent = 0;
        say("writing", 1);
    }
}

void install_stop(void)
{
    if (state != IDLE && state != WRITE) {
        state = IDLE;
        planned = -1;
        say("stopped: nothing was written", 1);
    }
}

void install_forget(void)
{
    if (state == READY) {
        state = IDLE;
        planned = -1;
    }
}

int install_running(void)
{
    return state == WRITE ? 2 : state != IDLE && state != READY;
}

int install_removing(void)
{
    return removing;
}

int install_planned(void)
{
    return state == READY ? planned : -1;
}

int install_percent(void)
{
    return percent;
}

void install_step(void)
{
    switch (state) {
    case ASKED: {
        uint8_t id[8];
        const char *not = nand_open(id);
        thea_nand_init();
        if (not) {
            stop(not);
        } else if (nand_blocks() < PACKAGE_FIRST + PACKAGE_COPIES * PACKAGE_BLOCKS) {
            stop("the NAND is too small");
        } else {
            at = 0;
            copy = 1;                       /* never from the copy that gets written */
            backup = 0;
            state = SOURCE;
        }
        break;
    }
    case SOURCE:  step_source(); break;
    case CURRENT: step_current(); break;
    case FILES: {
        const char *not = files();
        if (not) {
            stop(not);
        } else {
            at = 0;
            state = FIND;
        }
        break;
    }
    case FIND:    step_find(); break;
    case HASH:    step_hash(); break;
    case DIFFER:  step_differ(); break;
    case WRITE:   step_write(); break;
    default:      break;
    }
}
