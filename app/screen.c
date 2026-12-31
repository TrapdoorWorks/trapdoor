/* SPDX-License-Identifier: GPL-2.0-only
 *
 * Drawing into the 1280x720 XRGB8888 picture the boot loader set up: rectangles, raised boxes and smooth text, taken
 * from BareMetal1200's h6/floppy_h6.c. All drawing goes into a buffer in cached memory; screen_show() copies the lines
 * that changed to the picture, which is not cached.
 */
#include "screen.h"
#include "gui_font.h"

#define LIGHT   0x005a616d
#define DARK    0x00121418

static volatile uint32_t *tv;
static uint32_t *back;
static uint32_t shown[SCREEN_W * SCREEN_H];     /* what the picture holds, so as not to read it */
static int all;

void screen_init(uintptr_t framebuffer, uintptr_t back_buffer)
{
    tv = (volatile uint32_t *)framebuffer;
    back = (uint32_t *)back_buffer;
    all = 1;
}

uint32_t *screen_back(void)
{
    return tv ? back : 0;
}

void screen_fill(int x, int y, int w, int h, uint32_t colour)
{
    for (int j = y < 0 ? 0 : y; j < y + h && j < SCREEN_H; j++)
        for (int i = x < 0 ? 0 : x; i < x + w && i < SCREEN_W; i++)
            back[j * SCREEN_W + i] = colour;
}

void screen_image(const uint32_t *pixels)
{
    for (int i = 0; i < SCREEN_W * SCREEN_H; i++)
        back[i] = pixels[i];
}

void screen_box(int x, int y, int w, int h, uint32_t colour, int sunk)
{
    uint32_t top_left = sunk ? DARK : LIGHT, bottom_right = sunk ? LIGHT : DARK;
    screen_fill(x, y, w, h, colour);
    screen_fill(x, y, w, 2, top_left);
    screen_fill(x, y, 2, h, top_left);
    screen_fill(x, y + h - 2, w, 2, bottom_right);
    screen_fill(x + w - 2, y, 2, h, bottom_right);
}

static int clip_left, clip_top, clip_right = SCREEN_W, clip_bottom = SCREEN_H;

void screen_clip(int left, int top, int right, int bottom)
{
    clip_left = left < 0 ? 0 : left;
    clip_top = top < 0 ? 0 : top;
    clip_right = right > SCREEN_W ? SCREEN_W : right;
    clip_bottom = bottom > SCREEN_H ? SCREEN_H : bottom;
}

/* four lines through each row of pixels; along a line, a pixel takes as much colour as the shape covers of it */
void screen_poly(const int *at, int corners, uint32_t colour, int alpha)
{
    static uint16_t cover[SCREEN_W];
    int low = at[1], high = at[1], left = at[0], right = at[0];

    for (int i = 1; i < corners; i++) {
        left = at[2 * i] < left ? at[2 * i] : left;
        right = at[2 * i] > right ? at[2 * i] : right;
        low = at[2 * i + 1] < low ? at[2 * i + 1] : low;
        high = at[2 * i + 1] > high ? at[2 * i + 1] : high;
    }
    int x0 = left >> 8, x1 = (right + 255) >> 8, y0 = low >> 8, y1 = (high + 255) >> 8;
    x0 = x0 < clip_left ? clip_left : x0;
    x1 = x1 > clip_right ? clip_right : x1;
    y0 = y0 < clip_top ? clip_top : y0;
    y1 = y1 > clip_bottom ? clip_bottom : y1;
    if (x0 >= x1)
        return;
    for (int y = y0; y < y1; y++) {
        for (int x = x0; x < x1; x++)
            cover[x] = 0;
        for (int line = 0; line < 4; line++) {
            int sy = y * 256 + 32 + 64 * line, cross[8], n = 0;
            for (int i = 0; i < corners; i++) {
                int j = (i + 1) % corners, ax = at[2 * i], ay = at[2 * i + 1], bx = at[2 * j], by = at[2 * j + 1];
                if ((ay <= sy) == (by <= sy))
                    continue;
                int x = ax + (int)((int64_t)(sy - ay) * (bx - ax) / (by - ay)), k = n++;
                for (; k && cross[k - 1] > x; k--)
                    cross[k] = cross[k - 1];
                cross[k] = x;
            }
            for (int i = 0; i + 1 < n; i += 2) {
                int a = cross[i] < x0 * 256 ? x0 * 256 : cross[i];
                int b = cross[i + 1] > x1 * 256 ? x1 * 256 : cross[i + 1];
                for (int x = a >> 8; x * 256 < b; x++) {
                    int from = a > x * 256 ? a : x * 256, to = b < x * 256 + 256 ? b : x * 256 + 256;
                    cover[x] += (uint16_t)((to - from) >> 2);
                }
            }
        }
        for (int x = x0; x < x1; x++) {
            int a = cover[x] * alpha >> 8;
            if (!a)
                continue;
            uint32_t *p = &back[y * SCREEN_W + x], was = *p, mixed = 0;
            if (a >= 256) {
                *p = colour;
                continue;
            }
            for (int shift = 0; shift < 24; shift += 8)
                mixed |= ((((colour >> shift) & 255) * a + ((was >> shift) & 255) * (256 - a)) >> 8) << shift;
            *p = mixed;
        }
    }
}

static const struct gui_glyph *glyph(const struct gui_glyph *face, char c)
{
    return &face[(uint8_t)c < 32 || (uint8_t)c > 126 ? '?' - 32 : c - 32];
}

int screen_text_width(const char *t, int bold)
{
    int w = 0;
    for (; *t; t++)
        w += glyph(bold ? gui_bold_glyphs : gui_regular_glyphs, *t)->wide;
    return w;
}

void screen_text(int x, int y, const char *t, int bold, uint32_t ink)
{
    const struct gui_glyph *face = bold ? gui_bold_glyphs : gui_regular_glyphs;
    const uint8_t *map = bold ? gui_bold_ink : gui_regular_ink;

    for (; *t; t++) {
        const struct gui_glyph *g = glyph(face, *t);
        if (x < 0 || y < 0 || x + g->wide > SCREEN_W || y + GUI_HIGH > SCREEN_H)
            return;
        for (int j = 0; j < GUI_HIGH; j++) {
            for (int i = 0; i < g->wide; i++) {
                int n = g->at + j * g->wide + i;
                uint32_t a = n & 1 ? map[n / 2] & 15 : map[n / 2] >> 4;
                if (!a)
                    continue;
                uint32_t paper = back[(y + j) * SCREEN_W + x + i], mixed = 0;
                for (int shift = 0; shift < 24; shift += 8)
                    mixed |= ((((ink >> shift) & 255) * a + ((paper >> shift) & 255) * (15 - a)) / 15) << shift;
                back[(y + j) * SCREEN_W + x + i] = mixed;
            }
        }
        x += g->wide;
    }
}

/* an arrow, one bit a pixel: the outline and the inside */
static const uint16_t arrow_line[16] = { 0x8000, 0xc000, 0xa000, 0x9000, 0x8800, 0x8400, 0x8200, 0x8100,
                                         0x8080, 0x87c0, 0x9400, 0xaa00, 0xca00, 0x8500, 0x0500, 0x0200 };
static const uint16_t arrow_fill[16] = { 0x0000, 0x0000, 0x4000, 0x6000, 0x7000, 0x7800, 0x7c00, 0x7e00,
                                         0x7f00, 0x7800, 0x6800, 0x4400, 0x0400, 0x0200, 0x0200, 0x0000 };

static uint32_t shows;

uint32_t screen_count(void)
{
    return shows;
}

void screen_show(int px, int py)
{
    shows++;
    static uint32_t line[SCREEN_W];

    for (int y = 0; y < SCREEN_H; y++) {
        for (int x = 0; x < SCREEN_W; x++)
            line[x] = back[y * SCREEN_W + x];
        if (px >= 0 && y >= py && y < py + 32) {
            int row = (y - py) / 2;             /* drawn twice as large */
            for (int i = 0; i < 32 && px + i < SCREEN_W; i++) {
                uint16_t bit = 0x8000 >> (i / 2);
                if (arrow_line[row] & bit)
                    line[px + i] = 0;
                else if (arrow_fill[row] & bit)
                    line[px + i] = 0x00ffffff;
            }
        }
        uint32_t *old = shown + y * SCREEN_W;
        int differs = all;
        for (int x = 0; !differs && x < SCREEN_W; x++)
            differs = old[x] != line[x];
        if (differs)
            for (int x = 0; x < SCREEN_W; x++)
                tv[y * SCREEN_W + x] = old[x] = line[x];
    }
    all = 0;
}
