/* SPDX-License-Identifier: GPL-2.0-only
 * Starting the stock system that is on the NAND. */
#ifndef STOCK_H
#define STOCK_H

int stock_available(void);      /* is there a stock system on the NAND that can be started? at the start, once */
int stock_checking(void);       /* stock_available() is at work; it calls app_pump() as it goes */
void stock_leave(void);         /* an app starts: stock_available() is to come back at once, with no */
void stock_request(void);       /* from the menu: only noted */
void stock_step(void);          /* from the main loop; does not come back when stock starts */
#endif
