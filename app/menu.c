/* SPDX-License-Identifier: GPL-2.0-only
 *
 * Phase 1's menu: the jobs trapdoor will do, none of them built yet, moved through with keyboard, mouse or gamepad.
 */
#include "menu.h"
#include "pad_h6.h"
#include "screen.h"
#include "support.h"

#define BACK    0x00121418
#define PANEL   0x002b2f36
#define ACCENT  0x00137c86
#define INK     0x00e8eaed
#define FAINT   0x009aa0aa

#define WIDE    640
#define LEFT    ((SCREEN_W - WIDE) / 2)
#define TOP     150
#define ROW     52

static const char *const items[] = {
    "Back up this machine",
    "Copy my files to the stick",
    "Start the stock system",
    "Install trapdoor",
    "Restore a backup",
};
#define ITEMS   ((int)(sizeof items / sizeof *items))

static int at, changed = 1;
static int px = SCREEN_W / 2, py = SCREEN_H / 2, held;
static uint8_t last[8];
static uint16_t pad_was;
static const char *status = "";
static const char *answer = "";

static void move(int by)
{
    at = (at + by + ITEMS) % ITEMS;
    answer = "";
    changed = 1;
}

static void choose(void)
{
    answer = "Not built yet: nothing was done.";
    changed = 1;
}

void menu_key(const uint8_t report[8])
{
    for (int i = 2; i < 8; i++) {
        uint8_t k = report[i];
        int down = 0;
        for (int j = 2; j < 8; j++)
            down |= last[j] == k;
        if (k < 4 || down)
            continue;
        if (k == 0x52)                                  /* up */
            move(-1);
        else if (k == 0x51)                             /* down */
            move(1);
        else if (k == 0x28 || k == 0x58 || k == 0x2c)   /* Return, Enter, space */
            choose();
    }
    for (int i = 0; i < 8; i++)
        last[i] = report[i];
}

static int row_at(int x, int y)
{
    if (x < LEFT || x >= LEFT + WIDE || y < TOP || y >= TOP + ITEMS * ROW)
        return -1;
    return (y - TOP) / ROW;
}

void menu_mouse(int buttons, int dx, int dy)
{
    px += dx;
    py += dy;
    px = px < 0 ? 0 : px >= SCREEN_W ? SCREEN_W - 1 : px;
    py = py < 0 ? 0 : py >= SCREEN_H ? SCREEN_H - 1 : py;
    int over = row_at(px, py);
    if ((dx || dy) && over >= 0 && over != at)
        move(over - at);
    if ((buttons & 1) && !held && over >= 0)
        choose();
    held = buttons & 1;
    changed = 1;
}

void menu_pad(int pad, uint16_t state)
{
    (void)pad;
    uint16_t pressed = state & ~pad_was;
    pad_was = state;
    if (pressed & PAD_UP)
        move(-1);
    if (pressed & PAD_DOWN)
        move(1);
    if (pressed & (PAD_FIRE | PAD_PLAY))
        choose();
}

void menu_status(const char *text)
{
    status = text;
    changed = 1;
}

int menu_changed(void)
{
    return changed;
}

static void centred(int y, const char *t, int bold, uint32_t ink)
{
    screen_text((SCREEN_W - screen_text_width(t, bold)) / 2, y, t, bold, ink);
}

void menu_draw(void)
{
    screen_fill(0, 0, SCREEN_W, SCREEN_H, BACK);
    screen_box(LEFT - 40, 60, WIDE + 80, 560, PANEL, 0);
    centred(90, "trapdoor", 1, INK);
    screen_fill(LEFT, 122, WIDE, 2, ACCENT);
    for (int i = 0; i < ITEMS; i++) {
        screen_box(LEFT, TOP + i * ROW, WIDE, ROW - 8, i == at ? ACCENT : PANEL, i != at);
        centred(TOP + i * ROW + 12, items[i], i == at, INK);
    }
    centred(440, answer, 0, INK);
    centred(520, status, 0, FAINT);
    centred(550, "Up and down, then Return, a mouse click or the pad's fire button.", 0, FAINT);
    centred(576, "Nothing on the machine is written. Unplug the power to leave.", 0, FAINT);
    screen_show(px, py);
    changed = 0;
}
