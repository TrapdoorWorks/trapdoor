/*
 * SPDX-License-Identifier: GPL-2.0-or-later
 *
 * A small FTP server (RFC 959, 2428, 3659): FTP_CLIENTS clients at a time, passive mode only, no TLS. ftp_poll() is called
 * from a loop that has other things to do, so it never waits, and each call does a bounded amount: one command, or one
 * buffer of a transfer.
 *
 * An upload ends, in this protocol, when the data connection closes, and a client that is killed closes it too. So the
 * file is only given its name half a second later, and not if by then the control connection has closed or ABOR has
 * come; a connection that is reset, or goes quiet, gives it up at once. A client that says ALLO is held to that size.
 *
 * While one client uploads the other can list and download, but nothing else may change the stick, so what would is kept
 * waiting. An upload that waits is told so again and again, as the first lines of its 150 reply: clients give up when
 * they hear nothing. The other commands have no reply that can be begun early, so they are refused after WAIT_MS.
 */

#include <stdint.h>

#include "ftp.h"

#define LOGIN_MS        30000u          /* to say the password */
#define IDLE_MS         300000u         /* nothing from the client, no transfer */
#define DATA_MS         30000u          /* for the data connection to be made */
#define STALL_MS        60000u          /* a transfer that does not move */
#define COMMIT_MS       500u            /* between the end of an upload and its name */
#define LOCKED_MS       60000u
#define TRIES           5
#define WAIT_MS         15000u          /* for the other's upload: FileZilla gives up after 20 s of silence */
#define TELL_MS         4000u           /* between two lines to an upload that waits */
#define LIST_STEP       16              /* names in one step */

enum { NONE, LIST, NLST, MLSD, RETR, STOR };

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

static char upper(char c)
{
    return c >= 'a' && c <= 'z' ? (char)(c - 32) : c;
}

static int same_word(const char *a, const char *b)
{
    while (*a && upper(*a) == upper(*b))
        a++, b++;
    return !*a && !*b;
}

/* ---- text ---- */

typedef struct {
    char *to;
    uint32_t at, most;
} text_t;

static void add(text_t *t, const char *s)
{
    while (*s && t->at < t->most)
        t->to[t->at++] = *s++;
}

/* at least `wide` digits */
static void add_number(text_t *t, uint64_t v, int wide)
{
    char d[24];
    int n = 0;

    do
        d[n++] = (char)('0' + v % 10);
    while ((v /= 10) || n < wide);
    while (n && t->at < t->most)
        t->to[t->at++] = d[--n];
}

static void say_start(ftp_client_t *f, text_t *t)
{
    if (f->out_at == f->out_length)
        f->out_at = f->out_length = 0;
    t->to = f->out;
    t->at = f->out_length;
    t->most = sizeof f->out - 2;
}

static void say_end(ftp_client_t *f, text_t *t)
{
    t->to[t->at++] = '\r';
    t->to[t->at++] = '\n';
    f->out_length = t->at;
}

static void say(ftp_client_t *f, int code, const char *text)
{
    text_t t;

    say_start(f, &t);
    add_number(&t, (uint64_t)code, 3);
    add(&t, " ");
    add(&t, text);
    say_end(f, &t);
}

static void stamp(text_t *t, const ftp_info_t *i)
{
    add_number(t, i->year, 4);
    add_number(t, i->month, 2);
    add_number(t, i->day, 2);
    add_number(t, i->hour, 2);
    add_number(t, i->minute, 2);
    add_number(t, i->second, 2);
}

static void facts(text_t *t, const ftp_info_t *i)
{
    add(t, i->directory ? "type=dir;" : "type=file;size=");
    if (!i->directory) {
        add_number(t, i->size, 1);
        add(t, ";");
    }
    add(t, "modify=");
    stamp(t, i);
    add(t, "; ");
}

static void entry_line(text_t *t, int how, const char *name, const ftp_info_t *i)
{
    static const char months[] = "JanFebMarAprMayJunJulAugSepOctNovDec";

    if (how == LIST) {
        add(t, i->directory ? "drwxr-xr-x" : i->readonly ? "-r--r--r--" : "-rw-r--r--");
        add(t, " 1 a1200 a1200 ");
        add_number(t, i->size, 1);
        add(t, " ");
        int m = i->month >= 1 && i->month <= 12 ? i->month - 1 : 0;
        char month[4] = { months[3 * m], months[3 * m + 1], months[3 * m + 2], 0 };
        add(t, month);
        add(t, " ");
        add_number(t, i->day ? i->day : 1, 2);
        add(t, "  ");
        add_number(t, i->year, 4);
        add(t, " ");
    } else if (how == MLSD) {
        facts(t, i);
    }
    add(t, name);
    add(t, "\r\n");
}

/* ---- paths ---- */

/* arg seen from cwd, tidied into out: 0, or -1. There is no way above "/" */
static int resolve(const char *cwd, const char *arg, char *out)
{
    uint32_t n = 0;

    if (*arg != '/')
        for (; cwd[n] && !(n == 0 && !cwd[1]); n++)     /* "/" alone is kept as nothing */
            out[n] = cwd[n];
    while (*arg) {
        uint32_t m = 0;
        while (arg[m] && arg[m] != '/') {
            if ((uint8_t)arg[m] < 32 || arg[m] == 127 || arg[m] == '\\')
                return -1;
            m++;
        }
        if (m == 2 && arg[0] == '.' && arg[1] == '.') {
            while (n && out[--n] != '/')
                ;
        } else if (m && !(m == 1 && arg[0] == '.')) {
            if (n + 1 + m > FTP_PATH_MOST)
                return -1;
            out[n++] = '/';
            copy(out + n, arg, m);
            n += m;
        }
        arg += m;
        while (*arg == '/')
            arg++;
    }
    if (!n)
        out[n++] = '/';
    out[n] = 0;
    return 0;
}

/* ---- connections ---- */

static void data_close(ftp_client_t *f, int reset)
{
    if (f->data >= 0)
        f->net->close(f->data, reset);
    f->data = -1;
    f->passive = 0;
}

/* the transfer is over, well or not; nothing is said */
static void transfer_stop(ftp_client_t *f, int reset)
{
    const char *why;

    if (f->transfer == STOR)
        f->fs->write_abort(f->who);
    if (f->transfer == RETR)
        f->fs->read_close(f->who, &why);
    f->fs->dir_close(f->who);
    f->transfer = NONE;
    f->expected = 0;
    f->length = f->at = 0;
    f->activity = f->now;
    data_close(f, reset);
}

static void transfer_fail(ftp_client_t *f, int code, const char *why)
{
    transfer_stop(f, 1);
    say(f, code, why);
}

static void drop(ftp_client_t *f)
{
    if (f->control < 0)
        return;
    transfer_stop(f, 1);
    f->net->close(f->control, 0);
    f->control = -1;
}

static void greet(ftp_client_t *f, int s, uint32_t ip)
{
    f->control = s;
    f->peer = ip;
    f->logged = f->quitting = f->rebooting = f->rename_given = f->tried = 0;
    f->ascii = 1;
    f->expected = 0;
    f->cwd[0] = '/';
    f->cwd[1] = 0;
    f->line_length = f->out_length = f->out_at = 0;
    f->transfer = NONE;
    f->passive = f->waiting = f->wait_told = 0;
    f->activity = f->now;
    say(f, 220, "trapdoor FTP");
}

static void refuse(ftp_t *t, int s, const char *text)
{
    t->net->send(s, text, length_of(text));
    t->net->close(s, 0);
}

/*
 * A client that has closed and come again at once: its close may have arrived since the control connection was last
 * read, so read all there is before turning the new one away. 1 if the old one has gone, and is dropped
 */
static int gone(ftp_client_t *f)
{
    while (f->line_length < sizeof f->line) {
        int n = f->net->recv(f->control, f->line + f->line_length, (uint32_t)sizeof f->line - f->line_length);
        if (n > 0)
            f->line_length += (uint32_t)n;
        else if (n == FTP_AGAIN)
            break;
        else {
            drop(f);
            return 1;
        }
    }
    return 0;
}

static void accept_control(ftp_t *t)
{
    uint32_t ip = 0;
    int s = t->net->accept(t->listener, &ip);

    if (s == FTP_AGAIN)
        return;
    if (s < 0) {                        /* the listener is no good any more: open it again */
        t->net->close(t->listener, 1);
        t->listener = -1;
        return;
    }
    if (t->locked && t->now - t->locked_at < LOCKED_MS) {
        refuse(t, s, "421 Locked after wrong passwords, try again in a minute\r\n");
        return;
    }
    ftp_client_t *f = 0;
    for (int i = 0; i < FTP_CLIENTS && !f; i++)
        if (t->client[i].control < 0)
            f = &t->client[i];
    for (int i = 0; i < FTP_CLIENTS && !f; i++)
        if (gone(&t->client[i]))
            f = &t->client[i];
    if (!f) {
        refuse(t, s, "421 Two connections at a time\r\n");
        return;
    }
    t->locked = 0;
    greet(f, s, ip);
}

/* only one that the control connection's own address makes, and only when one has been asked for */
static void accept_data(ftp_client_t *f)
{
    uint32_t ip = 0;
    int s = f->net->accept(f->data_listener, &ip);

    if (s == FTP_AGAIN)
        return;
    if (s < 0) {
        f->net->close(f->data_listener, 1);
        f->data_listener = -1;
        return;
    }
    if (f->control >= 0 && f->passive && f->data < 0 && ip == f->peer) {
        f->data = s;
        f->progress = f->now;
    } else {
        f->net->close(s, 1);
    }
}

static int open_listener(const ftp_net_t *net, uint16_t port)
{
    int s = net->socket();

    if (s < 0)
        return -1;
    if (net->bind(s, port) < 0 || net->listen(s, 2) < 0) {
        net->close(s, 1);
        return -1;
    }
    return s;
}

/* ---- commands ---- */

static void passive(ftp_client_t *f, int extended)
{
    uint32_t ip = 0, s;
    text_t t;

    data_close(f, 1);
    /* whatever is waiting on the data port is from before */
    for (int i = 0; i < 4; i++) {
        uint32_t from;
        int old = f->net->accept(f->data_listener, &from);
        if (old < 0)
            break;
        s = (uint32_t)old;
        f->net->close((int)s, 1);
    }
    if (!extended && f->net->local_ip(f->control, &ip)) {
        say(f, 425, "No address");
        return;
    }
    f->passive = 1;
    say_start(f, &t);
    if (extended) {
        add(&t, "229 Entering Extended Passive Mode (|||");
        add_number(&t, f->data_port, 1);
        add(&t, "|)");
    } else {
        add(&t, "227 Entering Passive Mode (");
        for (int i = 24; i >= 0; i -= 8) {
            add_number(&t, ip >> i & 255, 1);
            add(&t, ",");
        }
        add_number(&t, f->data_port >> 8, 1);
        add(&t, ",");
        add_number(&t, f->data_port & 255, 1);
        add(&t, ")");
    }
    say_end(f, &t);
}

static void transfer_start(ftp_client_t *f, int what)
{
    f->transfer = what;
    if (what != STOR)
        f->expected = 0;
    f->length = f->at = 0;
    f->data_end = 0;
    f->received = 0;
    f->progress = f->now;
    say(f, 150, "Opening the data connection");
}

static void list(ftp_client_t *f, int what, const char *path)
{
    const char *why = "failed";
    ftp_info_t info;

    if (!f->passive) {
        say(f, 425, "Use PASV or EPSV first");
        return;
    }
    int r = f->fs->stat(path, &info, &why);
    if (!r && info.directory)
        r = f->fs->dir_open(f->who, path, &why);
    else if (!r && what == MLSD)
        r = 550, why = "not a folder";
    if (r) {
        data_close(f, 1);
        say(f, r, why);
        return;
    }
    copy(f->listed, path, length_of(path) + 1);
    transfer_start(f, what);
    if (!info.directory) {              /* LIST of a file: that one line */
        text_t t = { (char *)f->buffer, 0, FTP_BUFFER };
        const char *name = path;
        for (const char *p = path; *p; p++)
            if (*p == '/')
                name = p + 1;
        entry_line(&t, what, name, &info);
        f->length = t.at;
        f->data_end = 1;
    }
}

/* a command with a path: the reply for it */
static void on_path(ftp_client_t *f, const char *command, const char *arg)
{
    char path[FTP_PATH_MOST + 1];
    const char *why = "failed";
    ftp_info_t info;
    int r;

    if (resolve(f->cwd, arg, path)) {
        data_close(f, 1);
        say(f, 553, "That path cannot be used");
        return;
    }
    if (same_word(command, "CWD")) {
        r = f->fs->stat(path, &info, &why);
        if (!r && !info.directory)
            r = 550, why = "not a folder";
        if (!r)
            copy(f->cwd, path, length_of(path) + 1);
        say(f, r ? r : 250, r ? why : "OK");
    } else if (same_word(command, "SIZE") || same_word(command, "MDTM")) {
        r = f->fs->stat(path, &info, &why);
        if (!r && info.directory)
            r = 550, why = "that is a folder";
        if (r) {
            say(f, r, why);
            return;
        }
        text_t t;
        say_start(f, &t);
        add(&t, "213 ");
        if (same_word(command, "SIZE"))
            add_number(&t, info.size, 1);
        else
            stamp(&t, &info);
        say_end(f, &t);
    } else if (same_word(command, "MLST")) {
        r = f->fs->stat(path, &info, &why);
        if (r) {
            say(f, r, why);
            return;
        }
        text_t t;
        say_start(f, &t);
        add(&t, "250-Listing\r\n ");
        facts(&t, &info);
        add(&t, path);
        add(&t, "\r\n250 End");
        say_end(f, &t);
    } else if (same_word(command, "RETR")) {
        uint64_t size;
        if (!f->passive) {
            say(f, 425, "Use PASV or EPSV first");
            return;
        }
        r = f->fs->read_open(f->who, path, &size, &why);
        if (r) {
            data_close(f, 1);
            say(f, r, why);
        } else {
            transfer_start(f, RETR);
        }
    } else if (same_word(command, "STOR")) {
        if (!f->passive) {
            say(f, 425, "Use PASV or EPSV first");
        } else if (f->ascii) {
            data_close(f, 1);
            say(f, 550, "Set binary mode first (TYPE I)");
        } else if ((r = f->fs->write_open(f->who, path, &why))) {
            if (f->wait_told)           /* the reply that was begun must be ended before another */
                say(f, 150, "It is your turn");
            data_close(f, 1);
            say(f, r, why);
        } else {
            transfer_start(f, STOR);
        }
    } else if (same_word(command, "DELE")) {
        r = f->fs->remove(f->who, path, &why);
        say(f, r ? r : 250, r ? why : "Deleted");
    } else if (same_word(command, "MKD") || same_word(command, "XMKD")) {
        r = f->fs->make_dir(path, &why);
        say(f, r ? r : 257, r ? why : "Made");
    } else if (same_word(command, "RMD") || same_word(command, "XRMD")) {
        r = f->fs->remove_dir(f->who, path, &why);
        say(f, r ? r : 250, r ? why : "Removed");
    } else if (same_word(command, "RNFR")) {
        r = f->fs->stat(path, &info, &why);
        if (!r) {
            copy(f->from, path, length_of(path) + 1);
            f->rename_given = 2;            /* this command and the next */
        }
        say(f, r ? r : 350, r ? why : "To what?");
    } else {                                /* RNTO */
        if (!f->rename_given)
            say(f, 503, "RNFR first");
        else {
            r = f->fs->rename(f->who, f->from, path, &why);
            say(f, r ? r : 250, r ? why : "Renamed");
        }
        f->rename_given = 0;
    }
}

static int password_right(ftp_client_t *f, const char *given)
{
    return h6_password_right(&f->server->password, given);
}

/* what is another client doing? */
static int other(const ftp_client_t *f, int uploading)
{
    for (int i = 0; i < FTP_CLIENTS; i++) {
        const ftp_client_t *o = &f->server->client[i];
        if (o != f && (uploading ? o->transfer == STOR : o->transfer != NONE))
            return 1;
    }
    return 0;
}

static int other_at_work(const ftp_client_t *f)
{
    return other(f, 0);
}

/* must this line wait for another's upload to end? If so it stays where it is, to be looked at again */
static int must_wait(ftp_client_t *f, const char *line)
{
    static const char *const changing[] = { "STOR", "DELE", "MKD", "XMKD", "RMD", "XRMD", "RNTO", 0 };
    char word[5], path[FTP_PATH_MOST + 1];
    uint32_t n = 0;
    int i = 0;

    while (n < 4 && line[n] && line[n] != ' ')
        word[n] = line[n], n++;
    word[n] = 0;
    while (changing[i] && !same_word(changing[i], word))
        i++;
    if (!changing[i] || (line[n] && line[n] != ' ') || !f->logged || !other(f, 1) ||
        (!i && (!f->passive || f->ascii || !line[n] || !line[n + 1] || resolve(f->cwd, line + n + 1, path)))) {
        /* the last: an upload that will be refused anyway */
        f->waiting = 0;
        return 0;
    }
    f->activity = f->now;                           /* the wait is ours: not a client gone quiet */
    if (!f->waiting) {
        f->waiting = 1;
        f->wait_at = f->wait_said = f->now;
    }
    if (i) {
        if (f->now - f->wait_at < WAIT_MS)
            return 1;
        f->waiting = 0;                             /* and let it be refused */
        return 0;
    }
    if (f->now - f->wait_said >= TELL_MS && f->out_at == f->out_length) {
        text_t t;
        say_start(f, &t);
        add(&t, "150-Waiting for the other upload to end");
        say_end(f, &t);
        f->wait_said = f->now;
        f->wait_told = 1;
    }
    return 1;
}

static void command(ftp_client_t *f, char *line)
{
    char *arg = line;

    while (*arg && *arg != ' ')
        arg++;
    if (*arg)
        *arg++ = 0;
    if (f->rename_given)
        f->rename_given--;

    if (same_word(line, "USER")) {
        f->logged = 0;
        f->tried = 1;
        say(f, 331, "Password please");
    } else if (same_word(line, "PASS")) {
        if (!f->tried) {
            say(f, 503, "USER first");
        } else if (!f->server->password.rounds && !f->server->password.key_rounds) {
            say(f, 530, "No password set: set one in trapdoor's settings");
        } else if (password_right(f, arg)) {
            f->logged = 1;
            f->server->fails = 0;
            say(f, 230, "Logged in");
        } else if (++f->server->fails >= TRIES) {
            f->server->fails = 0;
            f->server->locked = 1;
            f->server->locked_at = f->now;
            f->logged = 0;
            f->quitting = 1;
            say(f, 421, "Too many wrong passwords");
        } else {
            f->logged = 0;
            say(f, 530, "Wrong password");
        }
    } else if (same_word(line, "QUIT")) {
        f->quitting = 1;
        say(f, 221, "Bye");
    } else if (same_word(line, "NOOP")) {
        say(f, 200, "OK");
    } else if (same_word(line, "SYST")) {
        say(f, 215, "UNIX Type: L8");
    } else if (same_word(line, "FEAT")) {
        text_t t;
        say_start(f, &t);
        add(&t, "211-Features:\r\n EPSV\r\n PASV\r\n SIZE\r\n MDTM\r\n MLST type*;size*;modify*;\r\n UTF8\r\n211 End");
        say_end(f, &t);
    } else if (same_word(line, "AUTH")) {
        say(f, 502, "No TLS here");
    } else if (!f->logged) {
        say(f, 530, "Log in first");
    } else if (same_word(line, "TYPE")) {
        char t = upper(arg[0]);
        if (t == 'A' || t == 'I' || t == 'L') {
            f->ascii = t == 'A';
            say(f, 200, "OK");
        } else {
            say(f, 504, "A or I");
        }
    } else if (same_word(line, "MODE")) {
        say(f, upper(arg[0]) == 'S' ? 200 : 504, "Stream mode only");
    } else if (same_word(line, "STRU")) {
        say(f, upper(arg[0]) == 'F' ? 200 : 504, "File structure only");
    } else if (same_word(line, "OPTS")) {
        say(f, 200, "OK");
    } else if (same_word(line, "PWD") || same_word(line, "XPWD")) {
        text_t t;
        say_start(f, &t);
        add(&t, "257 \"");
        for (const char *p = f->cwd; *p; p++) {
            char one[2] = { *p, 0 };
            add(&t, one);
            if (*p == '"')
                add(&t, one);
        }
        add(&t, "\"");
        say_end(f, &t);
    } else if (same_word(line, "CDUP") || same_word(line, "XCUP")) {
        on_path(f, "CWD", "..");
    } else if (same_word(line, "CWD") || same_word(line, "XCWD")) {
        on_path(f, "CWD", *arg ? arg : "/");
    } else if (same_word(line, "PASV")) {
        passive(f, 0);
    } else if (same_word(line, "EPSV")) {
        if (same_word(arg, "ALL"))
            say(f, 200, "OK");
        else
            passive(f, 1);
    } else if (same_word(line, "PORT") || same_word(line, "EPRT")) {
        say(f, 502, "Passive mode only");
    } else if (same_word(line, "LIST") || same_word(line, "NLST") || same_word(line, "MLSD")) {
        char path[FTP_PATH_MOST + 1];
        while (*arg == '-') {               /* "ls" options some clients add */
            while (*arg && *arg != ' ')
                arg++;
            while (*arg == ' ')
                arg++;
        }
        if (resolve(f->cwd, arg, path)) {
            data_close(f, 1);
            say(f, 553, "That path cannot be used");
        } else {
            list(f, same_word(line, "LIST") ? LIST : same_word(line, "NLST") ? NLST : MLSD, path);
        }
    } else if (same_word(line, "ALLO")) {
        uint64_t size = 0;
        const char *p = arg;
        while (*p >= '0' && *p <= '9' && size < 1ull << 40)
            size = size * 10 + (uint64_t)(*p++ - '0');
        f->expected = size;
        say(f, 200, "OK");
    } else if (same_word(line, "REST")) {
        if (arg[0] == '0' && !arg[1])
            say(f, 350, "OK");
        else
            say(f, 502, "No resuming: send the whole file");
    } else if (same_word(line, "ABOR")) {
        data_close(f, 1);
        say(f, 226, "Nothing to abort");
    } else if (same_word(line, "SITE")) {
        const char *why = "not now";
        if (!same_word(arg, "REBOOT") || !f->fs->reboot || !f->fs->reboot_check) {
            say(f, 502, "Not known");
        } else {
            int r = other_at_work(f) ? 450 : f->fs->reboot_check(&why);
            if (r) {
                say(f, r, why);
            } else {
                f->rebooting = 1;
                say(f, 200, "Restarting");
            }
        }
    } else if (same_word(line, "CWD") || same_word(line, "SIZE") || same_word(line, "MDTM") ||
               same_word(line, "MLST") || same_word(line, "RETR") || same_word(line, "STOR") ||
               same_word(line, "DELE") || same_word(line, "MKD") || same_word(line, "XMKD") ||
               same_word(line, "RMD") || same_word(line, "XRMD") || same_word(line, "RNFR") ||
               same_word(line, "RNTO")) {
        if (!*arg && !same_word(line, "MLST"))
            say(f, 501, "Which?");
        else
            on_path(f, line, arg);
        if (same_word(line, "STOR"))
            f->expected = f->transfer == STOR ? f->expected : 0;
    } else {
        say(f, 502, "Not known");
    }
}

/*
 * The first whole line of what has come, telnet's signals taken out: its length with the end, 0 if there is none yet.
 * out gets the text ("" also for a line with a zero byte in it, which is then answered as unknown)
 */
static uint32_t next_line(const ftp_client_t *f, char *out)
{
    uint32_t n = 0, m = 0;
    int zero = 0;

    while (n < f->line_length && f->line[n] != '\n' && f->line[n] != '\r')
        n++;
    if (n == f->line_length)
        return 0;
    for (uint32_t i = 0; i < n; i++) {
        uint8_t c = (uint8_t)f->line[i];
        if (c == 0xff) {                /* IAC and what follows */
            i++;
            continue;
        }
        if (c >= 0xf0 && !m)            /* the rest of one that came out of band */
            continue;
        zero |= !c;
        out[m++] = (char)c;
    }
    out[zero ? 0 : m] = 0;
    return n + 1;
}

static void consume(ftp_client_t *f, uint32_t n)
{
    f->line_length -= n;
    copy(f->line, f->line + n, f->line_length);
}

static void commands(ftp_client_t *f)
{
    char line[sizeof f->line];

    for (;;) {
        uint32_t n = next_line(f, line);
        if (!n) {
            if (f->line_length == sizeof f->line) {     /* a line without an end */
                f->quitting = 1;
                say(f, 500, "Too long");
            }
            return;
        }
        if (!line[0] && n == 1) {       /* the LF of a CR LF */
            consume(f, n);
            continue;
        }
        f->activity = f->now;
        if (f->transfer == NONE) {
            if (must_wait(f, line))
                return;
            consume(f, n);
            command(f, line);
            f->wait_told = 0;
            return;
        }
        /* during a transfer only these are looked at; anything else waits for it to end */
        if (same_word(line, "ABOR")) {
            consume(f, n);
            transfer_fail(f, 426, "Aborted");
            say(f, 226, "Done");
        } else if (same_word(line, "NOOP")) {
            consume(f, n);
            say(f, 200, "OK");
        } else if (same_word(line, "SITE REBOOT")) {
            consume(f, n);
            say(f, 450, "A transfer is in progress");
        } else if (same_word(line, "QUIT") && !(f->transfer == STOR && f->data_end)) {
            consume(f, n);
            transfer_fail(f, 426, "Aborted");
            f->quitting = 1;
            say(f, 221, "Bye");
        }
        return;
    }
}

/* ---- transfers ---- */

static void step_list(ftp_client_t *f)
{
    if (f->at == f->length && !f->data_end) {
        text_t t = { (char *)f->buffer, 0, FTP_BUFFER };
        char name[FTP_NAME_MOST];
        ftp_info_t info;
        for (int i = 0; i < LIST_STEP && t.at + FTP_NAME_MOST + 100 < FTP_BUFFER; i++) {
            int r = f->fs->dir_next(f->who, name, &info);
            if (r < 0) {
                transfer_fail(f, 451, "The stick could not be read");
                return;
            }
            if (!r) {
                f->data_end = 1;
                break;
            }
            entry_line(&t, f->transfer, name, &info);
        }
        f->length = t.at;
        f->at = 0;
        f->progress = f->now;
    }
    if (f->at < f->length) {
        int n = f->net->send(f->data, f->buffer + f->at, f->length - f->at);
        if (n > 0) {
            f->at += (uint32_t)n;
            f->progress = f->now;
        } else if (n < 0 && n != FTP_AGAIN) {
            transfer_fail(f, 426, "The data connection broke");
        }
    } else if (f->data_end) {
        f->fs->dir_close(f->who);
        f->transfer = NONE;
        f->activity = f->now;
        data_close(f, 0);
        say(f, 226, "Done");
    }
}

static void step_retr(ftp_client_t *f)
{
    if (f->at == f->length) {
        int32_t n = f->fs->read(f->who, f->buffer, FTP_BUFFER);
        if (n < 0) {
            transfer_fail(f, 451, "The stick could not be read");
            return;
        }
        if (!n) {
            const char *why = "failed";
            int r = f->fs->read_close(f->who, &why);
            f->transfer = NONE;
            f->activity = f->now;
            data_close(f, r != 0);
            say(f, r ? r : 226, r ? why : "Done");
            return;
        }
        f->length = (uint32_t)n;
        f->at = 0;
    }
    int n = f->net->send(f->data, f->buffer + f->at, f->length - f->at);
    if (n > 0) {
        f->at += (uint32_t)n;
        f->progress = f->now;
    } else if (n < 0 && n != FTP_AGAIN) {
        transfer_fail(f, 426, "The data connection broke");
    }
}

static void step_stor(ftp_client_t *f)
{
    const char *why = "failed";

    if (!f->data_end && f->length < FTP_BUFFER) {
        int n = f->net->recv(f->data, f->buffer + f->length, FTP_BUFFER - f->length);
        if (n > 0) {
            f->length += (uint32_t)n;
            f->received += (uint32_t)n;
            f->progress = f->now;
        } else if (!n) {
            f->data_end = 1;
            f->ended = f->now;
        } else if (n != FTP_AGAIN) {
            transfer_fail(f, 426, "The data connection broke: nothing saved");
            return;
        }
    }
    if (f->length == FTP_BUFFER || (f->data_end && f->length)) {
        int r = f->fs->write(f->who, f->buffer, f->length, &why);
        f->length = 0;
        if (r)
            transfer_fail(f, r, why);
        return;
    }
    if (!f->data_end || f->now - f->ended < COMMIT_MS)
        return;
    if (f->expected && f->received != f->expected) {
        f->expected = 0;
        transfer_fail(f, 426, "Not the size that was announced: nothing saved");
        return;
    }
    f->expected = 0;
    int r = f->fs->write_end(f->who, &why);
    f->transfer = NONE;
    f->activity = f->now;
    data_close(f, r != 0);
    say(f, r ? r : 226, r ? why : "Saved");
}

static void step(ftp_client_t *f)
{
    if (f->data < 0) {
        if (f->now - f->progress >= DATA_MS)
            transfer_fail(f, 425, "No data connection");
        return;
    }
    if (!(f->transfer == STOR && f->data_end) && f->now - f->progress >= STALL_MS) {
        transfer_fail(f, 426, "The transfer stopped: given up");
        return;
    }
    if (f->transfer == STOR)
        step_stor(f);
    else if (f->transfer == RETR)
        step_retr(f);
    else
        step_list(f);
}

/* ---- */

void ftp_start(ftp_t *t, const ftp_net_t *net, const ftp_fs_t *fs, const h6_password_t *password, uint16_t port,
               uint16_t data_port)
{
    for (uint32_t i = 0; i < sizeof *t; i++)
        ((uint8_t *)t)[i] = 0;
    t->net = net;
    t->port = port;
    t->password = *password;
    t->listener = -1;
    for (int i = 0; i < FTP_CLIENTS; i++) {
        ftp_client_t *f = &t->client[i];
        f->server = t;
        f->net = net;
        f->fs = fs;
        f->who = i;
        f->data_port = (uint16_t)(data_port + i);
        f->data_listener = f->control = f->data = -1;
    }
}

void ftp_stop(ftp_t *t)
{
    if (!t->net)
        return;
    for (int i = 0; i < FTP_CLIENTS; i++) {
        ftp_client_t *f = &t->client[i];
        drop(f);
        if (f->data_listener >= 0)
            t->net->close(f->data_listener, 0);
        f->data_listener = f->data = -1;
    }
    if (t->listener >= 0)
        t->net->close(t->listener, 0);
    t->listener = -1;
    t->net = 0;
}

int ftp_uploading(const ftp_t *t)
{
    for (int i = 0; i < FTP_CLIENTS; i++)
        if (t->client[i].transfer == STOR)
            return 1;
    return 0;
}

/* all the listeners there should be: 0, or -1 while one cannot be had */
static int listeners(ftp_t *t)
{
    int missing = t->listener < 0;

    for (int i = 0; i < FTP_CLIENTS; i++)
        missing |= t->client[i].data_listener < 0;
    if (!missing)
        return 0;
    if (t->retry && t->now - t->retry < 1000)
        return -1;
    t->retry = t->now | 1;
    if (t->listener < 0)
        t->listener = open_listener(t->net, t->port);
    missing = t->listener < 0;
    for (int i = 0; i < FTP_CLIENTS; i++) {
        ftp_client_t *f = &t->client[i];
        if (f->data_listener < 0)
            f->data_listener = open_listener(t->net, f->data_port);
        missing |= f->data_listener < 0;
    }
    return missing ? -1 : 0;
}

/* a client's part of a step, after its control connection has been read */
static void client_poll(ftp_client_t *f)
{
    if (f->control < 0 || f->data_listener < 0)
        return;
    if (f->out_at < f->out_length) {
        int n = f->net->send(f->control, f->out + f->out_at, f->out_length - f->out_at);
        if (n > 0) {
            f->out_at += (uint32_t)n;
        } else if (n != FTP_AGAIN) {
            drop(f);
            return;
        }
        /* a client that reads nothing gets no more done for it */
        if (f->out_at < f->out_length) {
            if (f->now - f->activity >= IDLE_MS)
                drop(f);
            return;
        }
    }
    if (f->rebooting) {
        f->rebooting = 0;
        f->fs->reboot();
        return;
    }
    if (f->quitting) {
        drop(f);
        return;
    }
    commands(f);
    if (f->quitting || f->out_length - f->out_at > sizeof f->out / 2)
        return;
    if (f->transfer != NONE) {
        step(f);
    } else if (f->now - f->activity >= (f->logged ? IDLE_MS : LOGIN_MS)) {
        f->quitting = 1;
        say(f, 421, "Idle too long");
    }
}

void ftp_poll(ftp_t *t, uint32_t now_ms)
{
    if (!t->net)
        return;
    t->now = now_ms;
    for (int i = 0; i < FTP_CLIENTS; i++)
        t->client[i].now = now_ms;
    if (listeners(t))
        return;
    if (t->locked && now_ms - t->locked_at >= LOCKED_MS)
        t->locked = 0;
    /*
     * The control connections first: a client that has gone must be seen before its upload is taken as whole, and
     * before one that comes again at once is turned away
     */
    for (int i = 0; i < FTP_CLIENTS; i++) {
        ftp_client_t *f = &t->client[i];
        if (f->control < 0 || f->line_length >= sizeof f->line)
            continue;
        int n = f->net->recv(f->control, f->line + f->line_length, (uint32_t)sizeof f->line - f->line_length);
        if (n > 0)
            f->line_length += (uint32_t)n;
        else if (n != FTP_AGAIN)
            drop(f);
    }
    accept_control(t);
    if (t->listener < 0)
        return;
    for (int i = 0; i < FTP_CLIENTS; i++)
        accept_data(&t->client[i]);
    for (int i = 0; i < FTP_CLIENTS; i++)
        client_poll(&t->client[i]);
}
