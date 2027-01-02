/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef MENU_H
#define MENU_H
#include <stdint.h>

/* input only notes what happened; menu_draw() is called from the main loop when this says so */
void menu_key(const uint8_t report[8]);
/*
 * a key from the network, pressed and let go. -1, and nothing done, where what is asked would write the NAND: that is
 * for someone at the machine
 */
int menu_remote_key(uint8_t k, int shift);
/* from the network: start the app at this place in menu_apps()'s list, as if its disk had been chosen. In standby the
 * menu comes on for it. It is over, or came to nothing, when menu_starting() is 0 again */
void menu_start(int app);
int menu_starting(void);
void menu_mouse(int buttons, int dx, int dy);
void menu_pad(int pad, uint16_t state);
void menu_status(const char *text);
/* The menu starts switched off: a dark picture, and nothing typed or clicked counts. The power button switches it */
void menu_power(void);
int menu_on(void);
int menu_standby_light(void);       /* the setting: whether the floppy light is lit in standby */
/* the program has crashed: show what was printed, under this heading */
void menu_crashed(const char *what);
int menu_changed(void);
void menu_tick(void);       /* call often: it times the button held before a restore writes */
void menu_answer(const char *text);      /* a line under the list */
void menu_stock_found(void);             /* there is a stock system to offer */
struct app;
struct prefs;
/* what the stick says (NULL: it says nothing), and whether there is a stick to keep changes on */
void menu_prefs(const struct prefs *p, int stick);
/* power has just come back (not a restart): go on by itself if the settings say so */
void menu_power_back(void);
/* an app has exited or restarted the machine: the menu is up at once, and nothing starts by itself */
void menu_return(void);
/* once, the app (its place in menu_apps()'s list) that was chosen to start, else -1 */
int menu_launch(void);
const struct prefs *menu_prefs_to_save(void);        /* once after a change, else NULL */
void menu_apps(const struct app *apps, int count);      /* the apps on the stick now, 0 for none */
/* whether the stick that is in was not ejected: the menu offers to check it, once it is on and has nothing else up */
void menu_unclean(int is);
void menu_network(void);         /* something the Network page shows has changed */
void menu_draw(void);
#endif
