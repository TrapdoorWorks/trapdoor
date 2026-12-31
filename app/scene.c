/* SPDX-License-Identifier: GPL-2.0-only
 *
 * The A1200 under its monitor, and lettering for the monitor's screen: picture and letters are those of trapdoor-linux's
 * installer (installer/thea-menu.c).
 */
#include "scene.h"
#include "screen.h"

#define SCENE   ((uint32_t *)0x4c000000UL)      /* the picture unpacked: ordinary memory nobody else uses */

extern const uint8_t scene_data[], scene_data_end[];

static const unsigned char FONT[59][7] = {   /* " " to "Z", five bits a row */
	{0,0,0,0,0,0,0},{4,4,4,4,4,0,4},{0,0,0,0,0,0,0},{0,0,0,0,0,0,0},{0,0,0,0,0,0,0},{24,25,2,4,8,19,3},{0,0,0,0,0,0,0},{4,4,8,0,0,0,0},
	{2,4,8,8,8,4,2},{8,4,2,2,2,4,8},{0,0,0,0,0,0,0},{0,4,4,31,4,4,0},{0,0,0,0,12,4,8},{0,0,0,14,0,0,0},{0,0,0,0,0,12,12},{0,1,2,4,8,16,0},
	{14,17,19,21,25,17,14},{4,12,4,4,4,4,14},{14,17,1,2,4,8,31},{30,1,1,14,1,1,30},{2,6,10,18,31,2,2},{31,16,30,1,1,17,14},{14,16,16,30,17,17,14},{31,1,2,4,8,8,8},
	{14,17,17,14,17,17,14},{14,17,17,15,1,1,14},{0,12,12,0,12,12,0},{0,0,0,0,0,0,0},{0,0,0,0,0,0,0},{0,0,0,0,0,0,0},{0,0,0,0,0,0,0},{14,17,1,2,4,0,4},
	{0,0,0,0,0,0,0},{14,17,17,31,17,17,17},{30,17,17,30,17,17,30},{14,17,16,16,16,17,14},{30,17,17,17,17,17,30},{31,16,16,30,16,16,31},{31,16,16,30,16,16,16},{14,17,16,23,17,17,15},
	{17,17,17,31,17,17,17},{14,4,4,4,4,4,14},{7,2,2,2,2,18,12},{17,18,20,24,20,18,17},{16,16,16,16,16,16,31},{17,27,21,21,17,17,17},{17,25,21,19,17,17,17},{14,17,17,17,17,17,14},
	{30,17,17,30,16,16,16},{14,17,17,17,21,18,13},{30,17,17,30,20,18,17},{15,16,16,14,1,1,30},{31,4,4,4,4,4,4},{17,17,17,17,17,17,14},{17,17,17,17,17,10,4},{17,17,17,21,21,27,17},
	{17,17,10,4,10,17,17},{17,17,10,4,4,4,4},{31,1,2,4,8,16,31},
};

static void unpack(const uint8_t *p, const uint8_t *last, uint32_t *to)
{
    static uint32_t palette[256];
    int colours = *p++;

    for (int i = 0; i < colours; i++, p += 3)
        palette[i] = (uint32_t)p[0] << 16 | (uint32_t)p[1] << 8 | p[2];
    uint32_t *out = to, *end = to + SCREEN_W * SCREEN_H;
    for (; p + 1 < last; p += 2)
        for (int n = p[0]; n && out < end; n--)
            *out++ = palette[p[1]];
}

void scene_draw(void)
{
    static int ready;
    if (!ready) {
        unpack(scene_data, scene_data_end, SCENE);
        ready = 1;
    }
    screen_image(SCENE);
}

static const uint32_t stops[] = { 0xdd2f25, 0xe6471a, 0xe66214, 0xe7810e, 0xe49a0a, 0xe3b709, 0xe3c908,
                                  0xbfc910, 0xa4c31e, 0x5ea94b, 0x298488, 0x155fa4, 0x0a4cc3 };

const uint8_t *scene_glyph(char c)
{
    if (c >= 'a' && c <= 'z')
        c -= 32;
    return FONT[(c < 32 || c > 'Z' ? '?' : c) - 32];
}

uint32_t scene_band(int row)
{
    return stops[row * 2];
}

void scene_line_at(const char *s, int across, int y, int size, uint32_t colour, int bands)
{
    int n = 0;
    while (s[n] && n < MONITOR_W / (6 * size))
        n++;
    int x = MONITOR_X + across + (MONITOR_W - (n * 6 - 1) * size) / 2;

    for (int k = 0; k < n; k++, x += 6 * size) {
        if (s[k] == '_') {                     /* past the font's end, and file names have it */
            screen_fill(x, MONITOR_Y + y + 6 * size, 5 * size, size, bands ? stops[12] : colour);
            continue;
        }
        const uint8_t *rows = scene_glyph(s[k]);
        for (int r = 0; r < 7; r++)
            for (int b = 0; b < 5; b++)
                if (rows[r] >> (4 - b) & 1)
                    screen_fill(x + b * size, MONITOR_Y + y + r * size, size, size, bands ? stops[r * 2] : colour);
    }
}

void scene_line(const char *s, int y, int size, uint32_t colour, int bands)
{
    scene_line_at(s, 0, y, size, colour, bands);
}

#define BIG     12      /* a dot of TRAP DOOR */

/* a word of four letters across the monitor, its rows coloured from this stop on */
static void big_word(const char *s, int y, int stop)
{
    int x = MONITOR_X + (MONITOR_W - 23 * BIG) / 2;

    for (; *s; s++, x += 6 * BIG)
        for (int r = 0; r < 7; r++)
            for (int b = 0; b < 5; b++)
                if (scene_glyph(*s)[r] >> (4 - b) & 1)
                    screen_fill(x + b * BIG, y + r * BIG, BIG, BIG, stops[stop + r]);
}

/* The menu's text off the monitor, and TRAP DOOR with a name in its place; the rest of the screen stays as it is. The
 * hole of the first O of DOOR is where thea_splash.h goes: 605, 225. */
void scene_title(const char *name)
{
    uint32_t *back = screen_back();

    for (int y = MONITOR_Y; y < MONITOR_Y + MONITOR_H; y++)
        for (int x = MONITOR_X; x < MONITOR_X + MONITOR_W; x++)
            back[y * SCREEN_W + x] = SCENE[y * SCREEN_W + x];
    big_word("TRAP", 225 - 7 * BIG / 2 - 8 * BIG, 0);
    big_word("DOOR", 225 - 7 * BIG / 2, 6);
    scene_line(name, 212, 3, 0x00a9a5b4, 0);
}
