/* SPDX-License-Identifier: GPL-2.0-only
 * app/drive_light.h, over a clock of 24 MHz looked at each millisecond */
#include <stdio.h>
#include "../app/drive_light.h"

#define HZ 24000000ull
#define MS (HZ / 1000)

static int failed;

static void check(int ok, const char *what, int got)
{
    printf("%s  %s (%d)\n", ok ? "ok  " : "FAIL", what, got);
    failed |= !ok;
}

/* the stick used every `every` ms from 1000 to `until`: how long it was lit, and how often it came on */
static void run(int every, int until, int *lit, int *flashes, int *after)
{
    drive_light_t d = { 0 };
    int was = 0;

    *lit = *flashes = *after = 0;
    for (int ms = 0; ms < 4000; ms++) {
        if (ms >= 1000 && ms < until && !((ms - 1000) % every))
            drive_light_used(&d, ms * MS, HZ);
        int on = drive_light_on(&d, ms * MS, HZ);
        *lit += on;
        *flashes += on && !was;
        if (on && ms >= until)
            (*after)++;
        was = on;
    }
}

int main(void)
{
    int lit, flashes, after;

    run(1, 1001, &lit, &flashes, &after);
    check(flashes == 1 && lit == 50, "one read shows, for 50 ms", lit);
    run(1, 3000, &lit, &flashes, &after);
    check(flashes >= 19 && flashes <= 21, "two seconds of use: 10 flashes a second", flashes);
    check(lit > 900 && lit < 1100, "lit half of the time", lit);
    check(after <= 50, "dark soon after", after);
    run(30, 3000, &lit, &flashes, &after);
    check(flashes >= 19 && flashes <= 21, "slow pieces, as over Wi-Fi", flashes);
    run(500, 3000, &lit, &flashes, &after);
    check(flashes == 4 && lit == 200, "now and then: one flash each", flashes);
    return failed;
}
