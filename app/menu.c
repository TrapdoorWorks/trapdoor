/* SPDX-License-Identifier: GPL-2.0-only
 *
 * The menu, on the monitor of an A1200 on a desk: the jobs trapdoor will do, none of them built yet, moved through with
 * keyboard, mouse or gamepad. A crash report takes the whole screen.
 */
#include <string.h>
#include "stock.h"
#include "apps.h"
#include "backup.h"
#include "files.h"
#include "console.h"
#include "install.h"
#include "menu.h"
#include "network.h"
#include "pad_h6.h"
#include "prefs.h"
#include "restore.h"
#include "scene.h"
#include "screen.h"
#include "support.h"
#include "tray.h"
#include "wifi.h"

#define BACK    0x00121418
#define INK     0x00e8eaed

/* on the monitor in the picture: the installer's colours */
#define TEXT    0x00f0eee6
#define FAINT   0x008c8698
#define PICKED  0x00ffaa22
#define UNDER   0x000f0d14          /* letters on the highlighted row */

#define TOP     (MONITOR_Y + 55)    /* the first row */
#define ROW     26
#define JOBS    50                  /* on Settings and the like, from the monitor's top: the first row, */
#define JOB_ROW 24                  /* each one's height there, */
#define TOOLS_TOP 46                /* and on Tools, which has six jobs: they end above a note of two lines */
#define TOOLS_ROW 21
#define CONFIG_ROW 20               /* on Settings, which has seven, above a note of one line */
#define BACK_ROW 207                /* "Back", */
#define JOBS_NOTE 192               /* and between them what was last said */
#define LEFT    (MONITOR_X + 16)
#define WIDE    (MONITOR_W - 32)

/* two pages: what to start, and behind "Tools" the jobs on the machine. Starting an app and "Install" are not built
 * yet */
/* the first page: THE A1200 when it is there, the stick's apps, and "Tools" */
#define FOOT        2               /* "Settings" and "Tools", side by side under the systems */
static char app_label[APPS_MOST][6 + APP_NAME + 1];
static int apps;
static const char *boot_list[APPS_MOST + 1 + FOOT] = { "Tools" };
static int boot_count = 1;
static int feet = 1;                /* FOOT, or 1 with no stick in: Settings are kept on it */
/* the first page is the box of disks: each item's height, the one on its way into the drive and the one in it */
#define ITEMS_MOST  (APPS_MOST + 1 + FOOT)
/* and on the monitor their names: this many of the systems at once, more scroll, and "Settings" and "Tools" under them */
#define BOOT_SHOWN  5
#define BOOT_TOP    (MONITOR_Y + 48)
#define BOOT_FOOT   (BOOT_TOP + BOOT_SHOWN * ROW + 5)
static int boot_scroll;             /* the first shown */
static int lift[ITEMS_MOST];
static uint64_t flying;             /* counter value when a disk was taken, 0 when none is on its way */
static char taken[6 + APP_NAME + 1];        /* its name: the list may change meanwhile */
static int inserted;                /* it is in the drive */
/* The stick takes a few seconds to be read, more after an app has exited: until then the screen says so, rather than
 * show an empty box. With no stick the wait just runs out */
#define LOOK_SECONDS 8
static int looked;                  /* the stick has been read, or waited for long enough */
static uint64_t looking;            /* counter value when the wait began */
static int dots;
static const char *const setup_items[] = {
    "Backup",
    "Restore",
    "Export",
    "Check stick",
    "Install",
    "Remove trapdoor",
    "Back",
};
enum { DO_BACKUP, DO_RESTORE, DO_EXPORT, DO_CHECK, DO_INSTALL, DO_REMOVE };
#define COUNT(a)    ((int)(sizeof a / sizeof *a))
static int tools_from;              /* the first job on the page: DO_REMOVE with no stick in, the one that needs none */

static const char *restore_items[BACKUPS_MOST + 1];    /* the backups on the stick, and "Back" */
static int restoring;               /* 1: the page with them is up; 2: asking whether to write; 3: what
                                     * a check of the stick found; 4: whether to check it at all */
static int unclean;                 /* the stick was not ejected, and that is still to be said */
static int offer_at, offer_moved;   /* the first page's highlight, for after the question */
static char offer_name[6 + APP_NAME + 1];
static const char *const offer_items[] = { "Check it", "Not now" };
#define LIST_SHOWN  5               /* backups on the screen at once; more scroll */
static int list_scroll;             /* the first shown */
static int naming;                  /* a new backup's name is being typed */
static char typed[BACKUP_NAME_MOST + 1];
static int typed_length;
#define FOUND_TOP   156             /* on that page, from the monitor's top: "Repair", or "Back" alone */
static const char *const found_items[] = { "Repair", "Back" };
static const char *confirm_items[] = { "Restore: hold 3 sec", "Back" };
static int asking_install;          /* the question being asked is Install's or Remove's, not Restore's */
#define HOLD_SECONDS    3
static uint64_t holding;            /* counter value when the button on "Restore" went down, 0 when it is not */
static int key_held, button_held, fire_held;    /* Return or space; the mouse's left button; the gamepad's fire */
static int hold_shown;

static uint64_t counter(uint64_t *hz)
{
    uint64_t now;
    __asm__ volatile("mrs %0, CNTPCT_EL0; mrs %1, CNTFRQ_EL0" : "=r"(now), "=r"(*hz));
    return now;
}

static int setup;                   /* the second page is up */
static const char *const *items = boot_list;
static int count = 1;
static int have_stock;              /* found: it heads the first page */
static int moved;                   /* the highlight has been moved by hand */
static int at, changed = 1;
static int px = SCREEN_W / 2, py = SCREEN_H / 2, held;
static uint64_t clicked;            /* counter value when a disk was clicked once, 0 when none was */
static int click_x, click_y;
static char click_name[sizeof taken];
static uint8_t last[8];
static uint16_t pad_was;
static const char *status = "";
static const char *answer = "";
static const char *crash;           /* set: its report is up instead of the menu, for good */
static int on;                      /* switched on with the power button */

static struct prefs prefs = { .delay = 5 };
static int configuring;             /* the Settings page is up (with setup set) */
static int to_save, have_stick;
static char row_text[7][48];
static const char *config_items[] = { row_text[0], row_text[1], row_text[2], row_text[3], row_text[4], row_text[5],
                                      row_text[6], "Back" };
static int networking;              /* the Network page is up, behind Settings (configuring stays set) */
static char net_text[6][48];
static const char *net_items[] = { net_text[0], net_text[1], net_text[2], net_text[3], net_text[4], net_text[5], "Back" };
enum { NET_CABLE, NET_WIFI, NET_PASSWORD, NET_FTP, NET_API, NET_ADDRESS };
static int addressing;              /* the Address page is up, behind Network (networking stays set) */
static char addr_text[1 + NETWORK_PARTS][48];
static const char *addr_items[] = { addr_text[0], addr_text[1], addr_text[2], addr_text[3], addr_text[4], "Back" };
static int timing;                  /* the Time page is up, behind Settings (configuring stays set) */
static char time_text[3][48];
static const char *time_items[] = { time_text[0], time_text[1], time_text[2], "Back" };
enum { TIME_NOW, TIME_SERVER, TIME_ZONE };
static int picking;                 /* the list of Wi-Fi networks is up, behind Network (networking stays set) */
static const char *pick_items[H6_WIFI_NETWORKS + 3];    /* the networks, "Look again", "Forget ...", "Back" */
static int picks;                   /* how many of them are networks */
static char pick_name[WIFI_NAME_MOST + 1];   /* the one whose password is being typed */
static int typing_password;         /* 1: a new password is being typed; 2: and FTP is to go on with it; 3: Wi-Fi's; 4: the API;
                                     * TYPING_PART and on: no password but a part of the address, or the time server */
#define TYPING_PART     5
#define TYPING_SERVER   (TYPING_PART + NETWORK_PARTS)
static char password[NETWORK_PASSWORD_MOST + 1];
static int password_length;
static uint64_t counting;           /* counter value when the count to an automatic start began, 0 when none */
static int stopped_counting;        /* by hand, until the menu is next switched on */
static int count_shown = -1;
static char count_text[40];

static int launching = -1;          /* the app to start, until main.c takes it */
static int asked_for = -1;          /* the app the network wants started, until menu_tick() does it */
static int power_back;              /* power has just come back, and the stick has not been asked yet */

static void password_done(int go);

void menu_power(void)
{
    if ((backup_running() || files_running() || network_receiving()) && on)         /* no standby in the middle of a backup: it would look switched off */
        return;
    on = !on;
    flying = 0;
    inserted = 0;
    looking = 0;
    naming = 0;
    password_done(0);
    stopped_counting = 0;
    counting = 0;
    count_shown = -1;
    changed = 1;
    if (!on)
        kprintf("standby: waiting for power button\n");
}

int menu_standby_light(void)
{
    return prefs.standbylight;
}

int menu_on(void)
{
    return on;
}
void menu_crashed(const char *what)
{
    crash = what;
    on = 1;
    changed = 1;
}

/* ---- settings ---- */

static void text(char *to, const char *a, const char *b)
{
    int n = 0;

    while (*a && n < 47)
        to[n++] = *a++;
    while (*b && n < 47)
        to[n++] = *b++;
    to[n] = 0;
}

static void config_fill(void)
{
    char seconds[12];
    int d = prefs.delay, n = 0;
    char r[8];

    do
        r[n++] = (char)('0' + d % 10);
    while ((d /= 10) && n < 7);
    for (int i = 0; i < n; i++)
        seconds[i] = r[n - 1 - i];
    seconds[n] = ' ';
    seconds[n + 1] = 's';
    seconds[n + 2] = 'e';
    seconds[n + 3] = 'c';
    seconds[n + 4] = 0;
    text(row_text[0], "Default app: ", prefs.autostart[0] ? prefs.autostart : "none");
    text(row_text[1], "After: ", seconds);
    text(row_text[2], "Remember last: ", prefs.remember ? "yes" : "no");
    text(row_text[3], "Power on after restore: ", prefs.poweron ? "yes" : "no");
    text(row_text[4], "Network: ", network_address());
    text(net_text[NET_CABLE], "Cable: ", network_cable());
    text(net_text[NET_WIFI], "Wi-Fi: ", network_wifi());
    text(net_text[NET_PASSWORD], "Password: ", network_has_password() ? "set" : "not set");
    text(net_text[NET_FTP], "File access (FTP): ", network_ftp() ? "on" : "off");
    text(net_text[NET_API], "Web API: ", network_api() ? "on" : "off");
    text(net_text[NET_ADDRESS], "Address: ", network_manual() ? "static" : "automatic");
    text(addr_text[0], "Address: ", network_manual() ? "static" : "automatic");
    static const char *const parts[NETWORK_PARTS] = { "IP address: ", "Netmask: ", "Gateway: ", "DNS server: " };
    for (int i = 0; i < NETWORK_PARTS; i++)
        text(addr_text[1 + i], parts[i], *network_part(i) ? network_part(i) : "none");
    text(row_text[5], "Time: ", network_time());
    text(row_text[6], "Standby light: ", prefs.standbylight ? "yes" : "no");
    text(time_text[TIME_NOW], "Now: ", network_time());
    const char *server = network_time_server();
    text(time_text[TIME_SERVER], strlen(server) > 20 ? "" : "Time server: ", *server ? server : "off");
    text(time_text[TIME_ZONE], "Time zone: ", network_zone());
}

/* the next choice of what a row holds */
static void config_change(int row)
{
    static const int delays[] = { 3, 5, 10, 30 };

    if (row == 0) {
        /* nothing, then every system there is now, then round again */
        int n = boot_count - feet, i = -1;
        for (int k = 0; k < n; k++)
            if (prefs_same(boot_list[k], prefs.autostart))
                i = k;
        const char *next = !prefs.autostart[0] ? (n ? boot_list[0] : "")
                           : i >= 0 && i + 1 < n ? boot_list[i + 1] : "";
        int m = 0;
        while (next[m] && m < PREFS_NAME) {
            prefs.autostart[m] = next[m];
            m++;
        }
        prefs.autostart[m] = 0;
    } else if (row == 1) {
        int next = delays[0];
        for (int i = 3; i >= 0; i--)
            if (delays[i] > prefs.delay)
                next = delays[i];
        prefs.delay = next;
    } else if (row == 2) {
        prefs.remember = !prefs.remember;
    } else if (row == 6) {
        prefs.standbylight = !prefs.standbylight;
    } else {
        prefs.poweron = !prefs.poweron;
    }
    config_fill();
    to_save = 1;
    answer = "";
    changed = 1;
}

static int first_page(void)
{
    return !setup && !restoring;
}

/* a list that scrolls, with "Back" fixed under it: the backups, or the Wi-Fi networks */
static int listing(void)
{
    return restoring == 1 || picking;
}

/* where the list's first row is, under the heading */
static int top(void)
{
    return TOP;
}

/* how far apart the rows are on this page */
static int row_apart(void)
{
    return items == setup_items || items == setup_items + DO_REMOVE ? TOOLS_ROW : items == config_items ? CONFIG_ROW : ROW;
}

/* where row i is, or -1000 when it is not a row or is scrolled out of sight. On Tools, "Back" is the very last line and the jobs are in the middle of the room above it */
static int row_y(int i)
{
    if (restoring >= 3)
        return MONITOR_Y + FOUND_TOP + i * ROW;
    if (row_apart() != ROW && i < count - 1)
        return MONITOR_Y + TOOLS_TOP + (i + (items == setup_items + DO_REMOVE ? 2 : 0)) * row_apart();
    if (setup && !restoring && !picking)
        return i == count - 1 ? MONITOR_Y + BACK_ROW : MONITOR_Y + JOBS + i * (count > 6 ? JOB_ROW - 1 : JOB_ROW);
    if (listing()) {
        int rows = count - 1 < LIST_SHOWN ? count - 1 : LIST_SHOWN;
        if (i == count - 1)
            return top() + rows * ROW;
        return i >= list_scroll && i < list_scroll + rows ? top() + (i - list_scroll) * ROW : -1000;
    }
    if (first_page()) {
        if (i >= count - feet)
            return BOOT_FOOT;
        return i >= boot_scroll && i < boot_scroll + BOOT_SHOWN ? BOOT_TOP + (i - boot_scroll) * ROW : -1000;
    }
    return top() + i * ROW;
}

/* keep the highlighted row on the screen */
static void follow(void)
{
    if (first_page()) {
        int systems = count - feet;
        if (at < systems && at < boot_scroll)
            boot_scroll = at;
        if (at < systems && at >= boot_scroll + BOOT_SHOWN)
            boot_scroll = at - BOOT_SHOWN + 1;
        if (boot_scroll > systems - BOOT_SHOWN)
            boot_scroll = systems - BOOT_SHOWN;
        if (boot_scroll < 0)
            boot_scroll = 0;
    }
    if (listing()) {
        if (at < count - 1 && at < list_scroll)
            list_scroll = at;
        if (at < count - 1 && at >= list_scroll + LIST_SHOWN)
            list_scroll = at - LIST_SHOWN + 1;
        if (list_scroll > count - 1 - LIST_SHOWN)
            list_scroll = count - 1 - LIST_SHOWN;
        if (list_scroll < 0)
            list_scroll = 0;
    }
}

static void move(int by)
{
    at = (at + by + count) % count;
    moved = 1;
    follow();
    answer = "";
    inserted = 0;
    changed = 1;
}

/* the jobs there are, with the highlight on one of them */
static void tools_fill(int job)
{
    tools_from = have_stick ? 0 : DO_REMOVE;
    items = setup_items + tools_from;
    count = COUNT(setup_items) - tools_from;
    at = job > tools_from ? job - tools_from : 0;
}

static void page(int second)
{
    int configuring_was = configuring;
    configuring = networking = picking = addressing = timing = 0;
    if (!second)
        backup_forget(), files_forget();    /* leaving Tools: what was said there goes with it */
    setup = second;
    if (second) {
        tools_fill(0);
    } else {
        items = boot_list;
        count = boot_count;
        at = count - 1;                         /* coming back, "Tools" is where we were */
    }
    if (configuring_was && feet == FOOT)
        at = count - 2;                         /* or "Settings" */
    follow();
    answer = "";
    changed = 1;
}

/* the list arrives after the page does */
static void restore_fill(void)
{
    int n = backup_count();

    for (int i = 0; i < n; i++)
        restore_items[i] = backup_label(i);
    restore_items[n] = "Back";
    items = restore_items;
    count = n + 1;
    if (at >= count)
        at = 0;
}

static void restore_page(int up)
{
    holding = 0;
    asking_install = 0;
    confirm_items[0] = "Restore: hold 3 sec";
    restore_forget();                   /* a preview is asked about once; nothing while it is being written */
    if (!up)
        backup_forget();                /* leaving: what the restore said goes with it */
    restoring = up;
    answer = "";
    changed = 1;
    if (up) {
        at = 0;
        list_scroll = 0;
        restore_fill();
        backup_list();
    } else {
        page(1);
        tools_fill(DO_RESTORE);
    }
}

/* leaving the question about Install or Remove */
static void install_leave(void)
{
    int at_was = install_removing() ? DO_REMOVE : DO_INSTALL;

    holding = 0;
    asking_install = 0;
    restoring = 0;
    install_forget();
    backup_forget();
    page(1);
    tools_fill(at_was);
}

/* what the check found: with a question, when it can be repaired here */
static void found_page(void)
{
    int ask = h6_check_wanted(files_found());

    restoring = 3;
    items = ask ? found_items : found_items + 1;
    count = ask ? 2 : 1;
    at = count - 1;                             /* on "Back" */
    answer = "";
    changed = 1;
}

static void found_leave(int repair)
{
    files_found_done();
    restoring = 0;
    page(1);
    tools_fill(DO_CHECK);
    if (repair)
        files_check(1);
}

/* the first page, or the question that can lie over it */
static int at_start(void)
{
    return first_page() || restoring == 4;
}

/* the disk that stands up in the box */
static int chosen_disk(void)
{
    if (restoring == 4)
        return offer_at < boot_count ? offer_at : 0;
    return first_page() ? at : configuring ? boot_count - feet : boot_count - 1;
}

/* the stick was not ejected: ask, over the first page */
static void offer_page(void)
{
    unclean = 0;
    offer_at = at;
    offer_moved = moved;
    memcpy(offer_name, boot_list[at], strlen(boot_list[at]) + 1);
    restoring = 4;
    items = offer_items;
    count = COUNT(offer_items);
    at = 0;
    answer = "";
    count_shown = -1;                           /* a count that is on goes on, and is said here */
    clicked = 0;
    changed = 1;
}

static void boot_fill(void);

/* back to the first page, whose list may have changed meanwhile, or on to the check */
static void offer_leave(int check)
{
    restoring = 0;
    if (check) {
        page(1);
        tools_fill(DO_CHECK);
        files_check(0);
        return;
    }
    items = boot_list;
    count = boot_count;
    at = 0;
    moved = 0;
    boot_fill();
    moved = offer_moved;
    for (int i = 0; moved && i < count; i++)
        if (!strcmp(boot_list[i], offer_name))
            at = i;
    follow();
    answer = "";
    count_shown = -1;
    changed = 1;
}

void menu_unclean(int is)
{
    unclean = is;
    if (!is && restoring == 4)                  /* it has been pulled out */
        offer_leave(0);
}

static void config_page(void)
{
    backup_forget(), files_forget();
    setup = configuring = 1;
    networking = picking = addressing = timing = 0;
    config_fill();
    items = config_items;
    count = COUNT(config_items);
    at = 0;
    answer = "";
    changed = 1;
}

static void network_page(void)
{
    networking = 1;
    picking = addressing = 0;
    config_fill();
    items = net_items;
    count = COUNT(net_items);
    at = 0;
    answer = "";
    changed = 1;
}

static void time_page(void)
{
    timing = 1;
    config_fill();
    items = time_items;
    count = COUNT(time_items);
    at = TIME_SERVER;
    answer = "";
    changed = 1;
}

/* the time zone, half an hour on or back */
static void zone_by(int step)
{
    network_zone_by(step);
    answer = "";
    config_fill();
    changed = 1;
}

static void time_choose(void)
{
    answer = "";
    changed = 1;
    if (at == count - 1) {
        config_page();
        at = 5;                                     /* "Time" is where we were */
    } else if (at == TIME_ZONE) {
        zone_by(1);
    } else if (at == TIME_SERVER) {
        const char *now = network_time_server();
        password_length = (int)strlen(now);
        memcpy(password, now, (size_t)password_length + 1);
        typing_password = TYPING_SERVER;
    }
}

static void address_page(void)
{
    addressing = 1;
    config_fill();
    items = addr_items;
    count = COUNT(addr_items);
    at = 0;
    answer = "";
    changed = 1;
}

static void address_choose(void)
{
    answer = "";
    changed = 1;
    if (at == count - 1) {
        network_page();
        at = NET_ADDRESS;
    } else if (!at) {
        network_set_manual(!network_manual());
        config_fill();
    } else if (!network_manual()) {
        answer = "from the router: change Address first";
    } else {
        const char *now = network_part(at - 1);
        password_length = (int)strlen(now);
        memcpy(password, now, (size_t)password_length + 1);
        typing_password = TYPING_PART + at - 1;
    }
}

/* the list as it is now, the highlight staying on what it was on */
static void pick_fill(void)
{
    char was[WIFI_NAME_MOST + 1] = "";
    int n = wifi_count(), from_end = count - at;

    if (at < picks)
        memcpy(was, pick_items[at], strlen(pick_items[at]) + 1);
    /* the names are in wifi.c's list, which is only filled again before this is called again */
    for (int i = 0; i < n; i++)
        pick_items[i] = wifi_network(i)->ssid;
    int all = n;
    pick_items[all++] = wifi_looking() ? "looking..." : "Look again";
    if (wifi_name()[0])
        pick_items[all++] = "Forget the saved network";
    pick_items[all++] = "Back";
    items = pick_items;
    at = was[0] || !n ? all - from_end : 0;
    for (int i = 0; was[0] && i < n; i++)
        if (!strcmp(was, pick_items[i]))
            at = i;
    if (at < 0 || at >= all)
        at = 0;
    picks = n;
    count = all;
    follow();
    changed = 1;
}

static void pick_page(void)
{
    picking = 1;
    picks = 0;
    at = count = 0;
    list_scroll = 0;
    answer = "";
    wifi_look(0);
    pick_fill();
    at = 0;
}

static void pick_choose(void)
{
    answer = "";
    changed = 1;
    if (at == count - 1) {
        network_page();
        at = NET_WIFI;
    } else if (at == picks) {
        wifi_look(1);
        pick_fill();
    } else if (at > picks) {
        wifi_forget();
        network_page();
        at = NET_WIFI;
    } else if (wifi_network(at)->security != H6_WIFI_WPA2) {
        answer = wifi_network(at)->security == H6_WIFI_OPEN ? "open networks are not supported"
                                                            : "only WPA2 networks are supported";
    } else if (wifi_joined() && !strcmp(wifi_name(), pick_items[at])) {
        answer = "already on this network";
    } else {
        memcpy(pick_name, pick_items[at], strlen(pick_items[at]) + 1);
        typing_password = 3;
    }
}

/* the password's page is done with: take it, or not. It is wiped here either way */
static void password_done(int go)
{
    int then_on = typing_password == 2, then_api = typing_password == 4;

    if (!typing_password)
        return;
    if (go && typing_password >= TYPING_PART) {
        const char *why = typing_password == TYPING_SERVER ? network_set_time_server(password)
                                                           : network_set_part(typing_password - TYPING_PART, password);
        if (why) {
            answer = why;
            changed = 1;
            return;                                 /* go on typing */
        }
    } else if (go) {
        if (typing_password == 3 ? wifi_join(pick_name, password) : network_set_password(password)) {
            answer = "at least 8 characters";
            changed = 1;
            return;                                 /* go on typing */
        }
        if (then_on)
            network_set_ftp(1);
        if (then_api)
            network_set_api(1);
        if (typing_password == 3) {
            network_page();                         /* where it says how the joining goes */
            at = NET_WIFI;
        }
    }
    typing_password = 0;
    password_length = 0;
    for (unsigned i = 0; i < sizeof password; i++)
        ((volatile char *)password)[i] = 0;
    answer = "";
    config_fill();
    changed = 1;
}

static void network_choose(void)
{
    answer = "";
    changed = 1;
    if (at == count - 1) {
        config_page();
        at = 4;                                     /* "Network" is where we were */
    } else if (at == NET_WIFI && !wifi_present()) {
        answer = !strcmp(network_wifi(), "not supported") ? "this adapter is not supported" : "plug in a Wi-Fi adapter";
    } else if (at == NET_WIFI) {
        pick_page();
    } else if (at == NET_ADDRESS) {
        address_page();
    } else if (at == NET_PASSWORD || ((at == NET_FTP || at == NET_API) && !network_has_password())) {
        typing_password = at == NET_FTP ? 2 : at == NET_API ? 4 : 1;
    } else if (at == NET_FTP) {
        network_set_ftp(!network_ftp());
        config_fill();
    } else if (at == NET_API) {
        network_set_api(!network_api());
        config_fill();
    }
}

void menu_network(void)
{
    config_fill();
    if (picking && !typing_password) {
        if (wifi_present()) {
            pick_fill();
        } else {                                    /* pulled out */
            network_page();
            at = NET_WIFI;
        }
    }
    changed = 1;
}

static int taken_row;               /* where it was: two may have the same name */

/* take the disk of the system at row i out of the box; it starts when it is in the drive */
static void take(int i)
{
    uint64_t hz;

    memcpy(taken, boot_list[i], strlen(boot_list[i]) + 1);
    taken_row = i;
    flying = counter(&hz);
    inserted = 0;
    answer = "";
    changed = 1;
}

/* start the system at row i of the first page */
static void start_system(int i)
{
    if (prefs.remember && have_stick) {
        const char *name = boot_list[i];
        int m = 0;
        while (name[m] && m < PREFS_NAME) {
            prefs.last[m] = name[m];
            m++;
        }
        prefs.last[m] = 0;
        to_save = 1;
    }
    if (have_stock && i == 0) {                 /* THE A1200 */
        stock_request();
        answer = "starting THE A1200...";
    } else {
        launching = i - have_stock;
        answer = "starting...";
    }
    changed = 1;
}

static void choose(void)
{
    if (picking) {
        pick_choose();
        return;
    }
    if (timing) {
        time_choose();
        return;
    }
    if (addressing) {
        address_choose();
        return;
    }
    if (networking) {
        network_choose();
        return;
    }
    if (configuring) {
        if (at == count - 1)
            page(0);
        else if (at == 4)
            network_page();
        else if (at == 5)
            time_page();
        else
            config_change(at);
        return;
    }
    if (restoring == 4) {
        offer_leave(at == 0);
        return;
    }
    if (restoring == 3) {
        found_leave(at < count - 1);
        return;
    }
    if (restoring == 2) {
        uint64_t hz;
        if (at == 1 && asking_install)
            install_leave();
        else if (at == 1)
            restore_page(1);
        else
            holding = counter(&hz);             /* menu_tick() sees whether it stays down */
        changed = 1;
        return;
    }
    if (restoring) {
        if (at == count - 1)
            restore_page(0);
        else
            restore_request(at, 0);             /* a preview: what differs */
        changed = 1;
        return;
    }
    int job = at + tools_from;                  /* on Tools */
    if (setup && job == DO_RESTORE) {
        restore_page(1);
        return;
    }
    if (!setup && feet == FOOT && at == count - 2) {            /* Settings */
        config_page();
        return;
    }
    if (!setup && at < count - feet) {
        take(at);
        return;
    }
    if (!setup && at == count - 1) {
        page(1);
        return;
    }
    if (setup && at == count - 1) {
        page(0);
        return;
    }
    if (setup && (job == DO_EXPORT || job == DO_CHECK)) {
        backup_forget();
        if (job == DO_EXPORT)
            files_start();
        else
            unclean = 0, files_check(0);
        changed = 1;
        return;
    }
    if (setup && job == DO_BACKUP) {             /* its name first */
        files_forget();
        backup_forget();
        naming = 1;
        typed_length = 0;
        typed[0] = 0;
        answer = "";
        changed = 1;
        return;
    }
    if (setup && (job == DO_INSTALL || job == DO_REMOVE)) {      /* it checks first */
        files_forget();
        install_request(job == DO_REMOVE);
    }
    changed = 1;
}

/* The first page's list again. It changes while the menu is up: stock is found after a moment, and sticks come and
 * go. The highlight starts at the top, or, once moved by hand, stays on what it was on */
static void boot_fill(void)
{
    char was[sizeof app_label[0]] = "";
    int n = 0;

    if (first_page() && moved && strlen(boot_list[at]) < sizeof was)
        memcpy(was, boot_list[at], strlen(boot_list[at]) + 1);
    if (have_stock)
        boot_list[n++] = "The A1200";
    for (int i = 0; i < apps; i++)
        boot_list[n++] = app_label[i];
    feet = have_stick ? FOOT : 1;
    if (have_stick)
        boot_list[n++] = "Settings";
    boot_list[n++] = "Tools";
    boot_count = n;
    if (!first_page())
        return;
    count = n;
    at = 0;
    for (int i = 0; !was[0] && prefs.remember && i < n - feet; i++)
        if (prefs_same(boot_list[i], prefs.last))
            at = i;
    for (int i = 0; was[0] && i < n; i++)
        if (!strcmp(boot_list[i], was))
            at = i;
    follow();
    changed = 1;
}

/* It comes after the apps, above them. With the menu up the highlight stays on its disk, or a press meant for an app
 * could start stock; only what was started last, if that is to be first, takes it */
void menu_stock_found(void)
{
    int keep = moved, last = prefs.remember && !counting && prefs_same("The A1200", prefs.last);

    if (on && looked && apps && !last)
        moved = 1;
    int foot = first_page() && moved && at >= count - feet ? count - at : 0;   /* 2 Settings, 1 Tools */

    have_stock = 1;
    boot_fill();
    moved = keep;
    if (foot)
        at = count - foot;
}

void menu_apps(const struct app *list, int n)
{
    char now[sizeof app_label[0]] = "";

    if (first_page() && moved && at < count - feet && strlen(boot_list[at]) < sizeof now)
        memcpy(now, boot_list[at], strlen(boot_list[at]) + 1);      /* its label may be about to be written over */
    int foot = first_page() && moved && at >= count - feet ? count - at : 0;

    apps = n > APPS_MOST ? APPS_MOST : n;
    for (int i = 0; i < apps; i++) {
        memcpy(app_label[i], list[i].name, sizeof list[i].name);
    }
    looked = 1;
    for (int i = have_stock; i < have_stock + apps; i++)
        lift[i] = TRAY_LIFT + 220 * 256;            /* the disks drop into the box */
    int keep = moved;
    moved = 0;
    boot_fill();
    moved = keep;
    if (first_page()) {
        for (int i = 0; now[0] && i < count; i++)
            if (!strcmp(boot_list[i], now))
                at = i;
        if (foot)
            at = count - foot;
        follow();
    }
}

int menu_launch(void)
{
    int i = launching;

    launching = -1;
    return i;
}

void menu_power_back(void)
{
    power_back = 1;
}

void menu_return(void)
{
    if (!on)
        menu_power();
    stopped_counting = 1;       /* or the default app would start again by itself */
}

/* A stick was put in or taken out: what needs one comes and goes. Nothing runs at such a time */
static void stick_changed(void)
{
    if (have_stick) {
        if (setup && !restoring)
            tools_fill(at + tools_from);
        return;
    }
    naming = 0;
    password_done(0);
    if (configuring) {                          /* Settings and the pages behind it */
        page(0);
        moved = 0;
    } else if (restoring == 3) {                /* what was found on that stick */
        found_leave(0);
    } else if (restoring == 2 && asking_install) {
        if (!install_removing())
            install_leave();
    } else if (restoring == 1 || restoring == 2) {      /* what a restore said stays: it may have asked for this */
        holding = 0;
        restore_forget();
        restoring = 0;
        page(1);
        tools_fill(DO_RESTORE);
    } else if (setup && !restoring) {
        tools_fill(at + tools_from);
    }
}

void menu_prefs(const struct prefs *p, int stick)
{
    int changes = have_stick != stick;

    have_stick = stick;
    if (p)
        prefs = *p;
    else
        prefs_default(&prefs);
    to_save = 0;
    if (changes)
        stick_changed();
    if (configuring) {
        config_fill();
        answer = "";
    } else if (first_page()) {
        boot_fill();
    }
    /* once, with the stick's answer: go on as if the power button had been pressed */
    if (p && power_back) {
        power_back = 0;
        if (prefs.poweron && !on) {
            kprintf("power on after restore\n");
            menu_power();
        }
    }
    changed = 1;
}

const struct prefs *menu_prefs_to_save(void)
{
    if (!to_save || !have_stick)
        return 0;
    to_save = 0;
    return &prefs;
}

/* any key, button or movement: whatever was about to start by itself does not */
static void touched(void)
{
    stopped_counting = 1;
    if (counting) {
        counting = 0;
        count_shown = -1;
        answer = "";
        changed = 1;
    }
}

/* the count towards an automatic start, while the menu is on and its first page untouched */
static void count_down(void)
{
    int target = -1;

    for (int i = 0; i < boot_count - feet; i++)
        if (prefs.autostart[0] && prefs_same(boot_list[i], prefs.autostart))
            target = i;
    if (!on || crash || stopped_counting || !at_start() || target < 0 || backup_running() || files_running() || network_receiving()) {
        counting = 0;
        count_shown = -1;
        return;
    }
    uint64_t hz, now = counter(&hz);
    if (!counting) {
        counting = now;
        if (first_page()) {
            at = target;
            follow();
        }
    }
    int left = prefs.delay - (int)((now - counting) / hz);
    if (left <= 0) {
        stopped_counting = 1;
        counting = 0;
        if (restoring == 4)
            offer_leave(0);
        at = target;
        follow();
        take(target);
        return;
    }
    if (left != count_shown) {
        count_shown = left;
        int n = 0;
        const char *a = "starting in ";
        while (*a)
            count_text[n++] = *a++;
        if (left >= 100)
            count_text[n++] = (char)('0' + left / 100 % 10);
        if (left >= 10)
            count_text[n++] = (char)('0' + left / 10 % 10);
        count_text[n++] = (char)('0' + left % 10);
        for (a = ": any key stops"; *a;)
            count_text[n++] = *a++;
        count_text[n] = 0;
        answer = count_text;
        changed = 1;
    }
}

void menu_answer(const char *text)
{
    answer = text;
    changed = 1;
}

/* the disks ease to their places, and one that was taken goes into the drive */
static void tray_step(void)
{
    static uint64_t last_step;
    uint64_t hz, now = counter(&hz);

    if (!on || crash) {
        flying = 0;
        return;
    }
    if (flying) {
        changed = 1;
        if ((now - flying) * 1000 / hz < TRAY_FLIGHT_MS)
            return;
        flying = 0;
        if (!first_page())
            return;
        int i = taken_row;
        if (i >= count - feet || strcmp(boot_list[i], taken))       /* the list has changed meanwhile */
            for (i = 0; i < count - feet && strcmp(boot_list[i], taken); i++)
                ;
        if (i < count - feet) {
            inserted = 1;
            at = i;
            start_system(i);
        }
        return;
    }
    if (!looked) {
        if (!looking)
            looking = now;
        int d = (int)((now - looking) * 3 / hz % 4);
        looked = now - looking > LOOK_SECONDS * hz;
        changed |= looked || d != dots;
        dots = d;
    }
    if (now - last_step < hz / 40)
        return;
    last_step = now;
    int chosen = chosen_disk();
    for (int i = 0; i < boot_count; i++) {
        int want = i >= chosen ? TRAY_LIFT : 0, by = (want - lift[i]) * 2 / 5;
        if (!by)
            by = want - lift[i];
        lift[i] += by;
        changed |= by != 0;
    }
}

void menu_start(int app)
{
    asked_for = app;
}

int menu_starting(void)
{
    return asked_for >= 0 || flying || launching >= 0;
}

/* what the network asked for. Here and not in menu_start(), so that main.c saves the settings before the start */
static void start_asked(void)
{
    int row = have_stock + asked_for;

    if (asked_for < 0)
        return;
    int there = asked_for < apps;
    asked_for = -1;
    if (!there || flying || launching >= 0 || crash)
        return;
    if (!on)
        menu_power();
    touched();
    if (restoring == 4)
        offer_leave(0);
    if (first_page()) {
        at = row;
        moved = 1;
        follow();
        take(row);
    } else {
        start_system(row);
    }
}

void menu_tick(void)
{
    start_asked();
    count_down();
    tray_step();
    if (restoring == 1 && restore_planned() > 0) {      /* the preview found something: ask */
        restoring = 2;
        items = confirm_items;
        count = 2;
        at = 0;                                         /* on "Restore": it still takes the long hold */
        holding = 0;
        changed = 1;
    }
    if (!restoring && setup && !configuring && install_planned() > 0) {    /* checked: ask */
        asking_install = 1;
        restoring = 2;
        confirm_items[0] = install_removing() ? "Remove: hold 3 sec" : "Install: hold 3 sec";
        items = confirm_items;
        count = 2;
        at = 0;
        holding = 0;
        changed = 1;
    }
    if (!restoring && setup && !configuring && files_found() && !files_running())
        found_page();
    if (unclean && on && !crash && looked && first_page() && !flying && !inserted && !backup_running() && !files_running() &&
        !network_receiving())
        offer_page();
    if (!holding)
        return;
    uint64_t hz, held_for = counter(&hz) - holding;
    if (!on || crash || restoring != 2 || at != 0 || !(key_held || button_held || fire_held)) {
        holding = 0;
        answer = "too short: keep it held down";
        changed = 1;
    } else if (held_for >= HOLD_SECONDS * hz) {
        holding = 0;
        if (asking_install) {
            install_confirm();
            install_leave();                            /* Tools, which shows how it goes and how it ended */
        } else {
            restore_confirm();
            restore_page(1);                            /* the list, which shows how it goes and how it ended */
        }
    } else if ((int)(held_for * 8 / hz) != hold_shown) {
        hold_shown = (int)(held_for * 8 / hz);
        changed = 1;
    }
}

/* the name is done with: back the machine up under it, or not at all */
static void name_done(int go)
{
    naming = 0;
    if (go)
        backup_start(typed);
    changed = 1;
}

/* a key while the name is typed. As a US keyboard: what a name may hold, and nothing else */
static void name_key(uint8_t k, int shift)
{
    char c = 0;

    if (k >= 0x04 && k <= 0x1d)
        c = (char)((shift ? 'A' : 'a') + k - 0x04);
    else if (k >= 0x1e && k <= 0x27 && !shift)      /* 1 to 9, then 0 */
        c = "1234567890"[k - 0x1e];
    else if (k >= 0x59 && k <= 0x62)                /* the same on the keypad */
        c = "1234567890"[k - 0x59];
    else if (k == 0x2d)
        c = shift ? '_' : '-';
    else if (k == 0x56)
        c = '-';
    else if ((k == 0x37 && !shift) || k == 0x63)
        c = '.';
    else if (k == 0x2a && typed_length)             /* rub out */
        typed[--typed_length] = 0;
    else if (k == 0x28 || k == 0x58)
        name_done(1);
    else if (k == 0x29)
        name_done(0);
    if (c && typed_length < BACKUP_NAME_MOST) {
        typed[typed_length++] = c;
        typed[typed_length] = 0;
    }
    changed = 1;
}

/* a key while the password is typed: every printable character of a US keyboard */
static void password_key(uint8_t k, int shift)
{
    static const char plain[] = "1234567890", shifted[] = "!@#$%^&*()";
    static const char more[] = "-=[]\\\\;'`,./", more_shifted[] = "_+{}||:\"~<>?";
    char c = 0;

    if (k >= 0x04 && k <= 0x1d)
        c = (char)((shift ? 'A' : 'a') + k - 0x04);
    else if (k >= 0x1e && k <= 0x27)
        c = (shift ? shifted : plain)[k - 0x1e];
    else if (k >= 0x59 && k <= 0x62)                /* the keypad */
        c = plain[k - 0x59];
    else if (k >= 0x2d && k <= 0x38)
        c = (shift ? more_shifted : more)[k - 0x2d];
    else if (k == 0x64)                             /* the key beside the left shift */
        c = shift ? '|' : '\\';
    else if (k == 0x2c)
        c = ' ';
    else if (k == 0x2a && password_length)          /* rub out */
        password[--password_length] = 0;
    else if (k == 0x28 || k == 0x58)
        password_done(1);
    else if (k == 0x29)
        password_done(0);
    if (typing_password == TYPING_SERVER) {
        if ((c < '0' || c > '9') && (c < 'a' || c > 'z') && (c < 'A' || c > 'Z') && c != '.' && c != '-')
            c = 0;
    } else if (typing_password >= TYPING_PART && ((c < '0' || c > '9') && c != '.'))
        c = 0;
    if (c && password_length < (typing_password == TYPING_SERVER ? 40 : typing_password >= TYPING_PART ? 15 : typing_password == 3 ? WIFI_PASSWORD_MOST : NETWORK_PASSWORD_MOST)) {
        password[password_length++] = c;
        password[password_length] = 0;
        answer = "";
    }
    changed = 1;
}

/* a key has gone down */
static void key_down(uint8_t k, int shift)
{
    if (!on || crash)
        return;
    touched();
    clicked = 0;
    if (naming) {
        name_key(k, shift);
        return;
    }
    if (network_receiving()) {                      /* only Esc, which stops it */
        if (k == 0x29)
            network_stop();
        return;
    }
    if (typing_password) {
        password_key(k, shift);
        return;
    }
    if (files_running()) {                          /* only Esc, which stops it */
        if (k == 0x29)
            files_stop();
        return;
    }
    if (backup_running()) {                         /* only Esc, which stops it */
        if (k == 0x29 && install_running())
            install_stop();
        else if (k == 0x29)
            backup_stop();
        return;
    }
    if (k == 0x29 && asking_install)                /* Esc */
        install_leave();
    else if (k == 0x29 && restoring == 4)
        offer_leave(0);
    else if (k == 0x29 && restoring == 3)
        found_leave(0);
    else if (k == 0x29 && restoring)
        restore_page(0);
    else if (flying) {                              /* only Esc, which puts the disk back */
        if (k == 0x29)
            flying = 0, changed = 1;
    } else if (first_page() && (k == 0x52 || k == 0x50))    /* up, left */
        move(-1);
    else if (first_page() && (k == 0x51 || k == 0x4f))      /* down, right */
        move(1);
    else if (k == 0x29 && picking) {
        network_page();
        at = NET_WIFI;
    } else if (k == 0x29 && timing) {
        config_page();
        at = 5;
    } else if (timing && at == TIME_ZONE && (k == 0x4f || k == 0x50)) {      /* right, left */
        zone_by(k == 0x4f ? 1 : -1);
    } else if (k == 0x29 && addressing) {
        network_page();
        at = NET_ADDRESS;
    } else if (k == 0x29 && networking) {
        config_page();
        at = 4;
    } else if (k == 0x29 && configuring)
        page(0);
    else if (k == 0x29 && setup)
        page(0);
    else if (k == 0x52)                             /* up */
        move(-1);
    else if (k == 0x51)                             /* down */
        move(1);
    else if (k == 0x28 || k == 0x58 || k == 0x2c)   /* Return, Enter, space */
        choose();
}

void menu_key(const uint8_t report[8])
{
    key_held = 0;
    for (int i = 2; i < 8; i++)
        key_held |= report[i] == 0x28 || report[i] == 0x58 || report[i] == 0x2c;
    for (int i = 2; i < 8; i++) {
        uint8_t k = report[i];
        int down = 0;
        for (int j = 2; j < 8; j++)
            down |= last[j] == k;
        if (k < 4 || down)
            continue;
        key_down(k, report[0] & 0x22);
    }
    for (int i = 0; i < 8; i++)
        last[i] = report[i];
}

int menu_remote_key(uint8_t k, int shift)
{
    /* the pages that ask before the NAND is written; anything but leaving them, or the other answer */
    if (restoring == 2 && !(k == 0x29 || k == 0x51 || k == 0x52 || at == 1))
        return -1;
    key_down(k, shift);
    return 0;
}

/* which of the three keys drawn under the list is at a point, or -1 */
static int key_at(int x, int y)
{
    int from = x - (MONITOR_X + MONITOR_W / 2 - 61);

    if (y < MONITOR_Y + 234 || y >= MONITOR_Y + 258 || from < 0 || from >= 122 || from % 44 >= 34)
        return -1;
    return from / 44;
}

static int row_at(int x, int y)
{
    if (x < LEFT || x >= LEFT + WIDE)
        return -1;
    for (int i = 0; i < count; i++)
        if (row_y(i) >= 0 && y >= row_y(i) && y < row_y(i) + row_apart() &&
            (!first_page() || i < count - feet || feet == 1 || (i == count - 1) == (x >= LEFT + WIDE / 2)))
            return i;
    return -1;
}

/*
 * A disk was clicked: is it the second of a double click? The first flips to the disk, and the disks move then, so the
 * second belongs to the disk of the first and not to what is under the pointer by now
 */
#define DOUBLE_MS   500
#define DOUBLE_NEAR 8               /* pixels the pointer may have moved */

static int second_click(void)
{
    uint64_t hz, now = counter(&hz);
    int x = px - click_x, y = py - click_y;

    if (!clicked || (now - clicked) * 1000 / hz > DOUBLE_MS || x < -DOUBLE_NEAR || x > DOUBLE_NEAR || y < -DOUBLE_NEAR ||
        y > DOUBLE_NEAR || at >= count - feet || strcmp(boot_list[at], click_name))
        return 0;
    clicked = 0;
    return 1;
}

static void first_click(void)
{
    uint64_t hz;

    memcpy(click_name, boot_list[at], strlen(boot_list[at]) + 1);
    click_x = px;
    click_y = py;
    clicked = counter(&hz);
}

void menu_mouse(int buttons, int dx, int dy)
{
    button_held = buttons & 1;
    if (crash || !on || backup_running() || files_running() || network_receiving()) {
        held = buttons & 1;
        return;
    }
    if (typing_password) {                          /* a click does nothing: the hands are on the keyboard */
        if ((buttons & 2) && !(held & 2))
            password_done(0);
        held = buttons & 3;
        return;
    }
    if (naming) {                                   /* left: as Enter; right: as Esc */
        static int right;
        if ((buttons & 1) && !held)
            name_done(1);
        else if ((buttons & 2) && !right)
            name_done(0);
        right = buttons & 2;
        held = buttons & 1;
        return;
    }
    if (dx || dy || (buttons & 1))
        touched();
    px += dx;
    py += dy;
    px = px < 0 ? 0 : px >= SCREEN_W ? SCREEN_W - 1 : px;
    py = py < 0 ? 0 : py >= SCREEN_H ? SCREEN_H - 1 : py;
    int click = (buttons & 1) && !held;
    if (first_page()) {                                 /* the disks move when flipped: only a click does that */
        int cap = key_at(px, py), row = row_at(px, py);
        int disk = row >= 0 ? row : tray_hit(count, feet, at, lift, px, py);
        if (click && !flying && second_click()) {
            choose();
        } else if (click && !flying && cap >= 0) {
            clicked = 0;
            if (cap == 2)
                choose();
            else
                move(cap == 0 ? -1 : 1);
        } else if (click && !flying && disk >= 0) {
            int was = at;
            if (disk != at)
                move(disk - at);
            if (disk < count - feet)                    /* a disk: a second click starts it */
                first_click();
            else if (disk == was || row >= 0)           /* the cards behind them, and their names under the list */
                choose();
        } else if (click) {
            clicked = 0;
        }
    } else {
        int over = row_at(px, py);
        if ((dx || dy) && over >= 0 && over != at)
            move(over - at);
        if (click && over >= 0)
            choose();
    }
    held = buttons & 1;
    changed = 1;
}

void menu_pad(int pad, uint16_t state)
{
    (void)pad;
    uint16_t pressed = state & ~pad_was;
    pad_was = state;
    fire_held = (state & (PAD_FIRE | PAD_PLAY)) != 0;
    if (crash || !on || backup_running() || files_running() || network_receiving())
        return;
    if (typing_password) {
        if (pressed & PAD_LEFT)
            password_done(0);
        return;
    }
    if (pressed)
        touched(), clicked = 0;
    if (naming) {                                   /* a gamepad cannot type: fire takes the numbered name */
        if (pressed & (PAD_FIRE | PAD_PLAY))
            name_done(1);
        else if (pressed & PAD_LEFT)
            name_done(0);
        return;
    }
    if (flying)
        return;
    if (timing && at == TIME_ZONE && (pressed & (PAD_LEFT | PAD_RIGHT)))
        zone_by(pressed & PAD_RIGHT ? 1 : -1);
    if (pressed & PAD_UP)
        move(-1);
    if (pressed & PAD_DOWN)
        move(1);
    if (pressed & (PAD_FIRE | PAD_PLAY))
        choose();
}

void menu_status(const char *text)
{
    status = text;
    changed = 1;
}

int menu_changed(void)
{
    return changed | (on && crash && console_changed());
}

#define CELL    12                  /* every character of the report takes this much, so that columns line up */
#define LINE    22
#define SHOWN   29

static void draw_crash(void)
{
    screen_fill(0, 0, SCREEN_W, SCREEN_H, BACK);
    screen_fill(0, 0, SCREEN_W, 40, 0x00aa2222);
    screen_text(40, 10, crash, 1, INK);
    for (int row = 0; row < SHOWN; row++) {
        const char *t = console_line(CONSOLE_ROWS - SHOWN + row);
        for (int i = 0; t[i]; i++) {
            char one[2] = { t[i], 0 };
            screen_text(40 + i * CELL + (CELL - screen_text_width(one, 0)) / 2, 56 + row * LINE, one, 0, INK);
        }
    }
    screen_show(-1, -1);
}

/* a note on the monitor, onto a second line when one will not hold it */
#define NOTE    32
static void note_line(const char *text, int y, uint32_t colour)
{
    char first[NOTE + 1];
    int n = 0, cut = 0;

    while (text[n])
        n++;
    if (n <= NOTE) {
        scene_line(text, y, 2, colour, 0);
        return;
    }
    for (int i = 0; i <= NOTE; i++)             /* break at the last space that fits */
        if (text[i] == ' ')
            cut = i;
    if (!cut)
        cut = NOTE;
    for (n = 0; n < cut; n++)
        first[n] = text[n];
    first[n] = 0;
    scene_line(first, y - 18, 2, colour, 0);
    scene_line(text + cut + (text[cut] == ' '), y, 2, colour, 0);
}

/* the hint under the list: the keys for up, down and Enter, drawn as key caps */
static void key_hints(void)
{
    const int w = 34, h = 24, apart = 10, y = MONITOR_Y + 234;
    int x = MONITOR_X + MONITOR_W / 2 - (3 * w + 2 * apart) / 2;

    for (int key = 0; key < 3; key++, x += w + apart) {
        int cx = x + w / 2;

        screen_fill(x + 1, y, w - 2, 1, FAINT);         /* the cap's edge, its corners taken off */
        screen_fill(x + 1, y + h - 1, w - 2, 1, FAINT);
        screen_fill(x, y + 1, 1, h - 2, FAINT);
        screen_fill(x + w - 1, y + 1, 1, h - 2, FAINT);
        if (key < 2) {                                  /* a triangle, pointing up or down */
            for (int row = 0; row < 8; row++)
                screen_fill(cx - 1 - row, y + (key ? h - 9 - row : 8 + row), 2 + 2 * row, 1, TEXT);
        } else {                                        /* Enter: down, then to the left */
            screen_fill(cx + 6, y + 5, 3, 10, TEXT);
            screen_fill(cx - 4, y + 12, 13, 3, TEXT);
            for (int column = 0; column < 6; column++)
                screen_fill(cx - 10 + column, y + 13 - column, 1, 1 + 2 * column, TEXT);
        }
    }
}

/* a Wi-Fi network's row: its name as it is written, then how strongly it is heard; faint when it cannot be joined */
static void draw_network(int i)
{
    const h6_wifi_network_t *n = wifi_network(i);
    char name[WIFI_NAME_MOST + 1];
    int y = row_y(i), length = (int)strlen(n->ssid);
    uint32_t ink = i == at ? UNDER : n->security == H6_WIFI_WPA2 ? TEXT : FAINT;
    int strong = n->signal > -55 ? 4 : n->signal > -65 ? 3 : n->signal > -75 ? 2 : 1;

    memcpy(name, n->ssid, (size_t)length + 1);
    while (length && screen_text_width(name, 0) > WIDE - 80)
        name[--length] = 0;
    screen_text(LEFT + 24, y + 2, name, 0, ink);
    for (int bar = 0; bar < 4; bar++)
        screen_fill(LEFT + WIDE - 34 + bar * 6, y + 18 - (bar < strong ? 4 + 3 * bar : 1), 4,
                    bar < strong ? 4 + 3 * bar : 1, ink);
}

/* The monitor's own lettering has capitals only, so the password is shown in the other one: to be seen as it is typed,
 * for it cannot be read anywhere later */
static void draw_password(void)
{
    char shown[NETWORK_PASSWORD_MOST + 2];
    const char *from = shown;

    memcpy(shown, password, (size_t)password_length);
    shown[password_length] = '_';
    shown[password_length + 1] = 0;
    while (screen_text_width(from, 0) > WIDE - 16)      /* its end, when it is too long */
        from++;
    static const char *const parts[NETWORK_PARTS + 1] = { "IP address", "netmask", "gateway", "DNS server", "time server (NTP)" };
    static const char *const hints[NETWORK_PARTS + 1] = { "one your router does not hand out", "usually 255.255.255.0",
                                                      "your router. Empty: none",
                                                      "often your router. Empty: none", "empty: off" };
    int part = typing_password - TYPING_PART;
    if (part >= 0) {
        scene_line(parts[part], 70, 2, TEXT, 0);
    } else if (typing_password == 3) {
        scene_line("password for Wi-Fi network", 62, 2, TEXT, 0);
        screen_text(MONITOR_X + (MONITOR_W - screen_text_width(pick_name, 0)) / 2, MONITOR_Y + 80, pick_name, 0, PICKED);
    } else {
        scene_line("password for file access", 70, 2, TEXT, 0);
    }
    screen_fill(LEFT, MONITOR_Y + 105, WIDE, ROW + 4, PICKED);
    screen_text(MONITOR_X + (MONITOR_W - screen_text_width(from, 0)) / 2, MONITOR_Y + 109, from, 0, UNDER);
    scene_line(*answer ? answer : part >= 0 ? hints[part] : "at least 8 characters", 150, 2, *answer ? PICKED : FAINT, 0);
    scene_line("Enter: set it", 178, 2, FAINT, 0);
    scene_line("Esc: cancel", 204, 2, FAINT, 0);
}

/* a number, written out: its text */
static const char *number_text(char *to, uint32_t v)
{
    char r[12];
    int n = 0, k = 0;

    do
        r[n++] = (char)('0' + v % 10);
    while (v /= 10);
    while (n)
        to[k++] = r[--n];
    to[k] = 0;
    return to;
}

/* what the box holds now: the systems, then the two dividers */
static int tray_fill(struct tray_item *item)
{
    static const struct tray_item stock = { 0, "", 0, 1, 0x003a3a40, 0x00232327, 0x00185a9d, 0x00ffffff };
    static const struct tray_item app[] = {
        { 0, "FROM THE STICK", 0, 0, 0x003f5c9c, 0x002c4272, 0x00e49a0a, 0x0026221c },
        { 0, "FROM THE STICK", 0, 0, 0x00b34a34, 0x00873627, 0x00298488, 0x00ffffff },
        { 0, "FROM THE STICK", 0, 0, 0x003a7a5e, 0x00285843, 0x00e3c908, 0x0026221c },
        { 0, "FROM THE STICK", 0, 0, 0x0074549a, 0x00543c72, 0x000a4cc3, 0x00ffffff },
    };

    for (int i = 0; i < boot_count; i++) {
        if (i >= boot_count - feet) {
            item[i] = (struct tray_item){ .divider = 1 };
        } else if (have_stock && i == 0) {
            item[i] = stock;
        } else {
            item[i] = app[(i - have_stock) % COUNT(app)];
        }
        item[i].name = boot_list[i];
    }
    return boot_count;
}

/* small triangles beside a list that has more above, or below */
static void draw_more(int y, int rows, int above, int below)
{
    for (int row = 0; row < 8; row++) {
        if (above)
            screen_fill(LEFT + 11 - row, y + 8 + row, 2 + 2 * row, 1, FAINT);
        if (below)
            screen_fill(LEFT + 11 - row, y + rows * ROW - 10 - row, 2 + 2 * row, 1, FAINT);
    }
}

/* the first page on the monitor: the names of the disks in the box, and "Settings" and "Tools" */
static void draw_names(void)
{
    static const char *const wait[] = { "looking   ", "looking.  ", "looking.. ", "looking..." };
    int systems = count - feet;

    if (!systems && !looked) {
        scene_line(wait[dots], 90, 4, PICKED, 0);
        scene_line("for your disks", 144, 2, TEXT, 0);
    } else if (!systems) {
        scene_line(have_stick ? "no disks on the stick" : "no stick", 104, 2, FAINT, 0);
    }
    for (int i = 0; i < count; i++) {
        int y = row_y(i), foot = i >= systems && feet == FOOT, half = WIDE / 2;
        char name[27];                              /* what fits between the triangles; a longer one is cut */
        int n = 0;

        if (y < 0)
            continue;
        for (; boot_list[i][n] && n < (int)sizeof name - 1; n++)
            name[n] = boot_list[i][n];
        name[n] = 0;
        if (boot_list[i][n])
            name[n - 1] = name[n - 2] = name[n - 3] = '.';
        if (i == at)
            screen_fill(LEFT + (foot && i == count - 1 ? half : 0), y, foot ? half : WIDE, ROW - 2, PICKED);
        scene_line_at(name, !foot ? 0 : i == count - 1 ? half / 2 : -half / 2, y - MONITOR_Y + 5, 2,
                      i == at ? UNDER : TEXT, 0);
    }
    screen_fill(LEFT, BOOT_FOOT - 4, WIDE, 1, FAINT);
    draw_more(BOOT_TOP, BOOT_SHOWN, boot_scroll > 0, boot_scroll < systems - BOOT_SHOWN);
    const char *note = *answer ? answer : status;
    if (!*note)
        note_line(at >= systems ? "press enter to open" : !looked ? "looking for more disks" : "press enter to boot", 213, FAINT);
    else
        note_line(note, 213, note != status ? PICKED : FAINT);
}

/* what the check found, above "Repair" and "Back" */
static void draw_found(void)
{
    const h6_check_t *f = files_found();
    const char *lines[5];
    char size[48], name[31], more[48];
    int n = 0;

    if (f->serious) {
        int length = (int)strlen(f->where), from = length > 30 ? length - 30 : 0;
        memcpy(name, f->where + from, (size_t)(length - from) + 1);
        if (from)
            name[0] = name[1] = '.';
        lines[n++] = length ? name : "the stick:";
        lines[n++] = f->what;
        if (f->serious > 1) {
            text(more, "and more like it: ", number_text(size, f->serious - 1));
            lines[n++] = more;
        }
        lines[n++] = "nothing was changed";
    } else {
        if (f->marked)
            lines[n++] = "it was not ejected";
        if (f->lost) {
            uint64_t kb = (f->lost_bytes + 1023) / 1024;
            number_text(name, (uint32_t)(kb > 9999 ? kb / 1024 : kb));
            text(size, name, kb > 9999 ? " MB is in no file" : " KB is in no file");
            lines[n++] = size;
        }
        if (f->trims)
            lines[n++] = "files have room past their end";
        if (f->differ || f->unmarked || f->count_wrong)
            lines[n++] = "its tables do not agree";
    }
    scene_line(f->serious ? "check this stick on a PC" : "the stick can be repaired", 60, 2, TEXT, 0);
    for (int i = 0; i < n; i++)
        scene_line(lines[i], 84 + 18 * i, 2, PICKED, 0);
    if (!f->serious && f->lost)
        note_line("what is in no file is given up", 213, FAINT);
}

static const char *ftp_note(void)
{
    static char note[64];
    char name[48];

    text(name, "ftp://", network_name());
    text(note, name, ".local  any user");
    return note;
}

void menu_draw(void)
{
    if (restoring == 1)
        restore_fill();
    if (!on) {
        screen_fill(0, 0, SCREEN_W, SCREEN_H, 0);
        screen_show(-1, -1);
        changed = 0;
        return;
    }
    if (crash) {
        draw_crash();
        changed = 0;
        return;
    }
    scene_draw();
    struct tray_item item[ITEMS_MOST];
    int items_in = tray_fill(item);
    int chosen = chosen_disk();
    uint64_t hz, now = counter(&hz);
    int ms = flying ? (int)((now - flying) * 1000 / hz) : 0;
    int gone = flying || (inserted && first_page()) ? chosen : -1;
    tray_drive((flying && ms > 1050) || inserted);
    tray_draw(item, items_in, feet, chosen, lift, gone);
    if (flying)
        tray_flight(&item[chosen], ms);
    scene_line("TRAPDOOR", 14, 4, 0, 1);
    if (restoring)
        scene_line(restoring >= 3 ? "check stick" : !asking_install ? "restore a backup" : install_removing() ? "remove trapdoor" :
                   "install trapdoor", 46, 1, FAINT, 0);
    if (install_running()) {
        int r = install_running();
        scene_line(r == 2 ? "WRITING THE NAND" : install_removing() ? "PREPARING TO REMOVE" : "PREPARING TO INSTALL",
                   100, 2, TEXT, 0);
        note_line(backup_status(), 140, PICKED);
        screen_fill(LEFT + 20, MONITOR_Y + 158, WIDE - 40, 14, FAINT);
        screen_fill(LEFT + 20, MONITOR_Y + 158, (WIDE - 40) * install_percent() / 100, 14, PICKED);
        scene_line(r == 2 ? "DO NOT UNPLUG ANYTHING" : "leave the stick and power in", 190, 2, r == 2 ? PICKED : FAINT, 0);
        if (r != 2)
            scene_line("esc to stop", 243, 2, FAINT, 0);
        screen_show(-1, -1);
        changed = 0;
        return;
    }
    if (backup_running()) {
        int r = restore_running();
        scene_line(r == 2 ? "RESTORING" : r ? "PREPARING TO RESTORE" : backup_comparing() ? "COMPARING A BACKUP" :
                   "BACKING UP THIS MACHINE", 100, 2, TEXT, 0);
        note_line(backup_status(), 140, PICKED);
        if (r) {                                                /* one bar, under the words */
            screen_fill(LEFT + 20, MONITOR_Y + 158, WIDE - 40, 14, FAINT);
            screen_fill(LEFT + 20, MONITOR_Y + 158, (WIDE - 40) * restore_percent() / 100, 14, PICKED);
        }
        scene_line(r == 2 ? "DO NOT UNPLUG ANYTHING" : "leave the stick and power in", 190, 2, r == 2 ? PICKED : FAINT, 0);
        if (r != 2)
            scene_line("esc to stop", 243, 2, FAINT, 0);
        screen_show(-1, -1);
        changed = 0;
        return;
    }
    if (files_running()) {
        int repairing = files_doing() == FILES_REPAIR;
        scene_line(repairing ? "REPAIRING THE STICK" : files_doing() == FILES_CHECK ? "CHECKING THE STICK" :
                   "EXPORTING YOUR FILES", 100, 2, TEXT, 0);
        note_line(files_status(), 140, PICKED);
        if (files_percent() >= 0) {
            screen_fill(LEFT + 20, MONITOR_Y + 158, WIDE - 40, 14, FAINT);
            screen_fill(LEFT + 20, MONITOR_Y + 158, (WIDE - 40) * files_percent() / 100, 14, PICKED);
        }
        scene_line(repairing ? "DO NOT UNPLUG ANYTHING" : "leave the stick and power in", 190, 2, repairing ? PICKED : FAINT, 0);
        if (!repairing)
            scene_line("esc to stop", 243, 2, FAINT, 0);
        screen_show(-1, -1);
        changed = 0;
        return;
    }
    if (naming) {
        scene_line("name this backup", 70, 2, TEXT, 0);
        screen_fill(LEFT, MONITOR_Y + 105, WIDE, ROW + 4, PICKED);
        char shown_name[BACKUP_NAME_MOST + 2];
        memcpy(shown_name, typed, (size_t)typed_length);
        shown_name[typed_length] = '_';
        shown_name[typed_length + 1] = 0;
        scene_line(shown_name, 112, 2, UNDER, 0);
        scene_line(typed_length ? "Enter: back up" : "Enter: back up, numbered", 160, 2, FAINT, 0);
        scene_line("Esc: cancel", 188, 2, FAINT, 0);
        screen_show(-1, -1);
        changed = 0;
        return;
    }
    if (network_receiving()) {
        scene_line("A FILE IS ARRIVING", 90, 2, TEXT, 0);
        note_line(network_file(), 140, PICKED);
        scene_line(network_amount(), 165, 2, TEXT, 0);
        scene_line("leave the stick and power in", 196, 2, FAINT, 0);
        scene_line("esc to stop", 243, 2, FAINT, 0);
        screen_show(-1, -1);
        changed = 0;
        return;
    }
    if (typing_password) {
        draw_password();
        screen_show(-1, -1);
        changed = 0;
        return;
    }
    if (first_page()) {
        follow();
        draw_names();
        key_hints();
        screen_show(px, py);
        changed = 0;
        return;
    }
    if (restoring == 3)
        draw_found();
    if (restoring == 4) {
        scene_line("the stick was not ejected", 66, 2, TEXT, 0);
        scene_line("nothing can be saved on it", 94, 2, PICKED, 0);
        scene_line("until it has been checked", 112, 2, PICKED, 0);
    }
    for (int i = 0; i < count; i++) {
        if (row_y(i) < 0)
            continue;
        if (i == at)
            screen_fill(LEFT, row_y(i), WIDE, row_apart() == ROW ? ROW - 2 : row_apart() + 1, PICKED);
        if (picking && i < picks)
            draw_network(i);
        else
            scene_line(items[i], row_y(i) - MONITOR_Y + (row_apart() == ROW ? 5 : 4), 2, i == at ? UNDER : TEXT, 0);
    }
    if (listing() && count - 1 > LIST_SHOWN)
        draw_more(top(), LIST_SHOWN, list_scroll > 0, list_scroll < count - 1 - LIST_SHOWN);
    const char *note = *answer ? answer :
                       restoring == 4 ? "the check changes nothing" :
                       picking ? (picks || wifi_looking() ? "" : "no networks heard") :
                       timing ? (at == TIME_ZONE ? "left and right change it" : network_time_note()) :
                       addressing ? network_part_note() :
                       networking && *wifi_note() ? wifi_note() :
                       networking && at == NET_WIFI && wifi_name()[0] ? wifi_name() :
                       networking ? (network_ftp() && network_up() ? ftp_note() : "") :
                       setup && *files_status() ? files_status() :
                       setup && *backup_status() ? backup_status() : status;
    if (restoring != 3)
        note_line(note, picking || restoring == 4 ? 213 : setup && !restoring ? JOBS_NOTE : 220, note != status ? PICKED : FAINT);
    if (holding) {                                              /* how long still to hold */
        uint64_t hz, held_for = counter(&hz) - holding;
        int width = (int)((uint64_t)WIDE * held_for / (HOLD_SECONDS * hz));
        screen_fill(LEFT, TOP + 3 * ROW, width > WIDE ? WIDE : width, 12, PICKED);
    }
    if (restoring == 2 && at == 0)
        scene_line("keep it held down", 243, 2, FAINT, 0);
    else
        key_hints();
    screen_show(px, py);
    changed = 0;
}
