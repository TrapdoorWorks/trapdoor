/* SPDX-License-Identifier: GPL-2.0-or-later
 * Telling the web page what starts (api.c). Apart from api.h, as boot/stockboot has no network */
#ifndef STARTING_H
#define STARTING_H
/* name is about to take trapdoor's place: 1 when it may. A page that is open is told first, which takes up to 2 seconds;
 * with none it is 1 at once. Ask again until then, and api_stay() if it does not start after all */
int api_may_go(const char *name);
void api_stay(void);
#endif
