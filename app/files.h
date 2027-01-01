/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef FILES_H
#define FILES_H

#include "check_h6.h"

/* The long jobs on the stick, one at a time: "Export" (extract.c, from the NAND to the stick) and "Check stick"
 * (common/stick/check_h6.c). Starting one only notes it: files_step() does the work */
void files_start(void);
void files_check(int repair);
/* what a check found that is to be shown, or 0: until files_found_done() */
const h6_check_t *files_found(void);
void files_found_done(void);
enum { FILES_NOTHING, FILES_EXPORT, FILES_CHECK, FILES_REPAIR };
int files_doing(void);
void files_step(void);              /* call often; while it works it calls app_pump() */
void files_stop(void);
int files_running(void);
int files_percent(void);            /* of what is being done now, -1: not known */
const char *files_status(void);     /* what is happening, or how it ended; "" before */
void files_forget(void);
int files_changed(void);

void app_pump(void);                /* main.c: the keyboard, the screen and the lights, once */
#endif
