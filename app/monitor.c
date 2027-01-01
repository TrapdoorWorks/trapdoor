/* SPDX-License-Identifier: GPL-2.0-only
 *
 * A few commands, typed on the serial port. Numbers are hexadecimal.
 */
#include "backup.h"
#include "restore.h"
#include "console.h"
#include "files.h"
#include "menu.h"
#include "monitor.h"
#include "nand.h"
#include "support.h"
#include "system.h"
#include "usb_h6.h"

static const char help[] =
    "md ADDR [COUNT]   show words\n"
    "mw ADDR VALUE     write a word\n"
    "info              where and how long the program has run\n"
    "usb               the stick\n"
    "nand id           the NAND's maker and type\n"
    "nand page PAGE    one page, decoded\n"
    "nand sum BLOCK [COUNT]   a checksum of each block, as in a backup\n"
    "backup [NAME|stop] the NAND to the stick\n"
    "compare [N]       list the backups; check number N against the NAND\n"
    "check [repair]    look at the stick's file system; put right what can be\n"
    "crash             crash on purpose, to see the report\n"
    "power             as the power button: switch the menu on or off\n"
    "A register whose clock is off can stop the machine dead: then only the power plug helps.\n";

/* the next word of the line, ended where it stands */
static char *word(char **at)
{
    char *s = *at;
    while (*s == ' ')
        s++;
    char *start = s;
    while (*s && *s != ' ')
        s++;
    if (*s)
        *s++ = 0;
    *at = s;
    return start;
}

static int same(const char *a, const char *b)
{
    while (*a && *a == *b)
        a++, b++;
    return *a == *b;
}

/* 0, or -1: not a number */
static int number(const char *s, uint64_t *v)
{
    if (s[0] == '0' && s[1] == 'x')
        s += 2;
    if (!*s)
        return -1;
    for (*v = 0; *s; s++) {
        int d = *s >= '0' && *s <= '9' ? *s - '0' : (*s | 32) >= 'a' && (*s | 32) <= 'f' ? (*s | 32) - 'a' + 10 : -1;
        if (d < 0)
            return -1;
        *v = *v << 4 | (uint64_t)d;
    }
    return 0;
}

static void run(char *line)
{
    char *command = word(&line), *first = word(&line), *second = word(&line);
    uint64_t a = 0, b = 0;
    int has_a = !number(first, &a), has_b = !number(second, &b);
    uint32_t v;

    if (!*command)
        return;
    if (same(command, "nand")) {
        uint64_t c = 0;
        int has_c = !number(word(&line), &c);
        nand_command(first, has_b, b, has_c, c);
        return;
    }
    if (same(command, "md") && has_a) {
        uint64_t count = has_b ? b : 16;
        a &= ~3UL;
        for (uint64_t i = 0; i < count && i < 0x400; i++, a += 4) {
            if (probe_read(a, &v))
                break;
            if (i % 4 == 0)
                kprintf("%8lx:", a);
            kprintf(" %8x", v);
            if (i % 4 == 3 || i == count - 1)
                kprintf("\n");
        }
    } else if (same(command, "mw") && has_a && has_b) {
        if (!probe_write(a & ~3UL, (uint32_t)b))
            kprintf("written\n");
    } else if (same(command, "info")) {
        uint64_t t, f;
        __asm__ volatile("mrs %0, CNTPCT_EL0; mrs %1, CNTFRQ_EL0" : "=r"(t), "=r"(f));
        kprintf("EL%d, counter %d s\n", exception_level(), (int)(t / f));
    } else if (same(command, "usb")) {
        kprintf("stick: %d MB\n", (int)(usb_h6_disk_sectors() / 2048));
    } else if (same(command, "backup")) {
        if (same(first, "stop"))
            backup_stop();
        else
            backup_start(first);
    } else if (same(command, "compare")) {
        if (has_a)
            backup_compare((int)a);
        else
            backup_list();
#ifdef NAND_WRITE
    } else if (same(command, "restore")) {
        if (has_a)
            restore_request((int)a, has_b && b == 1);
#endif
    } else if (same(command, "check")) {
        files_check(same(first, "repair"));
    } else if (same(command, "power")) {
        menu_power();
    } else if (same(command, "crash")) {
        *(volatile uint32_t *)0xfffffffffffff000UL = 0;
    } else {
        kprintf("%s", help);
    }
}

void monitor_char(int c)
{
    static char line[80];
    static int n;

    if (c == '\r' || c == '\n') {
        if (c == '\n' && !n)
            return;
        kprintf("\n");
        line[n] = 0;
        n = 0;
        run(line);
        kprintf("> ");
    } else if ((c == 8 || c == 127) && n) {
        n--;
        kprintf("\b \b");
    } else if (c >= ' ' && c < 127 && n < (int)sizeof line - 1) {
        line[n++] = (char)c;
        kprintf("%c", c);
    }
}

void monitor_poll(void)
{
    int c;

    while ((c = serial_get()) >= 0)
        monitor_char(c);
}
