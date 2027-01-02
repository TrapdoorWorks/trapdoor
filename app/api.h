/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef API_H
#define API_H
#include <stdint.h>
#include "access_h6.h"
#include "starting.h"

struct app;

/*
 * The web API, for a program on a PC that builds and tries trapdoor (docs/network.md): what is running, what it has
 * printed, a picture of the screen, keys, and the apps, which it can start; and a page that uses it from a browser (page.html). It never uses the stick, and cannot write the NAND: menu_remote_key().
 */
/* password: stays the caller's. On already: goes on with these */
void api_start(h6_password_t *password, uint16_t port);
void api_stop(void);
void api_poll(uint32_t now_ms);         /* call often */
/* main.c: the apps on the stick, and how often they have been read, which tells a page when to ask again */
const struct app *apps_found(int *count, uint32_t *times);
int api_restart_due(void);              /* a restart was asked for, and the answer has gone */
#endif
