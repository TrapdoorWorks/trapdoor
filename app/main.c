/* SPDX-License-Identifier: GPL-2.0-only
 *
 * trapdoor's program: started by U-Boot with "go", with no operating system under it. Finds the picture the boot loader
 * set up, turns the caches on, starts USB and runs the menu.
 */
#include <stdarg.h>
#include <stddef.h>
#include "menu.h"
#include "mmu.h"
#include "screen.h"
#include "support.h"
#include "usb_h6.h"

#define XHCI        0x05200000UL
#define DMA         0x46000000UL    /* 1 MB for the USB controller, not cached */
#define BACK_BUFFER 0x48000000UL    /* where the picture is drawn before it is shown */
#define PL_DATA     0x07022010UL    /* lights: PL6 hard drive, PL7 floppy */
#define DE_GATE     0x0300160cUL
#define DE_FB_ADDR  0x01101810UL    /* the address the display engine is showing */
#define SCREEN_SIZE (SCREEN_W * SCREEN_H * 4)

extern char vectors[];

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

/* ---------------------------------------------------------------- what the drivers say */

static void serial(char c)
{
#ifdef QEMU
    *(volatile uint8_t *)0x09000000 = (uint8_t)c;
#else
    for (int i = 0; i < 100000 && !(rd32le(0x05000014) & 0x20); i++)
        ;
    wr32le(0x05000000, (uint8_t)c);
#endif
}

/* %s, %d, %x, with a width: the last line is kept for the screen */
static char said[96];

static void format(const char *f, va_list a)
{
    static int n;
    for (; *f; f++) {
        char s[24];
        const char *t = s;
        int width = 0, len = 0;
        if (*f != '%') {
            serial(*f);
            if (*f == '\n')
                n = 0;
            else if (n < (int)sizeof said - 1) {
                said[n++] = *f;
                said[n] = 0;
            }
            continue;
        }
        while (*++f >= '0' && *f <= '9')
            width = width * 10 + *f - '0';
        if (*f == 's') {
            t = va_arg(a, const char *);
        } else {
            uint32_t v = va_arg(a, uint32_t), base = *f == 'd' ? 10 : 16;
            char r[12];
            int minus = *f == 'd' && (int32_t)v < 0, m = 0;
            if (minus)
                v = -v;
            do { r[m++] = "0123456789abcdef"[v % base]; v /= base; } while (v);
            while (m < width && m < 11) r[m++] = '0';
            if (minus) r[m++] = '-';
            while (m) s[len++] = r[--m];
            s[len] = 0;
        }
        for (; *t; t++) {
            serial(*t);
            if (n < (int)sizeof said - 1) {
                said[n++] = *t;
                said[n] = 0;
            }
        }
    }
}

void kprintf(const char *f, ...)
{
    va_list a;
    va_start(a, f);
    format(f, a);
    va_end(a);
}

/* ---------------------------------------------------------------- input from the USB driver */

void usb_h6_mouse(int buttons, int dx, int dy) { menu_mouse(buttons, dx, dy); }
void usb_h6_keyboard(const uint8_t report[8]) { menu_key(report); }
void usb_h6_pad(int pad, uint16_t state) { menu_pad(pad, state); }

/* ---------------------------------------------------------------- */

static int have_screen;

void fault(uint64_t esr, uint64_t elr, uint64_t far)
{
    static int again;
    kprintf("\nfault: esr %x at %x, address %x\n", (uint32_t)esr, (uint32_t)elr, (uint32_t)far);
    if (have_screen && !again++) {
        screen_fill(0, 0, SCREEN_W, 40, 0x00aa2222);
        screen_text(20, 10, said, 1, 0x00ffffff);
        screen_show(-1, -1);
    }
    for (;;)
        __asm__ volatile("wfe");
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
    uint64_t el;
    __asm__ volatile("mrs %0, CurrentEL" : "=r"(el));
    if ((el >> 2) == 2)
        __asm__ volatile("msr vbar_el2, %0; isb" :: "r"(vectors));
    else
        __asm__ volatile("msr vbar_el1, %0; isb" :: "r"(vectors));

#ifndef QEMU
    /* the boot loader leaves both drive lights on. Hard drive off: we are running */
    wr32le(PL_DATA, rd32le(PL_DATA) & ~(1u << 6));
#endif
    uintptr_t screen = find_screen();
    mmu_on(DMA, screen, screen ? SCREEN_SIZE : 0);
    kprintf("trapdoor at EL%d, picture at %x\n", (int)(el >> 2), (uint32_t)screen);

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

    for (;;) {
        usb_h6_poll();
        usb_h6_service_ports();
        usb_h6_service_hubs();
        usb_h6_queue_idle();
        if (have_screen && menu_changed())
            menu_draw();
    }
}
