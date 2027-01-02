/* SPDX-License-Identifier: GPL-2.0-only
 *
 * Starting stock with no stick in: a small program the boot loader carries (command thea_stockboot). It waits for the
 * power button, as stock would, then starts stock from its own boot package on the NAND with trapdoor's code
 * (app/stock.c). Nothing here writes to the NAND. */
#include <string.h>
#include "console.h"
#include "mmu.h"
#include "stock.h"
#include "support.h"

#define PL_CONFIG   0x07022000UL
#define PL_DATA     0x07022010UL
#define PL_BUTTON   (1u << 3)       /* low while pressed */
#define PL_POWER    (1u << 4)
#define PL_HDD      (1u << 6)
#define PL_FLOPPY   (1u << 7)

uint64_t fault_regs[32];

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
void *memset(void *d, int c, size_t n)
{
    volatile uint8_t *a = d;
    while (n--)
        *a++ = (uint8_t)c;
    return d;
}
size_t strlen(const char *s)
{
    size_t n = 0;
    while (s[n])
        n++;
    return n;
}
int strcmp(const char *a, const char *b)
{
    while (*a && *a == *b)
        a++, b++;
    return (uint8_t)*a - (uint8_t)*b;
}

void fault(void)
{
    kprintf("stockboot: fault\n");
    for (;;)
        __asm__ volatile("wfe");
}

/* what app/stock.c asks of the rest of trapdoor, and there is none of it here */
void menu_answer(const char *text) { kprintf("stockboot: %s\n", text); }
void scene_dive(const char *name) { (void)name; }
void app_pump(void) {}
int api_may_go(const char *name) { (void)name; return 1; }       /* no web page to tell here */
void api_stay(void) {}
void machine_as_found(void)
{
#ifndef QEMU
    wr32le(PL_DATA, (rd32le(PL_DATA) & ~(PL_FLOPPY | PL_HDD)) | PL_POWER);
#endif
}
void usb_h6_power_off(void)
{
#ifndef QEMU
    static const unsigned reg[] = { 0xa8c, 0xa70, 0xa74, 0xa7c };    /* as common/usb_h6.c */
    for (int i = 0; i < 4; i++)
        wr32le(0x03001000UL + reg[i], 0);
#endif
}

#ifndef QEMU
/* standby: the floppy light on until the power button is pressed */
static void wait_for_button(void)
{
    uint64_t hz, since, now;
    int was;

    wr32le(0x0700010cUL, 0);       /* the flashing core leaves the light alone */
    wr32le(PL_DATA, (rd32le(PL_DATA) & ~(PL_HDD | PL_POWER)) | PL_FLOPPY);
    wr32le(PL_CONFIG, (rd32le(PL_CONFIG) & ~((0xffu << 12) | (0xffu << 24))) | (1u << 16) | (1u << 24) | (1u << 28));
    kprintf("stockboot: waiting for power button\n");
    __asm__ volatile("mrs %0, CNTFRQ_EL0; mrs %1, CNTPCT_EL0" : "=r"(hz), "=r"(since));
    was = !(rd32le(PL_DATA) & PL_BUTTON);           /* held since before: not a press */
    for (;;) {
        int down = !(rd32le(PL_DATA) & PL_BUTTON);
        __asm__ volatile("mrs %0, CNTPCT_EL0" : "=r"(now));
        if (down == was)
            since = now;
        else if (now - since >= hz / 50) {          /* 20 ms: not a bounce */
            was = down;
            since = now;
            if (down)
                return;
        }
    }
}
#endif

int main(void)
{
    mmu_on(0x46000000UL, 0, 0);
    kprintf("stockboot: no stick to run\n");
#ifndef QEMU
    wait_for_button();
#endif
    stock_request();
    stock_step();                   /* does not come back if stock starts */
    kprintf("stockboot: stock was not started\n");
    for (;;)
        __asm__ volatile("wfe");
}
