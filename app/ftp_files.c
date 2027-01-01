/*
 * SPDX-License-Identifier: GPL-2.0-or-later
 *
 * The files the FTP server (common/net/ftp/ftp.c) offers: the whole USB stick, read through share_h6.c and
 * written through write_h6.c (files) and store_h6.c (folders); and its sockets, net.h's. From BareMetal1200's
 * h6/ftp_h6.c, without what is the Amiga's.
 *
 * An upload goes into free clusters and takes its name only when it is whole (write_h6.c). Nothing is changed while
 * something else here is at work on the stick or the NAND (ftp_files_busy). Nothing here can write the NAND.
 */
#include <stdint.h>

#include "ftp_files.h"
#include "ftp/ftp.h"
#include "net.h"
#include "share_h6.h"
#include "store_h6.h"
#include "usb_h6.h"

#define PORT            21
#define DATA_PORT       50000           /* and the ones after it, one for each client */
#define OURS            "trapdoor"      /* the folder the machine starts from: it stays where it is */
#define FULL_MOST       250             /* a path from the stick's root, Latin-1 */

static ftp_t ftp;
static write_raw_t any_stick;
static uint32_t upload_stick;           /* usb_h6_disk_number() when the upload began */
static const h6_store_t *store;
static int on;
static int stopped[FTP_CLIENTS];        /* its upload was stopped at the machine: said to the client once */
static uint32_t changes;

static struct {
    int open, who;
    char full[FULL_MOST + 1];
    uint32_t size;
} up;
static h6_job_t job;

static struct {
    int open;
    uint32_t disk;                      /* usb_h6_disk_number() then */
    char full[FULL_MOST + 1];
    share_entry_t entry;
    uint64_t at, length;
} down[FTP_CLIENTS];
static struct {
    int open;
    uint32_t disk;
    char full[FULL_MOST + 1];
    share_dir_t at;
} listing[FTP_CLIENTS];

static char reason[80];

/* ---- text ---- */

static uint32_t length_of(const char *s)
{
    uint32_t n = 0;
    while (s[n])
        n++;
    return n;
}

static void copy(void *to, const void *from, uint32_t n)
{
    uint8_t *t = to;
    const uint8_t *s = from;
    while (n--)
        *t++ = *s++;
}

static uint8_t fold(uint8_t c)
{
    if ((c >= 'A' && c <= 'Z') || (c >= 0xc0 && c <= 0xde && c != 0xd7))
        return c + 32;
    return c;
}

/* the same but for case */
static int same(const char *a, const char *b)
{
    while (*a && fold((uint8_t)*a) == fold((uint8_t)*b))
        a++, b++;
    return !*a && !*b;
}

/* what the client sends as the stick's names are read: 0, or -1 for a character they have no room for */
static int latin1(const char *from, char *to, uint32_t room)
{
    const uint8_t *p = (const uint8_t *)from;
    uint32_t n = 0;

    while (*p) {
        uint32_t c = *p++;
        if (c >= 0x80) {
            if ((c != 0xc2 && c != 0xc3) || (*p & 0xc0) != 0x80)
                return -1;
            c = (c & 3) << 6 | (*p++ & 0x3f);
        }
        if (n + 1 >= room)
            return -1;
        to[n++] = (char)c;
    }
    to[n] = 0;
    return 0;
}

static void utf8(const char *from, char *to, uint32_t room)
{
    uint32_t n = 0;

    for (const uint8_t *p = (const uint8_t *)from; *p && n + 3 < room; p++) {
        if (*p < 0x80) {
            to[n++] = (char)*p;
        } else {
            to[n++] = (char)(0xc0 | *p >> 6);
            to[n++] = (char)(0x80 | (*p & 0x3f));
        }
    }
    to[n] = 0;
}

static int refuse(const char **why, int code, const char *says)
{
    *why = says;
    return code;
}

/* ---- the stick ---- */

/* sticks can be changed faster than anyone looks: what an upload began on one is never written to the next */
static int stick(uint32_t lba, uint32_t count, void *data, int write)
{
    if (write && up.open && usb_h6_disk_number() != upload_stick)
        return -1;
    return any_stick(lba, count, data, write);
}

static int reader(uint32_t lba, uint32_t count, void *data)
{
    return stick(lba, count, data, 0);
}

/* read the volume afresh: 0, or a reply */
static int look(const char **why)
{
    h6_store_changed();                 /* the menu writes the stick too */
    if (!usb_h6_disk_sectors() || share_open(reader))
        return refuse(why, 450, "There is no stick");
    return 0;
}

typedef struct {
    char full[FULL_MOST + 1];           /* from the stick's root, in the stick's names as far as they are there */
    share_entry_t entry;                /* of it if exists, else of its folder */
    int exists;
} place_t;

/*
 * Where a path of the server's is on the stick. 0: there, or its folder is (exists says which). Names are matched as
 * share_h6.c does, by the long name only: a short alias of a file is not the file here
 */
static int locate(const char *path, place_t *out, const char **why)
{
    char wanted[FULL_MOST + 1];
    share_entry_t next;

    int r = look(why);
    if (r)
        return r;
    if (latin1(path, wanted, sizeof wanted))
        return refuse(why, 553, "That name cannot be used");
    share_root(&out->entry);
    out->full[0] = 0;
    out->exists = 1;

    uint32_t n = 0;
    for (char *p = wanted; *p;) {
        if (*p == '/') {
            p++;
            continue;
        }
        uint32_t m = 0;
        while (p[m] && p[m] != '/')
            m++;
        char after = p[m];
        p[m] = 0;
        if (!out->exists || !out->entry.directory)
            return refuse(why, 550, "No such folder");
        int found = share_lookup(&out->entry, p, &next);
        if (found < 0)
            return refuse(why, 450, "The stick could not be read");
        const char *name = found ? next.name : p;
        uint32_t k = length_of(name);
        if (n + 1 + k > FULL_MOST)
            return refuse(why, 553, "The path is too long");
        if (n)
            out->full[n++] = '/';
        copy(out->full + n, name, k + 1);
        n += k;
        if (found)
            copy(&out->entry, &next, sizeof next);
        else
            out->exists = 0;
        p[m] = after;
        p += m;
    }
    return 0;
}

static const char *last_part(const char *full)
{
    const char *name = full;

    for (const char *p = full; *p; p++)
        if (*p == '/')
            name = p + 1;
    return name;
}

/* may anything be written now? */
static int may_write(const char **why)
{
    if (up.open || h6_job_active())
        return refuse(why, 450, "A file is still being made");
    if (ftp_files_busy())
        return refuse(why, 450, "trapdoor is busy with the stick or the NAND");
    return 0;
}

/* is inner the same as outer, or in that folder? */
static int within(const char *outer, const char *inner)
{
    while (*outer && fold((uint8_t)*outer) == fold((uint8_t)*inner))
        outer++, inner++;
    return !*outer && (!*inner || *inner == '/');
}

/*
 * Is another client reading this file or folder, or something in it? Its clusters would be given to something else under
 * its hands if this one were replaced, moved or deleted
 */
static int others_read(int who, const char *full)
{
    for (int i = 0; i < FTP_CLIENTS; i++)
        if (i != who && ((down[i].open && within(full, down[i].full)) || (listing[i].open && within(full, listing[i].full))))
            return 1;
    return 0;
}

/* the stick has been written: whatever anyone read of it is out of date */
static void changed(void)
{
    usb_h6_disk_flush();                /* many sticks do not know the command: nothing to do about that */
    h6_store_changed();
    changes++;
}

/* a reply for what write_h6.c said */
static int written(const char **why)
{
    int full = 0;

    for (const char *p = reason; p[0] && p[1] && p[2] && p[3]; p++)
        full |= p[0] == 'f' && p[1] == 'u' && p[2] == 'l' && p[3] == 'l';
    *why = reason;
    return full || (reason[0] == 'n' && reason[1] == 'o' && reason[2] == 't' && reason[4] == 'e') ? 452 : 451;
}

static int stored(int error, const char **why)
{
    if (!error)
        return 0;
    return error == H6_STORE_BUSY ? refuse(why, 450, "The stick is busy") :
           error == H6_STORE_EXISTS ? refuse(why, 550, "That name is taken") :
           error == H6_STORE_NOT_FOUND ? refuse(why, 550, "There is no such file") :
           error == H6_STORE_BAD_NAME ? refuse(why, 553, "That name cannot be used") :
           error == H6_STORE_NOT_EMPTY ? refuse(why, 550, "The folder is not empty") :
           error == H6_STORE_FULL ? refuse(why, 452, "No room on the stick") :
           refuse(why, 451, "The stick failed, or needs checking on a PC");
}

/*
 * write_h6.c never makes a folder longer and store_h6.c does: a file made and removed there, with a name as long,
 * leaves the room. Its name is not the wanted one, so that a power cut leaves nothing that could be taken for it
 */
static void make_room(const char *full)
{
    static char spare[FULL_MOST + 1];
    static const char start[] = "~ftp-room";
    uint32_t cut = (uint32_t)(last_part(full) - full), n = length_of(full + cut), i;

    if (n < 28)
        n = 28;
    if (cut + n > FULL_MOST)
        return;
    copy(spare, full, cut);
    for (i = 0; i < n; i++)
        spare[cut + i] = i < 9 ? start[i] : '~';
    spare[cut + n] = 0;
    if (!store->create(spare))
        store->remove(spare);
    store->flush();
}

static int folder_is_full(void)
{
    static const char full[] = "the folder is full";

    for (uint32_t i = 0; i < sizeof full; i++)
        if (reason[i] != full[i])
            return 0;
    return 1;
}

/* ---- dates ---- */

static void date_of(const share_entry_t *e, ftp_info_t *out)
{
    static const uint8_t length[12] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    uint32_t days = e->days > 60000 ? 60000 : e->days, year = 1978, month = 0;

    for (;;) {
        uint32_t n = !(year % 4) && year != 2100 ? 366 : 365;
        if (days < n)
            break;
        days -= n;
        year++;
    }
    for (;;) {
        uint32_t n = length[month] + (month == 1 && !(year % 4) && year != 2100);
        if (days < n)
            break;
        days -= n;
        month++;
    }
    out->year = (uint16_t)year;
    out->month = (uint8_t)(month + 1);
    out->day = (uint8_t)(days + 1);
    out->hour = (uint8_t)(e->mins / 60 % 24);
    out->minute = (uint8_t)(e->mins % 60);
    out->second = (uint8_t)(e->ticks / 50 % 60);
}

static void info_of(const share_entry_t *e, ftp_info_t *out)
{
    out->size = e->directory ? 0 : e->size;
    out->directory = e->directory;
    out->readonly = e->readonly;
    date_of(e, out);
}

/* ---- what the server asks: reading ---- */

static int fs_stat(const char *path, ftp_info_t *info, const char **why)
{
    place_t p;

    int r = locate(path, &p, why);
    if (r)
        return r;
    if (!p.exists)
        return refuse(why, 550, "There is no such file");
    info_of(&p.entry, info);
    return 0;
}

static int fs_dir_open(int who, const char *path, const char **why)
{
    place_t p;

    listing[who].open = 0;
    int r = locate(path, &p, why);
    if (r)
        return r;
    if (!p.exists || !p.entry.directory || share_dir_open(&p.entry, &listing[who].at))
        return refuse(why, 550, "Not a folder that can be read");
    copy(listing[who].full, p.full, length_of(p.full) + 1);
    listing[who].disk = usb_h6_disk_number();
    listing[who].open = 1;
    return 0;
}

static int fs_dir_next(int who, char *name, ftp_info_t *info)
{
    share_entry_t e;

    if (!listing[who].open || listing[who].disk != usb_h6_disk_number())
        return -1;
    int r = share_dir_next(&listing[who].at, &e);
    if (r == 1) {
        utf8(e.name, name, FTP_NAME_MOST);
        info_of(&e, info);
    }
    return r;
}

static void fs_dir_close(int who)
{
    listing[who].open = 0;
}

static int fs_read_open(int who, const char *path, uint64_t *size, const char **why)
{
    place_t p;

    down[who].open = 0;
    int r = locate(path, &p, why);
    if (r)
        return r;
    if (!p.exists || p.entry.directory)
        return refuse(why, 550, "There is no such file");
    if (up.open && same(up.full, p.full))
        return refuse(why, 450, "It is being replaced now");
    down[who].open = 1;
    down[who].disk = usb_h6_disk_number();
    down[who].at = 0;
    *size = down[who].length = p.entry.size;
    copy(&down[who].entry, &p.entry, sizeof down[who].entry);
    copy(down[who].full, p.full, length_of(p.full) + 1);
    return 0;
}

static int32_t fs_read(int who, void *data, uint32_t count)
{
    if (!down[who].open || down[who].disk != usb_h6_disk_number())
        return -1;
    if (count > down[who].length - down[who].at)
        count = (uint32_t)(down[who].length - down[who].at);
    if (!count)
        return 0;
    if (share_read(&down[who].entry, down[who].at, data, count) != (int32_t)count)
        return -1;
    down[who].at += count;
    return (int32_t)count;
}

/* the menu goes on meanwhile: was it still the same file at the end? */
static int fs_read_close(int who, const char **why)
{
    share_entry_t e;
    int was = down[who].open;

    down[who].open = 0;
    if (!was)
        return 0;
    if (look(why) || share_lookup(0, down[who].full, &e) != 1 || e.cluster != down[who].entry.cluster ||
        e.size != down[who].entry.size || e.days != down[who].entry.days || e.mins != down[who].entry.mins ||
        e.ticks != down[who].entry.ticks)
        return refuse(why, 451, "The file changed while it was read: get it again");
    return 0;
}

/* ---- what the server asks: writing ---- */

static void upload_over(void)
{
    up.open = 0;
    h6_store_hold(0);
    changed();
}

static void fs_write_abort(int who)
{
    if (!up.open || up.who != who)
        return;
    h6_job_cancel(&job);
    upload_over();
}

static int fs_write_open(int who, const char *path, const char **why)
{
    place_t p;

    int r = may_write(why);
    if (!r)
        r = locate(path, &p, why);
    if (r)
        return r;
    if (p.exists) {
        if (p.entry.directory)
            return refuse(why, 550, "That is a folder");
        if (others_read(who, p.full))
            return refuse(why, 450, "It is being downloaded now");
    } else if (h6_name_ok(last_part(p.full), reason, sizeof reason)) {
        return refuse(why, 553, reason);
    }
    upload_stick = usb_h6_disk_number();
    if (h6_stream_begin(&job, stick, p.full, reason, sizeof reason)) {
        if (!folder_is_full())
            return written(why);
        make_room(p.full);
        if (h6_stream_begin(&job, stick, p.full, reason, sizeof reason))
            return written(why);
    }
    up.open = 1;
    up.who = who;
    stopped[who] = 0;
    up.size = 0;
    copy(up.full, p.full, length_of(p.full) + 1);
    h6_store_hold(1);
    return 0;
}

static int fs_write(int who, const void *data, uint32_t count, const char **why)
{
    if (!up.open || up.who != who)
        return refuse(why, 451, stopped[who] ? "Stopped at the machine" : "Nothing is being made");
    if (h6_stream_write(&job, data, count, reason, sizeof reason)) {
        upload_over();
        return written(why);
    }
    up.size += count;
    return 0;
}

static int fs_write_end(int who, const char **why)
{
    if (!up.open || up.who != who)
        return refuse(why, 451, stopped[who] ? "Stopped at the machine" : "Nothing is being made");
    int r = h6_stream_end(&job, reason, sizeof reason) ? written(why) : 0;
    upload_over();
    return r;
}

/* something that is there, not the root */
static int target(int who, const char *path, place_t *p, const char **why)
{
    int r = may_write(why);
    if (!r)
        r = locate(path, p, why);
    if (r)
        return r;
    if (!p->exists || !p->full[0])
        return refuse(why, 550, "There is no such file");
    if (same(p->full, OURS))
        return refuse(why, 550, "The machine starts from that folder");
    if (others_read(who, p->full))
        return refuse(why, 450, "The other connection is reading it");
    return 0;
}

static int fs_remove(int who, const char *path, const char **why)
{
    place_t p;

    int r = target(who, path, &p, why);
    if (r)
        return r;
    if (p.entry.directory)
        return refuse(why, 550, "That is a folder");
    r = h6_delete_file(stick, p.full, reason, sizeof reason) ? written(why) : 0;
    changed();
    return r;
}

static int fs_make_dir(const char *path, const char **why)
{
    place_t p;

    int r = may_write(why);
    if (!r)
        r = locate(path, &p, why);
    if (r)
        return r;
    if (p.exists)
        return refuse(why, 550, "That name is taken");
    if (h6_name_ok(last_part(p.full), reason, sizeof reason))
        return refuse(why, 553, reason);
    r = stored(store->make_dir(p.full), why);
    store->flush();
    changed();
    return r;
}

static int fs_remove_dir(int who, const char *path, const char **why)
{
    place_t p;

    int r = target(who, path, &p, why);
    if (r)
        return r;
    if (!p.entry.directory)
        return refuse(why, 550, "Not a folder");
    if (p.entry.readonly)
        return refuse(why, 550, "It is read-only");
    r = stored(store->remove(p.full), why);
    store->flush();
    changed();
    return r;
}

static int fs_rename(int who, const char *from, const char *to, const char **why)
{
    static place_t a, b;

    int r = target(who, from, &a, why);
    if (r)
        return r;
    if ((r = may_write(why)) || (r = locate(to, &b, why)))
        return r;
    if (b.exists && !same(a.full, b.full))
        return refuse(why, 550, "That name is taken");
    /* a folder may go to another folder; a file's rename stays where it is */
    uint32_t cut = (uint32_t)(last_part(a.full) - a.full), to_cut = (uint32_t)(last_part(b.full) - b.full);
    int moved = cut != to_cut;
    for (uint32_t i = 0; !moved && i < cut; i++) {
        char x = a.full[i], y = b.full[i];
        moved = (x >= 'A' && x <= 'Z' ? x + 32 : x) != (y >= 'A' && y <= 'Z' ? y + 32 : y);
    }
    if (moved && !a.entry.directory)
        return refuse(why, 553, "A file's rename stays in its folder");
    if (moved) {
        uint32_t i = 0;
        for (; a.full[i]; i++) {
            char x = a.full[i], y = b.full[i];
            if ((x >= 'A' && x <= 'Z' ? x + 32 : x) != (y >= 'A' && y <= 'Z' ? y + 32 : y))
                break;
        }
        if (!a.full[i] && b.full[i] == '/')
            return refuse(why, 550, "A folder cannot go into itself");
    }
    /* the new name as it was asked for, whatever its case on the stick */
    char name[FULL_MOST + 1];
    if (latin1(last_part(to), name, sizeof name) || h6_name_ok(name, reason, sizeof reason))
        return refuse(why, 553, "That name cannot be used");
    if (a.entry.directory) {
        static char full[FULL_MOST + 1];
        uint32_t n = length_of(name);
        if (a.entry.readonly)
            return refuse(why, 550, "It is read-only");
        if (to_cut + n > FULL_MOST)
            return refuse(why, 553, "The path is too long");
        copy(full, b.full, to_cut);
        copy(full + to_cut, name, n + 1);
        r = stored(store->rename(a.full, full), why);
        store->flush();
    } else {
        r = h6_rename_file(stick, a.full, name, reason, sizeof reason) ? written(why) : 0;
    }
    changed();
    return r;
}

static const ftp_fs_t files = {
    .stat = fs_stat, .dir_open = fs_dir_open, .dir_next = fs_dir_next, .dir_close = fs_dir_close,
    .read_open = fs_read_open, .read = fs_read, .read_close = fs_read_close, .write_open = fs_write_open, .write = fs_write, .write_end = fs_write_end,
    .write_abort = fs_write_abort, .remove = fs_remove, .make_dir = fs_make_dir, .remove_dir = fs_remove_dir,
    .rename = fs_rename
};

/* ---- the sockets ---- */

static int n_socket(void)
{
    return ns_socket(NS_STREAM);
}

static int n_bind(int s, uint16_t port)
{
    return ns_bind(s, 0, port);
}

static int n_listen(int s, int backlog)
{
    return ns_listen(s, backlog);
}

static int n_accept(int s, uint32_t *ip)
{
    uint16_t port;
    int c = ns_accept(s, ip, &port);
    return c == -NS_EWOULDBLOCK || c == -NS_EMFILE ? FTP_AGAIN : c;
}

static int n_recv(int s, void *data, uint32_t length)
{
    int n = ns_recv(s, data, length, 0);
    return n == -NS_EWOULDBLOCK ? FTP_AGAIN : n;
}

static int n_send(int s, const void *data, uint32_t length)
{
    int n = ns_send(s, data, length);
    return n == -NS_EWOULDBLOCK || n == -NS_ENOBUFS ? FTP_AGAIN : n;
}

static void n_close(int s, int reset)
{
    if (reset)
        ns_setopt(s, NS_OPT_LINGER0, 1);
    ns_close(s);
}

static int n_local_ip(int s, uint32_t *ip)
{
    uint16_t port;
    return ns_getsockname(s, ip, &port) ? -1 : 0;
}

static const ftp_net_t sockets = {
    .socket = n_socket, .bind = n_bind, .listen = n_listen, .accept = n_accept, .recv = n_recv, .send = n_send,
    .close = n_close, .local_ip = n_local_ip
};

/* ---- on and off ---- */

void ftp_files_start(write_raw_t raw, const h6_password_t *password)
{
    ftp_files_stop();
    any_stick = raw;
    store = h6_store(stick, usb_h6_disk_flush, 0);
    ftp_start(&ftp, &sockets, &files, password, PORT, DATA_PORT);
    on = 1;
}

void ftp_files_stop(void)
{
    if (on)
        ftp_stop(&ftp);
    on = 0;
}

void ftp_files_poll(uint32_t now_ms)
{
    if (on)
        ftp_poll(&ftp, now_ms);
}

int ftp_files_receiving(void)
{
    return up.open;
}

int ftp_files_stick_gone(void)
{
    return up.open && (!usb_h6_disk_sectors() || usb_h6_disk_number() != upload_stick);
}

const char *ftp_files_name(void)
{
    return last_part(up.full);
}

uint32_t ftp_files_size(void)
{
    return up.size;
}

void ftp_files_cancel(void)
{
    if (!up.open)
        return;
    stopped[up.who] = 1;
    fs_write_abort(up.who);
}

uint32_t ftp_files_changes(void)
{
    return changes;
}
