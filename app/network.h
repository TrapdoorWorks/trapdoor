/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef NETWORK_H
#define NETWORK_H
#include <stdint.h>
#include "write_h6.h"

/*
 * The network on a USB Ethernet adapter or by Wi-Fi (wifi.h), FTP to the stick and the web API (docs/network.md). The settings are
 * in NETWORK_FILE on the stick; the password is kept there as a salted hash only. Nothing here can write the NAND.
 */
#define NETWORK_FILE    "trapdoor/config/network.txt"
#define NETWORK_TEXT    1024            /* bytes of it that are read */

void network_init(write_raw_t raw);
void network_step(void);                /* call often */
/* the stick has been read: what NETWORK_FILE holds, n 0 without one. stick 0: there is no stick */
void network_stick(const char *text, uint32_t n, int stick);

/* for the Network page */
const char *network_name(void);         /* "a1200", or what bare metal's Machine tab says: NAME.local */
const char *network_address(void);      /* "192.168.1.40", or why there is none yet */
const char *network_cable(void);        /* the same for each way in */
const char *network_wifi(void);
int network_up(void);
int network_wireless(void);             /* it is Wi-Fi that is in use */
int network_has_password(void);
int network_ftp(void);
int network_set_password(const char *password);        /* 0, or -1: too short or too long */
void network_set_ftp(int on);
int network_api(void);                  /* the web API (api.h) */
void network_set_api(int on);
#define NETWORK_PASSWORD_LEAST  8
#define NETWORK_PASSWORD_MOST   64

/* the address: from the router, or set by hand */
enum { NETWORK_IP, NETWORK_MASK, NETWORK_GATEWAY, NETWORK_DNS, NETWORK_PARTS };
int network_manual(void);
void network_set_manual(int on);        /* begins with what the router gave */
const char *network_part(int part);     /* in use when automatic, else what is set; "" for none */
const char *network_set_part(int part, const char *text);      /* 0, or why not */
const char *network_part_note(void);    /* what is wrong with them together, or "" */

/* the time, from a time server: what the stick's files are dated with */
const char *network_time(void);         /* "2026-12-30 22:45", or "not known" */
const char *network_time_note(void);    /* why it is not, or "" */
const char *network_time_server(void);  /* "" for none */
const char *network_set_time_server(const char *name);  /* 0, or why not. "" for none */
const char *network_zone(void);         /* "UTC-05:00" */
void network_zone_by(int half_hours);

/* a file is arriving */
int network_receiving(void);
const char *network_file(void);         /* its name */
const char *network_amount(void);       /* "1234 KB" */
void network_stop(void);

int network_changed(void);              /* 1 once after anything above changed */
int network_files_changed(void);        /* 1 once, a moment after the stick's files were last changed */
#endif
