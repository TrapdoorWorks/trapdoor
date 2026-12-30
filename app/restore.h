/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef RESTORE_H
#define RESTORE_H

/*
 * Put backup i back, or with write 0 only work out what that would change, which restore_confirm() then writes. Without
 * NAND_WRITE in the build none of this does anything.
 */
void restore_request(int i, int write);
void restore_confirm(void);
void restore_step(void);
void restore_stop(void);        /* a preview only: writing is not to be broken off */
int restore_running(void);      /* 0, 1 reading only, 2 writing */
int restore_planned(void);      /* blocks a finished preview found to write; -1 without one */
void restore_forget(void);      /* that preview is not to be written */
int restore_percent(void);      /* how far what runs has got */
#include <stdint.h>
/* erase a block, program a raw block's pages and read them back, for install.c too: 0, or -1 */
int restore_write_block(uint32_t b, const uint8_t *raw);
#endif
