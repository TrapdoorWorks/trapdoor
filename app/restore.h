/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef RESTORE_H
#define RESTORE_H

/* Put backup i back, or with write 0 only say what that would change. Only in builds with NAND_WRITE. */
void restore_request(int i, int write);
void restore_step(void);
#endif
