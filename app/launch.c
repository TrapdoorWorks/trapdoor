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
