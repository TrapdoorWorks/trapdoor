/* SPDX-License-Identifier: GPL-2.0-only
 *
 * Without the MMU every access is to "device" memory: no caches, and drawing or copying is many times slower. So the
 * low 4 GB are mapped one to one in 2 MB blocks. Below 0x40000000 are the chip's registers; DRAM starts there.
 * Works at EL2, which is where U-Boot leaves us, and at EL1.
 */
#include "mmu.h"

#define DEVICE      0           /* numbers in MAIR */
#define NORMAL      1
#define UNCACHED    2
#define MAIR        (0x00UL | 0xffUL << 8 | 0x44UL << 16)

#define BLOCK       1UL
#define TABLE       3UL
#define ACCESSED    (1UL << 10)
#define INNER       (3UL << 8)
#define NEVER_RUN   (1UL << 54)

static uint64_t level1[512] __attribute__((aligned(4096)));
static uint64_t level2[4][512] __attribute__((aligned(4096)));

static int touches(uintptr_t block, uintptr_t at, uintptr_t size)
{
    return size && block < at + size && block + 0x200000 > at;
}

void mmu_on(uintptr_t dma, uintptr_t screen, uintptr_t screen_size)
{
    for (int g = 0; g < 4; g++) {
        level1[g] = (uintptr_t)level2[g] | TABLE;
        for (int i = 0; i < 512; i++) {
            uintptr_t at = (uintptr_t)g << 30 | (uintptr_t)i << 21;
            int kind = at < 0x40000000UL ? DEVICE : NORMAL;
            if (kind == NORMAL && (touches(at, dma, 0x100000) || touches(at, screen, screen_size)))
                kind = UNCACHED;
            level2[g][i] = at | BLOCK | ACCESSED | INNER | (uint64_t)kind << 2 | (kind == DEVICE ? NEVER_RUN : 0);
        }
    }

    uint64_t el, sctlr;
    __asm__ volatile("mrs %0, CurrentEL" : "=r"(el));
    /* 4 GB of addresses, 4 KB granule, tables read through the caches */
    uint64_t tcr = 32UL | 1UL << 8 | 1UL << 10 | 3UL << 12;
    if ((el >> 2) == 2) {
        tcr |= 1UL << 23 | 1UL << 31;           /* bits that must be one at EL2 */
        __asm__ volatile("dsb sy; msr mair_el2, %0; msr tcr_el2, %1; msr ttbr0_el2, %2; isb; "
                         "tlbi alle2; dsb sy; ic iallu; dsb sy; isb" :: "r"(MAIR), "r"(tcr), "r"(level1));
        __asm__ volatile("mrs %0, sctlr_el2" : "=r"(sctlr));
    } else {
        tcr |= 1UL << 23;                       /* no second table */
        __asm__ volatile("dsb sy; msr mair_el1, %0; msr tcr_el1, %1; msr ttbr0_el1, %2; isb; "
                         "tlbi vmalle1; dsb sy; ic iallu; dsb sy; isb" :: "r"(MAIR), "r"(tcr), "r"(level1));
        __asm__ volatile("mrs %0, sctlr_el1" : "=r"(sctlr));
    }
    sctlr |= 1UL | 1UL << 2 | 1UL << 12;        /* MMU, data cache, instruction cache */
    sctlr &= ~(1UL << 1 | 1UL << 19 | 1UL << 25); /* no alignment faults, writable can run, little-endian */
    if ((el >> 2) == 2)
        __asm__ volatile("msr sctlr_el2, %0; isb" :: "r"(sctlr));
    else
        __asm__ volatile("msr sctlr_el1, %0; isb" :: "r"(sctlr));
}
