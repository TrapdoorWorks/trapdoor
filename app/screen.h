/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef TD_SCREEN_H
#define TD_SCREEN_H
#include <stdint.h>

#define SCREEN_W    1280
#define SCREEN_H    720

/* colours are 0x00RRGGBB */
void screen_init(uintptr_t framebuffer, uintptr_t back_buffer);
uint32_t *screen_back(void);    /* the buffer drawn into, or 0 where there is no screen */
void screen_fill(int x, int y, int w, int h, uint32_t colour);
/* a picture the size of the screen */
void screen_image(const uint32_t *pixels);
void screen_box(int x, int y, int w, int h, uint32_t colour, int sunk);
/* a smooth-edged shape of up to 8 corners, given as x, y in 256ths of a pixel; alpha 256 is solid */
void screen_poly(const int *at, int corners, uint32_t colour, int alpha);
/* shapes are drawn only inside this from now on */
void screen_clip(int left, int top, int right, int bottom);
int screen_text_width(const char *t, int bold);
void screen_text(int x, int y, const char *t, int bold, uint32_t ink);
/* the mouse pointer is drawn over the picture as it is shown; -1 for none */
void screen_show(int pointer_x, int pointer_y);
/* goes up each time the picture has been shown */
uint32_t screen_count(void);
#endif
