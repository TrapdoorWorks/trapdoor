/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef NETWORK_H
#define NETWORK_H
#include <stdint.h>
#include "write_h6.h"

/*
 * The network on a USB Ethernet adapter, and FTP to the stick (docs/network.md). The settings are in NETWORK_FILE on
 * the stick; the password is kept there as a salted hash only. Nothing here can write the NAND.
 */
#define NETWORK_FILE    "trapdoor/config/network.txt"
#define NETWORK_TEXT    1024            /* bytes of it that are read */

void network_init(write_raw_t raw);
void network_step(void);                /* call often */
/* the stick has been read: what NETWORK_FILE holds, n 0 without one. stick 0: there is no stick */
void network_stick(const char *text, uint32_t n, int stick);

/* for the Network page */
const char *network_address(void);      /* "192.168.1.40", or why there is none yet */
int network_up(void);
int network_has_password(void);
int network_ftp(void);
int network_set_password(const char *password);        /* 0, or -1: too short or too long */
void network_set_ftp(int on);
#define NETWORK_PASSWORD_LEAST  8
#define NETWORK_PASSWORD_MOST   64

/* a file is arriving */
int network_receiving(void);
const char *network_file(void);         /* its name */
const char *network_amount(void);       /* "1234 KB" */
void network_stop(void);

int network_changed(void);              /* 1 once after anything above changed */
int network_files_changed(void);        /* 1 once, a moment after the stick's files were last changed */
#endif
