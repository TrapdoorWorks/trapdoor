/* SPDX-License-Identifier: GPL-2.0-only
 * See prefs.h. */
#include <string.h>
#include "prefs.h"

void prefs_default(struct prefs *p)
{
    memset(p, 0, sizeof *p);
    p->delay = 5;
}

/* is the line this key's? its value into to */
static int value(const char *line, uint32_t n, const char *key, char *to, uint32_t most)
{
    uint32_t k = (uint32_t)strlen(key), m = 0;

    if (n <= k || memcmp(line, key, k) || line[k] != '=')
        return 0;
    for (uint32_t i = k + 1; i < n && m < most - 1; i++)
        to[m++] = line[i];
    while (m && (to[m - 1] == ' ' || to[m - 1] == '\t'))
        m--;
    to[m] = 0;
    return 1;
}

void prefs_parse(struct prefs *p, const char *text, uint32_t n)
{
    uint32_t i = 0, kept = 0;
    char number[12];

    prefs_default(p);
    if (n >= 3 && !memcmp(text, "\xef\xbb\xbf", 3))      /* Notepad's mark */
        i = 3;
    while (i < n) {
        const char *line = text + i;
        uint32_t len = 0;
        while (i + len < n && line[len] != '\r' && line[len] != '\n')
            len++;
        i += len;
        while (i < n && (text[i] == '\r' || text[i] == '\n'))
            i++;
        if (!len)
            continue;
        if (value(line, len, "autostart", p->autostart, sizeof p->autostart) ||
            value(line, len, "last", p->last, sizeof p->last))
            continue;
        if (value(line, len, "delay", number, sizeof number)) {
            int d = 0;
            for (const char *s = number; *s >= '0' && *s <= '9' && d < 1000; s++)
                d = d * 10 + *s - '0';
            p->delay = d < 1 ? 1 : d;               /* never none: there must be time to stop it */
            continue;
        }
        if (value(line, len, "remember", number, sizeof number)) {
            p->remember = prefs_same(number, "yes");
            continue;
        }
        if (value(line, len, "poweron", number, sizeof number)) {
            p->poweron = prefs_same(number, "yes");
            continue;
        }
        if (value(line, len, "standbylight", number, sizeof number)) {
            p->standbylight = prefs_same(number, "yes");
            continue;
        }
        if (kept + len + 2 < sizeof p->other) {
            memcpy(p->other + kept, line, len);
            kept += len;
            p->other[kept++] = '\r';
            p->other[kept++] = '\n';
            p->other[kept] = 0;
        }
    }
}

static void add(char *to, uint32_t most, uint32_t *at, const char *s)
{
    while (*s && *at < most)
        to[(*at)++] = *s++;
}

uint32_t prefs_text(const struct prefs *p, char *to, uint32_t most)
{
    uint32_t at = 0;
    char number[12];
    int n = 0, d = p->delay;
    char r[12];

    do
        r[n++] = (char)('0' + d % 10);
    while ((d /= 10) && n < 11);
    for (int i = 0; i < n; i++)
        number[i] = r[n - 1 - i];
    number[n] = 0;

    add(to, most, &at, "autostart=");
    add(to, most, &at, p->autostart);
    add(to, most, &at, "\r\ndelay=");
    add(to, most, &at, number);
    add(to, most, &at, p->remember ? "\r\nremember=yes\r\n" : "\r\nremember=no\r\n");
    add(to, most, &at, p->poweron ? "poweron=yes\r\n" : "poweron=no\r\n");
    add(to, most, &at, p->standbylight ? "standbylight=yes\r\n" : "standbylight=no\r\n");
    if (p->last[0]) {
        add(to, most, &at, "last=");
        add(to, most, &at, p->last);
        add(to, most, &at, "\r\n");
    }
    add(to, most, &at, p->other);
    return at;
}

int prefs_same(const char *a, const char *b)
{
    for (;; a++, b++) {
        int x = *a >= 'A' && *a <= 'Z' ? *a + 32 : (unsigned char)*a;
        int y = *b >= 'A' && *b <= 'Z' ? *b + 32 : (unsigned char)*b;
        if (x != y || !x)
            return x == y;
    }
}
