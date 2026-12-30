/* SPDX-License-Identifier: GPL-2.0-only
 * The splash and the zoom into it, as the boot loader's stick start and trapdoor-linux have them: the frames are made by
 * the boot loader's own code (thea_splash.h).
 */
#include <string.h>
#include "scene.h"
#include "screen.h"
#include "../boot/u-boot/new/cmd/thea_splash.h"

#define HOLD_MS     1200        /* the picture stands before it moves; the television is already on */

static uint64_t ms(void)
{
    uint64_t now, hz;
    __asm__ volatile("mrs %0, CNTPCT_EL0; mrs %1, CNTFRQ_EL0" : "=r"(now), "=r"(hz));
    return now / (hz / 1000);
}

const uint32_t *scene_splash_picture(const char *name);   /* scene.c */

void scene_dive(const char *name)
{
    uint32_t *back = screen_back();
    unsigned int t;

    if (!back)
        return;
    const uint32_t *picture = scene_splash_picture(name);
    screen_show(-1, -1);
    for (uint64_t start = ms(); ms() - start < HOLD_MS; )
        ;
    uint64_t start = ms();
    do {
        uint64_t gone = ms() - start;
        t = gone >= SPLASH_DIVE_MS ? SPLASH_END : (unsigned int)(gone * SPLASH_END / SPLASH_DIVE_MS);
        splash_frame(back, picture, t);
        screen_show(-1, -1);
    } while (t < SPLASH_END);
}
