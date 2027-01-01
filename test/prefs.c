/* SPDX-License-Identifier: GPL-2.0-only
 * app/prefs.c on a PC. */
#include <stdio.h>
#include <string.h>
#include "prefs.h"

static int bad;
#define CHECK(x)    do { if (!(x)) { printf("WRONG: %s\n", #x); bad = 1; } } while (0)

int main(void)
{
    static struct prefs p, q;
    static char out[PREFS_TEXT];
    const char *in = "\xef\xbb\xbf" "autostart=Bare Metal A1200  \r\n# mine\r\ndelay=10\nremember=YES\npoweron=yes\nstandbylight=Yes\nlast=THE A1200\ncolour=red\n";

    prefs_parse(&p, in, (uint32_t)strlen(in));
    CHECK(!strcmp(p.autostart, "Bare Metal A1200") && p.delay == 10 && p.remember && p.poweron && p.standbylight && !strcmp(p.last, "THE A1200"));
    CHECK(!strcmp(p.other, "# mine\r\ncolour=red\r\n"));
    uint32_t n = prefs_text(&p, out, sizeof out);
    prefs_parse(&q, out, n);
    CHECK(!strcmp(p.autostart, q.autostart) && !strcmp(p.last, q.last) && !strcmp(p.other, q.other));
    CHECK(p.delay == q.delay && p.remember == q.remember && p.poweron == q.poweron && p.standbylight == q.standbylight);
    prefs_parse(&p, "delay=0\n", 8);
    CHECK(p.delay == 1 && !p.autostart[0] && !p.remember);
    prefs_parse(&p, "", 0);
    CHECK(p.delay == 5 && !p.standbylight);
    n = prefs_text(&p, out, sizeof out);
    prefs_parse(&q, out, n);
    CHECK(!q.standbylight && !q.other[0]);
    CHECK(prefs_same("The A1200", "THE A1200") && !prefs_same("a", "ab"));
    printf(bad ? "prefs: WRONG\n" : "prefs: read and written\n");
    return bad;
}
