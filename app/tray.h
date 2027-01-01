/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef TD_TRAY_H
#define TD_TRAY_H
#include <stdint.h>

/* The box of floppy disks on the desk beside the A1200: the first page's list. Item 0 is at the front; "at" is the one
 * flipped to. Items before it lean forward, the rest stand raised behind it, and the dividers ("Settings", "Tools";
 * feet: how many there are) keep the places at the back. */
struct tray_item {
    const char *name, *note;        /* note: a line under the name on the label */
    int divider;
    int maker;                      /* the maker's own disk: their logo and name on the label */
    uint32_t body, shade, tag, ink; /* the disk, its darker edge, the label's strip and the letters on that */
};

#define TRAY_LIFT   (34 * 256)      /* how far the disks from "at" back stand up */

/* lift: each item's height now, in 256ths of a pixel; gone: an item that is out of the box, or -1 */
void tray_draw(const struct tray_item *items, int n, int feet, int at, const int *lift, int gone);
/* the item on its way from the box into the drive, this long after it was taken; over at TRAY_FLIGHT_MS */
#define TRAY_FLIGHT_MS 1550
void tray_flight(const struct tray_item *item, int ms);
/* the item at a point, or -1 */
int tray_hit(int n, int feet, int at, const int *lift, int x, int y);
/* the drive's slot on the A1200's side, and its light */
void tray_drive(int lit);
#endif
