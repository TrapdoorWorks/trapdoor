/* SPDX-License-Identifier: GPL-2.0-or-later
 *
 * See api.h. One request to a connection, and one answered at a time. Browsers open connections they then say nothing on,
 * so one has its turn only when something has come from it. Nothing waits for the network here. Every call needs the
 * password (or key) in X-Password; the page itself does not, as it asks for it.
 */
#include <string.h>
#include "api.h"
#include "apps.h"
#include "backup.h"
#include "console.h"
#include "files.h"
#include "http.h"
#include "install.h"
#include "menu.h"
#include "net.h"
#include "network.h"
#include "png.h"
#include "restore.h"
#include "screen.h"
#include "support.h"
#include "usb_h6.h"

#ifndef BUILD_ID
#define BUILD_ID        "unknown"
#endif
/* the picture packed: ordinary memory nobody else uses, after the scene's (scene.c) and before thea_alloc()'s (nand.c) */
#define PICTURE         ((uint8_t *)0x4c400000UL)
_Static_assert(PNG_MOST(SCREEN_W, SCREEN_H) <= 0xc00000, "the picture runs into thea_alloc()'s memory");
#define REQUEST_MS      10000u          /* to send a request */
#define STALL_MS        20000u          /* an answer that is not taken */
#define LEAVE_MS        2000u           /* for the other end to close */
#define WAITING         5               /* connections that have not had their turn */
#define KEY_MS          60u             /* between two keys, so that the menu can follow */
#define WATCHED_MS      3000u           /* a page that has asked this lately is open */
#define TELL_MS         2000u           /* the most that a start waits for the page */
#define TOLD_MS         200u            /* for the answer to be on its way */
#define KEYS_MOST       200             /* characters of a list of keys */

enum { IDLE, READING, KEYS, SENDING, LEAVING };

static int listener = -1, client = -1, state;
static h6_password_t *password;
static uint16_t port;
static http_t http;
static http_gate_t gate;
static uint32_t now, since, tried;
static char head[768], text[1024], keys[KEYS_MOST + 1];
static uint32_t head_length, head_sent, data_length, data_sent;
static const uint8_t *data;
static uint8_t log_copy[CONSOLE_LOG];
static const char *next_key;
static char starting[64];               /* what is about to take our place, as info says it */
static uint32_t info_at, begun, told_at;
static int info_asked, watched, told;   /* told 1: in an answer; 2: and that has gone */
static int chosen = -1;                 /* the app to start once the answer has gone */
static char list[32 + APPS_MOST * (48 + 2 * (64 + APP_NAME))];
static int restart;                     /* 1: asked for; 2: and answered */

static struct {
    int s;                              /* a socket + 1, so that 0 is none */
    uint32_t since;
} waiting[WAITING];                     /* in the order they came */
extern const uint8_t web_page[], web_page_end[];
/* the page may run its own script and style and talk to where it came from, and nothing else */
#define PAGE_EXTRA "Content-Security-Policy: default-src 'none'; script-src 'unsafe-inline'; style-src 'unsafe-inline'; " \
                   "img-src blob: data:; connect-src 'self'; base-uri 'none'; form-action 'none'; frame-ancestors 'none'\r\n"

/* ---- answers ---- */

static char *put(char *to, const char *s)
{
    while (*s)
        *to++ = *s++;
    *to = 0;
    return to;
}

static char *put_number(char *to, uint32_t v)
{
    char r[10];
    int n = 0;

    do
        r[n++] = (char)('0' + v % 10);
    while (v /= 10);
    while (n)
        *to++ = r[--n];
    *to = 0;
    return to;
}

static void answer(int status, const char *type, const char *extra, const void *body, uint32_t length)
{
    head_length = http_head(head, sizeof head, status, type, length, extra);
    head_sent = data_sent = 0;
    data = body;
    data_length = length;
    state = SENDING;
    since = now;
}

/* {"errors":[...]}: message is one of ours, with nothing in it to escape; 0: no error */
static void reply(int status, const char *message)
{
    char *p = put(text, "{\"errors\":[");

    if (message)
        p = put(put(put(p, "\""), message), "\"");
    p = put(p, "]}\n");
    answer(status, "application/json", 0, text, (uint32_t)(p - text));
}

/* ---- the calls ---- */

static char *member(char *p, const char *name, uint32_t v)
{
    return put_number(put(put(put(p, ",\""), name), "\":"), v);
}

static char *truth(char *p, const char *name, int v)
{
    return put(put(put(put(p, ",\""), name), "\":"), v ? "true" : "false");
}

/* as it goes between quotes in JSON */
static char *put_quoted(char *to, const char *s)
{
    *to++ = '"';
    for (; *s; s++) {
        if (*s == '"' || *s == '\\')
            *to++ = '\\';
        *to++ = (uint8_t)*s < ' ' ? '?' : *s;
    }
    return put(to, "\"");
}

static int working(void)
{
    return backup_running() || restore_running() || install_running() || files_running();
}

static void call_info(void)
{
    int count;
    uint32_t times;

    apps_found(&count, &times);
    char *p = put(text, "{\"program\":\"trapdoor\",\"version\":\"" APP_VERSION "\",\"build\":\"" BUILD_ID "\",\"address\":\"");

    p = put(put(p, network_address()), "\"");
    p = member(p, "uptime_ms", now);
    p = truth(p, "menu", menu_on());
    p = truth(p, "screen", screen_back() != 0);
    p = member(p, "stick_mb", usb_h6_disk_sectors() / 2048);
    p = truth(p, "busy", working());
    p = truth(p, "receiving", network_receiving());
    p = truth(p, "wireless", network_wireless());
    p = member(p, "apps_read", times);
    p = member(p, "picture", screen_count());
    p = member(p, "log_end", console_log_end());
    if (starting[0]) {
        p = put(put(put(p, ",\"starting\":\""), starting), "\"");
        told = told ? told : 1;
    }
    p = put(p, ",\"can\":[\"screen\",\"log\",\"keys\",\"restart\",\"apps\"]");       /* docs/web.md */
    info_asked = 1;
    info_at = now;
    p = put(p, ",\"errors\":[]}\n");
    answer(200, "application/json", 0, text, (uint32_t)(p - text));
}

/* the log from byte from= on, or all there is; X-Log-End is what to ask for next */
static void call_log(void)
{
    static char extra[40];
    char v[12];
    uint32_t from = 0;
    int r = http_query(http.query, "from", v, sizeof v);

    if (r != -1) {
        if (r < 1 || r > 10) {
            reply(400, "from= is a number");
            return;
        }
        uint64_t n = 0;
        for (int i = 0; i < r; i++) {
            if (v[i] < '0' || v[i] > '9') {
                reply(400, "from= is a number");
                return;
            }
            n = n * 10 + (uint32_t)(v[i] - '0');
        }
        from = n > 0xffffffffu ? 0xffffffffu : (uint32_t)n;
    }
    uint32_t end = console_log_end(), n = console_log(from, log_copy);
    put(put_number(put(extra, "X-Log-End: "), end), "\r\n");
    answer(200, "text/plain; charset=utf-8", extra, log_copy, n);
}

static void call_screen(void)
{
    const uint32_t *pixels = screen_back();

    if (!pixels) {
        reply(409, "there is no picture");
        return;
    }
    answer(200, "image/png", 0, PICTURE, png_write(pixels, SCREEN_W, SCREEN_H, PICTURE));
}

/* one name of a list, n characters long, as a key's USB number: 0 unknown */
static int key_number(const char *s, uint32_t n, int *shift)
{
    static const struct { const char *name; uint8_t number; } named[] = {
        { "enter", 0x28 }, { "esc", 0x29 }, { "backspace", 0x2a }, { "tab", 0x2b }, { "space", 0x2c },
        { "minus", 0x2d }, { "dot", 0x37 }, { "right", 0x4f }, { "left", 0x50 }, { "down", 0x51 }, { "up", 0x52 },
    };
    *shift = n > 6 && !memcmp(s, "shift-", 6);
    if (*shift)
        s += 6, n -= 6;
    if (n == 1 && *s >= 'a' && *s <= 'z')
        return *s - 'a' + 0x04;
    if (n == 1 && *s >= '0' && *s <= '9')
        return *s == '0' ? 0x27 : *s - '1' + 0x1e;
    for (unsigned i = 0; i < sizeof named / sizeof *named; i++)
        if (strlen(named[i].name) == n && !memcmp(named[i].name, s, n))
            return named[i].number;
    return 0;
}

static uint32_t name_length(const char *s)
{
    uint32_t n = 0;

    while (s[n] && s[n] != ',')
        n++;
    return n;
}

/* PUT /v1/keys/down,down,enter: all of them are looked at before the first is pressed */
static void call_keys(const char *list)
{
    int shift, n = http_decode(list, (uint32_t)strlen(list), keys, sizeof keys);

    if (n < 1) {
        reply(400, "no keys, or too many");
        return;
    }
    for (const char *p = keys;; p++) {
        uint32_t length = name_length(p);
        if (!(length == 5 && !memcmp(p, "power", 5)) && !key_number(p, length, &shift)) {
            reply(400, "there is a key that is not known");
            return;
        }
        p += length;
        if (!*p)
            break;
    }
    next_key = keys;
    since = now - KEY_MS;
    state = KEYS;
}

/* the next key of the list */
static void press(void)
{
    uint32_t n = name_length(next_key);
    int shift;

    if (now - since < KEY_MS)
        return;
    since = now;
    if (n == 5 && !memcmp(next_key, "power", 5)) {
        kprintf("network: power button\n");
        menu_power();
    } else {
        int k = key_number(next_key, n, &shift);
        if (!menu_on()) {
            reply(409, "the menu is off: press power first");
            return;
        }
        if (menu_remote_key((uint8_t)k, shift)) {
            reply(409, "this has to be confirmed at the machine");
            return;
        }
    }
    next_key += n;
    if (*next_key)
        next_key++;
    else
        reply(200, 0);
}

/* THE A1200 is not among them: it has no way back over the network */
static void call_apps(void)
{
    int count;
    uint32_t times;
    const struct app *a = apps_found(&count, &times);
    char *p = put(list, "{\"apps\":[");

    for (int i = 0; i < count; i++) {
        p = put_quoted(put(p, i ? ",{\"folder\":" : "{\"folder\":"), a[i].folder);
        p = put_quoted(put(p, ",\"name\":"), a[i].name);
        p = put(truth(p, "wired", a[i].wired), "}");
    }
    p = member(put(p, "]"), "apps_read", times);
    p = put(p, ",\"errors\":[]}\n");
    answer(200, "application/json", 0, list, (uint32_t)(p - list));
}

/* PUT /v1/apps/FOLDER:start. launch() in main.c looks at the same things, but has nobody to tell */
static void call_start(const char *folder, uint32_t length)
{
    static char name[sizeof ((struct app *)0)->folder];
    int count, i = 0;
    uint32_t times;
    const struct app *a = apps_found(&count, &times);

    if (http_decode(folder, length, name, sizeof name) < 1)
        i = count;
    while (i < count && strcmp(a[i].folder, name))
        i++;
    if (i >= count) {
        reply(404, "there is no such app");
        return;
    }
    if (working() || network_receiving()) {
        reply(409, "something is being written or read: try again when it is done");
        return;
    }
    if (starting[0] || menu_starting()) {
        reply(409, "something is starting already");
        return;
    }
    kprintf("network: start %s\n", name);
    chosen = i;
    reply(200, 0);
}

static void call_restart(void)
{
    if (working() || network_receiving()) {
        reply(409, "something is being written or read: try again when it is done");
        return;
    }
    restart = 1;
    reply(200, 0);
}

int api_may_go(const char *name)
{
    if (!starting[0]) {
        int n = 0;

        for (; name[n] && n < (int)sizeof starting - 1; n++)        /* it goes into JSON as it is */
            starting[n] = name[n] < ' ' || name[n] > '~' || name[n] == '"' || name[n] == '\\' ? '?' : name[n];
        starting[n] = 0;
        begun = now;
        told = 0;
        watched = password && info_asked && now - info_at < WATCHED_MS;
    }
    return !watched || !password || now - begun >= TELL_MS || (told == 2 && now - told_at >= TOLD_MS);
}

void api_stay(void)
{
    starting[0] = 0;
}

int api_restart_due(void)
{
    int due = restart == 2;

    if (due)
        restart = 0;                            /* once: should it not work, the rest goes on */
    return due;
}

static void dispatch(void)
{
    const char *path = http.path;
    int get = http.method == HTTP_GET;

    if (get && !strcmp(path, "/")) {
        answer(200, "text/html; charset=utf-8", PAGE_EXTRA, web_page, (uint32_t)(web_page_end - web_page));
        return;
    }
    if (http_locked(&gate, now)) {
        reply(403, "too many wrong passwords: wait a minute");
        return;
    }
    if (http_password(&gate, http.password, password, now) != 1) {
        reply(403, "wrong or missing password");
        return;
    }
    if (get && !strcmp(path, "/v1/info"))
        call_info();
    else if (get && !strcmp(path, "/v1/log"))
        call_log();
    else if (get && !strcmp(path, "/v1/screen"))
        call_screen();
    else if (http.method == HTTP_PUT && strlen(path) >= 9 && !memcmp(path, "/v1/keys/", 9))
        call_keys(path + 9);
    else if (get && !strcmp(path, "/v1/apps"))
        call_apps();
    else if (http.method == HTTP_PUT && strlen(path) > 15 && !memcmp(path, "/v1/apps/", 9) &&
             !strcmp(path + strlen(path) - 6, ":start"))
        call_start(path + 9, (uint32_t)strlen(path) - 15);
    else if (http.method == HTTP_PUT && !strcmp(path, "/v1/restart"))
        call_restart();
    else
        reply(404, "no such call");
}

/* ---- the connection ---- */

static void drop(void)
{
    if (client >= 0)
        ns_close(client);
    client = -1;
    state = IDLE;
    if (restart)
        restart = 2;
    if (chosen >= 0)
        menu_start(chosen);
    chosen = -1;
    if (told == 1) {
        told = 2;
        told_at = now;
    }
    /* the password that was in it */
    for (unsigned i = 0; i < sizeof http.buf; i++)
        ((volatile char *)http.buf)[i] = 0;
}

static void forget(int i)
{
    for (; i + 1 < WAITING; i++)
        waiting[i] = waiting[i + 1];
    waiting[WAITING - 1].s = 0;
}

/* take in who has come: 0, or -1 when the listener is no good any more */
static int take_in(void)
{
    int s, n = 0;

    while ((s = ns_accept(listener, 0, 0)) >= 0) {
        ns_keep(s);
        for (n = 0; n < WAITING && waiting[n].s; n++)
            ;
        if (n == WAITING) {                     /* no room: the first has been silent the longest */
            ns_close(waiting[0].s - 1);
            forget(0);
            n--;
        }
        waiting[n].s = s + 1;
        waiting[n].since = now;
    }
    for (int i = WAITING - 1; i >= 0; i--)
        if (waiting[i].s && now - waiting[i].since >= REQUEST_MS && ns_available(waiting[i].s - 1) <= 0) {
            ns_close(waiting[i].s - 1);
            forget(i);
        }
    return s == -NS_EWOULDBLOCK ? 0 : -1;
}

/* the first of them that has said something */
static void next_client(void)
{
    for (int i = 0; i < WAITING && waiting[i].s; i++)
        if (ns_available(waiting[i].s - 1) > 0) {
            client = waiting[i].s - 1;
            forget(i);
            http_start(&http);
            state = READING;
            since = now;
            return;
        }
}

void api_start(h6_password_t *p, uint16_t at)
{
    if (listener >= 0 && at != port)
        api_stop();
    password = p;
    port = at;
}

void api_stop(void)
{
    drop();
    for (; waiting[0].s; forget(0))
        ns_close(waiting[0].s - 1);
    if (listener >= 0)
        ns_close(listener);
    listener = -1;
    password = 0;
}

static void listen_now(void)
{
    if (tried && now - tried < 1000)
        return;
    tried = now | 1;
    int s = ns_socket(NS_STREAM);
    if (s < 0)
        return;
    ns_keep(s);
    if (ns_bind(s, 0, port) || ns_listen(s, 4)) {
        ns_close(s);
        return;
    }
    listener = s;
    kprintf("network: API on\n");
}

/* some more of the answer: 1 when the network has taken all it will for now */
static int send_piece(void)
{
    int in_head = head_sent < head_length;
    const void *from = in_head ? (const void *)(head + head_sent) : data + data_sent;
    uint32_t n = in_head ? head_length - head_sent : data_length - data_sent;

    if (!n) {
        ns_shutdown(client, 1);                 /* nothing more from us */
        state = LEAVING;
        since = now;
        return 1;
    }
    int r = ns_send(client, from, n > 16384 ? 16384 : n);
    if (r > 0) {
        *(in_head ? &head_sent : &data_sent) += (uint32_t)r;
        since = now;
        return 0;
    }
    if ((r && r != -NS_EWOULDBLOCK) || now - since >= STALL_MS)
        drop();
    return 1;
}

void api_poll(uint32_t now_ms)
{
    char piece[256];
    int n = -NS_EWOULDBLOCK;

    now = now_ms;
    if (!password)
        return;
    if (listener < 0) {
        listen_now();
        return;
    }
    http_locked(&gate, now);                    /* lets the lock run out, however long nobody calls */
    if (take_in()) {
        ns_close(listener);
        listener = -1;
        return;
    }
    switch (state) {
    case IDLE:
        next_client();
        break;
    case READING:
        while (http.state == HTTP_MORE && (n = ns_recv(client, piece, sizeof piece, 0)) > 0)
            http_feed(&http, piece, (uint32_t)n);
        if (http.state == HTTP_DONE)
            dispatch();
        else if (http.state == HTTP_BAD)
            reply(400, "the request could not be read");
        else if (http.state == HTTP_UNSUPPORTED)
            reply(501, "not in this version");
        else if (n != -NS_EWOULDBLOCK || now - since >= REQUEST_MS)
            drop();
        break;
    case KEYS:
        press();
        break;
    case SENDING:
        for (int i = 0; i < 4 && !send_piece(); i++)
            ;
        break;
    case LEAVING:
        n = ns_recv(client, piece, sizeof piece, 0);
        if (!n || (n < 0 && n != -NS_EWOULDBLOCK) || now - since >= LEAVE_MS)
            drop();
        break;
    }
}
