/* Runs the demo screen on a PC and writes frames as PPM: cc -O2 -Imain host/sim.c main/radio_ui.c main/gfx.c main/assets.c -lm */
#include <stdio.h>
#include <stdlib.h>

#include "radio_ui.h"

static px_t fb[FB_W * FB_H];

static void dump(const char *name)
{
    FILE *f = fopen(name, "wb");
    fprintf(f, "P6\n%d %d\n255\n", FB_W, FB_H);
    for (int i = 0; i < FB_W * FB_H; i++) {
        int r, g, b;
        unrgb(fb[i], &r, &g, &b);
        fputc(r, f);
        fputc(g, f);
        fputc(b, f);
    }
    fclose(f);
}

int main(int argc, char **argv)
{
    int frames = argc > 1 ? atoi(argv[1]) : 100;
    ui_init(fb);
    rect_t r[UI_MAX_RECTS];
    char name[64];
    for (int i = 1; i <= frames; i++) {
        ui_frame(fb, 0.12f, r);
        if (i % 25 == 0) {
            snprintf(name, sizeof(name), "frame%04d.ppm", i);
            dump(name);
        }
    }
    return 0;
}
