/* SPDX-License-Identifier: GPL-2.0-only
 *
 * trapdoor's program: started by U-Boot with "go", with no operating system under it. Finds the picture the boot loader
 * set up, turns the caches on, starts USB and runs the menu.
 */
#include <stddef.h>
#include "console.h"
#include "menu.h"
#include "mmu.h"
#include "monitor.h"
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
#define PL_FLOPPY   (1u << 7)       /* yellow: lit while the menu is off, as a standby light */
#define DE_GATE     0x0300160cUL
#define DE_FB_ADDR  0x01101810UL    /* the address the display engine is showing */
#define SCREEN_SIZE (SCREEN_W * SCREEN_H * 4)

/* gcc may call these for structure copies and clearing */
void *memcpy(void *d, const void *s, size_t n)
{
    volatile uint8_t *a = d;
    const uint8_t *b = s;
    while (n--)
        *a++ = *b++;
    return d;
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

/* the lights follow the menu, which the console's "power" command and a crash switch too: power when on, floppy
 * when off */
static void power_light(void)
{
    uint32_t v = rd32le(PL_DATA), want = (v & ~(PL_POWER | PL_FLOPPY)) | (menu_on() ? PL_POWER : PL_FLOPPY);
    if (v != want)
        wr32le(PL_DATA, want);
}
#endif

/* the monitor's input from both places, and the screen kept up to date */
static void serve(void)
{
    int c;

    monitor_poll();
#ifndef QEMU
    button_poll();
    power_light();
#endif
    while ((c = menu_typed()) >= 0)
        monitor_char(c);
    if (have_screen && menu_changed())
        menu_draw();
}

/* from fault(), for ever after a crash: the keyboard still types into the console */
void crash_idle(void)
{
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

int main(void)
{
    crash_init();

#ifndef QEMU
    /* standby: the floppy light on, hard drive and power off, whatever the boot loader left */
    wr32le(PL_DATA, (rd32le(PL_DATA) & ~(PL_HDD | PL_POWER)) | PL_FLOPPY);
    /* the button's pin an input, the three lights' outputs */
    wr32le(PL_CONFIG, (rd32le(PL_CONFIG) & ~((0xffu << 12) | (0xffu << 24))) | (1u << 16) | (1u << 24) | (1u << 28));
#endif
    uintptr_t screen = find_screen();
    mmu_on(DMA, screen, screen ? SCREEN_SIZE : 0);
    kprintf("trapdoor at EL%d, picture at %x\n", exception_level(), (uint32_t)screen);

    if (screen) {
        screen_init(screen, BACK_BUFFER);
        have_screen = 1;
    }

    menu_status("Looking for the keyboard and mouse...");
    if (have_screen)
        menu_draw();

    uintptr_t xhci = controller();
    int found = xhci ? usb_h6_init(xhci, DMA, 0x100000) : 0;
    kprintf("USB: %d input devices\n", found);

    static char line[] = "USB input devices found: 0";
    line[sizeof line - 2] = (char)('0' + (found > 9 ? 9 : found));
    menu_status(line);

    kprintf("type help for the commands\n> ");
    for (;;) {
        usb_h6_poll();
        usb_h6_service_ports();
        usb_h6_service_hubs();
        usb_h6_queue_idle();
        serve();
    }
}
