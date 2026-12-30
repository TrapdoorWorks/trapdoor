/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef FILES_H
#define FILES_H

/* "Export": extract.c, from the NAND to the stick. */
void files_start(void);             /* only notes it: files_step() does the work */
void files_step(void);              /* call often; while it works it calls app_pump() */
void files_stop(void);
int files_running(void);
int files_percent(void);            /* of what is being done now, -1: not known */
const char *files_status(void);     /* what is happening, or how it ended; "" before */
void files_forget(void);
int files_changed(void);

void app_pump(void);                /* main.c: the keyboard, the screen and the lights, once */
#endif
