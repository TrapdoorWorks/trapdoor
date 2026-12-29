/* SPDX-License-Identifier: GPL-2.0-only
 *
 * Crashes. A crash is reported on the serial port (registers and the way there; tools/where.sh turns the
 * addresses into source lines) and on the screen, and the monitor goes on answering.
 */
#include "console.h"
#include "menu.h"
#include "monitor.h"
#include "support.h"
#include "system.h"

extern char vectors[];

uint64_t fault_regs[32];                /* filled by start.S */

static volatile int probing, probe_failed;

int exception_level(void)
{
    uint64_t el;
    __asm__ volatile("mrs %0, CurrentEL" : "=r"(el));
    return (int)(el >> 2) & 3;
}

void crash_init(void)
{
    if (exception_level() == 2)
        __asm__ volatile("msr vbar_el2, %0; isb" :: "r"(vectors));
    else
        __asm__ volatile("msr vbar_el1, %0; isb" :: "r"(vectors));
}

int probe_read(uintptr_t address, uint32_t *word)
{
    probe_failed = 0;
    probing = 1;
    __asm__ volatile("dsb sy");
    uint32_t v = *(volatile uint32_t *)address;
    __asm__ volatile("dsb sy");
    probing = 0;
    *word = v;
    return probe_failed ? -1 : 0;
}

int probe_write(uintptr_t address, uint32_t word)
{
    probe_failed = 0;
    probing = 1;
    __asm__ volatile("dsb sy");
    *(volatile uint32_t *)address = word;
    __asm__ volatile("dsb sy");
    probing = 0;
    return probe_failed ? -1 : 0;
}

static void backtrace(void)
{
    uintptr_t fp = fault_regs[29];

    kprintf("trail: %lx", fault_regs[30]);
    for (int i = 0; i < 16 && fp >= 0x45000000UL && fp < 0x46000000UL && !(fp & 15); i++) {
        kprintf(" %lx", ((uint64_t *)fp)[1]);
        fp = ((uint64_t *)fp)[0];
    }
    kprintf("\n");
}

void fault(void)
{
    static int depth;
    uint64_t esr, elr, far;

    if (exception_level() == 2)
        __asm__ volatile("mrs %0, esr_el2; mrs %1, elr_el2; mrs %2, far_el2" : "=r"(esr), "=r"(elr), "=r"(far));
    else
        __asm__ volatile("mrs %0, esr_el1; mrs %1, elr_el1; mrs %2, far_el1" : "=r"(esr), "=r"(elr), "=r"(far));

    if (probing) {                      /* the monitor asked for something that is not there: carry on after it */
        probing = 0;
        probe_failed = 1;
        kprintf("fault: esr %lx, address %lx\n", esr, far);
        elr += 4;
        if (exception_level() == 2)
            __asm__ volatile("msr elr_el2, %0" :: "r"(elr));
        else
            __asm__ volatile("msr elr_el1, %0" :: "r"(elr));
        return;
    }

    if (depth++ > 1)                    /* reporting it crashed too */
        for (;;)
            __asm__ volatile("wfe");

    kprintf("\n*** crash: esr %lx\n", esr);
    for (int i = 0; i < 31; i++)
        kprintf("x%2d %16lx%s", i, fault_regs[i], i % 3 == 2 ? "\n" : "  ");
    kprintf("sp  %16lx  far %lx\n", fault_regs[31], far);
    kprintf("at  %lx\n", elr);
    backtrace();
    if (depth == 1) {
        static char what[96];
        const char *hex = "0123456789abcdef";
        char *t = what;
        for (const char *p = "Crashed at "; *p; p++)
            *t++ = *p;
        for (int i = 28; i >= 0; i -= 4)
            *t++ = hex[elr >> i & 15];
        for (const char *p = ". Unplug the power to restart."; *p; p++)
            *t++ = *p;
        menu_crashed(what);
        kprintf("> ");
        for (;;)
            crash_idle();
    }
    for (;;)                            /* crashed again: only the serial port is left */
        monitor_poll();
}
