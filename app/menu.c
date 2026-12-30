/* SPDX-License-Identifier: GPL-2.0-only
 *
 * The menu, on the monitor of an A1200 on a desk: the jobs trapdoor will do, none of them built yet, moved through with
 * keyboard, mouse or gamepad. A crash report takes the whole screen.
 */
#include "stock.h"
#include "backup.h"
#include "files.h"
#include "console.h"
#include "menu.h"
#include "pad_h6.h"
#include "restore.h"
#include "scene.h"
#include "screen.h"
#include "support.h"

#define BACK    0x00121418
#define INK     0x00e8eaed

/* on the monitor in the picture: the installer's colours */
#define TEXT    0x00f0eee6
#define FAINT   0x008c8698
#define PICKED  0x00ffaa22
#define UNDER   0x000f0d14          /* letters on the highlighted row */

#define TOP     (MONITOR_Y + 55)    /* the first row */
#define ROW     26
#define GAP     ROW                 /* between the systems and "Tools" */
#define JOBS    68                  /* on Tools, from the monitor's top: the first job, */
#define BACK_ROW 207                /* "Back", */
#define JOBS_NOTE 192               /* and between them what was last said */
#define LEFT    (MONITOR_X + 16)
#define WIDE    (MONITOR_W - 32)

/* two pages: what to start, and behind "Tools" the jobs on the machine. "Trapdoor" and
 * "Install" are not built yet */
static const char *const boot_items[] = {
    "The A1200",
    "Trapdoor",
    "Tools",
};
static const char *const setup_items[] = {
    "Backup",
    "Restore",
    "Export",
    "Install",
    "Back",
};
#define COUNT(a)    ((int)(sizeof a / sizeof *a))

static const char *restore_items[BACKUPS_MOST + 1];    /* the backups on the stick, and "Back" */
static int restoring;               /* 1: the page with them is up; 2: asking whether to write */
static const char *const confirm_items[] = { "Restore: hold 3 sec", "Back" };
#define HOLD_SECONDS    3
static uint64_t holding;            /* counter value when the button on "Restore" went down, 0 when it is not */
static int key_held, button_held, fire_held;    /* Return or space; the mouse's left button; the gamepad's fire */
static int hold_shown;

static uint64_t counter(uint64_t *hz)
{
    uint64_t now;
    __asm__ volatile("mrs %0, CNTPCT_EL0; mrs %1, CNTFRQ_EL0" : "=r"(now), "=r"(*hz));
    return now;
}

static int setup;                   /* the second page is up */
static const char *const *items = boot_items + 1;
static int count = COUNT(boot_items) - 1;
static int no_stock = 1;            /* its first entry, stock, is left out until it has been found */
static int moved;                   /* the highlight has been moved by hand */
static int at, changed = 1;
static int px = SCREEN_W / 2, py = SCREEN_H / 2, held;
static uint8_t last[8];
static uint16_t pad_was;
static const char *status = "";
static const char *answer = "";
static const char *crash;           /* set: its report is up instead of the menu, for good */
static int on;                      /* switched on with the power button */

void menu_power(void)
{
    if ((backup_running() || files_running()) && on)         /* no standby in the middle of a backup: it would look switched off */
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
void menu_crashed(const char *what)
{
    crash = what;
    on = 1;
    changed = 1;
}

/* Where the list's first row is. The first page's short list sits in the middle of the room between the heading and the
 * line under the list; the longer ones start under the heading. */
static int top(void)
{
    int spare = 165 - count * ROW - (setup || restoring ? 0 : GAP);     /* that room's height */

    return TOP + (!setup && !restoring && spare > 0 ? spare / 2 : 0);
}

/* where row i is: on the first page, "Tools" stands apart from the systems above it; on Tools, "Back" is the very
 * last line and the jobs are in the middle of the room above it */
static int row_y(int i)
{
    if (setup && !restoring)
        return i == count - 1 ? MONITOR_Y + BACK_ROW : MONITOR_Y + JOBS + i * ROW;
    return top() + i * ROW + (!setup && !restoring && i == count - 1 ? GAP : 0);
}

static void move(int by)
{
    at = (at + by + count) % count;
    moved = 1;
    answer = "";
    changed = 1;
}

static void page(int second)
{
    if (!second)
        backup_forget(), files_forget();    /* leaving Tools: what was said there goes with it */
    setup = second;
    items = second ? setup_items : boot_items + no_stock;
    count = second ? COUNT(setup_items) : COUNT(boot_items) - no_stock;
    at = second ? 0 : count - 1;                /* coming back, "Tools" is where we were */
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
    holding = 0;
    restore_forget();                   /* a preview is asked about once; nothing while it is being written */
    if (!up)
        backup_forget();                /* leaving: what the restore said goes with it */
    restoring = up;
    answer = "";
    changed = 1;
    if (up) {
        at = 0;
        restore_fill();
        backup_list();
    } else {
        page(1);
        at = 1;                                 /* "Restore" is where we were */
    }
}

static void choose(void)
{
    if (restoring == 2) {
        uint64_t hz;
        if (at == 1)
            restore_page(1);
        else
            holding = counter(&hz);             /* menu_tick() sees whether it stays down */
        changed = 1;
        return;
    }
    if (restoring) {
        if (at == count - 1)
            restore_page(0);
        else
            restore_request(at, 0);             /* a preview: what differs */
        changed = 1;
        return;
    }
    if (setup && at == 1) {                     /* Restore */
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
    if (setup && at == 2) {                     /* Export */
        backup_forget();
        files_start();
        changed = 1;
        return;
    }
    if (setup && at == 0) {                     /* Backup */
        files_forget();
        backup_start();
        changed = 1;
        return;
    }
    if (!setup && at == 0 && !no_stock) {       /* The A1200 */
        stock_request();
        answer = "starting THE A1200...";
        changed = 1;
        return;
    }
    answer = "not built yet: nothing was done";
    changed = 1;
}

/* The check for stock ends after the menu is up, so the entry arrives: the highlight starts on it, or, if it has
 * been moved already, stays on what it was on */
void menu_stock_found(void)
{
    no_stock = 0;
    if (!setup && !restoring) {
        items = boot_items;
        count = COUNT(boot_items);
        at = moved ? at + 1 : 0;
        changed = 1;
    }
}

void menu_answer(const char *text)
{
    answer = text;
    changed = 1;
}

void menu_tick(void)
{
    if (restoring == 1 && restore_planned() > 0) {      /* the preview found something: ask */
        restoring = 2;
        items = confirm_items;
        count = 2;
        at = 0;                                         /* on "Restore": it still takes the long hold */
        holding = 0;
        changed = 1;
    }
    if (!holding)
        return;
    uint64_t hz, held_for = counter(&hz) - holding;
    if (!on || crash || restoring != 2 || at != 0 || !(key_held || button_held || fire_held)) {
        holding = 0;
        answer = "too short: keep it held down";
        changed = 1;
    } else if (held_for >= HOLD_SECONDS * hz) {
        holding = 0;
        restore_confirm();
        restore_page(1);                                /* the list, which shows how it goes and how it ended */
    } else if ((int)(held_for * 8 / hz) != hold_shown) {
        hold_shown = (int)(held_for * 8 / hz);
        changed = 1;
    }
}

void menu_key(const uint8_t report[8])
{
    key_held = 0;
    for (int i = 2; i < 8; i++)
        key_held |= report[i] == 0x28 || report[i] == 0x58 || report[i] == 0x2c;
    for (int i = 2; i < 8; i++) {
        uint8_t k = report[i];
        int down = 0;
        for (int j = 2; j < 8; j++)
            down |= last[j] == k;
        if (k < 4 || down)
            continue;
        if (!on || crash)
            continue;
        if (files_running()) {                          /* only Esc, which stops it */
            if (k == 0x29)
                files_stop();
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
    if (x < LEFT || x >= LEFT + WIDE)
        return -1;
    for (int i = 0; i < count; i++)
        if (y >= row_y(i) && y < row_y(i) + ROW)
            return i;
    return -1;
}

void menu_mouse(int buttons, int dx, int dy)
{
    button_held = buttons & 1;
    if (crash || !on || backup_running() || files_running()) {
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
    fire_held = (state & (PAD_FIRE | PAD_PLAY)) != 0;
    if (crash || !on || backup_running() || files_running())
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
    return changed | (on && crash && console_changed());
}

#define CELL    12                  /* every character of the report takes this much, so that columns line up */
#define LINE    22
#define SHOWN   29

static void draw_crash(void)
{
    screen_fill(0, 0, SCREEN_W, SCREEN_H, BACK);
    screen_fill(0, 0, SCREEN_W, 40, 0x00aa2222);
    screen_text(40, 10, crash, 1, INK);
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

/* the hint under the list: the keys for up, down and Enter, drawn as key caps */
static void key_hints(void)
{
    const int w = 34, h = 24, apart = 10, y = MONITOR_Y + 234;
    int x = MONITOR_X + MONITOR_W / 2 - (3 * w + 2 * apart) / 2;

    for (int key = 0; key < 3; key++, x += w + apart) {
        int cx = x + w / 2;

        screen_fill(x + 1, y, w - 2, 1, FAINT);         /* the cap's edge, its corners taken off */
        screen_fill(x + 1, y + h - 1, w - 2, 1, FAINT);
        screen_fill(x, y + 1, 1, h - 2, FAINT);
        screen_fill(x + w - 1, y + 1, 1, h - 2, FAINT);
        if (key < 2) {                                  /* a triangle, pointing up or down */
            for (int row = 0; row < 8; row++)
                screen_fill(cx - 1 - row, y + (key ? h - 9 - row : 8 + row), 2 + 2 * row, 1, TEXT);
        } else {                                        /* Enter: down, then to the left */
            screen_fill(cx + 6, y + 5, 3, 10, TEXT);
            screen_fill(cx - 4, y + 12, 13, 3, TEXT);
            for (int column = 0; column < 6; column++)
                screen_fill(cx - 10 + column, y + 13 - column, 1, 1 + 2 * column, TEXT);
        }
    }
}

void menu_draw(void)
{
    if (restoring == 1)
        restore_fill();
    if (!on) {
        screen_fill(0, 0, SCREEN_W, SCREEN_H, 0);
        screen_show(-1, -1);
        changed = 0;
        return;
    }
    if (crash) {
        draw_crash();
        changed = 0;
        return;
    }
    scene_draw();
    scene_line("TRAPDOOR", 14, 4, 0, 1);
    if (restoring)
        scene_line("restore a backup", 46, 1, FAINT, 0);
    if (backup_running()) {
        int r = restore_running();
        scene_line(r == 2 ? "RESTORING" : r ? "PREPARING TO RESTORE" : backup_comparing() ? "COMPARING A BACKUP" :
                   "BACKING UP THIS MACHINE", 100, 2, TEXT, 0);
        note_line(backup_status(), 140, PICKED);
        if (r) {                                                /* one bar, under the words */
            screen_fill(LEFT + 20, MONITOR_Y + 158, WIDE - 40, 14, FAINT);
            screen_fill(LEFT + 20, MONITOR_Y + 158, (WIDE - 40) * restore_percent() / 100, 14, PICKED);
        }
        scene_line(r == 2 ? "DO NOT UNPLUG ANYTHING" : "leave the stick and power in", 190, 2, r == 2 ? PICKED : FAINT, 0);
        if (r != 2)
            scene_line("esc to stop", 243, 2, FAINT, 0);
        screen_show(-1, -1);
        changed = 0;
        return;
    }
    if (files_running()) {
        scene_line("EXPORTING YOUR FILES", 100, 2, TEXT, 0);
        note_line(files_status(), 140, PICKED);
        if (files_percent() >= 0) {
            screen_fill(LEFT + 20, MONITOR_Y + 158, WIDE - 40, 14, FAINT);
            screen_fill(LEFT + 20, MONITOR_Y + 158, (WIDE - 40) * files_percent() / 100, 14, PICKED);
        }
        scene_line("leave the stick and power in", 190, 2, FAINT, 0);
        scene_line("esc to stop", 243, 2, FAINT, 0);
        screen_show(-1, -1);
        changed = 0;
        return;
    }
    for (int i = 0; i < count; i++) {
        if (i == at)
            screen_fill(LEFT, row_y(i), WIDE, ROW - 2, PICKED);
        scene_line(items[i], row_y(i) - MONITOR_Y + 5, 2, i == at ? UNDER : TEXT, 0);
    }
    const char *note = *answer ? answer : setup && *files_status() ? files_status() :
                       setup && *backup_status() ? backup_status() : status;
    note_line(note, setup && !restoring ? JOBS_NOTE : 220, note != status ? PICKED : FAINT);
    if (holding) {                                              /* how long still to hold */
        uint64_t hz, held_for = counter(&hz) - holding;
        int width = (int)((uint64_t)WIDE * held_for / (HOLD_SECONDS * hz));
        screen_fill(LEFT, TOP + 3 * ROW, width > WIDE ? WIDE : width, 12, PICKED);
    }
    if (restoring == 2 && at == 0)
        scene_line("keep it held down", 243, 2, FAINT, 0);
    else
        key_hints();
    screen_show(px, py);
    changed = 0;
}
