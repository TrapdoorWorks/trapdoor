/* SPDX-License-Identifier: GPL-2.0-only
 * The serial port (115200, set up by the boot loader) and kprintf().
 */
#include <stdarg.h>
#include "console.h"
#include "support.h"

#ifdef QEMU                             /* a PL011 */
#define UART    0x09000000UL
void serial_put(char c) { *(volatile uint8_t *)UART = (uint8_t)c; }
int serial_get(void) { return rd32le(UART + 0x18) & 0x10 ? -1 : (int)(rd32le(UART) & 0xff); }
#else                                   /* the H6's UART0, a 16550 */
#define UART    0x05000000UL
void serial_put(char c)
{
    for (int i = 0; i < 100000 && !(rd32le(UART + 0x14) & 0x20); i++)
        ;
    wr32le(UART, (uint8_t)c);
}
int serial_get(void) { return rd32le(UART + 0x14) & 1 ? (int)(rd32le(UART) & 0xff) : -1; }
#endif

static char lines[CONSOLE_ROWS][CONSOLE_COLS + 1];
static int newest, length, changed;

const char *console_line(int row)
{
    return lines[(newest + 1 + row) % CONSOLE_ROWS];
}

int console_changed(void)
{
    int c = changed;
    changed = 0;
    return c;
}

#ifndef NO_LOG
static unsigned char kept[CONSOLE_LOG];
static unsigned kept_end;

unsigned console_log_end(void)
{
    return kept_end;
}

unsigned console_log(unsigned from, unsigned char *to)
{
    unsigned first = kept_end > CONSOLE_LOG ? kept_end - CONSOLE_LOG : 0, n = 0;

    for (unsigned i = from > first ? from : first; i < kept_end; i++)
        to[n++] = kept[i % CONSOLE_LOG];
    return n;
}
#endif

static void new_line(void)
{
    newest = (newest + 1) % CONSOLE_ROWS;
    lines[newest][length = 0] = 0;
}

static void put(char c)
{
    changed = 1;
#ifndef NO_LOG
    kept[kept_end++ % CONSOLE_LOG] = (unsigned char)c;
#endif
    if (c == '\n') {
        serial_put('\r');
        serial_put(c);
        new_line();
        return;
    }
    serial_put(c);
    if (c == '\b') {
        if (length)
            lines[newest][--length] = 0;
        return;
    }
    if (length == CONSOLE_COLS)
        new_line();
    lines[newest][length++] = c;
    lines[newest][length] = 0;
}

void kprintf(const char *f, ...)
{
    va_list a;
    va_start(a, f);
    for (; *f; f++) {
        if (*f != '%') {
            put(*f);
            continue;
        }
        int width = 0, wide = 0;
        while (*++f >= '0' && *f <= '9')
            width = width * 10 + *f - '0';
        if (*f == 'l') {
            wide = 1;
            f++;
        }
        if (*f == 's') {
            for (const char *s = va_arg(a, const char *); *s; s++)
                put(*s);
        } else if (*f == 'c') {
            put((char)va_arg(a, int));
        } else {
            uint64_t v = wide ? va_arg(a, uint64_t) : va_arg(a, uint32_t), base = *f == 'd' ? 10 : 16;
            char r[24];
            int n = 0;
            if (*f == 'd' && (int32_t)v < 0) {
                put('-');
                v = (uint32_t)-(int32_t)v;
            }
            do { r[n++] = "0123456789abcdef"[v % base]; v /= base; } while (v);
            while (n < width && n < 20)
                r[n++] = '0';
            while (n)
                put(r[--n]);
        }
    }
    va_end(a);
}
