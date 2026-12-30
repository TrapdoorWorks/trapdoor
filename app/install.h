/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef INSTALL_H
#define INSTALL_H

/*
 * Put our boot loader in the first copy of the boot package, or with remove stock's back (docs/install.md). As with
 * Restore: first only check and work out what would change, then install_confirm() writes it.
 */
void install_request(int remove);
void install_confirm(void);
void install_step(void);
/* blocks 8 to 17 hold a loader of ours: 1, or 0 (also when they cannot be told). Call nand_open() first */
int install_holds_ours(void);
void install_stop(void);        /* the checking only: writing is not to be broken off */
void install_forget(void);      /* what was planned is not to be written */
int install_running(void);      /* 0, 1 reading only, 2 writing */
int install_removing(void);     /* what was last asked for */
int install_planned(void);      /* blocks to write after a finished check; -1 without one */
int install_percent(void);
#endif
