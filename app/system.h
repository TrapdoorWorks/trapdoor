/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef SYSTEM_H
#define SYSTEM_H
#include <stdint.h>

int exception_level(void);
void crash_init(void);
/* read a word that may not be there: 0 and the word, or -1 if reading it faulted */
int probe_read(uintptr_t address, uint32_t *word);
int probe_write(uintptr_t address, uint32_t word);
/* provided by main.c: what goes on after a crash */
void crash_idle(void);
#endif
