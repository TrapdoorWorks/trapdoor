/* SPDX-License-Identifier: GPL-2.0-only
 * What the code taken from BareMetal1200 expects of Emu68's support.h. */
#ifndef SUPPORT_H
#define SUPPORT_H
#include <stdint.h>

static inline uint32_t rd32le(uintptr_t a) { uint32_t v = *(volatile uint32_t *)a; __asm__ volatile("dsb ld"); return v; }
static inline void wr32le(uintptr_t a, uint32_t v) { __asm__ volatile("dsb st"); *(volatile uint32_t *)a = v; }


void kprintf(const char *format, ...);
/* main.c: restart the machine, which comes back to the menu. Nothing may be writing the stick */
void machine_restart(void);
#endif
