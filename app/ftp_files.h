/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef FTP_FILES_H
#define FTP_FILES_H
#include <stdint.h>
#include "access_h6.h"
#include "write_h6.h"

/* The stick's trapdoor/ folder over FTP: see ftp_files.c. raw: the stick, read and written; it is kept */
void ftp_files_start(write_raw_t raw, const h6_password_t *password);
void ftp_files_stop(void);
/* call often, but not while something else here works on the stick or the NAND */
void ftp_files_poll(uint32_t now_ms);

/* a file is being received: its name, the bytes so far, and stopping it (what was there before stays) */
int ftp_files_receiving(void);
const char *ftp_files_name(void);
uint32_t ftp_files_size(void);
void ftp_files_cancel(void);
int ftp_files_stick_gone(void);         /* the stick it goes to has been pulled out, or changed for another */
/* goes up each time the stick has been changed */
uint32_t ftp_files_changes(void);

/* for network.c to define: is something else here at work on the stick or the NAND? */
int ftp_files_busy(void);
#endif
