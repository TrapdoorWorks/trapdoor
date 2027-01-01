/* SPDX-License-Identifier: GPL-2.0-only
 *
 * The disk box and the disks, drawn with shapes: names come from the stick, so they cannot be a picture.
 * Screen places are in 256ths of a pixel; places on a disk are in its own units, 180 across and 184 down.
 */
#include "tray.h"
#include "logo.h"
#include "scene.h"
#include "screen.h"

#define F(v)        ((v) * 256)
#define COUNT(a)    ((int)(sizeof a / sizeof *a))
#define MIDDLE      1146
#define FRONT       512             /* the front disk's top */
#define STEP        40              /* each place behind stands this much higher */
#define PLACES      6               /* the back place: "Tools" */
#define DISK_W      180
#define SLOT_X      980             /* the far end of the drive's slot */
#define SLOT_Y      505
#define SLOT_RUN    12              /* from there to the near end */
#define SLOT_FALL   55
#define SLOT_DEPTH  60              /* a disk lying there, from its shutter to its label's end */
#define SLOT_GAP    14              /* how far short of the slot it stops before going in */

/* a shape given as x, y, x, y ... in whole pixels */
static void shape(const int *p, int n, uint32_t colour, int alpha)
{
    int at[16];

    for (int i = 0; i < 2 * n; i++)
        at[i] = F(p[i]);
    screen_poly(at, n, colour, alpha);
}

#define SHAPE(colour, alpha, ...) do { static const int p_[] = { __VA_ARGS__ };     \
    shape(p_, COUNT(p_) / 2, colour, alpha); } while (0)

static void box(int x, int y, int w, int h, uint32_t colour)
{
    int p[] = { x, y, x + w, y, x + w, y + h, x, y + h };

    shape(p, 4, colour, 256);
}

/* ---- one disk ---- */

/* top left and width on the screen; flat: 256 upright, less laid down. Or, turned, where its top edge (ax, ay) and
 * left edge (bx, by) run from x, y, and "gone" the depth down the disk past which it is inside the drive */
struct place { int x, y, w, flat; int turned, ax, ay, bx, by, gone; };

#define DISK_H      184

/* a point of the disk, in "scale"ths of its units, on the screen */
static void point(const struct place *d, int u, int v, int scale, int *at)
{
    if (!d->turned) {
        at[0] = d->x + (int)((int64_t)u * d->w / (DISK_W * scale));
        at[1] = d->y + (int)((int64_t)v * d->w / (DISK_W * scale) * d->flat / 256);
        return;
    }
    if (v > d->gone * scale)
        v = d->gone * scale;
    at[0] = d->x + (int)(((int64_t)u * d->ax * DISK_H + (int64_t)v * d->bx * DISK_W) / ((int64_t)DISK_W * DISK_H * scale));
    at[1] = d->y + (int)(((int64_t)u * d->ay * DISK_H + (int64_t)v * d->by * DISK_W) / ((int64_t)DISK_W * DISK_H * scale));
}

static void on_disk(const struct place *d, const int *p, int n, uint32_t colour, int alpha)
{
    int at[16];

    for (int i = 0; i < n; i++)
        point(d, p[2 * i], p[2 * i + 1], 1, &at[2 * i]);
    screen_poly(at, n, colour, alpha);
}

#define ON(colour, alpha, ...) do { static const int p_[] = { __VA_ARGS__ };        \
    on_disk(d, p_, COUNT(p_) / 2, colour, alpha); } while (0)

static void on_box(const struct place *d, int x, int y, int w, int h, uint32_t colour)
{
    int p[] = { x, y, x + w, y, x + w, y + h, x, y + h };

    on_disk(d, p, 4, colour, 256);
}

/* a line of the monitor's letters on a disk or divider, centred on cx: each of their dots "size" 16ths of a unit,
 * made smaller when the line would be wider than "room" */
static void letters(const struct place *d, const char *s, int cx, int y, int size, int room, uint32_t colour, int bands)
{
    int n = 0;

    while (s[n] && n < 24)
        n++;
    if (!n)
        return;
    if ((n * 6 - 1) * size > room * 16)
        size = room * 16 / (n * 6 - 1);
    int x = cx * 16 - (n * 6 - 1) * size / 2;
    for (int k = 0; k < n; k++, x += 6 * size) {
        const uint8_t *rows = scene_glyph(s[k]);
        for (int r = 0; r < 7; r++)
            for (int b = 0; b < 5; b++) {
                if (!(rows[r] >> (4 - b) & 1))
                    continue;
                int x0 = x + b * size, y0 = y * 16 + r * size;
                int p[] = { x0, y0, x0 + size, y0, x0 + size, y0 + size, x0, y0 + size };
                int at[8];
                for (int i = 0; i < 4; i++)
                    point(d, p[2 * i], p[2 * i + 1], 16, &at[2 * i]);
                screen_poly(at, 4, bands ? scene_band(r) : colour, 256);
            }
    }
}

/* the logo, its top left at x, y in the disk's units, on a white label */
static void logo_on(const struct place *d, int x, int y)
{
    for (int j = 0; j < LOGO_H; j++)
        for (int i = 0, run; i < LOGO_W; i += run) {
            uint32_t c = logo[j * LOGO_W + i];
            for (run = 1; i + run < LOGO_W && logo[j * LOGO_W + i + run] == c; run++)
                ;
            if (c != 0x00ffffff)
                on_box(d, x + i, y + j, run, 1, c);
        }
}

static void divider(const struct place *d, const struct tray_item *item, int second)
{
    int left = second ? 14 : 80;            /* the two tabs side by side */
    int tab[] = { left, 8, left + 6, 0, left + 80, 0, left + 86, 8, left + 86, 26, left, 26 };

    on_disk(d, tab, 6, 0x00e2d3ab, 256);
    on_box(d, 0, 22, 180, 162, 0x00d3c092);
    on_box(d, 0, 22, 180, 5, 0x00e2d3ab);
    letters(d, item->name, left + 43, 7, 26, 80, 0x004d3d1d, 0);
}

static void disk(const struct place *d, const struct tray_item *item)
{
    ON(item->body, 256, 0, 6, 6, 0, 174, 0, 180, 6, 180, 178, 174, 184, 20, 184, 0, 164);
    ON(item->shade, 256, 172, 0, 174, 0, 180, 6, 180, 178, 174, 184, 172, 184);
    ON(0x00ffffff, 64, 6, 2, 170, 2, 170, 4, 6, 4);
    ON(0x00ffffff, 64, 2, 8, 4, 8, 4, 164, 2, 164);
    on_box(d, 16, 8, 140, 86, item->maker ? 0x00ffffff : 0x00f3eedd);    /* the label, with its coloured strip */
    on_box(d, 16, 8, 140, item->maker ? 4 : 30, item->tag);
    if (item->maker) {                                  /* their logo, what they say of it, and their name */
        logo_on(d, 22, 15);
        letters(d, "EXPERIENCE BEAUTIFUL", 86, 55, 16, 134, 0x006d665a, 0);
        letters(d, "RETRO GAMING PERFECTED", 86, 66, 16, 134, 0x006d665a, 0);
        letters(d, "RETRO GAMES LTD", 86, 82, 16, 134, 0x0026221c, 0);
    } else {
        on_box(d, 24, 60, 124, 1, 0x00d8d0ba);
        on_box(d, 24, 74, 124, 1, 0x00d8d0ba);
        letters(d, item->name, 86, 16, 32, 134, item->ink, 0);
        letters(d, item->note, 86, 48, 16, 134, 0x006d665a, 0);
        letters(d, "TRAPDOOR", 86, 82, 16, 134, 0, 1);
    }
    on_box(d, 40, 118, 98, 66, 0x00c3c6c9);             /* the shutter */
    on_box(d, 40, 118, 98, 4, 0x00e0e2e4);
    on_box(d, 40, 118, 4, 66, 0x009a9da1);
    on_box(d, 56, 128, 20, 46, item->shade);
    on_box(d, 4, 9, 9, 11, 0x0017171a);
    
    ON(0x00ffffff, 90, 76, 103, 96, 103, 86, 112);
}

/* ---- the box ---- */

/* beige like the machine, its smoked lid leaning back */
static void back_of_box(void)
{
    SHAPE(0x00462d0f, 56, 1018, 676, 1274, 676, 1268, 694, 1028, 694);          /* its shadow on the desk */
    SHAPE(0x005c462c, 87, 1052, 250, 1240, 250, 1250, 420, 1042, 420);          /* the lid */
    SHAPE(0x006f5a3c, 256, 1052, 250, 1240, 250, 1240, 252, 1052, 252);
    SHAPE(0x006f5a3c, 256, 1052, 250, 1054, 250, 1044, 420, 1042, 420);
    SHAPE(0x006f5a3c, 256, 1238, 250, 1240, 250, 1250, 420, 1248, 420);
    SHAPE(0x00ffffff, 51, 1062, 260, 1096, 260, 1064, 400, 1052, 400);          /* light on it */
    SHAPE(0x008e8b7f, 256, 1040, 414, 1252, 414, 1272, 590, 1020, 590);
    SHAPE(0x0057554d, 256, 1048, 420, 1244, 420, 1260, 590, 1032, 590);         /* inside */
}

static void front_of_box(void)
{
    static const struct place label = { F(MIDDLE - 90), F(624), F(180), 256, 0, 0, 0, 0, 0, 0 };

    SHAPE(0x00c9c6b8, 256, 1020, 590, 1030, 590, 1048, 420, 1040, 414);
    SHAPE(0x00a29f92, 256, 1262, 590, 1272, 590, 1252, 414, 1244, 420);
    SHAPE(0x00c9c6b8, 256, 1020, 590, 1272, 590, 1268, 668, 1024, 668);
    SHAPE(0x00dedbce, 256, 1020, 590, 1272, 590, 1271, 600, 1021, 600);
    SHAPE(0x00a29f92, 256, 1024, 668, 1268, 668, 1262, 682, 1030, 682);
    box(1090, 614, 112, 34, 0x008e8b7f);
    box(1093, 617, 106, 28, 0x00f3eedd);
    letters(&label, "DISKS", 90, 0, 32, 140, 0x003a342a, 0);
}

/* the place an item has: 0 the chosen one's, up to PLACES; -1, -2 flipped past; -9 not to be seen */
static int place_of(int i, int n, int feet, int at)
{
    int depth = i - at;

    if (depth < 0)
        return depth < -2 ? -9 : depth;
    if (i >= n - feet) {                       /* a divider: at the back, however many disks there are */
        int most = PLACES - (n - 1 - i);
        return depth < most ? depth : most;
    }
    return depth > PLACES - feet ? -9 : depth;
}

static int top_of(int place, int lift)
{
    return (place < 0 ? F(FRONT + 52 + (-place - 1) * 6) : F(FRONT - place * STEP)) - lift;
}

/* a disk further back is a little narrower */
static int width_of(int place)
{
    return F(DISK_W) - (place > 0 ? place * F(DISK_W) * 18 / 1000 : 0);
}

void tray_draw(const struct tray_item *items, int n, int feet, int at, const int *lift, int gone)
{
    back_of_box();
    screen_clip(1024, 0, 1274, 600);
    for (int i = n - 1; i >= 0; i--) {
        int p = place_of(i, n, feet, at);
        if (p == -9 || i == gone)
            continue;
        struct place d = { 0, top_of(p, lift[i]), width_of(p), 256, 0, 0, 0, 0, 0, 0 };
        d.x = F(MIDDLE) - d.w / 2;
        int shadow[] = { d.x + F(4), d.y - F(4), d.x + d.w - F(4), d.y - F(4), d.x + d.w - F(4), d.y + F(2),
                         d.x + F(4), d.y + F(2) };
        screen_poly(shadow, 4, 0, 56);
        if (items[i].divider)
            divider(&d, &items[i], i == n - 1);
        else
            disk(&d, &items[i]);
    }
    screen_clip(0, 0, SCREEN_W, SCREEN_H);
    front_of_box();
}

/* 0..256 over a stretch of time, easing in and out */
static int ease(int ms, int from, int long_)
{
    int t = (ms - from) * 256 / long_;

    t = t < 0 ? 0 : t > 256 ? 256 : t;
    return t * t * (3 * 256 - 2 * t) >> 16;
}

/* up out of the box, over to the A1200's side while lying down and turning its shutter to the drive, and in */
void tray_flight(const struct tray_item *item, int ms)
{
    int a = ease(ms, 0, 450), b = ease(ms, 450, 600), c = ease(ms, 1150, 350);
    int y = F(FRONT - 34) + F(250 - FRONT + 34) * a / 256;
    struct place d = { F(MIDDLE - 90), y, F(DISK_W), 256, 0, 0, 0, 0, 0, 0 };

    if (ms > 450) {
        int arc = b * (256 - b) >> 6;       /* 0, up to 256 halfway, 0 */
        int in = F(SLOT_GAP + SLOT_DEPTH) * c / 256;

        /* its two edges, from upright to lying in front of the slot */
        d.turned = 1;
        d.ax = F(DISK_W) + (F(SLOT_RUN) - F(DISK_W)) * b / 256;
        d.ay = F(SLOT_FALL) * b / 256;
        d.bx = -F(SLOT_DEPTH) * b / 256;
        d.by = F(DISK_H) - F(DISK_H) * b / 256;
        /* and its middle, from there to there */
        int mx = F(MIDDLE) + (F(SLOT_X + SLOT_GAP + (SLOT_DEPTH + SLOT_RUN) / 2) - F(MIDDLE)) * b / 256 - in;
        int my = F(250 + DISK_H / 2) + (F(SLOT_Y + SLOT_FALL / 2) - F(250 + DISK_H / 2)) * b / 256 - F(60) * arc / 256;
        d.x = mx - (d.ax + d.bx) / 2;
        d.y = my - (d.ay + d.by) / 2;
        int left = F(SLOT_GAP + SLOT_DEPTH) - in;
        d.gone = c && left < F(SLOT_DEPTH) ? DISK_H * left / F(SLOT_DEPTH) : DISK_H;
    }
    if (!d.turned || d.gone > 0)
        disk(&d, item);
}

int tray_hit(int n, int feet, int at, const int *lift, int x, int y)
{
    if (x < MIDDLE - 92 || x > MIDDLE + 92 || y >= 590)
        return -1;
    for (int i = 0; i < n; i++) {           /* the front ones first */
        int p = place_of(i, n, feet, at);
        if (p != -9 && F(y) >= top_of(p, lift[i]))
            return i;
    }
    return -1;
}

void tray_drive(int lit)
{
    SHAPE(0x00cfccc0, 256, 983, 523, 978, 528, 978, 538, 982, 544, 988, 545);       /* where the thumb goes */
    SHAPE(0x00858276, 256, 978, 505, 980, 505, 992, 560, 990, 560);       /* the slit */
    SHAPE(0x008a8678, 256, 973, 494, 981, 496, 983, 504, 975, 502);       /* eject */
    if (lit)
        box(933, 529, 23, 3, 0x00ffb43c);
}
