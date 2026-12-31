/* SPDX-License-Identifier: GPL-2.0-only
 * app/png.c on a PC: each picture written, and its pixels beside it, for test/png.sh to compare */
#include <stdio.h>
#include <stdlib.h>
#include "../app/png.h"

int main(int argc, char **argv)
{
    static const uint32_t sizes[][2] = { { 1280, 720 }, { 1, 1 }, { 2, 3 }, { 7, 5 }, { 87, 40 }, { 1280, 2 } };

    if (argc < 2)
        return 2;
    srand(5);
    for (int s = 0; s < 6; s++)
        for (int kind = 0; kind < 5; kind++) {
            uint32_t w = sizes[s][0], h = sizes[s][1];
            uint32_t *p = malloc(4ul * w * h);
            uint8_t *out = malloc(PNG_MOST(w, h));      /* as big as it says, for the sanitiser to hold it to */
            for (uint32_t i = 0; i < w * h; i++) {
                uint32_t x = i % w, y = i / w;
                p[i] = kind == 0 ? 0 : kind == 1 ? (uint32_t)rand() & 0xffffff : kind == 2 ? x * 3 + y * 0x10200 :
                       kind == 3 ? (x / 37 ^ y / 11) & 1 ? 0xffaa00 : 0x102030 :
                       rand() % 40 ? (i ? p[i - 1] : 0) : (uint32_t)rand() | 0xff000000;      /* runs, and a top byte */
            }
            uint32_t n = png_write(p, w, h, out);
            char name[300];
            snprintf(name, sizeof name, "%s/%d-%d.png", argv[1], s, kind);
            FILE *f = fopen(name, "wb");
            fwrite(out, 1, n, f);
            fclose(f);
            snprintf(name, sizeof name, "%s/%d-%d.rgb", argv[1], s, kind);
            f = fopen(name, "wb");
            for (uint32_t i = 0; i < w * h; i++) {
                uint8_t c[3] = { (uint8_t)(p[i] >> 16), (uint8_t)(p[i] >> 8), (uint8_t)p[i] };
                fwrite(c, 1, 3, f);
            }
            fclose(f);
            free(p);
            free(out);
        }
    return 0;
}
