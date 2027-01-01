/* SPDX-License-Identifier: GPL-2.0-only
 * See launch.h. */
#include "launch.h"

static char *put(char *to, const char *end, const char *key, const char *value)
{
    if (!value[0])
        return to;
    while (*key && to < end)
        *to++ = *key++;
    while (*value && to < end)
        *to++ = *value++;
    if (to < end)
        *to++ = '\n';
    return to;
}

void launch_prepare(const struct app *a)
{
    char *at = (char *)LAUNCH_ENV, *end = at + LAUNCH_ROOM - 1;
    char folder[sizeof "trapdoor/apps/" + sizeof a->folder];
    int n = 0;

    for (const char *p = "trapdoor/apps/"; *p; p++)
        folder[n++] = *p;
    for (const char *p = a->folder; *p && n < (int)sizeof folder - 1; p++)
        folder[n++] = *p;
    folder[n] = 0;

    at = put(at, end, "app_dir=", folder);
    at = put(at, end, "app_kernel=", a->kernel);
    at = put(at, end, "app_initrd=", a->initrd);
    at = put(at, end, "app_dtb=", a->dtb);
    at = put(at, end, "app_args=", a->args);
    *at = 0;
}

void launch_time(uint32_t unix_seconds, uint64_t counter)
{
    volatile uint32_t *to = (volatile uint32_t *)LAUNCH_TIME;
    uint32_t w[4] = { LAUNCH_TIME_MARK, unix_seconds, (uint32_t)counter, (uint32_t)(counter >> 32) };

    for (int i = 0; i < 4; i++)
        to[i] = unix_seconds ? w[i] : 0;
    to[4] = unix_seconds ? w[0] + w[1] + w[2] + w[3] : 0;
}
