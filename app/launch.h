/* SPDX-License-Identifier: GPL-2.0-only
 * Starting an app: trapdoor says what to load, in text at LAUNCH_ENV, and returns to the boot loader, whose script
 * (boot/uEnv.txt, thea_app) loads it and starts it. */
#ifndef LAUNCH_H
#define LAUNCH_H
#include "apps.h"

#define LAUNCH_ENV  0x43300000UL
#define LAUNCH_ROOM 0x1000

void launch_prepare(const struct app *a);
#endif
