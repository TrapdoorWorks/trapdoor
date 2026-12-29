/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef MMU_H
#define MMU_H
#include <stdint.h>
/* caches on, everything mapped where it is. Blocks of 2 MB that a device and the processor share are not cached */
void mmu_on(uintptr_t dma, uintptr_t screen, uintptr_t screen_size);
#endif
