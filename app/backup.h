/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef BACKUP_H
#define BACKUP_H

/* Back the whole NAND up to the stick, a step at a time so that the keyboard stays alive. */
void backup_start(void);
void backup_step(void);             /* call often; returns at once when nothing is going on */
void backup_stop(void);
int backup_running(void);
/* what is happening, or how it ended; "" before the first backup */
const char *backup_status(void);
/* 1 once after the status changed */
int backup_changed(void);
#endif
