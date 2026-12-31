/*
 * SPDX-License-Identifier: GPL-2.0-only
 *
 * When the hard drive light is lit: for a twentieth of a second when the USB stick is read or written, however short
 * that was, and flashing ten times a second while it goes on. Times are in counts of a clock of hz a second.
 */
#ifndef DRIVE_LIGHT_H
#define DRIVE_LIGHT_H

#include <stdint.h>

typedef struct {
    int any;
    uint64_t begun, last;
} drive_light_t;

static inline void drive_light_used(drive_light_t *d, uint64_t now, uint64_t hz)
{
    if (!d->any || now - d->last >= hz / 10)
        d->begun = now;
    d->any = 1;
    d->last = now;
}

static inline int drive_light_on(const drive_light_t *d, uint64_t now, uint64_t hz)
{
    return d->any && now - d->last < hz / 20 && !((now - d->begun) / (hz / 20) & 1);
}

#endif
