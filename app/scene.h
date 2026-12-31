/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef SCENE_H
#define SCENE_H
#include <stdint.h>

/* the screen of the monitor in the picture, on the 1280x720 screen */
#define MONITOR_X   437
#define MONITOR_Y   71
#define MONITOR_W   408
#define MONITOR_H   265

/* the whole picture, over whatever was drawn */
void scene_draw(void);
/* a line of up to 34 capitals in the installer's lettering, centred on the monitor; y from the top of its screen.
 * "bands" colours it like the splash */
void scene_line(const char *s, int y, int size, uint32_t colour, int bands);
/* the same, centred this far to the right of the monitor's middle */
void scene_line_at(const char *s, int across, int y, int size, uint32_t colour, int bands);
/* the same lettering for elsewhere: a character's seven rows of five dots, and the splash's colour for a row */
const uint8_t *scene_glyph(char c);
uint32_t scene_band(int row);
/* TRAP DOOR and a name on the monitor, instead of what the menu has there */
void scene_title(const char *name);
/* The screen as it is with TRAP DOOR and the name of what is starting on the monitor, then the zoom through the first O
 * of DOOR into black: some five seconds, returning when the screen is black. */
void scene_dive(const char *name);
#endif
