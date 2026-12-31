/* SPDX-License-Identifier: GPL-2.0-only
 * See wifi.h. The radio is common/wifi/wifi_h6.c, the file's sealing common/net/secret_h6.c.
 */
#include <string.h>
#include "menu.h"
#include "net_port.h"
#include "secret_h6.h"
#include "share_h6.h"
#include "support.h"
#include "usb_h6.h"
#include "wifi.h"

#define SID             0x03006200UL    /* the chip's own number */
#define JOIN_MS         10000           /* a try that has not worked by then has failed */
#define LOST_MS         20000           /* the radio goes back by itself for this long, then listens afresh */
#define QUIET_MS        10000           /* a network sends ten beacons a second: after so long without one it is gone */
#define AGAIN_MS        30000           /* between tries by itself */
#define WAKES           3               /* an adapter that keeps failing is left alone after so many */

struct network {
    char name[H6_WIFI_SSID_MOST + 1], password[H6_WIFI_PASS_MOST + 1];
};

static write_raw_t stick;
static struct network saved, asked;     /* asked: from the page, kept once it has worked */
static int have_stick, to_save, changed;
static uint32_t saved_on;               /* usb_h6_disk_number() when to_save was set */

static uint32_t seen;                   /* the adapter's generation: another is one that starts from nothing */
static int awake, wakes, stopped;       /* stopped: it did not work, until it is put in again or asked again */
static int looking, looked;             /* listening; and it has been done since the adapter woke */
static int joining, was_joined;
static uint32_t heard_count, heard_at;
static uint32_t began, lost, next;      /* ms: this try, when the network went, when to try again by itself */
static int waiting;                     /* for next */
static h6_wifi_network_t heard[H6_WIFI_NETWORKS], list[H6_WIFI_NETWORKS];
static int list_count;
static const char *text = "no adapter", *note = "";

static int look_due, join_due, forget_due;

static uint8_t firmware[H6_WIFI_FIRMWARE_MOST] __attribute__((aligned(64)));
static uint32_t firmware_size;
static int firmware_chip;

static int has(const char *s, const char *word)
{
    size_t n = strlen(word);

    for (; *s; s++)
        if (!strncmp(s, word, n))
            return 1;
    return 0;
}

static void say(const char *now, const char *why)
{
    if (!strcmp(now, text) && !strcmp(why, note))
        return;
    text = now;
    note = why;
    changed = 1;
}

static void chip_id(uint8_t id[H6_CHIP_ID])
{
    memset(id, 0, H6_CHIP_ID);
#ifndef QEMU
    for (int i = 0; i < H6_CHIP_ID / 4; i++) {
        uint32_t v = rd32le(SID + 4 * (uintptr_t)i);
        for (int k = 0; k < 4; k++)
            id[4 * i + k] = (uint8_t)(v >> (8 * k));
    }
#endif
}

static void wipe(struct network *n)
{
    for (unsigned i = 0; i < sizeof *n; i++)
        ((volatile char *)n)[i] = 0;
}

void wifi_init(write_raw_t raw)
{
    stick = raw;
}

/* ---- the file ---- */

void wifi_stick(const uint8_t *file, uint32_t n, int there)
{
    static struct network read;
    uint8_t id[H6_CHIP_ID];

    /* what waits to be written is newer than what was read */
    if (there && to_save && usb_h6_disk_number() == saved_on)
        return;
    have_stick = there;
    to_save = 0;
    if (stopped && there)
        stopped = wakes = 0;            /* it may have the firmware */
    if (!there)
        return;                         /* it stays connected: the stick may only be out for a moment */
    chip_id(id);
    wipe(&read);
    if (n && h6_wifi_open(id, file, n, read.name, read.password))
        kprintf("wi-fi: the saved network cannot be read: another machine's, or damaged\n");
    if (!strcmp(read.name, saved.name) && !strcmp(read.password, saved.password))
        return;
    saved = read;
    wipe(&read);
    waiting = 0;
    if (joining && !asked.name[0]) {
        h6_wifi_leave();
        joining = was_joined = 0;
    }
    changed = 1;
}

static void save(void)
{
    static uint8_t file[H6_WIFI_FILE];
    static char why[64];
    uint8_t id[H6_CHIP_ID];

    to_save = 0;
    chip_id(id);
    h6_wifi_seal(id, net_port_entropy(), saved.name, saved.password, file);
    if (h6_make_dir(stick, "trapdoor", why, sizeof why) ||
        h6_make_dir(stick, "trapdoor/config", why, sizeof why) ||
        h6_write_file(stick, WIFI_FILE, file, sizeof file, why, sizeof why)) {
        kprintf("wi-fi: not saved: %s\n", why);
        menu_answer(why);
        return;
    }
    usb_h6_disk_flush();
    kprintf("wi-fi: saved\n");
}

/* ---- the adapter ---- */

static void stop(const char *why)
{
    kprintf("wi-fi: %s\n", why);
    h6_wifi_leave();
    awake = looking = joining = was_joined = 0;
    stopped = 1;
    next = net_port_ms() + AGAIN_MS;    /* a few more tries by itself */
    wipe(&asked);
    say("not working", why);
}

static int reader(uint32_t lba, uint32_t count, void *data)
{
    return usb_h6_disk(lba, count, data, 0);
}

static int firmware_at(const share_entry_t *from, const char *path)
{
    share_entry_t file;

    if (share_lookup(from, path, &file) != 1 || file.directory || !file.size || file.size > sizeof firmware ||
        share_read(&file, 0, firmware, (uint32_t)file.size) != (int32_t)file.size)
        return 0;
    firmware_size = (uint32_t)file.size;
    return 1;
}

/* the chip's firmware, from trapdoor's folder or an app's that has it, as BareMetal1200's: 1 when it is in memory */
static int have_firmware(int chip)
{
    const char *name = chip == H6_WIFI_8188CUS ? "firmware/rtl8192cufw_TMSC.bin" : "firmware/rtl8188eufw.bin";
    share_entry_t root, folder, app;
    share_dir_t at;

    if (firmware_size && firmware_chip == chip)
        return 1;
    firmware_size = 0;
    firmware_chip = chip;
    if (!usb_h6_disk_sectors() || share_open(reader))
        return 0;
    share_root(&root);
    if (share_lookup(&root, "trapdoor", &folder) == 1 && folder.directory && firmware_at(&folder, name))
        return 1;
    if (share_lookup(&root, "trapdoor/apps", &folder) != 1 || !folder.directory || share_dir_open(&folder, &at))
        return 0;
    while (share_dir_next(&at, &app) == 1)
        if (app.directory && app.name[0] != '.' && firmware_at(&app, name))
            return 1;
    return 0;
}

/* about a second */
static void wake(void)
{
    static h6_wifi_bus_t bus = { usb_h6_wifi_reg, usb_h6_wifi_wait, usb_h6_wifi_receive, usb_h6_wifi_now, 0,
                                 usb_h6_wifi_send, 0, 0 };
    h6_wifi_info_t info;
    const char *why = "it stopped answering";

    bus.chip = usb_h6_wifi_chip();
    bus.out_pipes = usb_h6_wifi_out_pipes();
    if (!have_firmware(bus.chip)) {
        wakes--;                        /* the adapter is not to blame */
        stop("the stick has no wi-fi firmware");
        return;
    }
    if (h6_wifi_wake(&bus, firmware, firmware_size, &info, &why) || h6_wifi_radio(&why)) {
        stop(why);
        return;
    }
    kprintf("wi-fi: firmware %d.%d running\n", info.version, info.revision);
    awake = 1;
    looked = 0;
}

/* the list for the page: names once each, and not those that do not say theirs */
static void sort_out(int n)
{
    list_count = 0;
    for (int i = 0; i < n; i++) {
        int k = 0;
        while (k < list_count && strcmp(list[k].ssid, heard[i].ssid))
            k++;
        if (heard[i].ssid[0] && k == list_count)
            list[list_count++] = heard[i];
        else if (k < list_count && list[k].security != H6_WIFI_WPA2 && heard[i].security == H6_WIFI_WPA2)
            list[k] = heard[i];         /* the one that can be joined stands for the name */
    }
    kprintf("wi-fi: %d networks\n", list_count);
    changed = 1;
}

static void start_looking(void)
{
    h6_wifi_leave();
    joining = was_joined = 0;
    h6_wifi_scan_begin();
    looking = 1;
}

static const h6_wifi_network_t *find(const char *name)
{
    for (int i = 0; i < list_count; i++)
        if (!strcmp(list[i].ssid, name))
            return &list[i];
    return 0;
}

static void try_later(uint32_t now)
{
    next = now + AGAIN_MS;
    waiting = 1;
}

/* a try that did not work */
static void failed(uint32_t now)
{
    const char *why = h6_wifi_trouble();
    int key = !why || has(why, "key exchange");

    kprintf("wi-fi: not joined: %s\n", why ? why : "no answer");
    h6_wifi_leave();
    joining = 0;
    say("not connected", key ? "not joined: check the password" : "not joined: the router did not accept it");
    wipe(&asked);                       /* and the one that was saved has its turn again */
    try_later(now);
}

static void joins(uint32_t now)
{
    if (h6_wifi_joined()) {
        h6_wifi_counts_t n;
        h6_wifi_counts(&n);
        if (n.heard != heard_count || !was_joined) {
            heard_count = n.heard;
            heard_at = now;
        }
        lost = now;
        if (was_joined && now - heard_at > QUIET_MS) {
            kprintf("wi-fi: the network has gone\n");
            h6_wifi_leave();
            joining = was_joined = looked = 0;
        }
        if (was_joined || !joining)
            return;
        was_joined = 1;
        wakes = 0;
        kprintf("wi-fi: joined\n");
        say("connected", "");
        if (asked.name[0]) {
            saved = asked;
            wipe(&asked);
            to_save = 1;
            saved_on = usb_h6_disk_number();
        }
    } else if (was_joined) {
        say("connection lost", "");
        if (now - lost > LOST_MS) {     /* another access point of the same name may be nearer by now */
            h6_wifi_leave();
            joining = was_joined = looked = 0;
        }
    } else if (now - began > JOIN_MS || (h6_wifi_trouble() && has(h6_wifi_trouble(), "turned away"))) {
        failed(now);
    }
}

void wifi_step(int free, int wired)
{
    static uint8_t dropped[1514];
    static int shown;                   /* "starting" has been on the screen before the wait for it */
    uint32_t now = net_port_ms(), generation = usb_h6_wifi_generation();

    if (forget_due) {
        forget_due = 0;
        wipe(&saved);
        wipe(&asked);
        h6_wifi_leave();
        joining = was_joined = waiting = 0;
        to_save = 1;
        saved_on = usb_h6_disk_number();
        kprintf("wi-fi: forgotten\n");
    }
    if (to_save && have_stick && free)
        save();

    if (generation != seen) {
        seen = generation;
        h6_wifi_leave();
        awake = looking = joining = was_joined = shown = waiting = 0;
        stopped = wakes >= WAKES;       /* one that comes and goes by itself is not woken for ever */
        list_count = 0;
        if (stopped && generation)
            say("not working", "the adapter keeps stopping: try another socket");
        changed = 1;
    }
    if (!generation) {
        int supported = 0;
        look_due = join_due = 0;
        wipe(&asked);
        say(usb_h6_adapter(1, &supported) && !supported ? "not supported" : "no adapter", "");
        return;
    }
    if (look_due || join_due)           /* asked for by hand: a new chance */
        stopped = wakes = 0;
    if (stopped) {
        if (wakes < WAKES && (int32_t)(now - next) >= 0)
            stopped = 0;
        return;
    }

    const struct network *to = asked.name[0] ? &asked : &saved;
    int wanted = look_due || asked.name[0] || (saved.name[0] && !wired);
    if (waiting && (int32_t)(now - next) >= 0)
        waiting = looked = 0;

    if (!awake) {
        if (!wanted) {
            say(saved.name[0] ? "off, the cable is used" : "not set up", "");
            return;
        }
        if (!free && !firmware_size)
            return;                     /* the stick is in use, and the firmware is on it */
        if (!shown) {
            shown = 1;
            say("starting", "");
            return;
        }
        shown = 0;
        wakes++;
        wake();
        return;
    }
    if (!h6_wifi_answers()) {
        stop("the adapter stopped answering");
        return;
    }

    if (look_due && !looking) {
        look_due = 0;
        start_looking();
    }
    if (looking) {
        int n = h6_wifi_scan_step(heard, H6_WIFI_NETWORKS);
        say("looking", "");
        if (n < 0)
            return;
        looking = 0;
        look_due = 0;
        looked = 1;
        sort_out(n);
        say(to->name[0] ? "looking" : "not set up", "");
    }
    if (join_due) {
        join_due = 0;
        if (joining)
            h6_wifi_leave();
        joining = was_joined = waiting = 0;
    }
    if (joining) {
        if (wired || !h6_wifi_joined())     /* else the network stack takes what arrives (network.c) */
            h6_wifi_receive(dropped, sizeof dropped);
        joins(now);
        return;
    }
    if (!to->name[0]) {
        say("not set up", note);
        return;
    }
    if (waiting || (wired && !asked.name[0]))
        return;
    const h6_wifi_network_t *there = find(to->name);
    if (!looked) {
        start_looking();
        return;
    }
    if (!there || there->security != H6_WIFI_WPA2) {
        say("not connected", there ? "that network is not WPA2" : "the saved network was not heard");
        wipe(&asked);
        try_later(now);
        return;
    }
    kprintf("wi-fi: joining on channel %d\n", there->channel);
    say("joining", "");
    h6_wifi_join(there, to->password, net_port_entropy());
    joining = 1;
    began = now;
}

/* ---- for the pages ---- */

int wifi_present(void) { return usb_h6_wifi_present(); }
int wifi_joined(void) { return joining && h6_wifi_joined(); }
const char *wifi_text(void) { return text; }
const char *wifi_note(void) { return note; }
const char *wifi_name(void) { return asked.name[0] ? asked.name : saved.name; }
int wifi_looking(void) { return look_due || looking; }
int wifi_count(void) { return list_count; }
const h6_wifi_network_t *wifi_network(int i) { return &list[i]; }

void wifi_look(int again)
{
    if (again || !list_count)
        look_due = 1;
}

int wifi_join(const char *name, const char *password)
{
    size_t n = strlen(password);

    if (!name[0] || strlen(name) > H6_WIFI_SSID_MOST || n < 8 || n > WIFI_PASSWORD_MOST)
        return -1;
    wipe(&asked);
    memcpy(asked.name, name, strlen(name) + 1);
    memcpy(asked.password, password, n + 1);
    join_due = 1;
    say("joining", "");
    return 0;
}

void wifi_forget(void)
{
    forget_due = 1;
}

int wifi_changed(void)
{
    int c = changed;

    changed = 0;
    return c;
}
