/* SPDX-License-Identifier: GPL-2.0-only
 *
 * The menu, on the monitor of an A1200 on a desk: the jobs trapdoor will do, none of them built yet, moved through with
 * keyboard, mouse or gamepad. The console takes the whole screen.
 */
#include "backup.h"
#include "console.h"
#include "menu.h"
#include "pad_h6.h"
#include "scene.h"
#include "screen.h"
#include "support.h"

#define BACK    0x00121418
#define PANEL   0x002b2f36
#define INK     0x00e8eaed

/* on the monitor in the picture: the installer's colours */
#define TEXT    0x00f0eee6
#define FAINT   0x008c8698
#define PICKED  0x00ffaa22
#define UNDER   0x000f0d14          /* letters on the highlighted row */

#define TOP     (MONITOR_Y + 55)    /* the first row */
#define ROW     26
#define LEFT    (MONITOR_X + 16)
#define WIDE    (MONITOR_W - 32)

/* two pages: what to start, and behind "Setup" the jobs on the machine. None of either is built yet, the console
 * apart */
static const char *const boot_items[] = {
    "Stock system",
    "Trapdoor",
    "Setup",
};
static const char *const setup_items[] = {
    "Back up this machine",
    "Copy my files to the stick",
    "Install trapdoor",
    "Restore a backup",
    "Console",
    "Back",
};
#define COUNT(a)    ((int)(sizeof a / sizeof *a))

static const char *restore_items[BACKUPS_MOST + 1];    /* the backups on the stick, and "Back" */
static int restoring;               /* the page with them is up */

static int setup;                   /* the second page is up */
static const char *const *items = boot_items;
static int count = COUNT(boot_items);
static int at, changed = 1;
static int px = SCREEN_W / 2, py = SCREEN_H / 2, held;
static uint8_t last[8];
static uint16_t pad_was;
static const char *status = "";
static const char *answer = "";
static int console;                 /* the console is up instead of the menu */
static const char *crash;
static int on;                      /* switched on with the power button */

void menu_power(void)
{
    if (backup_running() && on)         /* no standby in the middle of a backup: it would look switched off */
        return;
    on = !on;
    changed = 1;
    if (!on)
        kprintf("standby: waiting for power button\n");
}

int menu_on(void)
{
    return on;
}
static char typed[64];
static unsigned put_at, got_at;

static void type(char c)
{
    if (put_at - got_at < sizeof typed)
        typed[put_at++ % sizeof typed] = c;
}

int menu_typed(void)
{
    return got_at == put_at ? -1 : typed[got_at++ % sizeof typed];
}

/* a key of a USB keyboard as a character, as far as the commands need; 0 for none */
static char character(uint8_t k)
{
    if (k >= 0x04 && k <= 0x1d)
        return (char)('a' + k - 0x04);
    if (k >= 0x1e && k <= 0x26)
        return (char)('1' + k - 0x1e);
    return k == 0x27 ? '0' : k == 0x2c ? ' ' : k == 0x2a ? 8 : k == 0x28 || k == 0x58 ? '\r' : 0;
}

void menu_crashed(const char *what)
{
    crash = what;
    console = on = 1;
    changed = 1;
}

static void move(int by)
{
    at = (at + by + count) % count;
    answer = "";
    changed = 1;
}

static void page(int second)
{
    setup = second;
    items = second ? setup_items : boot_items;
    count = second ? COUNT(setup_items) : COUNT(boot_items);
    at = second ? 0 : COUNT(boot_items) - 1;    /* coming back, "Setup" is where we were */
    answer = "";
    changed = 1;
}

/* the list arrives after the page does */
static void restore_fill(void)
{
    int n = backup_count();

    for (int i = 0; i < n; i++)
        restore_items[i] = backup_label(i);
    restore_items[n] = "Back";
    items = restore_items;
    count = n + 1;
    if (at >= count)
        at = 0;
}

static void restore_page(int up)
{
    restoring = up;
    answer = "";
    changed = 1;
    if (up) {
        at = 0;
        restore_fill();
        backup_list();
    } else {
        page(1);
        at = 3;                                 /* "Restore a backup" is where we were */
    }
}

static void choose(void)
{
    if (restoring) {
        if (at == count - 1)
            restore_page(0);
        else
            backup_compare(at);
        changed = 1;
        return;
    }
    if (setup && at == 3) {                     /* Restore a backup: so far, compare one */
        restore_page(1);
        return;
    }
    if (!setup && at == count - 1) {
        page(1);
        return;
    }
    if (setup && at == count - 1) {
        page(0);
        return;
    }
    if (setup && at == count - 2) {             /* Console */
        console = changed = 1;
        return;
    }
    if (setup && at == 0) {                     /* Back up this machine */
        backup_start();
        changed = 1;
        return;
    }
    answer = "not built yet: nothing was done";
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
        if (!on)
            continue;
        if (console) {
            if (k == 0x29 && !crash)                    /* Esc */
                console = 0, changed = 1;
            else if (character(k))
                type(character(k));
            continue;
        }
        if (backup_running()) {                         /* only Esc, which stops it */
            if (k == 0x29)
                backup_stop();
            continue;
        }
        if (k == 0x29 && restoring)                     /* Esc */
            restore_page(0);
        else if (k == 0x29 && setup)
            page(0);
        else if (k == 0x52)                             /* up */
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
    if (x < LEFT || x >= LEFT + WIDE || y < TOP || y >= TOP + count * ROW)
        return -1;
    return (y - TOP) / ROW;
}

void menu_mouse(int buttons, int dx, int dy)
{
    if (console || !on || backup_running()) {
        held = buttons & 1;
        return;
    }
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
    if (console || !on || backup_running())
        return;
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
    return changed | (on && console && console_changed());
}

#define CELL    12                  /* every character of the console takes this much, so that columns line up */
#define LINE    22
#define SHOWN   29

static void draw_console(void)
{
    screen_fill(0, 0, SCREEN_W, SCREEN_H, BACK);
    screen_fill(0, 0, SCREEN_W, 40, crash ? 0x00aa2222 : PANEL);
    screen_text(40, 10, crash ? crash : "Console. Type help and Return; Esc goes back to the menu.", 1, INK);
    for (int row = 0; row < SHOWN; row++) {
        const char *t = console_line(CONSOLE_ROWS - SHOWN + row);
        for (int i = 0; t[i]; i++) {
            char one[2] = { t[i], 0 };
            screen_text(40 + i * CELL + (CELL - screen_text_width(one, 0)) / 2, 56 + row * LINE, one, 0, INK);
        }
    }
    screen_show(-1, -1);
}

/* a note on the monitor, onto a second line when one will not hold it */
#define NOTE    32
static void note_line(const char *text, int y, uint32_t colour)
{
    char first[NOTE + 1];
    int n = 0, cut = 0;

    while (text[n])
        n++;
    if (n <= NOTE) {
        scene_line(text, y, 2, colour, 0);
        return;
    }
    for (int i = 0; i <= NOTE; i++)             /* break at the last space that fits */
        if (text[i] == ' ')
            cut = i;
    if (!cut)
        cut = NOTE;
    for (n = 0; n < cut; n++)
        first[n] = text[n];
    first[n] = 0;
    scene_line(first, y - 18, 2, colour, 0);
    scene_line(text + cut + (text[cut] == ' '), y, 2, colour, 0);
}

void menu_draw(void)
{
    if (restoring)
        restore_fill();
    if (!on) {
        screen_fill(0, 0, SCREEN_W, SCREEN_H, 0);
        screen_show(-1, -1);
        changed = 0;
        return;
    }
    if (console) {
        draw_console();
        changed = 0;
        return;
    }
    scene_draw();
    scene_line("TRAPDOOR", 14, 4, 0, 1);
    scene_line(restoring ? "compare a backup" : setup ? "setup" : "start which system?", 46, 1, FAINT, 0);
    if (backup_running()) {
        scene_line(backup_comparing() ? "COMPARING A BACKUP" : "BACKING UP THIS MACHINE", 100, 2, TEXT, 0);
        note_line(backup_status(), 140, PICKED);
        scene_line("leave the stick and power in", 190, 2, FAINT, 0);
        scene_line("esc to stop", 243, 2, FAINT, 0);
        screen_show(-1, -1);
        changed = 0;
        return;
    }
    for (int i = 0; i < count; i++) {
        if (i == at)
            screen_fill(LEFT, TOP + i * ROW, WIDE, ROW - 2, PICKED);
        scene_line(items[i], TOP - MONITOR_Y + i * ROW + 5, 2, i == at ? UNDER : TEXT, 0);
    }
    const char *note = *answer ? answer : setup && *backup_status() ? backup_status() : status;
    note_line(note, 220, note != status ? PICKED : FAINT);
    scene_line("up and down, then press", 243, 2, FAINT, 0);
    screen_show(px, py);
    changed = 0;
}
