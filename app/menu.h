/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef MENU_H
#define MENU_H
#include <stdint.h>

/* input only notes what happened; menu_draw() is called from the main loop when this says so */
void menu_key(const uint8_t report[8]);
void menu_mouse(int buttons, int dx, int dy);
void menu_pad(int pad, uint16_t state);
void menu_status(const char *text);
/* The menu starts switched off: a dark picture, and nothing typed or clicked counts. The power button switches it */
void menu_power(void);
int menu_on(void);
/* the program has crashed: show what was printed, under this heading */
void menu_crashed(const char *what);
int menu_changed(void);
void menu_tick(void);       /* call often: it times the button held before a restore writes */
void menu_answer(const char *text);      /* a line under the list */
void menu_stock_found(void);             /* there is a stock system to offer */
void menu_draw(void);
#endif
