/* SPDX-License-Identifier: GPL-2.0-only
 * See network.h. The stack is lwIP behind common/net/net.h, the adapters common/ecm_h6.c and, for Wi-Fi, app/wifi.c.
 */
#include <string.h>
#include "access_h6.h"
#include "api.h"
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
#include "wifi.h"

#define SID             0x03006200UL    /* the chip's own number */
#define TIME_SERVER     "pool.ntp.org"  /* unless the settings name another */
#define SETTLE_MS       2000            /* the stick's files are looked at again this long after the last change */

static write_raw_t stick;
static h6_access_t access;
static int have_stick, to_save, changed;
static char address[24] = "no adapter", cable[24] = "no adapter", air[24] = "no adapter", amount[16];
static int up;
static uint32_t files_seen, files_at;
static int files_waiting;
/* Keys arrive from inside the USB driver, where the stick cannot be used: these are done by network_step() */
static int stop_due, serve_due, address_due, server_due;
static char clock_text[24] = "not known";
static net_config_t config;             /* what the stack was told */
static uint32_t given[NETWORK_PARTS];   /* what is in use now */

/* ---- the adapters, for the stack (net_frame.h): the cable while there is one, and otherwise Wi-Fi ---- */

static int wired(void)
{
    return ecm_h6_present() && ecm_h6_link() != 0;      /* -1, not told, counts as up */
}

static int over_air(void)
{
    return !wired() && wifi_joined();
}

int net_eth_send(const void *frame, uint32_t length)
{
    if (over_air())
        return h6_wifi_send(frame, (int)length);
    return ecm_h6_send(frame, length) ? -1 : 0;
}

uint32_t net_eth_recv(void *buf, uint32_t max)
{
    int n = over_air() ? h6_wifi_receive(buf, (int)max) : ecm_h6_receive(buf, max);

    return n > 0 ? (uint32_t)n : 0;
}

void net_eth_mac(uint8_t mac[6])
{
    if (over_air())
        h6_wifi_address(mac);
    else
        ecm_h6_mac(mac);
}

int net_eth_link(void)
{
    static int was = -1;
    int now = over_air(), link = now || wired();

    /* a change of adapter is a link going and coming, so that the address is asked for afresh */
    if (link && was >= 0 && was != now) {
        was = -1;
        return 0;
    }
    if (link)
        was = now;
    return link;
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

/* can a machine be reached at this address? */
static int host_ok(uint32_t ip, uint32_t mask)
{
    return ip >> 24 && ip >> 24 != 127 && ip >> 24 < 224 && (ip & ~mask) && (ip & ~mask) != ~mask;
}

static int mask_ok(uint32_t mask)
{
    return mask && !(~mask & (~mask + 1)) && ~mask > 1;
}

static int by_hand(void)
{
    return access.manual && mask_ok(access.mask) && host_ok(access.ip, access.mask);
}

/* the address as the settings say; one that cannot work is not used, and the router is asked instead */
static void set_address(void)
{
    static net_config_t next;

    address_due = 0;
    next = config;
    next.dhcp = !by_hand();
    next.ip = next.dhcp ? 0 : access.ip;
    next.mask = next.dhcp ? 0 : access.mask;
    next.gateway = next.dhcp ? 0 : access.gateway;
    next.dns[0] = next.dhcp ? 0 : access.dns;
    memcpy(next.hostname, network_name(), strlen(network_name()) + 1);
    if (!strcmp(next.hostname, config.hostname) && next.dhcp == config.dhcp && next.ip == config.ip && next.mask == config.mask && next.gateway == config.gateway &&
        next.dns[0] == config.dns[0])
        return;
    config = next;
    kprintf("network: address %s, as %s\n", config.dhcp ? "from the router" : "static", config.hostname);
    ns_configure(&config);
}

static const char *time_server(void)
{
    return access.ntp[0] ? access.ntp : TIME_SERVER;
}

/* FTP and the API as the settings say. Without a password they stay off, whatever the file says */
static void serve(void)
{
    serve_due = 0;
    if (have_stick && access.ftp && access.password.rounds) {
        ftp_files_start(stick, &access.password);
        kprintf("network: FTP on\n");
    } else {
        ftp_files_stop();
    }
    if (have_stick && access.api && access.password.rounds)
        api_start(&access.password, access.port);
    else
        api_stop();
    changed = 1;
}

void network_init(write_raw_t raw)
{
    /* no time server until the stick has said which, or that there is to be none */
    static const net_config_t first = { .lan = 1, .dhcp = 1, .hostname = "a1200", .ntp = "-" };
    uint64_t seed = net_port_entropy();

#ifndef QEMU
    for (int i = 0; i < 4; i++)
        seed = seed * 0x100000001b3ULL ^ rd32le(SID + 4 * (uintptr_t)i);
#endif
    stick = raw;
    config = first;
    wifi_init(raw);
    ns_init(&config, seed, net_port_ms());
}

void network_stick(const char *text, uint32_t n, int there)
{
    static h6_access_t next;
    uint8_t salt[H6_SALT];

    make_salt(salt);
    h6_access_parse(&next, text, n, salt);
    if (!there) {                       /* the address stays when the stick is pulled out */
        next.manual = access.manual;
        next.ip = access.ip;
        next.mask = access.mask;
        next.gateway = access.gateway;
        next.dns = access.dns;
        next.zone = access.zone;
        memcpy(next.host, access.host, sizeof next.host);
        memcpy(next.ntp, access.ntp, sizeof next.ntp);
    }
    static int told;
    if (there && !told)
        told = server_due = 1;
    /* the stick is also read again after every upload: who is logged in stays so, if this says the same as before */
    static char now[H6_ACCESS_FILE], then[H6_ACCESS_FILE];
    now[h6_access_write(&next, now)] = 0;
    then[h6_access_write(&access, then)] = 0;
    if (there == have_stick && !strcmp(now, then))
        return;
    have_stick = there;
    to_save = 0;
    server_due |= strcmp(next.ntp, access.ntp) != 0;
    access = next;
    if (access.plain && access.password.rounds)
        to_save = 1;                    /* a password typed into the file on a PC: only its hash is to stay */
    set_address();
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

static int put(char to[24], const char *what)
{
    if (!strcmp(to, what))
        return 0;
    memcpy(to, what, strlen(what) + 1);
    return 1;
}

/* what the page says of each way in, and of the address in all */
static void look(void)
{
    char ip[24], *p = ip;
    net_status_t s;
    int on_air = over_air(), by_wire = wired();

    ns_status(&s);
    int is_up = s.up && s.link && (on_air || by_wire);
    given[NETWORK_IP] = is_up ? s.ip : 0;
    given[NETWORK_MASK] = is_up ? s.mask : 0;
    given[NETWORK_GATEWAY] = is_up ? s.gateway : 0;
    given[NETWORK_DNS] = is_up ? s.dns[0] : 0;
    for (int shift = 24; shift >= 0; shift -= 8) {
        p = number(p, s.ip >> shift & 255);
        if (shift)
            *p++ = '.';
    }
    const char *now = is_up ? ip : "asking...";
    const char *wire = by_wire ? now : ecm_h6_present() ? "no cable" : "no adapter";
    const char *radio = on_air ? now : wifi_text();
    int differs = put(cable, wire);
    differs |= put(air, radio);
    if (put(address, by_wire ? wire : wifi_present() ? radio : wire)) {
        kprintf("network: %s\n", address);
        differs = 1;
    }
    up = is_up;
    changed |= differs | wifi_changed();
}

static char *two(char *to, uint32_t v)
{
    *to++ = (char)('0' + v / 10 % 10);
    *to++ = (char)('0' + v % 10);
    return to;
}

/* the clock: what the page says, and the date files are given from now on */
static void tell_time(void)
{
    static const uint8_t lengths[12] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    static uint32_t last;
    uint32_t t, year = 1978, month = 0;
    char now[24], *p = now;

    if (ns_time(&t))
        return;
    t = ns_time_amiga(t, access.zone);
    int first = ns_time_take();
    if (t == last && !first)
        return;
    last = t;
    uint32_t days = t / 86400, rest = t % 86400;
    for (uint32_t n; days >= (n = year % 4 ? 365 : 366); year++)       /* right from 1978 to 2099 */
        days -= n;
    for (uint32_t n; days >= (n = lengths[month] + (month == 1 && !(year % 4))); month++)
        days -= n;
    if (year >= 1980 && year < 2100)
        h6_write_time((year - 1980) << 25 | (month + 1) << 21 | (days + 1) << 16 | rest / 3600 << 11 |
                      rest / 60 % 60 << 5 | rest % 60 / 2);
    p = two(two(p, year / 100), year);
    *p++ = '-';
    p = two(p, month + 1);
    *p++ = '-';
    p = two(p, days + 1);
    *p++ = ' ';
    p = two(p, rest / 3600);
    *p++ = ':';
    p = two(p, rest / 60 % 60);
    *p = 0;
    changed |= put(clock_text, now);
    if (first)
        kprintf("network: time %s\n", clock_text);
}

void network_step(void)
{
    static uint32_t shown;
    uint32_t now = net_port_ms();

    ns_poll(now);
    wifi_step(!busy() && !ftp_files_receiving(), wired());
    look();
    if (stop_due || ftp_files_stick_gone())
        ftp_files_cancel();
    stop_due = 0;
    if (address_due)
        set_address();
    if (server_due) {
        server_due = 0;
        ns_ntp(time_server());
    }
    tell_time();
    if (serve_due)
        serve();
    if (!busy())
        ftp_files_poll(now);
    api_poll(now);
    if (to_save && have_stick && !busy() && !ftp_files_receiving())
        save();
    if (!(to_save && have_stick) && !busy() && !ftp_files_receiving() && api_restart_due())
        machine_restart();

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

const char *network_name(void) { return access.host[0] ? access.host : "a1200"; }
const char *network_address(void) { return address; }
const char *network_cable(void) { return cable; }
const char *network_wifi(void) { return air; }
int network_up(void) { return up; }
int network_wireless(void) { return over_air(); }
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

int network_api(void) { return access.api && access.password.rounds; }

void network_set_api(int on)
{
    access.api = on != 0;
    to_save = serve_due = 1;
}

static uint32_t *part_of(int part)
{
    return part == NETWORK_IP ? &access.ip : part == NETWORK_MASK ? &access.mask :
           part == NETWORK_GATEWAY ? &access.gateway : &access.dns;
}

int network_manual(void) { return access.manual; }

void network_set_manual(int on)
{
    if (on && !access.ip) {
        access.ip = given[NETWORK_IP];
        access.mask = given[NETWORK_MASK] ? given[NETWORK_MASK] : 0xffffff00;
        access.gateway = given[NETWORK_GATEWAY];
        access.dns = given[NETWORK_DNS];
    }
    access.manual = on != 0;
    to_save = address_due = 1;
}

const char *network_part(int part)
{
    static char shown[NETWORK_PARTS][16];
    uint32_t a = access.manual ? *part_of(part) : given[part];

    if (a)
        h6_address_text(shown[part], a);
    else
        shown[part][0] = 0;
    return shown[part];
}

const char *network_set_part(int part, const char *typed)
{
    uint32_t a = 0, n = (uint32_t)strlen(typed);

    if ((n || part < NETWORK_GATEWAY) && h6_address_parse(typed, n, &a))
        return "like 192.168.1.50";
    if (part == NETWORK_MASK && !mask_ok(a))
        return "such as 255.255.255.0";
    if (part == NETWORK_IP && !host_ok(a, mask_ok(access.mask) ? access.mask : 0xffffff00))
        return "not an address for a machine";
    *part_of(part) = a;
    to_save = address_due = 1;
    return 0;
}

const char *network_part_note(void)
{
    return !access.manual ? "" : !by_hand() ? "not usable: the router is asked" :
           access.gateway && ((access.gateway ^ access.ip) & access.mask) ? "gateway: not on this network" : "";
}

const char *network_time(void) { return clock_text; }
const char *network_time_server(void) { return access.ntp[0] == '-' ? "" : time_server(); }

const char *network_time_note(void)
{
    uint32_t a;

    if (strcmp(clock_text, "not known"))
        return "";
    return access.ntp[0] == '-' ? "no time server: files get no date" :
           by_hand() && !access.dns && h6_address_parse(time_server(), (uint32_t)strlen(time_server()), &a) ?
           "set a DNS server under Address" : up ? "asking..." : "no network yet";
}

const char *network_set_time_server(const char *name)
{
    uint32_t n = (uint32_t)strlen(name);

    if (n && !h6_server_ok(name, n))
        return "a name or an address";
    if (!n)
        memcpy(access.ntp, "-", 2);
    else if (!strcmp(name, TIME_SERVER))
        access.ntp[0] = 0;
    else
        memcpy(access.ntp, name, n + 1);
    to_save = server_due = 1;
    return 0;
}

const char *network_zone(void)
{
    static char shown[12] = "UTC";

    h6_zone_text(shown + 3, access.zone);
    return shown;
}

void network_zone_by(int half_hours)
{
    int z = access.zone + 30 * half_hours;

    access.zone = (int16_t)(z > H6_ZONE_MOST ? H6_ZONE_LEAST : z < H6_ZONE_LEAST ? H6_ZONE_MOST : z);
    to_save = 1;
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
