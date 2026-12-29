/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef MENU_H
#define MENU_H
#include <stdint.h>

/* input only notes what happened; menu_draw() is called from the main loop when this says so */
void menu_key(const uint8_t report[8]);
void menu_mouse(int buttons, int dx, int dy);
void menu_pad(int pad, uint16_t state);
void menu_status(const char *text);
int menu_changed(void);
void menu_draw(void);
#endif
