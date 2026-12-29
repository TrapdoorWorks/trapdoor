/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef CONSOLE_H
#define CONSOLE_H

void serial_put(char c);
/* the next character that has come in, or -1 */
int serial_get(void);
/* what kprintf() wrote is also kept for the screen: CONSOLE_ROWS lines, row 0 the oldest */
#define CONSOLE_ROWS    64
#define CONSOLE_COLS    100
const char *console_line(int row);
/* 1 once after anything new was written */
int console_changed(void);
/* kprintf() knows %s %c %d %x %lx, with a width */
#endif
