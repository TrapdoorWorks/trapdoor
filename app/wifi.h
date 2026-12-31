/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef WIFI_H
#define WIFI_H
#include <stdint.h>
#include "wifi_h6.h"
#include "write_h6.h"

/*
 * Wi-Fi (docs/network.md): a Realtek adapter, the networks it hears, and the one it is to be on, whose name and password
 * are in WIFI_FILE on the stick, encrypted for this machine. What is asked here is done by wifi_step(), as keys arrive
 * from inside the USB driver.
 */
#define WIFI_FILE       "trapdoor/config/wifi.bin"
#define WIFI_TEXT       256             /* bytes of it that are read */
#define WIFI_PASSWORD_MOST  63
#define WIFI_NAME_MOST      32

void wifi_init(write_raw_t raw);
/* call often. free: the stick may be used now. wired: a cable carries the network, so join only when asked to */
void wifi_step(int free, int wired);
/* the stick has been read: WIFI_FILE, n 0 without one. stick 0: there is no stick */
void wifi_stick(const uint8_t *file, uint32_t n, int stick);

int wifi_present(void);                 /* an adapter there is a driver for */
int wifi_joined(void);
const char *wifi_text(void);            /* how it stands, in a word or two */
const char *wifi_note(void);            /* what went wrong, or "" */
const char *wifi_name(void);            /* the network it is on, or is to be on; "" for none */

/* the list: names once each, strongest first */
void wifi_look(int again);              /* listen, if there is no list yet or again is set */
int wifi_looking(void);
int wifi_count(void);
const h6_wifi_network_t *wifi_network(int i);
int wifi_join(const char *name, const char *password);  /* 0, or -1: 8 to 63 characters. Kept on the stick once it worked */
void wifi_forget(void);

int wifi_changed(void);                 /* 1 once after anything above changed */
#endif
