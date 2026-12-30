/* SPDX-License-Identifier: GPL-2.0-only
 * See network.h. The stack is lwIP behind common/net/net.h, the adapter common/ecm_h6.c.
 */
#include <string.h>
#include "access_h6.h"
#include "backup.h"
#include "ecm_h6.h"
#include "files.h"
#include "ftp_files.h"
#include "install.h"
#include "menu.h"
#include "net.h"
#include "net_frame.h"
#include "net_port.h"
#include "network.h"
#include "restore.h"
#include "secret_h6.h"
#include "support.h"
#include "usb_h6.h"

#define SID             0x03006200UL    /* the chip's own number */
#define SETTLE_MS       2000            /* the stick's files are looked at again this long after the last change */

static write_raw_t stick;
static h6_access_t access;
static int have_stick, to_save, changed;
static char address[24] = "no adapter", amount[16];
static int up;
static uint32_t files_seen, files_at;
static int files_waiting;
/* Keys arrive from inside the USB driver, where the stick cannot be used: these are done by network_step() */
static int stop_due, serve_due;

/* ---- the adapter, for the stack (net_frame.h) ---- */

int net_eth_send(const void *frame, uint32_t length)
{
    return ecm_h6_send(frame, length) ? -1 : 0;
}

uint32_t net_eth_recv(void *buf, uint32_t max)
{
    int n = ecm_h6_receive(buf, max);

    return n > 0 ? (uint32_t)n : 0;
}

void net_eth_mac(uint8_t mac[6])
{
    ecm_h6_mac(mac);
}

int net_eth_link(void)
{
    return ecm_h6_present() && ecm_h6_link() != 0;      /* -1, not told, counts as up */
}

/* ---- */

static int busy(void)
{
    return backup_running() || restore_running() || install_running() || files_running();
}

int ftp_files_busy(void)
{
    return busy();
}

static char *number(char *to, uint32_t v)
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

/* sixteen bytes that no other password was given */
static void make_salt(uint8_t salt[H6_SALT])
{
    static uint32_t count;
    uint32_t from[8] = { 0 };
    uint8_t sum[32];
    uint64_t now = net_port_entropy();
    h6_sha256_t s;

#ifndef QEMU
    for (int i = 0; i < 4; i++)
        from[i] = rd32le(SID + 4 * (uintptr_t)i);
#endif
    from[4] = (uint32_t)now;
    from[5] = (uint32_t)(now >> 32);
    from[6] = ++count;
    h6_sha256_init(&s);
    h6_sha256_add(&s, from, sizeof from);
    h6_sha256_done(&s, sum);
    memcpy(salt, sum, H6_SALT);
}

/* FTP as the settings say. Without a password it stays off, whatever the file says */
static void serve(void)
{
    serve_due = 0;
    if (have_stick && access.ftp && access.password.rounds) {
        ftp_files_start(stick, &access.password);
        kprintf("network: FTP on\n");
    } else {
        ftp_files_stop();
    }
    changed = 1;
}

void network_init(write_raw_t raw)
{
    /* no time server: nothing here needs the time, and nothing is asked of the internet */
    static const net_config_t config = { .lan = 1, .dhcp = 1, .hostname = "a1200", .ntp = "-" };
    uint64_t seed = net_port_entropy();

#ifndef QEMU
    for (int i = 0; i < 4; i++)
        seed = seed * 0x100000001b3ULL ^ rd32le(SID + 4 * (uintptr_t)i);
#endif
    stick = raw;
    ns_init(&config, seed, net_port_ms());
}

void network_stick(const char *text, uint32_t n, int there)
{
    static h6_access_t next;
    uint8_t salt[H6_SALT];

    make_salt(salt);
    h6_access_parse(&next, text, n, salt);
    /* the stick is also read again after every upload: who is logged in stays so, if this says the same as before */
    if (there == have_stick && next.ftp == access.ftp && next.password.rounds == access.password.rounds &&
        !memcmp(next.password.salt, access.password.salt, H6_SALT) &&
        !memcmp(next.password.hash, access.password.hash, sizeof next.password.hash))
        return;
    have_stick = there;
    to_save = 0;
    access = next;
    if (access.plain && access.password.rounds)
        to_save = 1;                    /* a password typed into the file on a PC: only its hash is to stay */
    serve();
}

static void save(void)
{
    static char text[H6_ACCESS_FILE], why[64];

    to_save = 0;
    uint32_t n = h6_access_write(&access, text);
    if (h6_make_dir(stick, "trapdoor", why, sizeof why) ||
        h6_make_dir(stick, "trapdoor/config", why, sizeof why) ||
        h6_write_file(stick, NETWORK_FILE, text, n, why, sizeof why)) {
        kprintf("network: not saved: %s\n", why);
        menu_answer(why);
        return;
    }
    usb_h6_disk_flush();
    kprintf("network: saved\n");
}

/* what the page says of the address */
static void look(void)
{
    char now[sizeof address];
    net_status_t s;

    ns_status(&s);
    int is_up = s.up && s.link;
    if (!ecm_h6_present()) {
        memcpy(now, "no adapter", sizeof "no adapter");
    } else if (!net_eth_link()) {
        memcpy(now, "no cable", sizeof "no cable");
    } else if (!is_up) {
        memcpy(now, "asking...", sizeof "asking...");
    } else {
        char *p = now;
        for (int shift = 24; shift >= 0; shift -= 8) {
            p = number(p, s.ip >> shift & 255);
            if (shift)
                *p++ = '.';
        }
    }
    if (is_up == up && !strcmp(now, address))
        return;
    up = is_up;
    memcpy(address, now, sizeof address);
    kprintf("network: %s\n", address);
    changed = 1;
}

void network_step(void)
{
    static uint32_t shown;
    uint32_t now = net_port_ms();

    ns_poll(now);
    look();
    if (stop_due || ftp_files_stick_gone())
        ftp_files_cancel();
    stop_due = 0;
    if (serve_due)
        serve();
    if (!busy())
        ftp_files_poll(now);
    if (to_save && have_stick && !busy() && !ftp_files_receiving())
        save();

    int receiving = ftp_files_receiving();
    static int was_receiving;
    if (receiving != was_receiving || (receiving && now - shown > 250)) {
        was_receiving = receiving;
        shown = now;
        memcpy(number(amount, ftp_files_size() / 1024), " KB", 4);
        changed = 1;
    }
    if (ftp_files_changes() != files_seen) {
        files_seen = ftp_files_changes();
        files_at = now;
        files_waiting = 1;
    }
}

const char *network_address(void) { return address; }
int network_up(void) { return up; }
int network_has_password(void) { return access.password.rounds != 0; }
int network_ftp(void) { return access.ftp && access.password.rounds; }

int network_set_password(const char *password)
{
    uint8_t salt[H6_SALT];

    make_salt(salt);
    if (h6_password_set(&access.password, password, salt))
        return -1;
    to_save = serve_due = 1;
    return 0;
}

void network_set_ftp(int on)
{
    access.ftp = on != 0;
    to_save = serve_due = 1;
}

int network_receiving(void) { return ftp_files_receiving(); }
const char *network_file(void) { return ftp_files_name(); }
const char *network_amount(void) { return amount; }
void network_stop(void) { stop_due = 1; }

int network_changed(void)
{
    int c = changed;

    changed = 0;
    return c;
}

int network_files_changed(void)
{
    if (!files_waiting || ftp_files_receiving() || busy() || net_port_ms() - files_at < SETTLE_MS)
        return 0;
    files_waiting = 0;
    return 1;
}
