/* SPDX-License-Identifier: GPL-2.0-only
 *
 * Putting a backup back. The rules for where each block goes are those of trapdoor-linux's installer/thea-install.c,
 * which has restored this machine: the stock system finds its data by the tags on the pages and works in pairs of
 * blocks, so data for a pair with a bad block here moves to a spare pair; boot0 and the boot package sit at fixed
 * places in several copies; boot0 is written last, and not at all if anything else failed.
 *
 * Unlike that installer it does not erase the chip first: only blocks that differ from what belongs there are erased
 * and written. From the menu it is two goes: a preview, which checks the whole file and finds what differs, and then,
 * after a button is held, the writing of those blocks, each checked against what the preview saw.
 */
#include "restore.h"
#ifdef NAND_WRITE
#include <string.h>
#include "backup.h"
#include "backup_int.h"
#include "nand.h"
#include "sha256.h"
#include "support.h"
#include "thea_mark.h"
#include "thea_nand.h"

#define BLOCK_RAW   (NAND_PPB * NAND_PAGE)
#define BLOCKS_MOST 4096
#define FIXED       60          /* below this nothing moves */
#define OURS        64          /* where trapdoor-linux's own layout has its startup image */
#define NONE        0xffff
#define TRIES       2
#define READS       24          /* reads of one page before a difference counts */
#define WEAK        4           /* bits a restored page may differ by: well within what the stock system corrects */

enum { EMPTY, ZEROS, DATA };

static enum { IDLE, CHECK, APPLY } state;
static int asked = -1, writing, confirmed;
static int planned = -1;                /* blocks to write, from a preview that finished */
static uint8_t need[BLOCKS_MOST];       /* which ones */
static uint32_t seen[BLOCKS_MOST];      /* and what was to go there, summed: the stick may be another by then */
static uint32_t done_blocks;
static uint32_t at, blocks, changed_blocks, moved, failed, marks;
static uint16_t source[BLOCKS_MOST];    /* which block of the file belongs on each block of the chip */
static uint8_t has[BLOCKS_MOST], bad[BLOCKS_MOST], spare[BLOCKS_MOST / 2];
static uint8_t want[BLOCK_RAW] __attribute__((aligned(16)));
static uint8_t got[NAND_PAGE] __attribute__((aligned(16))), plain[NAND_PAGE] __attribute__((aligned(16)));
static char wanted_sum[65];
static sha256_t sha;
static int ours;

static char *put(char *to, const char *s)
{
    while (*s)
        *to++ = *s++;
    *to = 0;
    return to;
}

static char *number(char *to, uint32_t v)
{
    char r[12];
    int n = 0;
    do
        r[n++] = (char)('0' + v % 10);
    while (v /= 10);
    while (n)
        *to++ = r[--n];
    *to = 0;
    return to;
}

/* One bar for all there is to wait for: reading the file is a fifth of a preview, comparing it the rest. The words say
 * which it is, and every tenth goes to the log. */
#define CHECK_SHARE     20
static int percent = -1;                /* -1 before the first word */

static void progress(const char *what, uint32_t now)
{
    char s[64];

    if ((int)now == percent)
        return;
    percent = (int)now;
    put(number(put(put(s, what), ", "), now), "%");
    backup_show(s, now % 10 == 0);
}

static void stop(const char *why)
{
    char s[96];

    state = IDLE;
    planned = -1;
    put(put(s, "FAILED: "), why);
    backup_show(s, 1);
}

static uint32_t sum_of(const uint8_t *p)
{
    uint32_t h = 2166136261u;
    for (int i = 0; i < BLOCK_RAW; i++)
        h = (h ^ p[i]) * 16777619u;
    return h;
}

static int kind(const uint8_t *p)
{
    int i = 0, z = 0;
    while (i < BLOCK_RAW && p[i] == 0xff)
        i++;
    if (i == BLOCK_RAW)
        return EMPTY;
    while (z < BLOCK_RAW && !p[z])
        z++;
    return z == BLOCK_RAW ? ZEROS : DATA;
}

/* one block of the file: what it holds, and the bad mark this chip has there */
static void check_step(void)
{
    static const unsigned pages[] = THEA_MARK_PAGES;

    if (!backup_file_block(at, want)) {
        stop("cannot read the backup");
        return;
    }
    sha256_add(&sha, want, BLOCK_RAW);
    int k = kind(want);
    has[at] = k == DATA;
    bad[at] = (uint8_t)backup_chip_marked(at);
    marks += bad[at];
    if (k == DATA)          /* data that reads as a bad mark could never be erased again */
        for (unsigned i = 0; i < sizeof pages / sizeof *pages; i++)
            if (thea_page_marked(want + pages[i] * NAND_PAGE)) {
                stop("a block of the backup looks like a bad mark");
                return;
            }
    if (!at && k != DATA) {
        stop("the backup has nothing in block 0");
        return;
    }
    if (at >= OURS && at < OURS + 8 && k == DATA && thea_page_decode176(want, 0, plain) >= 0 &&
        plain[THEA_DATA_SIZE] == 0xff && plain[THEA_DATA_SIZE + 1] == 0x54)
        ours = 1;
    /* a pair is spare if both halves hold nothing (2), or the even one carries only the mark of a free pair (1) */
    if (at >= FIXED && !(at & 1))
        spare[at / 2] = k == EMPTY ? 2 : k == DATA && thea_page_decode176(want, 0, plain) >= 0 &&
                        !memcmp(plain + THEA_DATA_SIZE + 1, "UUUU", 4);
    if (at >= FIXED && (at & 1) && spare[at / 2] == 2 && k != EMPTY)
        spare[at / 2] = 0;
    at++;
    progress("checking the file", at * CHECK_SHARE / blocks);
}

/* where everything goes on this chip: NULL, or why this backup cannot be restored here */
static const char *fit(void)
{
    int bad_boot0 = 0, bad_package = 0;

    for (uint32_t b = 0; b < blocks; b++)
        source[b] = has[b] && !bad[b] ? (uint16_t)b : NONE;

    for (uint32_t b = 0; b < 8 && b < blocks; b++)
        bad_boot0 |= bad[b] && has[b];
    if (bad_boot0) {
        int left = 0;
        for (int b = 0; b < 8; b += 2)
            left += has[b] && !bad[b];
        if (!left)
            return "no block is left for boot0";
    }
    for (uint32_t b = 8; b < 58 && b < blocks; b++)
        bad_package |= bad[b] && has[b];
    if (bad_package) {
        int whole = 0;
        for (int c = 0; c < 5 && !whole; c++) {
            int i = 0;
            while (i < 10 && has[8 + c * 10 + i] && !bad[8 + c * 10 + i])
                i++;
            whole = i == 10;
        }
        if (!whole)
            return "no whole copy of the boot package is left on good blocks";
    }
    if (blocks > 59 && ((bad[58] && has[58]) || (bad[59] && has[59])))
        return "block 58 or 59 is bad, and what they hold cannot move";

    for (uint32_t b = FIXED; b + 1 < blocks; b += 2) {
        if (!bad[b] && !bad[b + 1])
            continue;
        if (spare[b / 2] || (!has[b] && !has[b + 1])) {     /* nothing to save: leave both unwritten */
            source[b] = source[b + 1] = NONE;
            continue;
        }
        uint32_t to = 0;
        for (int wanted = 2; wanted && !to; wanted--)
            for (uint32_t t = FIXED; t + 1 < blocks; t += 2)
                if (spare[t / 2] == wanted && !bad[t] && !bad[t + 1]) {
                    to = t;
                    break;
                }
        if (!to)
            return "there is no spare pair of blocks left to move data into";
        spare[to / 2] = 0;
        source[b] = source[b + 1] = NONE;
        source[to] = has[b] ? (uint16_t)b : NONE;
        source[to + 1] = has[b + 1] ? (uint16_t)(b + 1) : NONE;
        kprintf("restore: block %d or %d is bad here: their data goes to blocks %d and %d\n", (int)b, (int)b + 1,
                (int)to, (int)to + 1);
        moved++;
    }
    return 0;
}

static void checked(void)
{
    uint8_t digest[32];
    char sum[65];

    sha256_end(&sha, digest);
    backup_hex(sum, digest, 32);
    if (strcmp(sum, wanted_sum)) {
        stop("the backup file is damaged");
        return;
    }
    if (marks > THEA_MARK_MAX) {
        stop("too many blocks look bad: the chip is not being read correctly");
        return;
    }
    if (ours) {
        stop("this is a backup of a machine running trapdoor-linux: restore it with its installer");
        return;
    }
    const char *not = fit();
    if (not) {
        stop(not);
        return;
    }
    kprintf("restore: the backup is whole and fits this machine, %d bad blocks\n", (int)marks);
    state = APPLY;
    at = 0;
    memset(need, 0, sizeof need);
}

/* the order of writing: everything from block 8 up, then 7 down to 0, so that boot0 is last */
static uint32_t block_of(uint32_t step)
{
    uint32_t low = blocks < 8 ? blocks : 8;
    return step < blocks - low ? low + step : blocks - 1 - step;
}

static int page_is(uint32_t b, unsigned p, const uint8_t *meant)
{
    if (!backup_chip_page(b, p, got) && !memcmp(got, meant, NAND_PAGE))
        return 1;
    /* not byte for byte: within a few bits as it comes off the chip is good enough */
    for (int r = 0; r < READS; r++) {
        int d = 0;
        if (nand_read(b * NAND_PPB + p, got))
            continue;
        for (int i = 0; i < NAND_PAGE && d <= WEAK; i++)
            for (unsigned v = got[i] ^ meant[i]; v; v &= v - 1)
                d++;
        if (d <= WEAK)
            return 1;
    }
    return 0;
}

static int blank(const uint8_t *p)
{
    for (int i = 0; i < NAND_PAGE; i++)
        if (p[i] != 0xff)
            return 0;
    return 1;
}

/* erase, program the pages that hold anything, read back */
int restore_write_block(uint32_t b, const uint8_t *meant)
{
    for (int t = 0; t < TRIES; t++) {
        int ok = !nand_erase(b);
        for (int p = 0; p < NAND_PPB && ok; p++)
            if (!blank(meant + p * NAND_PAGE))
                ok = !nand_program(b * NAND_PPB + p, meant + p * NAND_PAGE);
        for (int p = 0; p < NAND_PPB && ok; p++)
            ok = page_is(b, p, meant + p * NAND_PAGE);
        if (ok)
            return 0;
    }
    return -1;
}

/* what belongs on block b, into want: 1, or 0 if the file cannot be read */
static int meant(uint32_t b)
{
    if (source[b] == NONE) {
        memset(want, 0xff, BLOCK_RAW);
        return 1;
    }
    return backup_file_block(source[b], want);
}

static void finished(void)
{
    char s[96];

    state = IDLE;
    if (failed) {
        planned = -1;
        put(number(put(s, "FAILED: "), failed), " blocks not written. do not unplug: try again");
    } else if (writing) {
        planned = -1;
        put(number(put(s, "restored "), changed_blocks), " blocks. take the stick out, then unplug");
        kprintf("restore: done: %d blocks written and read back, %d pairs moved\n", (int)changed_blocks, (int)moved);
    } else {
        planned = (int)changed_blocks;
        if (changed_blocks)
            put(number(s, changed_blocks), " blocks differ. nothing written yet");
        else
            put(s, "the machine matches this backup: nothing to restore");
    }
    backup_show(s, 1);
}

/* one block: the preview notes it, the writing writes it */
static void apply_step(void)
{
    /* writing: straight to the next block the preview marked, not a step for each of the thousands between */
    if (confirmed)
        while (at + 1 < blocks && !need[block_of(at)])
            at++;
    uint32_t b = block_of(at);

    if (b < 8 && failed) {
        finished();
        return;
    }
    if (!bad[b] && (!confirmed || need[b])) {
        if (!meant(b)) {
            stop("cannot read the backup");
            return;
        }
        if (confirmed && sum_of(want) != seen[b]) {
            stop("the file on the stick is not what was checked");
            return;
        }
        int same = 1;
        for (int p = 0; p < NAND_PPB && same; p++)
            same = !backup_chip_page(b, p, got) && !memcmp(got, want + p * NAND_PAGE, NAND_PAGE);
        if (!same) {
            changed_blocks++;
            if (!writing) {
                need[b] = 1;
                seen[b] = sum_of(want);
                kprintf("restore: block %d would be written\n", (int)b);
            } else if (backup_chip_marked(b) || restore_write_block(b, want)) {
                /* marked: asked again just before, as erasing a marked block loses its mark for good */
                failed++;
                kprintf("restore: block %d does not take the data\n", (int)b);
            } else {
                kprintf("restore: block %d written\n", (int)b);
            }
        }
        if (confirmed)
            done_blocks++;
    }
    if (confirmed)
        progress("restoring", done_blocks * 100 / (uint32_t)planned);
    else
        progress(writing ? "restoring" : "comparing with this machine",
                 CHECK_SHARE + (at + 1) * (100 - CHECK_SHARE) / blocks);
    if (++at == blocks)
        finished();
}

void restore_request(int i, int write)
{
    if (state == IDLE && asked < 0 && !backup_running()) {
        asked = i;
        writing = write;
        confirmed = 0;
        planned = -1;
        backup_show("starting", 0);
    }
}

void restore_confirm(void)
{
    if (state == IDLE && asked < 0 && planned > 0) {
        writing = confirmed = 1;
        at = changed_blocks = failed = done_blocks = 0;
        percent = 0;
        state = APPLY;
        backup_show("restoring 0%", 1);
    }
}

void restore_stop(void)
{
    if (!writing && (state != IDLE || asked >= 0)) {
        state = IDLE;
        asked = -1;
        planned = -1;
        backup_show("stopped: nothing was written", 1);
    }
}

void restore_forget(void)
{
    if (state == IDLE)
        planned = -1;
}

int restore_running(void)
{
    if (state == IDLE && asked < 0)
        return 0;
    return writing ? 2 : 1;
}

int restore_percent(void)
{
    return percent < 0 ? 0 : percent;
}

int restore_planned(void)
{
    return state == IDLE && asked < 0 ? planned : -1;
}

void restore_step(void)
{
    if (asked >= 0) {
        uint8_t id[8];
        const char *not = nand_open(id);
        int i = asked;
        asked = -1;
        if (!not)
            not = backup_open(i, wanted_sum);
        if (not) {
            stop(not);
            return;
        }
        blocks = nand_blocks();
        at = changed_blocks = moved = failed = marks = 0;
        percent = -1;
        ours = 0;
        memset(spare, 0, sizeof spare);
        sha256_start(&sha);
        state = CHECK;
        kprintf("restore: checking the backup\n");
        return;
    }
    if (state == CHECK) {
        check_step();
        if (state == CHECK && at == blocks)
            checked();
    } else if (state == APPLY) {
        apply_step();
    }
}
#else
void restore_request(int i, int write)
{
    (void)i;
    (void)write;
}

void restore_confirm(void)
{
}

void restore_step(void)
{
}

void restore_stop(void)
{
}

void restore_forget(void)
{
}

int restore_running(void)
{
    return 0;
}

int restore_planned(void)
{
    return -1;
}

int restore_percent(void)
{
    return 0;
}
#endif
