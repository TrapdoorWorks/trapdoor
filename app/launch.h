/* SPDX-License-Identifier: GPL-2.0-only
 * Starting an app: trapdoor says what to load, in text at LAUNCH_ENV, and returns to the boot loader, whose script
 * (boot/uEnv.txt, thea_app) loads it and starts it. */
#ifndef LAUNCH_H
#define LAUNCH_H
#include <stdint.h>

#include "apps.h"

#define LAUNCH_ENV  0x43300000UL
#define LAUNCH_ROOM 0x1000

/* beside it, the time for the app, so that it need not wait for the network: a mark, the seconds since 1970 (UTC), the
 * processor's counter at that moment (low, high) and the four added up. All 0 while the time is not known. The counter
 * goes on until the processor is reset, so an app can tell how long ago that was */
#define LAUNCH_TIME (LAUNCH_ENV + LAUNCH_ROOM)
#define LAUNCH_TIME_MARK 0x54494d45u

void launch_prepare(const struct app *a);
void launch_time(uint32_t unix_seconds, uint64_t counter);      /* 0: not known */
#endif
