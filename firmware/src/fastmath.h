/* Small float helpers without libm, for the transmitter's audio (main.c) and the receiver's demodulators (rx.c). No division:
 * the S3 has none for floats, and the ROM's __divsf3 must not run while the receiver captures (rx.c). */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#define FM_PI 3.14159265f

static inline float absf(float x) { return x < 0 ? -x : x; }

/* 1 / sqrt(x) for x > 0, two Newton steps (relative error below 1e-5). */
static inline float rsqrtf(float x)
{
    union {
        float f;
        uint32_t u;
    } v = {.f = x};
    v.u = 0x5F3759DFu - (v.u >> 1);
    v.f *= 1.5f - 0.5f * x * v.f * v.f;
    v.f *= 1.5f - 0.5f * x * v.f * v.f;
    return v.f;
}

/* 1 / x for x > 0 (relative error below 3e-5). */
static inline float recipf(float x)
{
    float r = rsqrtf(x);
    return r * r;
}

/* atan2 with an error below 1e-4 rad. */
static inline float atan2_approx(float y, float x)
{
    float ax = absf(x), ay = absf(y);
    if (ax == 0 && ay == 0)
        return 0;
    bool swap = ay > ax;
    float t = swap ? ax * recipf(ay) : ay * recipf(ax), t2 = t * t;
    float a = t * (0.9998660f + t2 * (-0.3302995f + t2 * (0.1801410f + t2 * (-0.0851330f + t2 * 0.0208351f))));
    if (swap)
        a = 1.5707963f - a;
    if (x < 0)
        a = 3.1415927f - a;
    return y < 0 ? -a : a;
}

/* sin(x) for any x, error below 1e-7 near zero: reduced to [-pi/2, pi/2], Taylor series to x^11. */
static inline float sin_approx(float x)
{
    float k = x * (0.5f / FM_PI);
    x -= 2 * FM_PI * (float)(int32_t)(k + (k < 0 ? -0.5f : 0.5f));
    if (x > FM_PI / 2)
        x = FM_PI - x;
    else if (x < -FM_PI / 2)
        x = -FM_PI - x;
    float x2 = x * x;
    return x * (1 - x2 * (1.0f / 6) * (1 - x2 * (1.0f / 20) * (1 - x2 * (1.0f / 42) * (1 - x2 * (1.0f / 72) * (1 - x2 * (1.0f / 110))))));
}

static inline float cos_approx(float x) { return sin_approx(x + FM_PI / 2); }
