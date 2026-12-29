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
#define PL_DATA     0x07022010UL    /* lights: PL6 hard drive, PL7 floppy */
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

/* the monitor's input from both places, and the screen kept up to date */
static void serve(void)
{
    int c;

    monitor_poll();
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
    /* the boot loader leaves both drive lights on. Hard drive off: we are running */
    wr32le(PL_DATA, rd32le(PL_DATA) & ~(1u << 6));
#endif
    uintptr_t screen = find_screen();
    mmu_on(DMA, screen, screen ? SCREEN_SIZE : 0);
    kprintf("trapdoor at EL%d, picture at %x\n", exception_level(), (uint32_t)screen);

    if (screen) {
        screen_init(screen, BACK_BUFFER);
        have_screen = 1;
#ifndef QEMU
        wr32le(PL_DATA, rd32le(PL_DATA) & ~(1u << 7));  /* floppy off too: the picture was found */
#endif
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
