/* SPDX-License-Identifier: GPL-2.0-only
 * check_h6.c on an image in a file, for check.sh and check.py.
 *   check IMAGE look | repair | cut N          cut: the power goes at the Nth write of the repair
 *   check IMAGE fill SEED                      folders and files in pieces, through store_h6.c
 */
#define _FILE_OFFSET_BITS 64
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "check_h6.h"
#include "store_h6.h"

static FILE *image;
static long left = -1, writes, reads;

static int raw(uint32_t lba, uint32_t count, void *data, int write)
{
    if (count < 1 || count > 128) {
        printf("a transfer of %u sectors\n", count);
        exit(3);
    }
    if (fseeko(image, (off_t)lba * 512, SEEK_SET))
        return -1;
    if (!write) {
        reads++;
        return fread(data, 512, count, image) == count ? 0 : -1;
    }
    writes++;
    if (left == 0)
        return -1;
    if (left > 0)
        left--;
    return fwrite(data, 512, count, image) == count ? 0 : -1;
}

static int flush(void) { return -1; }           /* as the many sticks that refuse it */

static int fill(unsigned seed)
{
    const h6_store_t *s = h6_store(raw, 0, 0);
    static uint8_t data[32768];
    char name[200];
    static uint32_t size[400];
    int bad = 0;

    srand(seed);
    bad |= s->make_dir("Empty folder") || s->make_dir("A folder") || s->make_dir("A folder/deeper") || s->make_dir("A folder/deeper/DEEPEST");
    /* several files grow by turns, so that they lie in pieces; some go again, so that the free room does too */
    static const char *const in[] = { "", "A folder/", "A folder/deeper/", "A folder/deeper/DEEPEST/" };
    for (int i = 0; i < 300; i++) {
        snprintf(name, sizeof name, i & 1 ? "%sF%d.DAT" : "%sA file with a long name, number %d.data", in[i & 3], i);
        bad |= s->create(name);
    }
    for (int i = 0; i < 1500; i++) {
        int k = rand() % 300;
        uint32_t n = 1 + (uint32_t)rand() % sizeof data;
        if (k % 17 == 0)
            continue;                           /* these stay empty */
        memset(data, k, sizeof data);
        snprintf(name, sizeof name, k & 1 ? "%sF%d.DAT" : "%sA file with a long name, number %d.data", in[k & 3], k);
        bad |= s->write(name, size[k], data, n);
        size[k] += n;
    }
    for (int k = 5; k < 300; k += 9) {
        snprintf(name, sizeof name, k & 1 ? "%sF%d.DAT" : "%sA file with a long name, number %d.data", in[k & 3], k);
        bad |= s->remove(name);
    }
    s->flush();
    return bad;
}

int main(int argc, char **argv)
{
    h6_check_t f;
    h6_check_io_t io = { raw, flush, 0, 0, 0 };

    if (argc < 3 || !(image = fopen(argv[1], "r+b")))
        return 2;
    if (!strcmp(argv[2], "fill")) {
        int bad = fill((unsigned)atoi(argv[3]));
        return fclose(image) || bad;
    }
    /* what was in the memory before must not matter */
    io.claimed = aligned_alloc(64, H6_CHECK_ROOM), io.cache = aligned_alloc(64, H6_CHECK_CACHE);
    memset(io.claimed, 0xa5, H6_CHECK_ROOM), memset(io.cache, 0xa5, H6_CHECK_CACHE);
    if (!strcmp(argv[2], "cut"))
        left = atol(argv[3]);
    const char *why = strcmp(argv[2], "look") ? h6_check_repair(&io, &f) : h6_check(&io, &f);
    printf("{\"why\": \"%s\", \"files\": %u, \"folders\": %u, \"marked\": %d, \"lost\": %u, \"unmarked\": %u, \"trims\": %u, "
           "\"differ\": %u, \"count\": %d, \"bytes\": %llu, \"serious\": %u, \"what\": \"%s\", \"where\": \"%s\", \"wanted\": %d, "
           "\"reads\": %ld, \"writes\": %ld}\n", why ? why : "", f.files, f.folders, f.marked != 0, f.lost, f.unmarked, f.trims, f.differ,
           f.count_wrong, (unsigned long long)f.lost_bytes, f.serious, f.what ? f.what : "", f.where, h6_check_wanted(&f), reads, writes);
    free(io.claimed), free(io.cache);
    return fclose(image) != 0;
}
