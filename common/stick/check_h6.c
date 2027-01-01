/*
 * SPDX-License-Identifier: GPL-2.0-only
 *
 * Check a FAT32 or exFAT stick, and repair what is left when it was pulled out, or the power went, while it was written.
 *
 * Every folder is walked and every cluster a file or folder has is claimed in a bitmap; one claimed twice, or a chain
 * that ends too early, is serious. Then the table (exFAT: the bitmap on the stick) is compared with what was claimed.
 *
 * Repaired, because no file loses anything by it:
 *   - clusters that are taken but in no file: marked free. What they hold is given up; chkdsk on a PC could make files of it
 *   - a chain longer than its file: cut off at the file's end
 *   - exFAT: a file's clusters that are marked free: marked taken, before something else is put there
 *   - FAT32: copies of the table that differ: all made like the first, which is the one that was followed
 *   - FAT32: the count of free clusters
 *   - the mark that says the stick was not ejected, last and only if a second look finds nothing
 *
 * Anything else is serious, and then nothing is written at all: with a broken chain, what looks lost may be the rest of
 * a file. That is work for a PC. This is no full chkdsk: what is in the files is not read, names are not compared, and
 * unused pieces of long names, which do no harm, are not mentioned.
 *
 * Nothing here touches the H6, so the file also builds on a PC (test/check.sh).
 */

#include "check_h6.h"

#define SECTOR      512
#define BULK        128                     /* sectors at a time: as much as the stick takes at once */
#define BLOCKS      (H6_CHECK_CACHE / (BULK * SECTOR))
#define WINDOW      32                      /* sectors of a folder at a time */
#define DEEP        64                      /* folders in folders */
#define SET_MOST    19                      /* entries of one exFAT file */
#define PER         (SECTOR / 4)            /* entries of the table in a sector */

static const char unread[] = "the stick could not be read";
static const char unwritten[] = "the stick could not be written";
static const char stopped[] = "stopped";

static const h6_check_io_t *io;
static h6_check_t *so;
static h6_volume_t v;
static const char *why;
static int fixing;                          /* this walk cuts off chains that are too long */
static int stopping;                        /* whether a stop is heeded */
static uint32_t used;                       /* clusters claimed */
static uint32_t cached[BLOCKS];             /* which block of the table each place holds, from 1 */
static uint8_t window[WINDOW * SECTOR] __attribute__((aligned(64)));
static uint32_t window_first, window_count;
static uint8_t bulk[BULK * SECTOR] __attribute__((aligned(64)));
static uint8_t other[BULK * SECTOR] __attribute__((aligned(64)));
static uint8_t one[SECTOR] __attribute__((aligned(64)));
static uint32_t map_first;                  /* exFAT: the bitmap's first cluster, */
static uint64_t map_length;                 /* and its bytes */

static struct level {
    uint32_t first, cluster, left;          /* left: clusters still to come, of a folder in one piece */
    uint32_t entry;                         /* in this cluster */
    int contiguous, over;
    uint32_t path;                          /* how much of so->where is this folder's own path */
} level[DEEP];
static int depth;
static char path[sizeof ((h6_check_t *)0)->where];
static char name[20 * 13 + 1];

static uint32_t le(const uint8_t *p, int n)
{
    uint32_t x = 0;
    while (n--)
        x = x << 8 | p[n];
    return x;
}

static uint64_t le64(const uint8_t *p)
{
    return le(p, 4) | (uint64_t)le(p + 4, 4) << 32;
}

static void put_le(uint8_t *p, uint32_t x, int n)
{
    for (; n--; x >>= 8)
        *p++ = (uint8_t)x;
}

static void clear(void *p, uint32_t n)
{
    uint8_t *b = p;

    /* 8 bytes at a time: the bitmap is large. The pieces at the ends by the byte */
    for (; n && ((uintptr_t)b & 7); n--)
        *(volatile uint8_t *)b++ = 0;
    for (; n >= 8; n -= 8, b += 8)
        *(volatile uint64_t *)(void *)b = 0;
    for (; n; n--)
        *(volatile uint8_t *)b++ = 0;
}

static int fail(const char *reason)
{
    if (!why)
        why = reason;
    return -1;
}

/* ---- sectors ---- */

static int get(uint32_t lba, uint32_t count, void *to)
{
    return io->raw(lba, count, to, 0) ? fail(unread) : 0;
}

/* the only way to the stick: nothing outside the volume, whatever has gone wrong */
static int put(uint32_t lba, uint32_t count, void *from)
{
    if (lba < v.base || lba - v.base >= v.length || count > v.length - (lba - v.base) || io->raw(lba, count, from, 1))
        return fail(unwritten);
    return 0;
}

static void flush(void)
{
    if (io->flush)
        io->flush();
}

static int breathe(int percent)
{
    return io->progress && io->progress(so, percent) && stopping ? fail(stopped) : 0;
}

/* ---- clusters ---- */

static int in_volume(uint32_t c)
{
    return c >= 2 && c - 2 < v.clusters;
}

static uint32_t sector_of(uint32_t c)
{
    return v.heap + ((c - 2) << v.shift);
}

static int is_claimed(uint32_t c)
{
    return io->claimed[(c - 2) >> 3] >> ((c - 2) & 7) & 1;
}

/* the sector of the table that has a cluster's entry, in the cache; 0 on trouble */
static uint8_t *table_sector(uint32_t c)
{
    uint32_t sector = c / PER, block = sector / BULK, place = block % BLOCKS;
    uint8_t *at = io->cache + place * BULK * SECTOR;

    if (cached[place] != block + 1) {
        uint32_t count = v.fat_size - block * BULK;
        cached[place] = 0;
        if (get(v.fat + block * BULK, count < BULK ? count : BULK, at))
            return 0;
        cached[place] = block + 1;
    }
    return at + sector % BULK * SECTOR;
}

static int is_end(uint32_t x)
{
    return x >= (v.exfat ? 0xfffffff8u : 0x0ffffff8u);
}

static int is_bad(uint32_t x)
{
    return x == (v.exfat ? 0xfffffff7u : 0x0ffffff7u);
}

static int next_of(uint32_t c, uint32_t *next)
{
    const uint8_t *s = table_sector(c);

    if (!s)
        return -1;
    *next = le(s + 4 * (c % PER), 4) & (v.exfat ? 0xffffffffu : 0x0fffffffu);
    return 0;
}

/* make a cluster the last of its chain, in every copy of the table */
static int end_here(uint32_t c)
{
    uint8_t *s = table_sector(c);

    if (!s)
        return -1;
    uint8_t *e = s + 4 * (c % PER);
    put_le(e, v.exfat ? 0xffffffffu : (le(e, 4) & 0xf0000000u) | 0x0fffffffu, 4);
    for (uint32_t k = 0; k < v.copies; k++)
        if (put(v.fat + k * v.fat_size + c / PER, 1, s))
            return -1;
    return 0;
}

/* ---- what is found ---- */

static void path_add(uint32_t at, const char *s)
{
    while (*s && at < sizeof path - 1)
        path[at++] = *s++;
    path[at] = 0;
}

static uint32_t path_length(void)
{
    uint32_t n = 0;
    while (path[n])
        n++;
    return n;
}

/* something that is not repaired here, in the file whose path is in path[] */
static void serious(const char *what)
{
    if (so->serious++)
        return;
    so->what = what;
    for (uint32_t i = 0; i < sizeof path; i++)
        so->where[i] = path[i];
}

/* 0, or 1: it was claimed already */
static int claim(uint32_t c)
{
    uint8_t bit = (uint8_t)(1u << ((c - 2) & 7)), *b = &io->claimed[(c - 2) >> 3];

    if (*b & bit)
        return 1;
    *b |= bit;
    used++;
    return 0;
}

/*
 * Claim what a file or folder has, from its first cluster: `need` clusters of it, or with 0 all there are. 1 good, 0
 * something serious, -1 trouble with the stick
 */
static int claim_all(uint32_t first, uint32_t need, int contiguous)
{
    uint32_t c = first, next;

    if (contiguous && (!in_volume(first) || need > v.clusters - (first - 2))) {
        serious("damaged: it points nowhere");
        return 0;
    }
    for (uint32_t n = 1;; n++) {
        if (!in_volume(c)) {
            serious(n == 1 ? "damaged: it points nowhere" : "the rest of it is missing");
            return 0;
        }
        if (claim(c)) {
            serious("shares its space with another file");
            return 0;
        }
        if (!(n & 0xfff) && breathe(-1))
            return -1;
        if (contiguous) {
            if (n == need)
                return 1;
            c++;
            continue;
        }
        if (next_of(c, &next))
            return -1;
        if (is_end(next)) {
            if (n >= need)
                return 1;
            serious("the rest of it is missing");
            return 0;
        }
        if (n == need) {                    /* it goes on after the file's end */
            so->trims++;
            return fixing && end_here(c) ? -1 : 1;
        }
        c = next;
    }
}

/* clusters for so many bytes, or 0 when there cannot be that many */
static uint32_t clusters_of(uint64_t bytes)
{
    uint64_t n = (bytes >> (v.shift + 9)) + ((bytes & (((uint64_t)1 << (v.shift + 9)) - 1)) != 0);

    return n > v.clusters ? 0 : (uint32_t)n;
}

/* ---- folders ---- */

/* go into a folder whose clusters have been claimed */
static int enter(uint32_t first, uint32_t count, int contiguous)
{
    if (depth == DEEP) {
        serious("too many folders inside each other");
        return 0;
    }
    struct level *l = &level[depth++];
    l->first = l->cluster = first;
    l->left = count;
    l->contiguous = contiguous;
    l->entry = 0;
    l->over = 0;
    l->path = path_length();
    return 1;
}

/* the entry the folder is at, and its sector. 0: the folder ends here, or there is trouble (why is set) */
static uint8_t *entry_at(struct level *l, uint32_t *lba)
{
    uint32_t per = 1u << v.shift;

    if (l->entry == per * (SECTOR / 32)) {
        uint32_t next = l->cluster + 1;
        if (l->contiguous) {
            if (l->left <= 1)
                l->over = 1;
            else
                l->left--;
        } else if (next_of(l->cluster, &next)) {
            return 0;
        } else if (!in_volume(next)) {      /* the chain was sound when it was claimed: its end */
            l->over = 1;
        } else if (l->left && !--l->left) { /* exFAT: and no further than its length */
            l->over = 1;
        }
        if (!l->over) {
            l->cluster = next;
            l->entry = 0;
        }
    }
    if (l->over)
        return 0;
    uint32_t in = l->entry / (SECTOR / 32), at = sector_of(l->cluster) + in;
    if (at - window_first >= window_count) {
        uint32_t count = per - in < WINDOW ? per - in : WINDOW;
        window_count = 0;
        if (get(at, count, window))
            return 0;
        window_first = at;
        window_count = count;
    }
    *lba = at;
    return window + (at - window_first) * SECTOR + 32 * (l->entry % (SECTOR / 32));
}

static char plain(uint32_t c)
{
    return c < 32 || c > 126 ? '?' : (char)c;
}

/* ---- FAT32 ---- */

static uint8_t short_sum(const uint8_t *e)
{
    uint8_t sum = 0;
    for (int i = 0; i < 11; i++)
        sum = (uint8_t)((sum >> 1 | sum << 7) + e[i]);
    return sum;
}

/* the folder's entries until it ends or another folder is gone into: 0, or -1 */
static int walk_fat(void)
{
    static int parts, sum;                  /* of the long name in name[] so far; 0 none. Never kept over a folder */
    struct level *l = &level[depth - 1];
    uint8_t *e;
    uint32_t lba;

    parts = 0;
    while ((e = entry_at(l, &lba))) {
        uint32_t place = l->entry++;
        if (!(place & 0x3ff) && breathe(-1))
            return -1;
        if (!e[0]) {
            l->over = 1;
            break;
        }
        if (e[0] == 0xe5) {
            parts = 0;
            continue;
        }
        if ((e[11] & 0x3f) == 0x0f) {
            static const uint8_t where[13] = { 1, 3, 5, 7, 9, 14, 16, 18, 20, 22, 24, 28, 30 };
            int part = e[0] & 0x1f;
            if (e[0] & 0x40) {
                parts = part;
                sum = e[13];
                if (part <= 20)
                    name[part * 13] = 0;
            } else if (part != parts - 1 || sum != e[13]) {
                parts = 0;
            } else {
                parts = part;
            }
            if (parts < 1 || parts > 20) {
                parts = 0;
                continue;
            }
            for (int i = 0; i < 13; i++) {
                uint32_t c = le(e + where[i], 2);
                name[(part - 1) * 13 + i] = c ? plain(c) : 0;
            }
            continue;
        }
        if (e[11] & 0x08) {                 /* the stick's name */
            parts = 0;
            continue;
        }
        if (parts != 1 || sum != short_sum(e)) {
            int n = 0;
            for (int i = 0; i < 11; i++) {
                if (i == 8 && e[8] != ' ')
                    name[n++] = '.';
                if (e[i] != ' ')
                    name[n++] = plain(e[i]);
            }
            name[n] = 0;
        }
        parts = 0;

        uint32_t first = le(e + 20, 2) << 16 | le(e + 26, 2), size = le(e + 28, 4);
        int folder = e[11] & 0x10, strange = e[11] & 0xc0;
        for (int i = 0; i < 11; i++)
            strange |= e[i] < 32 && !(i == 0 && e[i] == 5);
        path[l->path] = 0;
        if (strange) {
            serious("holds something that is no name");
            l->over = 1;                    /* the rest of it is no better */
            break;
        }
        if (e[0] == '.') {                  /* this folder, and the one it is in */
            uint32_t up = depth > 1 ? level[depth - 2].first : 0;
            int dots = e[1] == '.' ? 2 : 1;
            for (int i = dots; i < 11; i++)
                strange |= e[i] != ' ';
            if (strange || depth == 1 || !folder ||
                (dots == 1 ? first != l->first : first != up && !(depth == 2 && !first)))
                serious("damaged: it is not where it should");
            continue;
        }
        if (l->path)
            path_add(l->path, "/");
        path_add(path_length(), name);
        if (folder) {
            so->folders++;
            int r = claim_all(first, 0, 0);
            if (r < 0)
                return -1;
            if (r && enter(first, 0, 0))
                return 0;
            continue;
        }
        so->files++;
        if (!size && first) {               /* clusters, and nothing in them */
            so->trims++;
            if (fixing) {
                put_le(e + 20, 0, 2);
                put_le(e + 26, 0, 2);
                if (put(lba, 1, e - 32 * (place % (SECTOR / 32))))
                    return -1;
            }
        } else if (size) {
            uint32_t need = clusters_of(size);
            if (!need)
                serious("its size is impossible");
            else if (claim_all(first, need, 0) < 0)
                return -1;
        }
    }
    if (why)
        return -1;
    if (l->over)
        depth--;
    return 0;
}

/* ---- exFAT ---- */

static int walk_exfat(void)
{
    static uint8_t set[SET_MOST * 32];
    struct level *l = &level[depth - 1];
    uint8_t *e;
    uint32_t lba;

    while ((e = entry_at(l, &lba))) {
        uint8_t type = e[0];
        if (!(l->entry++ & 0x3ff) && breathe(-1))
            return -1;
        if (!type) {
            l->over = 1;
            break;
        }
        path[l->path] = 0;
        if (!(type & 0x80) || type == 0x83)     /* not in use; the stick's name */
            continue;
        if (type == 0x81 || type == 0x82) {     /* the bitmap, and the table of capitals */
            uint64_t length = le64(e + 24);
            uint32_t first = le(e + 20, 4), need = clusters_of(length);
            if (depth != 1 || !need || (type == 0x81 && (map_first || (e[1] & 1) || length < (v.clusters + 7ull) / 8))) {
                serious("its tables are damaged");
                continue;
            }
            if (type == 0x81)
                map_first = first, map_length = length;
            if (claim_all(first, need, 0) < 0)
                return -1;
            continue;
        }
        if (type != 0x85) {
            if ((type & 0x60) == 0x20)          /* may be passed over by who does not know it, and is alone */
                continue;
            serious("holds something that is no name");
            continue;
        }

        uint32_t more = e[1], got = 1;
        uint16_t sum = 0;
        if (more < 2 || more > SET_MOST - 1) {
            serious("holds a damaged name");
            continue;
        }
        for (int i = 0; i < 32; i++)
            set[i] = e[i];
        for (; got <= more && (e = entry_at(l, &lba)) && (e[0] & 0xc0) == 0xc0; got++, l->entry++)
            for (int i = 0; i < 32; i++)
                set[32 * got + i] = e[i];
        if (why)
            return -1;
        for (uint32_t i = 0; i < 32 * got; i++)
            if (i != 2 && i != 3)
                sum = (uint16_t)((sum >> 1 | sum << 15) + set[i]);
        if (got != more + 1 || sum != le(set + 2, 2) || set[32] != 0xc0) {
            serious("holds a damaged name");
            continue;
        }
        uint32_t letters = set[35], n = 0;
        int strange = 0;
        for (uint32_t i = 2; i <= more; i++) {
            if (set[32 * i] == 0xc1)
                for (int k = 0; k < 15 && n < letters; k++)
                    name[n++] = plain(le(set + 32 * i + 2 + 2 * k, 2));
            else
                strange |= set[32 * i + 1] & 1; /* something of a maker's own, with clusters */
        }
        name[n] = 0;
        if (l->path)
            path_add(l->path, "/");
        path_add(path_length(), name);
        uint32_t first = le(set + 52, 4);
        uint64_t length = le64(set + 56), valid = le64(set + 40);
        int contiguous = set[33] & 2, folder = set[4] & 0x10;
        uint32_t need = clusters_of(length);
        if (folder)
            so->folders++;
        else
            so->files++;
        if (strange) {
            serious("has parts this check does not know");
            continue;
        }
        if (valid > length || (length && !need) || (!length && first) || (folder && !length)) {
            serious("its size is impossible");
            continue;
        }
        if (!length)
            continue;
        int r = claim_all(first, need, contiguous);
        if (r < 0)
            return -1;
        if (r && folder && enter(first, need, contiguous))
            return 0;
    }
    if (why)
        return -1;
    if (l->over)
        depth--;
    return 0;
}

/* every folder, from the root: 0, or -1 */
static int walk(void)
{
    clear(io->claimed, (v.clusters + 7) / 8);
    clear(cached, sizeof cached);
    window_count = 0;
    used = 0;
    so->files = so->folders = so->trims = 0;
    map_first = 0;
    depth = 0;
    path[0] = 0;
    int r = claim_all(v.root, 0, 0);
    if (r < 0)
        return -1;
    if (r)
        enter(v.root, 0, 0);
    while (depth)
        if (v.exfat ? walk_exfat() : walk_fat())
            return -1;
    path[0] = 0;
    if (v.exfat && !map_first)
        serious("its tables are damaged");
    return 0;
}

/* ---- the tables ---- */

/* FAT32: the table against what is claimed, and with fix made so. free: how many clusters are free in the end */
static int scan_fat(int fix, uint32_t *free)
{
    uint32_t sectors = (v.clusters + 2 + PER - 1) / PER, c = 0;

    *free = 0;
    for (uint32_t at = 0; at < sectors; at += BULK) {
        uint32_t count = sectors - at < BULK ? sectors - at : BULK;
        int changed = 0;
        if (breathe((int)((uint64_t)at * 100 / sectors)) || get(v.fat + at, count, bulk))
            return -1;
        for (uint32_t i = 0; i < count * PER && c < v.clusters + 2; i++, c++) {
            uint32_t x = le(bulk + 4 * i, 4);
            if (c < 2)
                continue;
            if ((x & 0x0fffffff) && !is_bad(x & 0x0fffffff) && !is_claimed(c)) {
                if (fix) {
                    put_le(bulk + 4 * i, x & 0xf0000000, 4);
                    changed = 1;
                    ++*free;
                } else {
                    so->lost++;
                }
            } else if (!(x & 0x0fffffff)) {
                ++*free;
            }
        }
        if (changed && put(v.fat + at, count, bulk))
            return -1;
        for (uint32_t k = 1; k < v.copies; k++) {
            uint32_t lba = v.fat + k * v.fat_size + at;
            int differ = 0;
            if (get(lba, count, other))
                return -1;
            for (uint32_t s = 0; s < count; s++) {
                int here = 0;
                for (uint32_t i = s * PER; i < (s + 1) * PER; i++)
                    /* not the marks of the second entry, which are looked at with the mark in the first sector */
                    here |= ((le(bulk + 4 * i, 4) ^ le(other + 4 * i, 4)) & (at + i == 1 ? 0x03ffffff : 0x0fffffff)) != 0;
                differ |= here;
                if (!fix)
                    so->differ += (uint32_t)here;
            }
            if (fix && differ && put(lba, count, bulk))
                return -1;
        }
    }
    return 0;
}

/* exFAT: likewise, with the bitmap */
static int scan_exfat(int fix)
{
    uint32_t bytes = (v.clusters + 7) / 8, done = 0, c = map_first;

    while (done < bytes) {
        for (uint32_t s = 0; s < 1u << v.shift && done < bytes; s += BULK) {
            uint32_t count = (1u << v.shift) - s, want = (bytes - done + SECTOR - 1) / SECTOR;
            int changed = 0;
            count = count < BULK ? count : BULK;
            count = count < want ? count : want;
            if (breathe((int)((uint64_t)done * 100 / bytes)) || get(sector_of(c) + s, count, bulk))
                return -1;
            for (uint32_t i = 0; i < count * SECTOR && done < bytes; i++, done++) {
                uint8_t has = bulk[i], all = 0xff;
                if (done == bytes - 1 && (v.clusters & 7))
                    all = (uint8_t)((1u << (v.clusters & 7)) - 1);
                uint8_t off = (uint8_t)((has ^ io->claimed[done]) & all);
                for (int bit = 0; off && bit < 8; bit++) {
                    uint32_t cluster = 2 + 8 * done + (uint32_t)bit, next;
                    if (!(off >> bit & 1))
                        continue;
                    if (has >> bit & 1) {
                        if (next_of(cluster, &next))
                            return -1;
                        if (is_bad(next))
                            continue;
                        so->lost += !fix;
                    } else {
                        so->unmarked += !fix;
                    }
                    bulk[i] ^= (uint8_t)(1u << bit);
                    changed = 1;
                }
            }
            if (fix && changed && put(sector_of(c) + s, count, bulk))
                return -1;
        }
        if (done < bytes) {
            uint32_t next;
            if (next_of(c, &next))
                return -1;
            if (!in_volume(next))
                return fail("the stick needs checking on a PC");
            c = next;
        }
    }
    return 0;
}

/* FSInfo in one[]: 1 if it is one */
static int info(void)
{
    if (!v.fsinfo)
        return 0;
    if (get(v.base + v.fsinfo, 1, one))
        return -1;
    return le(one, 4) == 0x41615252 && le(one + 484, 4) == 0x61417272 && le(one + 510, 2) == 0xaa55;
}

static int info_write(uint32_t free)
{
    int r = info();

    if (r <= 0)
        return r;
    put_le(one + 488, free, 4);
    return put(v.base + v.fsinfo, 1, one);
}

/* ---- the marks ---- */

/* the first sector: the marks, and what the writers refuse */
static int look_marks(void)
{
    if (get(v.base, 1, one))
        return -1;
    if (!v.exfat) {
        if (le(one + 17, 2) || le(one + 19, 2) || le(one + 22, 2) || le(one + 42, 2))
            serious("its first sector is damaged");
        so->marked |= one[65] & 1;
        int errors = one[65] & 2;
        for (uint32_t k = 0; k < v.copies; k++) {
            if (get(v.fat + k * v.fat_size, 1, one))
                return -1;
            uint32_t x = le(one + 4, 4);
            so->marked |= !(x & 0x08000000);
            errors |= !(x & 0x04000000);
        }
        if (errors)
            serious("it has had read or write errors");
        return 0;
    }
    if (one[110] != 1 || one[105] != 1)
        serious("an unknown kind of exFAT");
    so->marked |= (one[106] & 2) != 0;
    if (one[106] & 4)
        serious("it has had read or write errors");
    uint32_t sum = 0;
    for (uint32_t s = 0; s < 12; s++) {
        if (get(v.base + s, 1, one))
            return -1;
        for (uint32_t i = 0; s < 11 && i < SECTOR; i++)
            if (s || (i != 106 && i != 107 && i != 112))
                sum = (sum >> 1 | sum << 31) + one[i];
    }
    if (le(one, 4) != sum)
        serious("its first sector is damaged");
    return 0;
}

/* put the mark there, or take it away */
static int mark(int on)
{
    if (!v.exfat && !on)
        for (uint32_t k = v.copies; k--;) {
            if (get(v.fat + k * v.fat_size, 1, one))
                return -1;
            if (le(one + 4, 4) & 0x08000000)
                continue;
            one[7] |= 0x08;
            if (put(v.fat + k * v.fat_size, 1, one))
                return -1;
        }
    if (get(v.base, 1, one))
        return -1;
    uint8_t *flag = one + (v.exfat ? 106 : 65), bit = v.exfat ? 2 : 1;
    *flag = on ? *flag | bit : *flag & (uint8_t)~bit;
    if (v.exfat && !on)
        one[112] = (uint8_t)((uint64_t)used * 100 / v.clusters);
    return put(v.base, 1, one);
}

/* ---- */

static int look(void)
{
    uint32_t free = 0;
    int r;

    clear(so, sizeof *so);
    if (look_marks() || walk())
        return -1;
    if (so->serious)                        /* what looks lost may be the rest of a file */
        return 0;
    if (v.exfat ? scan_exfat(0) : scan_fat(0, &free))
        return -1;
    so->lost_bytes = (uint64_t)so->lost << (v.shift + 9);
    if (!v.exfat) {
        if ((r = info()) < 0)
            return -1;
        uint32_t said = r ? le(one + 488, 4) : 0xffffffff;
        so->count_wrong = said != 0xffffffff && said != free;
    }
    return 0;
}

static int begin(const h6_check_io_t *with, h6_check_t *found)
{
    static char reason[64];

    io = with;
    so = found;
    why = 0;
    fixing = 0;
    stopping = 1;
    clear(so, sizeof *so);
    if (h6_find_volume(io->raw, &v, reason, sizeof reason))
        return fail(reason);
    return 0;
}

int h6_check_marked(write_raw_t raw)
{
    static const h6_check_io_t nothing;
    static h6_check_t marks;
    h6_check_io_t with = nothing;

    with.raw = raw;
    int r = begin(&with, &marks) || look_marks() ? -1 : marks.marked || marks.serious;
    io = 0;
    return r;
}

int h6_check_wanted(const h6_check_t *f)
{
    return !f->serious && (f->marked || f->lost || f->unmarked || f->trims || f->differ || f->count_wrong);
}

const char *h6_check(const h6_check_io_t *with, h6_check_t *found)
{
    return begin(with, found) || look() ? why : 0;
}

const char *h6_check_repair(const h6_check_io_t *with, h6_check_t *found)
{
    static h6_check_t again;
    uint32_t free = 0;

    if (begin(with, found) || look())
        return why;
    if (found->serious)
        return "the stick needs checking on a PC";
    if (!h6_check_wanted(found))
        return 0;

    /* ---- from here on the stick is written, and a stop is not heeded ---- */

    stopping = 0;
    if (mark(1))
        return why;
    flush();
    if (!v.exfat && info_write(0xffffffff))
        return why;
    again = *found;
    so = &again;
    if (found->trims) {
        fixing = 1;
        int r = walk();
        fixing = 0;
        if (r)
            return why;
        if (so->serious)
            return "the stick needs checking on a PC";
        flush();
    }
    if (v.exfat ? scan_exfat(1) : scan_fat(1, &free) || info_write(free))
        return why;
    flush();

    /* is it sound now? */
    if (look())
        return why;
    so->marked = 0;
    if (so->serious || h6_check_wanted(so))
        return "the repair did not hold: check it on a PC";
    if (mark(0))
        return why;
    flush();
    return 0;
}
