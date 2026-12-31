/* SPDX-License-Identifier: GPL-2.0-only
 * The zoom through the monitor: what the menu last drew, with TRAP DOOR on the monitor, is the picture, so the desk is
 * always the one on the screen. The frames are made by the boot loader's own code (thea_splash.h).
 */
#include <string.h>
#include "scene.h"
#include "screen.h"
#include "../boot/u-boot/new/cmd/thea_splash.h"

#define HOLD_MS     1200        /* the picture stands before it moves; the television is already on */
#define PICTURE     ((uint32_t *)0x4e800000UL)      /* the picture, kept while its frames are drawn over it */

static uint64_t ms(void)
{
    uint64_t now, hz;
    __asm__ volatile("mrs %0, CNTPCT_EL0; mrs %1, CNTFRQ_EL0" : "=r"(now), "=r"(hz));
    return now / (hz / 1000);
}

void scene_dive(const char *name)
{
    uint32_t *back = screen_back();
    unsigned int t;

    if (!back)
        return;
    scene_title(name);
    for (int i = 0; i < SCREEN_W * SCREEN_H; i++)
        PICTURE[i] = back[i];
    screen_show(-1, -1);
    for (uint64_t start = ms(); ms() - start < HOLD_MS; )
        ;
    uint64_t start = ms();
    do {
        uint64_t gone = ms() - start;
        t = gone >= SPLASH_DIVE_MS ? SPLASH_END : (unsigned int)(gone * SPLASH_END / SPLASH_DIVE_MS);
        splash_frame(back, PICTURE, t);
        screen_show(-1, -1);
    } while (t < SPLASH_END);
}
