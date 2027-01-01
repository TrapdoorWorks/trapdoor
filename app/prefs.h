/* SPDX-License-Identifier: GPL-2.0-only
 * trapdoor/config/prefs.txt on the stick (docs/prefs.md): its text to settings and back. Plain C; test/prefs.sh runs it on a
 * PC. */
#ifndef PREFS_H
#define PREFS_H
#include <stdint.h>

#define PREFS_NAME  40          /* characters of a system's name */
#define PREFS_TEXT  2048        /* bytes of the file */

struct prefs {
    char autostart[PREFS_NAME + 1];     /* "" nothing starts by itself */
    char last[PREFS_NAME + 1];          /* what was started last, kept when remember is set */
    int delay;                          /* seconds before autostart */
    int remember;
    int poweron;                        /* go on without the power button when power comes back */
    int standbylight;                   /* the floppy light is lit while it waits for the power button */
    char other[PREFS_TEXT / 2];         /* lines we do not know, kept as they are */
};

void prefs_default(struct prefs *p);
void prefs_parse(struct prefs *p, const char *text, uint32_t n);
/* the file's text: its length */
uint32_t prefs_text(const struct prefs *p, char *to, uint32_t most);
/* two systems' names, ignoring case */
int prefs_same(const char *a, const char *b);
#endif
