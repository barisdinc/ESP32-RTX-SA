/* The demo's receiver screen and the band it shows, simulated; plain C (also built on a PC by host/sim.c). */
#pragma once

#include <stdint.h>

#include "gfx.h"

typedef struct {
    int x0, y0, x1, y1;
} rect_t;

#define UI_MAX_RECTS 6

/* Draws the whole screen into fb. */
void ui_init(px_t *fb);
/* Advances the simulation by dt seconds and redraws what changed; returns the rectangles to send. */
int ui_frame(px_t *fb, float dt, rect_t *rects);
/* The tuning knob: steps of 10 Hz (the demo tunes by itself while it is left alone). */
void ui_tune(int steps);
