/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef MONITOR_H
#define MONITOR_H
/* a typed character; a whole line is a command */
void monitor_char(int c);
/* take what has come in on the serial port. Call often */
void monitor_poll(void);
#endif
