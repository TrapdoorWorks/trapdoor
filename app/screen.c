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

void screen_show(int px, int py)
{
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
