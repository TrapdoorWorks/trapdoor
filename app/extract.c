/* SPDX-License-Identifier: GPL-2.0-only
 * See extract.h. What is copied and from where is what trapdoor-linux's installer copies (copy_from_stock in
 * installer/init): the Kickstarts from stock's root file system (ext2), and out of the launcher's resources.bod the
 * disk images (squashfs images inside it) and the built-in games (gzip streams that carry their names). To that come
 * stock's kernel and ramdisk out of the "boot" partition.
 */
#include <string.h>
#include "extract.h"
#include "inflate.h"

#define RESOURCES   "usr/share/manhattan/resources.bod"
#define KICKSTARTS  "usr/share/amiberry/kickstarts"
#define NAME_MOST   100
#define FOUND_MOST  64

static const struct extract_io *io;
static struct extract_tally *tally;
static const char *stopped;                 /* why nothing more can be done: the stick, or the owner */

static uint32_t le16(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8; }
static uint32_t le32(const uint8_t *p) { return le16(p) | le16(p + 2) << 16; }
static uint64_t le64(const uint8_t *p) { return le32(p) | (uint64_t)le32(p + 4) << 32; }

/* ---------------------------------------------------------------- one file out */

static int out_begin(const char *folder, const char *name)
{
    int r = io->begin(io->ctx, folder, name);
    if (r < 0)
        stopped = "the stick cannot be written";
    else if (!r)
        tally->there++;
    return r;
}

static int out_write(const void *data, uint32_t n)
{
    if (io->write(io->ctx, data, n)) {
        stopped = "stopped: the stick cannot be written, or esc";
        return -1;
    }
    return 0;
}

static void out_end(int good)
{
    if (io->end(io->ctx, good) && good) {
        stopped = "the stick cannot be written";
        good = 0;
    }
    if (good)
        tally->copied++;
    else
        tally->lost++;
}

/* ---------------------------------------------------------------- stock's root file system: ext2, or ext4 */

#define BLOCK_MOST  4096

static struct {
    uint32_t bs, ipg, inode_size, gdt, desc_size, incompat;
    uint8_t ind[3][BLOCK_MOST];             /* the indirect blocks last used, one for each depth */
    uint32_t ind_at[3];
} fs;

struct inode {
    uint32_t mode, flags;
    uint64_t size;
    uint8_t block[60];
};

static int disk(uint64_t at, void *data, uint32_t n)
{
    return io->read(io->ctx, 0, at, data, n);
}

static int fs_open(void)
{
    uint8_t sb[256];

    if (disk(1024, sb, sizeof sb) || le16(sb + 56) != 0xef53)
        return -1;
    fs.bs = 1024u << le32(sb + 24);
    fs.ipg = le32(sb + 40);
    fs.inode_size = le32(sb + 76) ? le16(sb + 88) : 128;
    fs.incompat = le32(sb + 96);
    fs.gdt = le32(sb + 20) + 1;
    fs.desc_size = fs.incompat & 0x80 ? le16(sb + 254) : 32;
    memset(fs.ind_at, 0, sizeof fs.ind_at);
    return fs.bs > BLOCK_MOST || !fs.ipg || !fs.inode_size || !fs.desc_size ? -1 : 0;
}

static int inode_read(uint32_t n, struct inode *i)
{
    uint8_t d[64], raw[128];

    if (!n || disk((uint64_t)fs.gdt * fs.bs + (uint64_t)((n - 1) / fs.ipg) * fs.desc_size, d, 32))
        return -1;
    uint64_t table = le32(d + 8);
    if (fs.desc_size >= 64) {
        if (disk((uint64_t)fs.gdt * fs.bs + (uint64_t)((n - 1) / fs.ipg) * fs.desc_size, d, 64))
            return -1;
        table |= (uint64_t)le32(d + 40) << 32;
    }
    if (disk(table * fs.bs + (uint64_t)((n - 1) % fs.ipg) * fs.inode_size, raw, sizeof raw))
        return -1;
    i->mode = le16(raw);
    i->size = le32(raw + 4) | ((i->mode & 0xf000) == 0x8000 ? (uint64_t)le32(raw + 108) << 32 : 0);
    i->flags = le32(raw + 32);
    memcpy(i->block, raw + 40, 60);
    return 0;
}

/* an entry of an indirect block, kept for the next */
static int indirect(int depth, uint32_t block, uint32_t entry, uint32_t *out)
{
    if (!block) {
        *out = 0;
        return 0;
    }
    if (fs.ind_at[depth] != block) {
        if (disk((uint64_t)block * fs.bs, fs.ind[depth], fs.bs))
            return -1;
        fs.ind_at[depth] = block;
    }
    *out = le32(fs.ind[depth] + 4 * entry);
    return 0;
}

/* where block n of the file is: 0 for a hole */
static int block_of(const struct inode *i, uint32_t n, uint64_t *out)
{
    static uint8_t node[BLOCK_MOST];

    if (i->flags & 0x80000) {                           /* extents */
        const uint8_t *h = i->block;
        for (int depth = 0; depth < 6; depth++) {
            uint32_t entries = le16(h + 2), deeper = le16(h + 6), k;
            if (le16(h) != 0xf30a)
                return -1;
            if (!deeper) {
                for (k = 0; k < entries; k++) {
                    const uint8_t *e = h + 12 + 12 * k;
                    uint32_t first = le32(e), len = le16(e + 4), written = len <= 32768;
                    if (!written)
                        len -= 32768;
                    if (n >= first && n < first + len) {
                        *out = written ? (le32(e + 8) | (uint64_t)le16(e + 6) << 32) + (n - first) : 0;
                        return 0;
                    }
                }
                *out = 0;
                return 0;
            }
            for (k = 1; k < entries && le32(h + 12 + 12 * k) <= n; k++)
                ;
            const uint8_t *e = h + 12 + 12 * (k - 1);
            if (disk((le32(e + 4) | (uint64_t)le16(e + 8) << 32) * fs.bs, node, fs.bs))
                return -1;
            h = node;
        }
        return -1;
    }

    uint32_t per = fs.bs / 4, b;
    if (n < 12) {
        *out = le32(i->block + 4 * n);
        return 0;
    }
    n -= 12;
    if (n < per) {
        if (indirect(0, le32(i->block + 48), n, &b))
            return -1;
    } else if ((n -= per) < per * per) {
        if (indirect(1, le32(i->block + 52), n / per, &b) || indirect(0, b, n % per, &b))
            return -1;
    } else {
        n -= per * per;
        if (indirect(2, le32(i->block + 56), n / (per * per), &b) || indirect(1, b, n / per % per, &b)
            || indirect(0, b, n % per, &b))
            return -1;
    }
    *out = b;
    return 0;
}

static int file_read(const struct inode *i, uint64_t at, void *data, uint32_t count)
{
    uint8_t *to = data;

    if (at + count > i->size)
        return -1;
    while (count) {
        uint64_t block, next;
        uint32_t skip = (uint32_t)(at % fs.bs), n = fs.bs - skip, k = (uint32_t)(at / fs.bs);
        if (block_of(i, k, &block))
            return -1;
        /* blocks that follow one another are read in one go */
        while (n < count && n < 0x10000) {
            if (block_of(i, k + (skip + n) / fs.bs, &next))
                return -1;
            if (next != (block ? block + (skip + n) / fs.bs : 0))
                break;
            n += fs.bs;
        }
        if (n > count)
            n = count;
        if (!block)
            memset(to, 0, n);
        else if (disk(block * fs.bs + skip, to, n))
            return -1;
        at += n;
        to += n;
        count -= n;
    }
    return 0;
}

/* entry number k (from 0) of a folder: 1 found, 0 no more */
static int entry_of(const struct inode *dir, uint32_t k, char *name, uint32_t *number)
{
    uint8_t h[8];

    for (uint64_t at = 0; at + 8 <= dir->size;) {
        if (file_read(dir, at, h, 8))
            return -1;
        uint32_t ino = le32(h), rec = le16(h + 4), len = h[6];
        if (rec < 8)
            return -1;
        if (ino && len && !k--) {
            if (file_read(dir, at + 8, name, len))
                return -1;
            name[len] = 0;
            *number = ino;
            return 1;
        }
        at += rec;
    }
    return 0;
}

static int lookup(const char *path, struct inode *i)
{
    static char name[256];

    if (inode_read(2, i))
        return -1;
    while (*path) {
        uint32_t len = 0, ino = 0;
        while (path[len] && path[len] != '/')
            len++;
        for (uint32_t k = 0;; k++) {
            uint32_t n;
            if (entry_of(i, k, name, &n) != 1)
                return -1;
            if (strlen(name) == len && !memcmp(name, path, len)) {
                ino = n;
                break;
            }
        }
        if (inode_read(ino, i))
            return -1;
        path += len + (path[len] == '/');
    }
    return 0;
}

/* ---------------------------------------------------------------- unpacking */

static struct inflate zip;
static uint8_t chunk[0x20000], packed[0x20000], plain[0x20000];

struct stream {                             /* packed bytes out of resources.bod; unpacked ones to the file or to memory */
    const struct inode *file;
    uint64_t at, end;
    uint8_t *to;
    uint32_t room, got;
};

static int stream_in(void *ctx, uint8_t *buf, uint32_t max)
{
    struct stream *s = ctx;
    uint64_t left = s->end - s->at;
    uint32_t n = left < max ? (uint32_t)left : max;

    if (n && file_read(s->file, s->at, buf, n))
        return -1;
    s->at += n;
    return (int)n;
}

static int stream_out(void *ctx, const uint8_t *data, uint32_t n)
{
    struct stream *s = ctx;

    if (!s->to)
        return out_write(data, n);
    if (n > s->room - s->got)
        return -1;
    memcpy(s->to + s->got, data, n);
    s->got += n;
    return 0;
}

struct memory { const uint8_t *from; uint32_t left; };

static int memory_in(void *ctx, uint8_t *buf, uint32_t max)
{
    struct memory *m = ctx;
    uint32_t n = m->left < max ? m->left : max;

    memcpy(buf, m->from, n);
    m->from += n;
    m->left -= n;
    return (int)n;
}

struct into { uint8_t *to; uint32_t room, got; };

static int into_out(void *ctx, const uint8_t *data, uint32_t n)
{
    struct into *o = ctx;

    if (n > o->room - o->got)
        return -1;
    memcpy(o->to + o->got, data, n);
    o->got += n;
    return 0;
}

struct both { struct memory in; struct into out; };
static int both_in(void *ctx, uint8_t *buf, uint32_t max) { return memory_in(&((struct both *)ctx)->in, buf, max); }
static int both_out(void *ctx, const uint8_t *d, uint32_t n) { return into_out(&((struct both *)ctx)->out, d, n); }

/* a zlib stream from memory to memory: its length, or -1 */
static int unzip(const uint8_t *from, uint32_t n, uint8_t *to, uint32_t room)
{
    struct both b = { { from, n }, { to, room, 0 } };

    return inflate_run(&zip, 1, both_in, both_out, &b) ? -1 : (int)b.out.got;
}

/* ---------------------------------------------------------------- squashfs, inside resources.bod */

#define META    8192

static struct {
    const struct inode *file;
    uint64_t base, size, inodes, dirs, frags;
    uint32_t block, fragments;
} sq;

struct meta {                               /* a place in the metadata: a block, and how far into it unpacked */
    uint64_t next;
    uint32_t at, have;
    uint8_t data[META];
};

static int image(uint64_t at, void *data, uint32_t n)
{
    return at + n > sq.size ? -1 : file_read(sq.file, sq.base + at, data, n);
}

static int meta_block(struct meta *m)
{
    static uint8_t raw[META];
    uint8_t h[2];

    if (image(m->next, h, 2))
        return -1;
    uint32_t n = le16(h) & 0x7fff, stored = le16(h) & 0x8000;
    if (!n || n > META || image(m->next + 2, stored ? m->data : raw, n))
        return -1;
    int got = stored ? (int)n : unzip(raw, n, m->data, META);
    if (got <= 0)
        return -1;
    m->have = (uint32_t)got;
    m->at = 0;
    m->next += 2 + n;
    return 0;
}

static int meta_start(struct meta *m, uint64_t block, uint32_t offset)
{
    m->next = block;
    if (meta_block(m) || offset > m->have)
        return -1;
    m->at = offset;
    return 0;
}

static int meta_get(struct meta *m, void *data, uint32_t n)
{
    uint8_t *to = data;

    while (n) {
        if (m->at == m->have && meta_block(m))
            return -1;
        uint32_t k = m->have - m->at < n ? m->have - m->at : n;
        memcpy(to, m->data + m->at, k);
        m->at += k;
        to += k;
        n -= k;
    }
    return 0;
}

static int squash_open(const struct inode *file, uint64_t base, uint64_t *root)
{
    uint8_t s[96];

    if (file_read(file, base, s, sizeof s) || memcmp(s, "hsqs", 4) || le16(s + 28) != 4 || le16(s + 20) != 1
        || le32(s + 12) > sizeof plain || le32(s + 12) != 1u << le16(s + 22))
        return -1;
    sq.file = file;
    sq.base = base;
    sq.block = le32(s + 12);
    sq.fragments = le32(s + 16);
    *root = le64(s + 32);
    sq.size = le64(s + 40);
    sq.inodes = le64(s + 64);
    sq.dirs = le64(s + 72);
    sq.frags = le64(s + 80);
    return sq.size > file->size - base ? -1 : 0;
}

/* one data block, or a fragment block, unpacked into plain[]: its length, or -1 */
static int data_block(uint64_t at, uint32_t word, uint32_t whole)
{
    uint32_t n = word & 0xffffff;

    if (!word) {                            /* a hole */
        memset(plain, 0, whole);
        return (int)whole;
    }
    if (n > sizeof packed)
        return -1;
    if (word & 0x1000000)
        return image(at, plain, n) ? -1 : (int)n;
    return image(at, packed, n) ? -1 : unzip(packed, n, plain, sizeof plain);
}

static int ends_in(const char *name, const char *ending)
{
    size_t n = strlen(name), e = strlen(ending);

    if (n < e)
        return 0;
    for (size_t i = 0; i < e; i++) {
        char c = name[n - e + i];
        if ((c >= 'A' && c <= 'Z' ? c + 32 : c) != ending[i])
            return 0;
    }
    return 1;
}

static int is_disk(const char *name)
{
    static const char *const endings[] = { ".vhd", ".uae", ".hdf", ".iso", ".cue", ".bin", ".adf", ".img" };

    for (unsigned i = 0; i < sizeof endings / sizeof endings[0]; i++)
        if (ends_in(name, endings[i]))
            return 1;
    return 0;
}

/* a regular file of the image, its inode read up to the block sizes */
static void squash_file(struct meta *m, int extended, const char *name)
{
    uint8_t h[40], w[8];
    uint64_t start, size;
    uint32_t frag, offset;

    if (meta_get(m, h, extended ? 40 : 16)) {
        tally->lost++;
        return;
    }
    if (extended) {
        start = le64(h);
        size = le64(h + 8);
        frag = le32(h + 28);
        offset = le32(h + 32);
    } else {
        start = le32(h);
        frag = le32(h + 4);
        offset = le32(h + 8);
        size = le32(h + 12);
    }
    if (out_begin("Disks", name) != 1)
        return;

    uint64_t done = 0;
    int good = 1;
    while (good && done < size && (frag == 0xffffffff || size - done >= sq.block)) {
        uint32_t whole = size - done < sq.block ? (uint32_t)(size - done) : sq.block;
        if (meta_get(m, w, 4)) {
            good = 0;
            break;
        }
        int n = data_block(start, le32(w), whole);
        good = n == (int)whole && !out_write(plain, whole);
        start += le32(w) & 0xffffff;
        done += whole;
        io->say(io->ctx, name, (int)(done * 100 / size));
    }
    if (good && done < size) {              /* the tail lies with others' in a fragment block */
        static struct meta table;
        uint8_t p[8], e[16];
        good = frag < sq.fragments && !image(sq.frags + 8 * (frag / 512), p, 8)
               && !meta_start(&table, le64(p), 0);
        for (uint32_t k = 0; good && k <= frag % 512; k++)
            good = !meta_get(&table, e, 16);
        if (good) {
            int n = data_block(le64(e), le32(e + 8), sq.block);
            good = n >= 0 && offset + (size - done) <= (uint64_t)n && !out_write(plain + offset, (uint32_t)(size - done));
        }
    }
    out_end(good);
}

/* walk a folder of the image, copying the disk images found in it and under it */
static void squash_folder(uint64_t ref, int depth)
{
    static struct meta list[4], node[4];
    static char name[4][257];
    uint8_t h[32], e[8];
    uint32_t block, offset, size;

    if (depth >= 4 || meta_start(&node[depth], sq.inodes + (ref >> 16), ref & 0xffff) || meta_get(&node[depth], h, 16)) {
        tally->lost++;
        return;
    }
    if (le16(h) == 1) {
        if (meta_get(&node[depth], h, 16))
            return;
        block = le32(h);
        size = le16(h + 8);
        offset = le16(h + 10);
    } else if (le16(h) == 8) {
        if (meta_get(&node[depth], h, 24))
            return;
        size = le32(h + 4);
        block = le32(h + 8);
        offset = le16(h + 18);
    } else
        return;
    if (size <= 3 || meta_start(&list[depth], sq.dirs + block, offset))
        return;

    for (uint32_t left = size - 3; left >= 12 && !stopped;) {
        if (meta_get(&list[depth], h, 12))
            break;
        left -= 12;
        uint32_t count = le32(h) + 1, start = le32(h + 4);
        while (count-- && left >= 8 && !stopped) {
            if (meta_get(&list[depth], e, 8))
                return;
            uint32_t len = le16(e + 6) + 1u;
            if (len > 256 || meta_get(&list[depth], name[depth], len))
                return;
            name[depth][len] = 0;
            left -= 8 + len;
            uint64_t child = (uint64_t)start << 16 | le16(e);
            uint32_t type = le16(e + 4);
            if (type == 1)
                squash_folder(child, depth + 1);
            else if (type == 2 && is_disk(name[depth])) {
                if (meta_start(&node[depth], sq.inodes + start, le16(e)) || meta_get(&node[depth], h, 16))
                    tally->lost++;
                else
                    squash_file(&node[depth], le16(h) == 9, name[depth]);
            }
        }
    }
}

/* ---------------------------------------------------------------- the jobs */

struct found {
    uint64_t at;
    char name[NAME_MOST + 1];               /* a save state's; empty for a squashfs image */
};
static struct found found[FOUND_MOST];
static int founds;

/* one pass over resources.bod for both kinds of thing in it */
static int search(const struct inode *r)
{
    const uint32_t keep = 256;              /* so that nothing is cut in two between pieces */
    uint32_t have = 0;
    uint64_t base = 0, at = 0;

    founds = 0;
    while (at < r->size) {
        uint32_t n = r->size - at < sizeof chunk - have ? (uint32_t)(r->size - at) : (uint32_t)sizeof chunk - have;
        if (file_read(r, at, chunk + have, n))
            return -1;
        at += n;
        have += n;
        uint32_t end = at < r->size ? have - keep : have;
        for (uint32_t i = 0; i < end && i + 12 < have && founds < FOUND_MOST; i++) {
            const uint8_t *p = chunk + i;
            if (p[0] == 'h' && !memcmp(p, "hsqs", 4)) {
                found[founds].at = base + i;
                found[founds++].name[0] = 0;
            } else if (p[0] == 0x1f && p[1] == 0x8b && p[2] == 8 && p[3] == 8) {
                uint32_t k = 0;
                while (k < NAME_MOST && i + 10 + k < have && p[10 + k] >= 32 && p[10 + k] < 127 && p[10 + k] != '/')
                    k++;
                if (k > 4 && i + 10 + k < have && !p[10 + k] && !memcmp(p + 10 + k - 4, ".uss", 4)) {
                    found[founds].at = base + i;
                    memcpy(found[founds].name, p + 10, k + 1);
                    founds++;
                }
            }
        }
        io->say(io->ctx, "looking through THE A1200's files", (int)(at * 100 / r->size));
        if (at < r->size) {
            memcpy(chunk, chunk + end, have - end);      /* no overlap: the buffer was full */
            base += end;
            have -= end;
        }
    }
    return 0;
}

static void kickstarts(void)
{
    static struct inode dir, f;
    static char name[256];
    uint32_t number;

    if (lookup(KICKSTARTS, &dir)) {
        tally->lost++;
        return;
    }
    for (uint32_t k = 0; !stopped && entry_of(&dir, k, name, &number) == 1; k++) {
        if (inode_read(number, &f) || (f.mode & 0xf000) != 0x8000)
            continue;
        io->say(io->ctx, name, -1);
        if (out_begin("Kickstarts", name) != 1)
            continue;
        int good = 1;
        for (uint64_t at = 0; good && at < f.size;) {
            uint32_t n = f.size - at < sizeof chunk ? (uint32_t)(f.size - at) : (uint32_t)sizeof chunk;
            good = !file_read(&f, at, chunk, n) && !out_write(chunk, n);
            at += n;
        }
        out_end(good);
    }
}

/* a piece of the "boot" partition into a file */
static void boot_piece(const char *name, uint64_t at, uint32_t size)
{
    if (stopped || out_begin("System", name) != 1)
        return;
    int good = 1;
    for (uint32_t done = 0; good && done < size;) {
        uint32_t n = size - done < sizeof chunk ? size - done : (uint32_t)sizeof chunk;
        good = !io->read(io->ctx, 1, at + done, chunk, n) && !out_write(chunk, n);
        done += n;
        io->say(io->ctx, name, (int)((uint64_t)done * 100 / size));
    }
    out_end(good);
}

static void boot_image(void)
{
    uint8_t h[48];

    if (io->read(io->ctx, 1, 0, h, sizeof h) || memcmp(h, "ANDROID!", 8)) {
        tally->lost++;
        return;
    }
    uint32_t kernel = le32(h + 8), ramdisk = le32(h + 16), second = le32(h + 24), page = le32(h + 36);
    if (page < 512 || page > 65536 || kernel > 0x1000000 || ramdisk > 0x1000000 || second > 0x1000000) {
        tally->lost++;
        return;
    }
#define PAGES(n)    (((n) + page - 1) / page * page)
    boot_piece("kernel", page, kernel);
    boot_piece("ramdisk", page + PAGES(kernel), ramdisk);
    boot_piece("boot.img", 0, page + PAGES(kernel) + PAGES(ramdisk) + PAGES(second));
}

const char *extract_run(const struct extract_io *how, struct extract_tally *t)
{
    static struct inode res;

    io = how;
    tally = t;
    stopped = 0;
    t->copied = t->there = t->lost = 0;
    if (fs_open())
        return "THE A1200's files cannot be read";

    kickstarts();
    if (!stopped)
        boot_image();
    if (!stopped && (lookup(RESOURCES, &res) || search(&res)))
        return "THE A1200's resources.bod cannot be read";
    for (int i = 0; i < founds && !stopped; i++) {
        uint64_t root;
        if (!found[i].name[0]) {
            if (!squash_open(&res, found[i].at, &root))
                squash_folder(root, 0);
            continue;                       /* not an image after all: four letters by chance */
        }
        io->say(io->ctx, found[i].name, -1);
        if (out_begin("Games", found[i].name) != 1)
            continue;
        struct stream s = { &res, found[i].at, res.size, 0, 0, 0 };
        out_end(!inflate_run(&zip, 2, stream_in, stream_out, &s));
    }
    if (stopped)
        return stopped;
    return t->lost ? "not every file could be copied" : 0;
}
