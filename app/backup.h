/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef BACKUP_H
#define BACKUP_H

/* Back the whole NAND up to the stick, a step at a time so that the keyboard stays alive. */
void backup_start(void);
void backup_step(void);             /* call often; returns at once when nothing is going on */
void backup_stop(void);

/* Comparing a backup on the stick with the NAND, the first half of a restore: nothing is written anywhere. */
#define BACKUPS_MOST    5
void backup_list(void);                 /* look on the stick; the list is there once backup_changed() says so */
int backup_count(void);
const char *backup_label(int i);        /* short, for the menu */
void backup_compare(int i);             /* the file against the NAND and, in the same pass, against its .sha256 */
int backup_running(void);
int backup_comparing(void);           /* what runs is a comparison, not a backup */
/* what is happening, or how it ended; "" before the first backup */
const char *backup_status(void);
void backup_forget(void);       /* the last message has been seen: nothing more to show */
/* 1 once after the status changed */
int backup_changed(void);
#endif
