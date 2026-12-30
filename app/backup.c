/* SPDX-License-Identifier: GPL-2.0-only
 *
 * The whole NAND into one file on the stick, the same kind of file trapdoor-linux's installer saves and restores (its
 * installer/thea-install.c and init): 4096 blocks of 64 raw pages of 2176 bytes, correctable bit errors corrected, bad
 * blocks as zeros, with .sha256, .details and .unchecked beside it. The NAND is only read. The file is written as
 * backup-....raw.part, read back from the stick and compared, and only then given its name; a backup that is there
 * already is never written over.
 */
#include <string.h>
#include "backup.h"
#include "nand.h"
#include "sha256.h"
#include "share_h6.h"
#include "support.h"
#include "thea_mark.h"
#include "thea_nand.h"
#include "usb_h6.h"
#include "write_h6.h"

#define BLOCK_RAW   (NAND_PPB * NAND_PAGE)
#define BLOCKS_MOST 4096
#define VOTES       5
#define READS       24          /* tries at getting VOTES good reads of a page */

static uint8_t raw[BLOCK_RAW];
static uint32_t sum[BLOCKS_MOST];
static char unchecked[0x10000];
static unsigned unchecked_length;

static enum { IDLE, COPY, CHECK } state;
static h6_job_t job;
static sha256_t sha;
static share_entry_t file;
static uint32_t at, blocks;
static uint64_t began;
static uint64_t t_nand, t_write;       /* counter ticks spent reading the NAND (decoding too) and writing */
static struct { uint32_t clean, fixed, bits, blank, unchecked, unsteady, bad; } tally;
static uint8_t chip[8];
static char folder[16], name[80], path[112], why[64];
static char status[96];
static int changed, shown = -1;

/* ---- text, with no C library ---- */

static char *put(char *to, const char *s)
{
    while (*s)
        *to++ = *s++;
    *to = 0;
    return to;
}

static char *number(char *to, uint64_t v)
{
    char r[24];
    int n = 0;
    do
        r[n++] = (char)('0' + v % 10);
    while (v /= 10);
    while (n)
        *to++ = r[--n];
    *to = 0;
    return to;
}

static char *hex(char *to, const uint8_t *p, int n)
{
    while (n--) {
        *to++ = "0123456789abcdef"[*p >> 4];
        *to++ = "0123456789abcdef"[*p++ & 15];
    }
    *to = 0;
    return to;
}

static uint64_t seconds(void)
{
    uint64_t t, f;
    __asm__ volatile("mrs %0, CNTPCT_EL0; mrs %1, CNTFRQ_EL0" : "=r"(t), "=r"(f));
    return t / f;
}

static uint64_t ticks(void)
{
    uint64_t t;
    __asm__ volatile("mrs %0, CNTPCT_EL0" : "=r"(t));
    return t;
}

static uint64_t in_seconds(uint64_t t)
{
    uint64_t f;
    __asm__ volatile("mrs %0, CNTFRQ_EL0" : "=r"(f));
    return t / f;
}

static void say(const char *s)
{
    put(status, s);
    changed = 1;
    kprintf("backup: %s\n", status);
}

/* ---- the stick ---- */

static int stick_read(uint32_t lba, uint32_t count, void *data)
{
    return usb_h6_disk(lba, count, data, 0);
}

static int there(const char *p)
{
    share_entry_t root, out;
    share_root(&root);
    return share_lookup(&root, p, &out);
}

/* this machine's serial number, as Linux names its backups */
static char *machine(char *to)
{
#ifdef QEMU
    return put(to, "qemu");
#else
    uint8_t id[16];
    for (int i = 0; i < 4; i++) {
        uint32_t v = rd32le(0x03006200UL + 4 * i);
        for (int k = 0; k < 4; k++)
            id[4 * i + k] = (uint8_t)(v >> (8 * k));
    }
    return hex(to, id, 16);
#endif
}

/* a name no file has yet: backup-ID.raw, then -2, -3 ... */
static int choose_name(void)
{
    char *end;

    put(folder, there("trapdoor") == 1 ? "trapdoor/" : "");
    for (int n = 1; n < 100; n++) {
        end = machine(put(name, "backup-"));
        if (n > 1)
            end = number(put(end, "-"), n);
        put(end, ".raw");
        put(put(path, folder), name);
        int found = there(path);
        if (found < 0)
            return -1;
        if (!found)
            return 0;
    }
    return -1;
}

/* a small file beside the backup */
static int sidecar(const char *ending, const char *data, unsigned length)
{
    char p[128];
    h6_job_t j;

    put(put(put(p, folder), name), ending);
    if (h6_stream_begin(&j, usb_h6_disk, p, why, sizeof why) || h6_stream_write(&j, data, length, why, sizeof why))
        return -1;
    return h6_stream_end(&j, why, sizeof why);
}

/* Ask the stick to store what it holds. Many refuse the command, having nothing to store: that is no failure, and the
 * file is read back from the stick either way. */
static void flush(void)
{
    if (usb_h6_disk_flush())
        kprintf("backup: the stick does not take the flush command; going on\n");
}

/* ---- one page, as it should be written back ---- */

static uint8_t got[VOTES][NAND_PAGE], plain[NAND_PAGE], spare[NAND_PAGE];

/* a page that decodes: left in out. 1 done, 0 it does not decode */
static int decoded(const uint8_t *in, unsigned p, uint8_t *out)
{
    int n = thea_page_decode176(in, p, plain);

    if (n == THEA_PAGE_ERASED) {
        memset(out, 0xff, NAND_PAGE);
        tally.blank++;
    } else if (n == 0) {
        for (int i = 0; i < NAND_PAGE; i++)
            out[i] = in[i];
        tally.clean++;
    } else if (n > 0) {
        thea_page_encode176(plain, plain + THEA_DATA_SIZE, p, out);
        tally.fixed++;
        tally.bits += n;
    } else {
        return 0;
    }
    return 1;
}

static void note(uint32_t block, unsigned p, int unsteady)
{
    if (unchecked_length + 32 > sizeof unchecked)
        return;
    char *end = number(put(number(unchecked + unchecked_length, block), " "), p);
    end = put(end, unsteady ? " reads differ\n" : "\n");
    unchecked_length = (unsigned)(end - unchecked);
}

/* Anything that does not decode (boot0 has another format) is decided by repeated reads. 0, or -1: not readable */
static int page(uint32_t block, unsigned p, uint8_t *out)
{
    uint32_t row = block * NAND_PPB + p;
    int reads = 0;

    for (int r = 0; r < READS && reads < VOTES; r++) {
        if (nand_read(row, got[reads]))
            continue;
        /* error correction that fails is slow: not tried again on bytes it has failed on already */
        if (!(reads && !memcmp(got[reads], got[reads - 1], NAND_PAGE)) && decoded(got[reads], p, out))
            return 0;
        reads++;
    }
    if (reads < VOTES)
        return -1;

    int unsteady = 0;
    for (int i = 0; i < NAND_PAGE; i++) {
        unsigned v = got[0][i];
        if (got[1][i] != v || got[2][i] != v || got[3][i] != v || got[4][i] != v) {
            unsteady = 1;
            v = 0;
            for (int bit = 0; bit < 8; bit++) {
                int ones = 0;
                for (int r = 0; r < VOTES; r++)
                    ones += got[r][i] >> bit & 1;
                v |= (unsigned)(ones > VOTES / 2) << bit;
            }
        }
        out[i] = (uint8_t)v;
    }
    tally.unchecked++;
    tally.unsteady += unsteady;
    note(block, p, unsteady);
    return 0;
}

static int marked(uint32_t block)
{
    static const int pages[] = THEA_MARK_PAGES;
    for (unsigned i = 0; i < sizeof pages / sizeof *pages; i++)
        if (!nand_read(block * NAND_PPB + pages[i], spare) && thea_page_marked(spare))
            return 1;
    return 0;
}

static uint32_t crc32_of(const uint8_t *p, int n)
{
    static uint32_t table[256];
    uint32_t c = 0xffffffff;

    if (!table[1])
        for (int i = 0; i < 256; i++) {
            uint32_t v = i;
            for (int k = 0; k < 8; k++)
                v = v >> 1 ^ (0xedb88320 & -(v & 1));
            table[i] = v;
        }
    while (n--)
        c = c >> 8 ^ table[(c ^ *p++) & 0xff];
    return ~c;
}

/* ---- the steps ---- */

static void fail(const char *what)
{
    if (state == COPY)
        h6_job_cancel(&job);
    state = IDLE;
    char s[sizeof status];
    put(put(put(s, "FAILED: "), what), "");
    say(s);
}

static void progress(const char *what)
{
    int percent = (int)((uint64_t)at * 100 / blocks);
    int log = percent != shown || at < 32;

    if (!log && at % 8)
        return;
    shown = percent;
    char *end = put(number(put(put(status, what), " "), percent), "%, block ");
    number(end, at);
    changed = 1;
    if (log)
        kprintf("backup: %s\n", status);
}

/* Both are asked for from the menu, inside the keyboard's handling in the middle of the USB driver, where nothing may
 * wait on USB: so they are only noted here and done by backup_step(). */
static int want_start, want_stop;
static void stop(void);

void backup_start(void)
{
    if (state == IDLE && !want_start) {
        want_start = 1;
        say("starting");
    }
}

static void start(void)
{
    const char *not;
    uint32_t sectors = usb_h6_disk_sectors();

    if (state != IDLE)
        return;
    shown = -1;
    if (!sectors) {
        say("put a USB stick in first");
        return;
    }
    if ((not = nand_open(chip))) {
        fail(not);
        return;
    }
    blocks = nand_blocks();
    if (share_open(stick_read)) {
        fail("the stick has no FAT32 or exFAT volume");
        return;
    }
    if (choose_name()) {
        fail("cannot read the stick");
        return;
    }
    char part[128];
    put(put(part, path), ".part");
    if (h6_stream_begin(&job, usb_h6_disk, part, why, sizeof why)) {
        fail(why);
        return;
    }
    memset(&tally, 0, sizeof tally);
    unchecked_length = 0;
    unchecked[0] = 0;
    at = 0;
    began = seconds();
    t_nand = t_write = 0;
    state = COPY;
    kprintf("backup: to %s\n", path);
    progress("backing up");
}

static void copy_step(void)
{
    uint64_t t = ticks();

    if (marked(at)) {
        memset(raw, 0, sizeof raw);
        if (++tally.bad > THEA_MARK_MAX) {
            fail("too many bad blocks: the chip is not being read right");
            return;
        }
    } else {
        for (int p = 0; p < NAND_PPB; p++)
            if (page(at, p, raw + p * NAND_PAGE)) {
                fail("a page of the NAND cannot be read");
                return;
            }
    }
    sum[at] = crc32_of(raw, sizeof raw);
    t_nand += ticks() - t;
    t = ticks();
    if (h6_stream_write(&job, raw, sizeof raw, why, sizeof why)) {
        state = IDLE;           /* the writer has given the room back */
        fail(why);
        return;
    }
    t_write += ticks() - t;
    if (++at < blocks) {
        progress("backing up");
        return;
    }
    state = IDLE;               /* from here the writer's job ends itself */
    char line[96];
    put(number(put(number(put(line, "time: "), in_seconds(t_nand)), " s reading the NAND, "), in_seconds(t_write)),
        " s saving to the stick");
    kprintf("backup: %s\n", line);
    char part[128];
    put(put(part, path), ".part");
    if (h6_stream_end(&job, why, sizeof why)) {
        fail(why);
        return;
    }
    flush();
    share_entry_t root;
    if (share_open(stick_read) || (share_root(&root), share_lookup(&root, part, &file) != 1) ||
        file.size != (uint64_t)blocks * BLOCK_RAW) {
        fail("the file is not on the stick as written");
        return;
    }
    sha256_start(&sha);
    at = 0;
    shown = -1;
    state = CHECK;
}

static void finish(void)
{
    char part[128], text[1024], *end;
    uint8_t digest[32];

    state = IDLE;
    put(put(part, path), ".part");
    if (h6_rename_file(usb_h6_disk, part, name, why, sizeof why)) {
        fail(why);
        return;
    }
    sha256_end(&sha, digest);
    end = put(put(put(hex(text, digest, 32), "  "), name), "\n");
    if (sidecar(".sha256", text, (unsigned)(end - text))) {
        fail("could not write the checksum file");
        return;
    }
    end = put(number(text, tally.clean), " pages good as read\n");
    end = put(number(put(number(end, tally.fixed), " pages repaired by error correction ("), tally.bits),
              " bits): normal for NAND\n");
    end = put(number(end, tally.blank), " blank pages\n");
    end = put(number(put(number(end, tally.unchecked), " pages in a format without error correction this tool "
              "reads, saved as 5 reads agreed ("), tally.unsteady), " unsteady)\n");
    end = put(number(end, tally.bad), " bad blocks left out\n");
    end = put(hex(put(end, "NAND chip id: "), chip, 8), "\nmade by trapdoor, in the boot loader\n");
    kprintf("%s", text);
    if (sidecar(".details", text, (unsigned)(end - text)) || sidecar(".unchecked", unchecked, unchecked_length)) {
        fail(why);
        return;
    }
    flush();
    char s[sizeof status];
    put(number(put(s, "done and checked, "), seconds() - began), " s");
    kprintf("backup: %d s in all\n", (int)(seconds() - began));
    say(s);
    kprintf("backup: saved as %s\n", path);
}

/* read it back from the stick, not from memory */
static void check_step(void)
{
    if (share_read(&file, (uint64_t)at * BLOCK_RAW, raw, BLOCK_RAW) != BLOCK_RAW || crc32_of(raw, BLOCK_RAW) != sum[at]) {
        fail("the backup did not save correctly");
        return;
    }
    sha256_add(&sha, raw, BLOCK_RAW);
    if (++at < blocks)
        progress("checking");
    else
        finish();
}

void backup_stop(void)
{
    want_stop = 1;
}

void backup_step(void)
{
    if (want_start) {
        want_start = 0;
        start();
        return;
    }
    if (want_stop) {
        want_stop = 0;
        stop();
        return;
    }
    if (state == COPY)
        copy_step();
    else if (state == CHECK)
        check_step();
}

static void stop(void)
{
    if (state == IDLE)
        return;
    if (state == COPY)
        h6_job_cancel(&job);
    state = IDLE;
    say("stopped: there is no backup from this run");
}

int backup_running(void)
{
    return state != IDLE || want_start;
}

const char *backup_status(void)
{
    return status;
}

int backup_changed(void)
{
    int c = changed;
    changed = 0;
    return c;
}
