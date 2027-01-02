/* SPDX-License-Identifier: GPL-2.0-only
 * Start stock from the menu. Its boot pieces are read from the NAND (stock_items.c), put where stub.S expects them, and
 * BL31 is asked to enter the stub at EL3, which does the rest of what stock boot0 would have done
 * (docs/booting-stock.md). Nothing here writes to the NAND; stock, once running, writes to it as it always does.
 */
#include <string.h>
#include "support.h"
#include "starting.h"
#include "console.h"
#include "menu.h"
#include "nand.h"
#include "scene.h"
#include "stock.h"
#include "stock_items.h"
#include "thea_nand.h"
#include "usb_h6.h"
#include "files.h"

#define PACKAGE     0x4e000000UL    /* what is read: ordinary memory nobody else uses */
#define BOOT0       0x4e200000UL
#define SMC_PROBE   0xc2005400u     /* boot/tf-a/new/plat/allwinner/common/thea_stock.c */
#define SMC_STOCK   0xc2005401u
#define SMC_HERE    0x54484541u
#define CCU         0x03001000UL
#define RTC         0x07000100UL    /* its general registers, which last over a restart */
#define MIXER       0x01100000UL    /* boot/u-boot/new/drivers/video/thea_h6_video.c */
#define DE_GATE     0x0300160cUL    /* the display engine's clock and reset */

extern const uint8_t stock_stub[], stock_stub_end[];
void machine_as_found(void);        /* main.c */

static int start_wanted, checking, leaving;

void stock_request(void)
{
    start_wanted = 1;
}

void stock_leave(void)
{
    leaving = 1;
}

int stock_checking(void)
{
    return checking;
}

/* while the menu waits on the check: the keyboard, the button and the screen, between pages. Not 0: no more reading */
static int breathe(void)
{
    static uint64_t last;
    uint64_t now, hz;

    if (!checking)
        return 0;
    __asm__ volatile("mrs %0, CNTPCT_EL0; mrs %1, CNTFRQ_EL0" : "=r"(now), "=r"(hz));
    if (now - last >= hz / 100) {
        last = now;
        app_pump();
    }
    return leaving;
}

static int read_page(uint32_t row, uint8_t *data)
{
    static uint8_t raw[NAND_PAGE] __attribute__((aligned(8))), plain[NAND_PAGE] __attribute__((aligned(8)));

    if (breathe() || nand_read(row, raw))
        return -1;
    /* boot0's pages carry no parity: the decode "fails" and leaves them descrambled, and boot0's own sum judges them */
    int n = thea_page_decode176(raw, row % NAND_PPB, plain);
    memcpy(data, plain, 2048);
    return n == THEA_PAGE_BAD_ECC && row >= 8 * NAND_PPB ? -1 : 0;
}

static int read_raw(void *ctx, uint32_t row, uint8_t *raw)
{
    (void)ctx;
    return breathe() ? -1 : nand_read(row, raw);
}

static void fail(const char *why)
{
    kprintf("stock: not started: %s\n", why);
    menu_answer(why);
    api_stay();
}

#ifndef QEMU
static uint64_t smc(uint32_t what)
{
    register uint64_t x0 __asm__("x0") = what;
    __asm__ volatile("smc #0" : "+r"(x0) :: "x1", "x2", "x3", "x4", "x5", "x6", "x7", "x8", "x9", "x10", "x11",
                     "x12", "x13", "x14", "x15", "x16", "x17", "memory");
    return x0;
}

/* to DRAM, and out of the cache: what comes next runs with caches off */
static void put_at(uintptr_t to, const void *from, size_t n)
{
    if (from)
        memcpy((void *)to, from, n);
    else
        memset((void *)to, 0, n);
    for (uintptr_t a = to & ~63UL; a < to + n; a += 64)
        __asm__ volatile("dc civac, %0" :: "r"(a) : "memory");
    __asm__ volatile("dsb sy");
}

/* USB and the NAND controller back to how a cold start has them. The display goes on sending, so that the monitor does
 * not go to sleep before stock has set it up again: it shows its black background, and its picture layer is switched
 * off so that nothing is read from memory, which is about to be stock's. */
static void quiet(void)
{
    static const uint16_t nand[] = { 0x82c, 0x810, 0x814 };     /* its bus gate and reset, and its two clocks */

    usb_h6_power_off();
    if ((rd32le(DE_GATE) & 0x10001) == 0x10001) {      /* not set up: touching it would hang */
        wr32le(MIXER + 0x800, 1);               /* blender: the background only */
        wr32le(MIXER + 0x1800, 0);              /* the picture layer off */
        wr32le(MIXER + 0x08, 1);                /* take the settings */
    }
    for (unsigned i = 0; i < sizeof nand / sizeof nand[0]; i++)
        wr32le(CCU + nand[i], 0);
}

static void __attribute__((noreturn)) hand_over(const struct stock_items *s)
{
    quiet();
    kprintf("stock: devices quiet\n");
    machine_as_found();
    kprintf("stock: CPU clock back\n");
    /* from here on no picture is drawn: the back buffer lies where the stub and a part of the firmware go */
    put_at(0x50000000UL, s->uboot, STOCK_UBOOT_SIZE);
    put_at(0x50100000UL, s->monitor, STOCK_MONITOR_SIZE);
    put_at(0x50200000UL, s->scp, STOCK_SCP_SRAM);
    put_at(0x48100000UL, 0, STOCK_SCP_DRAM);
    put_at(0x48100000UL, s->scp + STOCK_SCP_SRAM, s->scp_size - STOCK_SCP_SRAM);
    put_at(0x4a200000UL, s->dtb, s->dtb_size);
    put_at(0x4a300000UL, s->soc_cfg, s->soc_cfg_size);
    put_at(0x4a000000UL, s->uboot, STOCK_UBOOT_SIZE);
    static const uint8_t monitor_there[4] = { 0, 1, 0, 0 };     /* byte 0x4e9: a monitor is there */
    put_at(0x4a0004e8UL, monitor_there, 4);
    put_at(0x48000000UL, stock_stub, (size_t)(stock_stub_end - stock_stub));

    wr32le(RTC + 0x08, 0x0000000f);             /* U-Boot: no waiting for the power button */
    wr32le(RTC + 0x14, 0x4b4f5453);             /* the stub: stock's way */
    __asm__ volatile("dsb sy; ic iallu; dsb sy; isb");
    kprintf("stock: pieces in place, asking the boot loader\n");
    smc(SMC_STOCK);
    kprintf("stock: the boot loader did not let go\n");
    for (;;)
        __asm__ volatile("wfe");
}
#endif

/* read what starting stock takes, and check it: NULL, or why it cannot be started */
static const char *look(struct stock_items *s)
{
    uint8_t id[8];
    const char *why = nand_open(id);

    if (why)
        return why;
    thea_nand_init();
    why = stock_system_check(read_raw);         /* before anything else: is there a system to start? */
    if (why)
        return why;
    return stock_items_read(read_page, (uint8_t *)PACKAGE, (uint8_t *)BOOT0, s);
}

int stock_available(void)
{
    struct stock_items s;

    checking = 1;
    const char *why = look(&s);
    checking = 0;
    if (leaving)
        return 0;
#ifdef QEMU
    if (*(volatile uint32_t *)0x51ff000cUL) {   /* test/early.sh: found, whatever is there */
        memset(&s, 0, sizeof s);
        why = 0;
    }
#endif
    if (why)
        kprintf("stock: not offered: %s\n", why);
    else
        kprintf("stock: boot package copy %d and boot0 copy %d are whole\n", s.package_copy, s.boot0_copy);
    return !why;
}

void stock_step(void)
{
    struct stock_items s;

    if (!start_wanted || !api_may_go("THE A1200"))
        return;
    start_wanted = 0;
    const char *why = look(&s);                 /* again: what is on the stick or the chip may have changed */
    if (why) {
        fail(why);
        return;
    }
#ifdef QEMU
    fail("THE A1200 cannot be started here");
#else
    if (smc(SMC_PROBE) != SMC_HERE) {
        fail("this boot loader is too old to start THE A1200");
        return;
    }
    kprintf("stock: handing the machine over\n");
    scene_dive("THE A1200");
    hand_over(&s);
#endif
}
