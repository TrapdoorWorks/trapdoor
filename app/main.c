/* SPDX-License-Identifier: GPL-2.0-only
 *
 * trapdoor's program: started by U-Boot with "go", with no operating system under it. Finds the picture the boot loader
 * set up, turns the caches on, starts USB and runs the menu.
 */
#include <stddef.h>
#include "drive_light.h"
#include "apps.h"
#include "launch.h"
#include "net.h"
#include "network.h"
#include "wifi.h"
#include "prefs.h"
#include "share_h6.h"
#include "write_h6.h"
#include "api.h"
#include "stock.h"
#include "backup.h"
#include "install.h"
#include "restore.h"
#include "console.h"
#include "menu.h"
#include "mmu.h"
#include "monitor.h"
#include "files.h"
#include "scene.h"
#include "screen.h"
#include "support.h"
#include "system.h"
#include "usb_h6.h"

#define XHCI        0x05200000UL
#define DMA         0x46000000UL    /* 1 MB for the USB controller, not cached */
#define BACK_BUFFER 0x48000000UL    /* where the picture is drawn before it is shown */
#define PL_DATA     0x07022010UL    /* lights: port L */
#define PL_CONFIG   0x07022000UL
#define PL_BUTTON   (1u << 3)       /* the power button: low while pressed */
#define PL_POWER    (1u << 4)
#define PL_HDD      (1u << 6)
#define PL_FLOPPY   (1u << 7)       /* yellow: flashes until the button counts, then lit while the menu is off, if so set */
#define BLINK_MODE  0x0700010cUL
#define DE_GATE     0x0300160cUL
#define DE_FB_ADDR  0x01101810UL    /* the address the display engine is showing */
#define SCREEN_SIZE (SCREEN_W * SCREEN_H * 4)
/* the HDMI transmitter the boot loader started: its registers are bytes (u-boot's include/dw_hdmi.h) */
#define HDMI_PHY_CONF0  0x06003000UL
#define HDMI_PHY_STAT0  0x06003004UL
#define PHY_PDDQ        0x10        /* powered down */
#define PHY_TXPWRON     0x08        /* sending */
#define PHY_LOCKED      0x01

/* gcc may call these for structure copies and clearing, and common/nand uses them */
size_t strlen(const char *s)
{
    const volatile char *p = s;
    while (*p)
        p++;
    return (size_t)(p - s);
}
int strcmp(const char *a, const char *b)
{
    while (*a && *a == *b)
        a++, b++;
    return (uint8_t)*a - (uint8_t)*b;
}
int memcmp(const void *a, const void *b, size_t n)
{
    const uint8_t *x = a, *y = b;
    for (; n--; x++, y++)
        if (*x != *y)
            return *x - *y;
    return 0;
}
void *memcpy(void *d, const void *s, size_t n)
{
    volatile uint8_t *a = d;
    const uint8_t *b = s;
    while (n--)
        *a++ = *b++;
    return d;
}
void *memmove(void *d, const void *s, size_t n)
{
    volatile uint8_t *a = d;
    const uint8_t *b = s;
    if ((uintptr_t)a <= (uintptr_t)b)
        return memcpy(d, s, n);
    while (n--)
        a[n] = b[n];
    return d;
}
int strncmp(const char *a, const char *b, size_t n)
{
    for (; n; n--, a++, b++)
        if (*a != *b || !*a)
            return (uint8_t)*a - (uint8_t)*b;
    return 0;
}
void *memset(void *d, int c, size_t n)
{
    volatile uint8_t *a = d;
    while (n--)
        *a++ = (uint8_t)c;
    return d;
}

/* ---------------------------------------------------------------- input from the USB driver */

void usb_h6_mouse(int buttons, int dx, int dy) { menu_mouse(buttons, dx, dy); }
void usb_h6_keyboard(const uint8_t report[8]) { menu_key(report); }
void usb_h6_pad(int pad, uint16_t state) { menu_pad(pad, state); }

/* ---------------------------------------------------------------- */

static int have_screen;

#ifndef QEMU
static int button_ready;        /* a press of the power button counts, so the floppy light may be solid */
static int stick_seen;          /* the stick has been read: its settings may switch the menu on by themselves */

static uint64_t ticks(uint64_t *hz)
{
    uint64_t now;
    __asm__ volatile("mrs %0, CNTFRQ_EL0; mrs %1, CNTPCT_EL0" : "=r"(*hz), "=r"(now));
    return now;
}

static int usb_changed;         /* something was plugged in or pulled out: flash again until it is dealt with */
static uint64_t since;          /* when the wait to be ready began */

/* what the core that flashes the floppy light is to do (boot/tf-a/.../thea_blink.S): 0 leave it, 2 flash */
static void blink(uint32_t beats)
{
    if (rd32le(BLINK_MODE) != beats)
        wr32le(BLINK_MODE, beats);
}

void usb_h6_changed(void)
{
    uint64_t hz;

    if (!button_ready)
        return;
    button_ready = 0;
    usb_changed = 1;
    since = ticks(&hz);
    blink(2);
}

static drive_light_t drive;
static int handed_over;         /* the lights are the next program's */

/* from inside the USB driver, as a long job may not come back to power_light() for a while */
void usb_h6_disk_used(void)
{
    uint64_t hz, now = ticks(&hz);

    drive_light_used(&drive, now, hz);
    if (handed_over || backup_running() || files_running())     /* those flicker it themselves */
        return;
    uint32_t v = rd32le(PL_DATA), want = drive_light_on(&drive, now, hz) ? v | PL_HDD : v & ~PL_HDD;
    if (v != want)
        wr32le(PL_DATA, want);
}
#else
void usb_h6_disk_used(void) { }
#endif

#ifndef QEMU
#define RTC_SEEN    0x0700011cUL    /* a general register of the RTC: it lasts over a restart, not without power */
#define SEEN        0x4e455254      /* "TREN" */

/* what an app leaves in the same register before it restarts the machine (BareMetal1200 and trapdoor-linux) */
#define NOTE_OFF    0x54484f46      /* shut down */
#define NOTE_EXIT   0x54484541      /* exit to the menu, or restart */
#define NOTE_AMIGA  0x5448454d      /* restart */

/* has the power been off since trapdoor last ran, and did an app send us back here? */
static void power_check(void)
{
    uint32_t mark = rd32le(RTC_SEEN);
    int exited = mark == NOTE_EXIT || mark == NOTE_AMIGA;
    int back = mark != SEEN && mark != NOTE_OFF && !exited;     /* the register is empty after the power was off */

    wr32le(RTC_SEEN, SEEN);
    kprintf("power: %s\n", back ? "has just come back" : "has stayed on since the last start");
    if (back)
        menu_power_back();
    if (exited) {
        kprintf("power: an app has exited\n");
        menu_return();
    }
}

/* a press of the power button switches the menu on or off, and the power light with it */
static void button_poll(void)
{
    static int was = -1;
    static uint64_t since;
    uint64_t now, hz;
    __asm__ volatile("mrs %0, CNTPCT_EL0; mrs %1, CNTFRQ_EL0" : "=r"(now), "=r"(hz));
    int down = !(rd32le(PL_DATA) & PL_BUTTON);

    if (was < 0)
        was = down;                             /* held since before we started: not a press */
    if (down == was || now - since < hz / 50)   /* a contact bounces: 20 ms of quiet between changes */
        return;
    was = down;
    since = now;
    kprintf("power button %s\n", down ? "down" : "up");
    if (down)
        menu_power();
}

static void wait_locked(int locked)
{
    uint64_t start, now, hz;
    __asm__ volatile("mrs %0, CNTPCT_EL0; mrs %1, CNTFRQ_EL0" : "=r"(start), "=r"(hz));
    do {
        if ((*(volatile uint8_t *)HDMI_PHY_STAT0 & PHY_LOCKED) == locked)
            return;
        __asm__ volatile("mrs %0, CNTPCT_EL0" : "=r"(now));
    } while (now - start < hz / 20);
    kprintf("HDMI: the transmitter did not %s\n", locked ? "start" : "stop");
}

/* in standby nothing is sent, so that the monitor goes to sleep too */
static void hdmi_signal(void)
{
    static int sending = 1;
    volatile uint8_t *conf = (volatile uint8_t *)HDMI_PHY_CONF0;

    if (!have_screen || sending == menu_on())
        return;
    sending = menu_on();
    if (sending) {
        *conf &= (uint8_t)~PHY_PDDQ;
        *conf |= PHY_TXPWRON;
        wait_locked(PHY_LOCKED);
    } else {
        *conf &= (uint8_t)~PHY_TXPWRON;
        wait_locked(0);
        *conf |= PHY_PDDQ;
    }
    kprintf("HDMI %s\n", sending ? "on" : "off");
}

/* the lights follow the menu, which the serial "power" command and a crash switch too: power when on, floppy
 * when off */
static void power_light(void)
{
    static uint32_t beat;
    uint64_t hz, now = ticks(&hz);

    /* ready once the stick has been read, or there is none to wait for; after a change, a moment at least, so that
     * it shows */
    if (!since)
        since = now;
    int stick = usb_h6_disk_sectors() != 0;
    if (!button_ready && (usb_changed ? now - since > 3 * hz / 2 && (!stick || stick_seen)
                                      : stick_seen || (!stick && now - since > 3 * hz)))
        button_ready = 1;
    uint32_t v = rd32le(PL_DATA), want = v & ~(PL_POWER | PL_FLOPPY | PL_HDD);
    if (menu_on())
        want |= PL_POWER;
    else if (button_ready)
        want |= menu_standby_light() ? PL_FLOPPY : 0;
    else
        want |= v & PL_FLOPPY;          /* flashing: the other core's */
    blink(menu_on() || button_ready ? 0 : 2);
    if (backup_running() || files_running() ? ++beat & 1        /* one flicker a step: still alive */
                                            : (uint32_t)drive_light_on(&drive, now, hz))
        want |= PL_HDD;
    if (v != want)
        wr32le(PL_DATA, want);
}
#endif

static int stick_read(uint32_t lba, uint32_t count, void *data)
{
    return usb_h6_disk(lba, count, data, 0);
}

void machine_as_found(void);                /* below, for the machine only */

static int stick_write(uint32_t lba, uint32_t count, void *data, int write);

static struct app found[APPS_MOST];
static int found_count;
static uint32_t found_times;                /* how often they have been read */

const struct app *apps_found(int *count, uint32_t *times)
{
    *count = found_count;
    *times = found_times;
    return found;
}

/* a stick put in or taken out, or its files changed over the network (again): what apps there are now. Not while
 * something else is reading it */
static void apps_step(int again)
{
    static int had;
    int have = usb_h6_disk_sectors() != 0, n = 0;

    if ((have == had && !again) || backup_running() || restore_running() || files_running())
        return;
    had = have;
    static struct prefs prefs;
    int read = 0;
    static char net_text[NETWORK_TEXT];
    static uint8_t wifi_file[WIFI_TEXT];
    int32_t net_length = 0, wifi_length = 0;
    if (have && !share_open(stick_read)) {
        static char text[PREFS_TEXT];
        share_entry_t root, file;
        n = apps_read(found, APPS_MOST);
        share_root(&root);
        if (share_lookup(&root, "trapdoor/config/prefs.txt", &file) == 1 && !file.directory) {
            int32_t length = share_read(&file, 0, text, sizeof text);
            if (length >= 0) {
                prefs_parse(&prefs, text, (uint32_t)length);
                read = 1;
            }
        }
        if (share_lookup(&root, NETWORK_FILE, &file) == 1 && !file.directory)
            net_length = share_read(&file, 0, net_text, sizeof net_text);
        if (share_lookup(&root, WIFI_FILE, &file) == 1 && !file.directory)
            wifi_length = share_read(&file, 0, wifi_file, sizeof wifi_file);
    }
    network_stick(net_text, net_length > 0 ? (uint32_t)net_length : 0, have);
    wifi_stick(wifi_file, wifi_length > 0 ? (uint32_t)wifi_length : 0, have);
    menu_prefs(read ? &prefs : 0, have);
#ifndef QEMU
    if (have)
        stick_seen = 1;
#endif
    for (int i = 0; i < n; i++)
        kprintf("app: %s, %s\n", found[i].name, found[i].kernel);
    found_count = n;
    found_times++;
    menu_apps(found, n);
    if (!again || !have) {                      /* a stick is asked about once, when it is first seen */
        int marked = have && h6_check_marked(stick_write) > 0;
        if (marked)
            kprintf("stick: it was not ejected\n");
        menu_unclean(marked);
    }
}

static int stick_write(uint32_t lba, uint32_t count, void *data, int write)
{
    return usb_h6_disk(lba, count, data, write);
}

/* a setting was changed: put the file on the stick */
static void prefs_step(void)
{
    static char text[PREFS_TEXT], why[64];

    if (backup_running() || restore_running() || files_running() || network_receiving())
        return;
    const struct prefs *p = menu_prefs_to_save();
    if (!p)
        return;
    uint32_t n = prefs_text(p, text, sizeof text);
    if (h6_make_dir(stick_write, "trapdoor", why, sizeof why) ||
        h6_make_dir(stick_write, "trapdoor/config", why, sizeof why) ||
        h6_write_file(stick_write, "trapdoor/config/prefs.txt", text, n, why, sizeof why)) {
        kprintf("prefs: not saved: %s\n", why);
        static const char unclean[] = "the stick was not ejected";
        menu_answer(memcmp(why, unclean, sizeof unclean - 1) ? why : "not saved: see Tools, Check stick");
        return;
    }
    usb_h6_disk_flush();
    kprintf("prefs: saved\n");
}

void machine_restart(void)
{
    kprintf("restarting\n");
    usb_h6_disk_flush();
#ifndef QEMU
    wr32le(RTC_SEEN, NOTE_EXIT);
#endif
    __asm__ volatile("dsb sy");
    register uint64_t x0 __asm__("x0") = 0x84000009;        /* PSCI SYSTEM_RESET */
    __asm__ volatile("smc #0" : "+r"(x0) : : "x1", "x2", "x3", "memory");
    kprintf("it did not\n");
}

static int crashed;

/* the monitor's input from both places, and the screen kept up to date */
static void serve(void)
{
    int checking = stock_checking();            /* the NAND is in use: nothing else may start on it */

    if (!checking)
        monitor_poll();
#ifndef QEMU
    button_poll();
    power_light();
#endif
    if (!crashed)
        network_step();                         /* a crash may have left the network half way through something */
    if (!crashed && network_files_changed())
        apps_step(1);                           /* before menu_tick(), which may choose from the list */
    menu_tick();
    if (!checking) {
        backup_step();
        restore_step();
        install_step();                         /* after backup_step(), which lists the backups for it */
        files_step();                           /* while it copies, this comes round again through app_pump() */
    }
    if (!network_receiving())
        apps_step(0);                           /* the stick only: the apps need not wait for the NAND */
    prefs_step();                               /* before stock_step(), which takes the stick away */
    static int shown_percent;
    int moved = install_running() && install_percent() != shown_percent;
    shown_percent = install_percent();
    if (network_changed())
        menu_network();
    if (moved | backup_changed() | files_changed() | (have_screen && menu_changed()))
        menu_draw();
#ifndef QEMU
    hdmi_signal();                              /* after drawing: the picture is ready when it comes back */
#endif
    if (!checking)
        stock_step();                           /* last: the screen says what it is about to do */
}

static int launch(void);
static int leaving;                             /* an app starts, chosen while stock was looked for */

void app_pump(void)
{
    if (leaving)
        return;
    usb_h6_poll();
    usb_h6_service_ports();
    usb_h6_service_hubs();
    usb_h6_queue_idle();
    serve();
    if (stock_checking() && launch()) {
        leaving = 1;
        stock_leave();                          /* back to main(), which goes back to the boot loader */
    }
}

/* an app was chosen: say what to load, leave the machine as it was found and return to the boot loader (main()
 * returns), whose script does the rest (boot/uEnv.txt) */
static int launch(void)
{
    static int next = -1;                       /* chosen, while a web page is told of it */
    int i = menu_launch();

    if (i >= 0)
        next = i;
    i = next;
    if (i < 0)
        return 0;
    if (i >= found_count || network_receiving() || backup_running() || restore_running() || install_running() ||
        files_running()) {
        next = -1;
        api_stay();
        return 0;
    }
    if (!api_may_go(found[i].name))
        return 0;
    if (menu_changed() && have_screen)
        menu_draw();
    scene_dive(found[i].name);
    launch_prepare(&found[i]);
    uint32_t unix_seconds;
    uint64_t at;
    if (ns_time(&unix_seconds))
        unix_seconds = 0;
    __asm__ volatile("isb; mrs %0, cntpct_el0" : "=r"(at));
    launch_time(unix_seconds, at);
    kprintf("app: starting %s\n", found[i].name);
    usb_h6_halt();
#ifndef QEMU
    usb_h6_power_off();
    machine_as_found();
#endif
    return 1;
}

/* from fault(), for ever after a crash: the serial port still takes commands */
void crash_idle(void)
{
    crashed = 1;
    usb_h6_poll();
    serve();
}

static uintptr_t find_screen(void)
{
#ifdef QEMU
    return 0x50000000UL;            /* just memory: the test reads it out */
#else
    if ((rd32le(DE_GATE) & 0x10001) != 0x10001)
        return 0;
    uintptr_t at = rd32le(DE_FB_ADDR);
    return at >= 0x40000000UL && at < 0x60000000UL ? at : 0;
#endif
}

#ifdef QEMU
/* QEMU's virt machine has its xHCI controller on PCI */
static uintptr_t controller(void)
{
    for (int dev = 0; dev < 32; dev++) {
        uintptr_t c = 0x3f000000UL + (dev << 15);
        if ((rd32le(c + 8) >> 8) != 0x0c0330)
            continue;
        wr32le(c + 0x10, 0x10000000);
        wr32le(c + 0x14, 0);
        wr32le(c + 4, rd32le(c + 4) | 6);
        return 0x10000000;
    }
    return 0;
}
#else
static uintptr_t controller(void)
{
    usb_h6_power_on();
    return XHCI;
}
#endif

#ifndef QEMU
#define PLL_CPUX    0x03001000UL    /* 24 MHz * (bits 15:8 + 1); bit 28: locked */
#define CPUX_AXI    0x03001500UL    /* bits 25:24: what the CPU runs from, 0 the 24 MHz crystal */

/* 1.8 GHz, as stock 1.0.5 and the bare metal app run it (the boot loader leaves 888 MHz). The CPU sits on the
 * crystal while its PLL is changed. */
#define PLL_LOCK_ON     (1u << 29)      /* without it bit 28 never comes, and it is off as found */
static uint32_t pll_found;              /* as the boot loader left it */

static void cpu_clock(uint32_t want)
{
    uint32_t axi = rd32le(CPUX_AXI);
    uint64_t hz, start, now;
    int locked;

    wr32le(CPUX_AXI, axi & ~(3u << 24));
    wr32le(PLL_CPUX, want | PLL_LOCK_ON);
    __asm__ volatile("mrs %0, CNTFRQ_EL0; mrs %1, CNTPCT_EL0" : "=r"(hz), "=r"(start));
    do
        __asm__ volatile("mrs %0, CNTPCT_EL0" : "=r"(now));
    while (now - start < hz / 1000 || (!(rd32le(PLL_CPUX) & (1u << 28)) && now - start < hz / 10));
    locked = (rd32le(PLL_CPUX) >> 28) & 1;
    if (!locked || want == pll_found)
        wr32le(PLL_CPUX, pll_found);    /* to the bit as it was; no lock: that speed again, with time to settle */
    __asm__ volatile("mrs %0, CNTPCT_EL0" : "=r"(start));
    do
        __asm__ volatile("mrs %0, CNTPCT_EL0" : "=r"(now));
    while (now - start < (locked ? hz / 1000 : hz / 10));
    wr32le(CPUX_AXI, axi);
}

static void cpu_fast(void)
{
    pll_found = rd32le(PLL_CPUX);
    cpu_clock((pll_found & ~(0xffu << 8)) | (74u << 8));
    kprintf("CPU clock: register %x, was %x\n", rd32le(PLL_CPUX), pll_found);
}

/* for handing the machine over: the CPU's speed and the lights as a start expects them */
void machine_as_found(void)
{
    cpu_clock(pll_found);
    handed_over = 1;
    wr32le(PL_DATA, (rd32le(PL_DATA) & ~(PL_FLOPPY | PL_HDD)) | PL_POWER);
}
#endif

/* the CPU's clock as it runs: its cycle counter against the 24 MHz one, over 10 ms */
static uint32_t cpu_mhz(void)
{
    uint64_t hz, start, now, c0, c1;

    __asm__ volatile("mrs %0, CNTFRQ_EL0" : "=r"(hz));
    if (exception_level() == 2)
        __asm__ volatile("msr pmccfiltr_el0, %0" :: "r"(1UL << 27));       /* count at EL2 too */
    __asm__ volatile("msr pmcntenset_el0, %0; msr pmcr_el0, %1; isb" :: "r"(1UL << 31), "r"(1UL | 1UL << 6));
    __asm__ volatile("mrs %0, CNTPCT_EL0; mrs %1, PMCCNTR_EL0" : "=r"(start), "=r"(c0));
    do
        __asm__ volatile("mrs %0, CNTPCT_EL0" : "=r"(now));
    while (now - start < hz / 100);
    __asm__ volatile("mrs %0, PMCCNTR_EL0" : "=r"(c1));
    return (uint32_t)((c1 - c0) / 10000);
}

static int since_start(void)
{
    uint64_t now, hz;

    __asm__ volatile("mrs %0, CNTPCT_EL0; mrs %1, CNTFRQ_EL0" : "=r"(now), "=r"(hz));
    return (int)(now * 1000 / hz);
}

int main(void)
{
    crash_init();

#ifndef QEMU
    /* starting: the hard drive light off, the floppy light flashing, whatever the boot loader left */
    uint32_t note = rd32le(0x0700011cUL);
    int exited = note == 0x54484541 || note == 0x5448454d;
    wr32le(PL_DATA, (rd32le(PL_DATA) & ~(PL_HDD | PL_POWER | PL_FLOPPY)) | (exited ? PL_POWER : PL_FLOPPY));
    blink(exited ? 0 : 2);
    /* the button's pin an input, the three lights' outputs */
    wr32le(PL_CONFIG, (rd32le(PL_CONFIG) & ~((0xffu << 12) | (0xffu << 24))) | (1u << 16) | (1u << 24) | (1u << 28));
#endif
    uintptr_t screen = find_screen();
    mmu_on(DMA, screen, screen ? SCREEN_SIZE : 0);
    kprintf("trapdoor at EL%d, picture at %x\n", exception_level(), (uint32_t)screen);
#ifndef QEMU
    cpu_fast();
#endif
    kprintf("CPU at %d MHz\n", (int)cpu_mhz());

    if (screen) {
        screen_init(screen, BACK_BUFFER);
        have_screen = 1;
    }

    menu_status("looking for keyboard and mouse");
    if (have_screen)
        menu_draw();

    uintptr_t xhci = controller();
    int found = xhci ? usb_h6_init(xhci, DMA, 0x100000) : 0;
#ifndef QEMU
    /* the leftmost socket and the floppy drive's have an EHCI controller each, with an OHCI one for slower devices */
    if (xhci) {
        usb_h6_power_on_ehci();
        usb_h6_ehci(0x05101000);
        usb_h6_ohci(0x05101400);
        usb_h6_ehci(0x05311000);
        usb_h6_ohci(0x05311400);
    }
#endif
    kprintf("USB: %d input devices\n", found);

    network_init(stick_write);
    menu_status("");
#ifndef QEMU
    power_check();
#else
    menu_power_back();
#endif

    kprintf("type help for the commands\n");
    kprintf("standby: waiting for power button, %d ms after the processor started\n> ", since_start());
    if (stock_available())                      /* the button and the menu work meanwhile */
        menu_stock_found();
    if (leaving)
        return 0;
    kprintf("THE A1200 looked for, %d ms after the processor started\n> ", since_start());
    for (;;) {
        usb_h6_poll();
        usb_h6_service_ports();
        usb_h6_service_hubs();
        usb_h6_queue_idle();
        serve();
        if (launch())
            return 0;
    }
}
