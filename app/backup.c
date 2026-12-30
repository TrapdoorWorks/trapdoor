/* SPDX-License-Identifier: GPL-2.0-only
 *
 * The whole NAND into one file on the stick, the same kind of file trapdoor-linux's installer saves and restores (its
 * installer/thea-install.c and init): 4096 blocks of 64 raw pages of 2176 bytes, correctable bit errors corrected, bad
 * blocks as zeros. It is trapdoor/backups/backup-NAME.raw, with its checksum and the rest in backup-NAME.txt. The NAND
 * is only read. The file is written as backup-NAME.raw.part, read back from the stick and compared, and only then given
 * its name; a backup that is there already is never written over.
 *
 * Backups made before, and by trapdoor-linux's installer, are in trapdoor/ or at the top of the stick with .sha256,
 * .details, .unchecked and perhaps .label beside them: those are listed and restored too.
 */
#include <string.h>
#include "backup.h"
#include "backup_int.h"
#include "nand.h"
#include "restore.h"
#include "install.h"
#include "sha256.h"
#include "perf_h6.h"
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

static uint8_t raw[BLOCK_RAW] __attribute__((aligned(16))), file_block[BLOCK_RAW] __attribute__((aligned(16)));
static uint32_t sum[BLOCKS_MOST];
static char unchecked[0x10000];
static unsigned unchecked_length;

static enum { IDLE, COPY, CHECK, COMPARE } state;
/* where backups are looked for; new ones go in the first */
static const char *const places[] = { "trapdoor/backups/", "trapdoor/", "" };
static struct {
    char name[80], label[30];
    const char *folder;
} found[BACKUPS_MOST];
static char asked[BACKUP_NAME_MOST + 2];    /* the name typed, or "" */
static int found_count;
static int want_list, want_compare = -1;
static uint32_t differ;
static char wanted_sum[65];
static h6_job_t job;
static sha256_t sha;
static share_entry_t file;
static uint32_t at, blocks;
static uint64_t began;
static uint64_t t_nand, t_write;       /* counter ticks spent reading the NAND (decoding too) and writing */
static struct { uint32_t clean, fixed, bits, blank, unchecked, unsteady, bad; } tally;
static uint8_t chip[8];
static char name[80], path[112], why[64];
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

/* where checking and comparing spend their time, in counter ticks */
static struct { uint64_t nand, ecc, file, sha; } spent;

static uint32_t in_ms(uint64_t t)
{
    uint64_t f;
    __asm__ volatile("mrs %0, CNTFRQ_EL0" : "=r"(f));
    return (uint32_t)(t * 1000 / f);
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

static int ends(const char *s, const char *ending)
{
    int n = (int)strlen(s), m = (int)strlen(ending);
    return n >= m && !strcmp(s + n - m, ending);
}

/* a new backup's folder, plus the name's stem (the name without ".raw"), plus ending */
static void beside(char *to, const char *folder, const char *file_name, const char *ending)
{
    char *end = put(put(to, folder), file_name);
    put(end - 4, ending);
}

/* the number for a backup nobody named: one more than the highest there is, 1 when there is none */
static int next_number(void)
{
    share_entry_t root, dir, entry;
    share_dir_t at_dir;
    int most = 0;

    share_root(&root);
    if (share_lookup(&root, places[0], &dir) != 1 || share_dir_open(&dir, &at_dir))
        return 1;
    while (share_dir_next(&at_dir, &entry) == 1) {
        if (entry.directory || memcmp(entry.name, "backup-", 7))
            continue;
        const char *p = entry.name + 7;
        int n = 0;
        while (*p >= '0' && *p <= '9' && n < 100000)
            n = n * 10 + (*p++ - '0');
        if ((*p == '-' || *p == '.') && n > most)
            most = n;
    }
    return most + 1;
}

/* make the folder, and settle the name: 0, or -1 with the reason said */
static void fail(const char *what);
static int choose_name(void)
{
    char *end = put(name, "backup-");

    for (const char *p = asked; *p; p++)
        if (!((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') || (*p >= '0' && *p <= '9') || *p == '-' ||
              *p == '_' || *p == '.')) {
            fail("that name cannot be used");
            return -1;
        }
    if (strlen(asked) > BACKUP_NAME_MOST) {
        fail("that name is too long");
        return -1;
    }
    if (*asked)
        end = put(end, asked);
    else {
        const char *holds = install_holds_ours() ? "-trapdoor" : "-stock";
        end = put(number(end, (uint64_t)next_number()), holds);
    }
    put(end, ".raw");

    if (h6_make_dir(usb_h6_disk, "trapdoor", why, sizeof why) || share_open(stick_read) ||
        h6_make_dir(usb_h6_disk, "trapdoor/backups", why, sizeof why) || share_open(stick_read)) {
        fail("cannot make trapdoor/backups on the stick");
        return -1;
    }
    put(put(path, places[0]), name);
    int raw_there = there(path);
    char other[112];
    beside(other, places[0], name, ".txt");
    int text_there = there(other);
    if (raw_there < 0 || text_there < 0) {
        fail("cannot read the stick");
        return -1;
    }
    if (raw_there || text_there) {
        fail("that name is taken: choose another");
        return -1;
    }
    return 0;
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
        uint64_t t = ticks();
        int failed = nand_read(row, got[reads]);
        spent.nand += ticks() - t;
        if (failed)
            continue;
        /* error correction that fails is slow: not tried again on bytes it has failed on already */
        if (!(reads && !memcmp(got[reads], got[reads - 1], NAND_PAGE))) {
            t = ticks();
            int ok = decoded(got[reads], p, out);
            spent.ecc += ticks() - t;
            if (ok)
                return 0;
        }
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

/* ---- comparing a backup with the NAND ---- */

/* the start of a small text file on the stick, as a string: its length, or -1 */
static int text_file(const char *p, char *to, int most)
{
    share_entry_t root, entry;

    share_root(&root);
    if (share_lookup(&root, p, &entry) != 1)
        return -1;
    int n = share_read(&entry, 0, to, most - 1);
    if (n < 0)
        return -1;
    to[n] = 0;
    return n;
}

/* the checksum a backup came with, 64 characters and a 0 into sum: 1 from its .txt, 2 from a .sha256 of before, 0 none */
static int checksum(const char *folder, const char *file_name, char *sum_text)
{
    char p[128], text[128];

    beside(p, folder, file_name, ".txt");
    if (text_file(p, text, sizeof text) >= 71 && !memcmp(text, "sha256=", 7)) {
        memcpy(sum_text, text + 7, 64);
        sum_text[64] = 0;
        return 1;
    }
    put(put(put(p, folder), file_name), ".sha256");
    if (text_file(p, text, sizeof text) >= 64) {
        memcpy(sum_text, text, 64);
        sum_text[64] = 0;
        return 2;
    }
    return 0;
}

/* backup*.raw files that have a checksum beside them */
static void list(void)
{
    share_entry_t root, dir, entry;
    share_dir_t at_dir;

    found_count = 0;
    if (!usb_h6_disk_sectors()) {
        say("put a USB stick in first");
        return;
    }
    if (share_open(stick_read)) {
        say("FAILED: cannot read the stick");
        return;
    }
    for (unsigned where = 0; where < sizeof places / sizeof *places; where++) {
        int first = found_count;
        share_root(&root);
        if (share_lookup(&root, places[where], &dir) != 1 || share_dir_open(&dir, &at_dir))
            continue;
        while (found_count < BACKUPS_MOST && share_dir_next(&at_dir, &entry) == 1) {
            if (entry.directory || strlen(entry.name) >= sizeof found->name || !ends(entry.name, ".raw") ||
                memcmp(entry.name, "backup", 6))
                continue;
            put(found[found_count].name, entry.name);
            found_count++;
        }
        /* now that the folder has been gone through: keep those with a checksum, and name them */
        int kept = first;
        for (int i = first; i < found_count; i++) {
            char text[128], sum_text[65];
            int kind = checksum(places[where], found[i].name, sum_text);
            if (!kind)
                continue;
            if (kept != i)
                put(found[kept].name, found[i].name);
            found[kept].folder = places[where];
            /* the name it was given; for one from before, the owner's label or else the end of the file's name */
            int length = (int)strlen(found[kept].name) - 4;     /* without ".raw" */
            int n = 0;
            if (kind == 1 && length > 7) {
                for (const char *p = found[kept].name + 7; n < length - 7 && n < (int)sizeof found->label - 1; n++)
                    text[n] = p[n];
                text[n] = 0;
            } else {
                char p[128];
                put(put(put(p, places[where]), found[kept].name), ".label");
                n = text_file(p, text, sizeof found->label);
                while (n > 0 && (text[n - 1] == '\n' || text[n - 1] == '\r' || text[n - 1] == ' '))
                    text[--n] = 0;
            }
            if (n <= 0) {
                const char *tail = found[kept].name + (length > 12 ? length - 12 : 0);
                char *end = put(text, "backup ..");
                while (*tail && *tail != '.')
                    *end++ = *tail++;
                *end = 0;
            }
            put(found[kept].label, text);
            kprintf("backup %d: %s%s (%s)\n", kept, places[where], found[kept].name, found[kept].label);
            kept++;
        }
        found_count = kept;
    }
    say(found_count ? "pick one: nothing is written" : "no backup on this stick");
}

static void compare(int i)
{
    const char *not;
    share_entry_t root;

    if (i < 0 || i >= found_count) {
        say("no such backup");
        return;
    }
    if ((not = nand_open(chip))) {
        fail(not);
        return;
    }
    blocks = nand_blocks();
    put(put(path, found[i].folder), found[i].name);
    if (share_open(stick_read) || !checksum(found[i].folder, found[i].name, wanted_sum) ||
        (share_root(&root), share_lookup(&root, path, &file) != 1)) {
        fail("cannot read the backup");
        return;
    }
    if (file.size != (uint64_t)blocks * BLOCK_RAW) {
        fail("that file is not the size of a backup");
        return;
    }
    sha256_start(&sha);
    at = 0;
    shown = -1;
    began = seconds();
    state = COMPARE;
    memset(&tally, 0, sizeof tally);
    unchecked_length = 0;
    differ = 0;
    memset(&spent, 0, sizeof spent);
    h6_perf_reset();
    kprintf("backup: comparing %s\n", path);
    progress("comparing");
}

static int file_read(uint8_t *to)
{
    uint64_t t = ticks();
    int ok = share_read(&file, (uint64_t)at * BLOCK_RAW, to, BLOCK_RAW) == BLOCK_RAW;
    spent.file += ticks() - t;
    return ok;
}

/* what the pass that just ended spent; the stick's own share of the file reads is what the USB driver counted */
static void report(const char *pass)
{
    uint64_t f;
    uint32_t runs = 0, average = 0, worst = 0;

    __asm__ volatile("mrs %0, CNTFRQ_EL0" : "=r"(f));
    h6_perf_get(H6_PERF_STICK_READ, (uint32_t)f, &runs, &average, &worst);
    uint32_t usb = (uint32_t)((uint64_t)runs * average / 1000), file_ms = in_ms(spent.file);
    kprintf("timers, %s, in ms: stick USB %d (%d reads), stick copying %d, checksum %d, NAND %d, ECC %d\n", pass,
            (int)usb, (int)runs, (int)(file_ms > usb ? file_ms - usb : 0), (int)in_ms(spent.sha), (int)in_ms(spent.nand),
            (int)in_ms(spent.ecc));
    memset(&spent, 0, sizeof spent);
    h6_perf_reset();
}

/* one block of the chip, read as a backup reads it, against the file's */
static void compare_step(void)
{
    if (!file_read(file_block)) {
        fail("cannot read the backup");
        return;
    }
    /* the file is checked as it goes by: a comparison writes nothing, so a damaged one can be told at the end */
    uint64_t t = ticks();
    sha256_add(&sha, file_block, BLOCK_RAW);
    spent.sha += ticks() - t;
    if (marked(at)) {
        tally.bad++;
        for (int i = 0; i < BLOCK_RAW; i++)
            if (file_block[i] && file_block[i] != 0xff) {
                kprintf("backup: block %d is bad here, and the backup has data for it\n", (int)at);
                break;
            }
    } else {
        int pages = 0;
        for (int p = 0; p < NAND_PPB; p++) {
            if (page(at, p, raw + p * NAND_PAGE)) {
                fail("a page of the NAND cannot be read");
                return;
            }
            pages += memcmp(raw + p * NAND_PAGE, file_block + p * NAND_PAGE, NAND_PAGE) != 0;
        }
        if (pages) {
            differ++;
            kprintf("backup: block %d differs in %d pages\n", (int)at, pages);
        }
    }
    if (++at < blocks) {
        progress("comparing");
        return;
    }
    state = IDLE;
    report("comparing");
    uint8_t digest[32];
    char got_sum[65];
    sha256_end(&sha, digest);
    hex(got_sum, digest, 32);
    if (strcmp(got_sum, wanted_sum)) {
        fail("the backup file is damaged");
        return;
    }
    kprintf("backup: the file matches its checksum\n");
    char s[sizeof status];
    put(number(put(s, ""), differ), differ == 1 ? " block differs, nothing written" : " blocks differ, nothing written");
    kprintf("backup: %d s in all, %d bad blocks skipped\n", (int)(seconds() - began), (int)tally.bad);
    say(s);
}

/* ---- for restore.c ---- */

const char *backup_open(int i, char *sum_text)
{
    share_entry_t root;

    if (i < 0 || i >= found_count)
        return "no such backup";
    put(put(path, found[i].folder), found[i].name);
    if (share_open(stick_read) || !checksum(found[i].folder, found[i].name, sum_text) ||
        (share_root(&root), share_lookup(&root, path, &file) != 1))
        return "cannot read the backup";
    if (file.size != (uint64_t)nand_blocks() * BLOCK_RAW)
        return "that file is not the size of a backup";
    return 0;
}

int backup_file_block(uint32_t block, uint8_t *out)
{
    return share_read(&file, (uint64_t)block * BLOCK_RAW, out, BLOCK_RAW) == BLOCK_RAW;
}

int backup_chip_page(uint32_t block, unsigned p, uint8_t *out)
{
    return page(block, p, out);
}

int backup_chip_marked(uint32_t block)
{
    return marked(block);
}

void backup_show(const char *text, int log)
{
    put(status, text);
    changed = 1;
    if (log)
        kprintf("restore: %s\n", status);
}

void backup_hex(char *to, const uint8_t *p, int n)
{
    hex(to, p, n);
}

/* Both are asked for from the menu, inside the keyboard's handling in the middle of the USB driver, where nothing may
 * wait on USB: so they are only noted here and done by backup_step(). */
static int want_start, want_stop;
static void stop(void);

void backup_list(void)
{
    if (state == IDLE && !restore_running())
        want_list = 1;
}

void backup_compare(int i)
{
    if (state == IDLE && want_compare < 0) {
        want_compare = i;
        say("starting");
    }
}

int backup_count(void)
{
    return found_count;
}

const char *backup_label(int i)
{
    return found[i].label;
}

void backup_start(const char *as)
{
    if (state == IDLE && !want_start) {
        int n = 0;
        while (as[n] && n < (int)sizeof asked - 1) {
            asked[n] = as[n];
            n++;
        }
        asked[n] = 0;
        want_start = 1;
        say("starting");
    }
}

static void start(void)
{
    const char *not;
    uint32_t sectors = usb_h6_disk_sectors();

    if (state != IDLE || restore_running())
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
    if (choose_name())
        return;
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

/* the .txt beside the backup: the checksum first, where it is looked for, the rest for whoever reads it */
static int write_text(const char *head, unsigned head_length)
{
    static const char pages[] = "\npages saved as read, without error correction (block page):\n";
    char p[128];
    h6_job_t j;

    beside(p, places[0], name, ".txt");
    if (h6_stream_begin(&j, usb_h6_disk, p, why, sizeof why) ||
        h6_stream_write(&j, head, head_length, why, sizeof why))
        return -1;
    if (unchecked_length && (h6_stream_write(&j, pages, sizeof pages - 1, why, sizeof why) ||
                             h6_stream_write(&j, unchecked, unchecked_length, why, sizeof why)))
        return -1;
    return h6_stream_end(&j, why, sizeof why);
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
    end = put(text, "sha256=");
    end = put(hex(end, digest, 32), "\nmachine=");
    end = put(machine(end), "\nNAND chip id=");
    end = put(hex(end, chip, 8), "\nmade by trapdoor, in the boot loader\n\n");
    end = put(number(end, tally.clean), " pages good as read\n");
    end = put(number(put(number(end, tally.fixed), " pages repaired by error correction ("), tally.bits),
              " bits): normal for NAND\n");
    end = put(number(end, tally.blank), " blank pages\n");
    end = put(number(put(number(end, tally.unchecked), " pages in a format without error correction this tool "
              "reads, saved as 5 reads agreed ("), tally.unsteady), " unsteady)\n");
    end = put(number(end, tally.bad), " bad blocks left out\n");
    kprintf("%s", text);
    if (write_text(text, (unsigned)(end - text))) {
        fail(why);
        return;
    }
    flush();
    char s[sizeof status];
    end = put(number(put(put(s, name + 7) - 4, ": done and checked, "), seconds() - began), " s");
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
    restore_stop();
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
    if (want_list) {
        want_list = 0;
        list();
        return;
    }
    if (want_compare >= 0) {
        int i = want_compare;
        want_compare = -1;
        compare(i);
        return;
    }
    if (state == COMPARE)
        compare_step();
    else if (state == COPY)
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
    int copying = state == COPY || state == CHECK;
    state = IDLE;
    say(copying ? "stopped: there is no backup from this run" : "stopped: nothing was written");
}

int backup_comparing(void)
{
    return state == COMPARE || want_compare >= 0;
}

int backup_running(void)
{
    return state != IDLE || want_start || want_compare >= 0 || restore_running() || install_running();
}

void backup_forget(void)
{
    if (!backup_running())
        status[0] = 0;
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
