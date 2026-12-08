/* SPDX-License-Identifier: MPL-2.0 */
/* Freestanding single-precision math for the FM-1 (no libm on the device).
 * Everything is float or 32-bit integer: the pi32v2 erratum (felucca-bsp docs/CPU.md) makes inlined 64-bit
 * multiplies unsafe beside 16-bit loads, so none are used here. */
#pragma once
#include <stdint.h>

#define F_PI 3.14159265358979f
#define F_TWO_PI 6.28318530717959f
#define F_Q32 4294967296.0f            /* 2^32: Q32 phase to turns */
#define F_INV_Q32 2.3283064365386963e-10f

typedef union { float f; uint32_t u; int32_t i; } f_bits_t;
/* the small ones always inline: RAM code (PLAT_RAM_CODE in synth.c) may call no copy kept in the flash */
#define F_AI static inline __attribute__((always_inline))
#ifdef F_ALL_INLINE                    /* (synth.c: the larger ones too, there only: its RAM code uses them) */
#define F_AIX F_AI
#else
#define F_AIX static inline
#endif

F_AI float f_abs(float x) { f_bits_t b; b.f = x; b.u &= 0x7FFFFFFFu; return b.f; }
F_AI float f_min(float a, float b) { return a < b ? a : b; }
F_AI float f_max(float a, float b) { return a > b ? a : b; }
F_AI float f_clamp(float x, float lo, float hi) { return x < lo ? lo : x > hi ? hi : x; }
F_AI float f_floor(float x)
{
    int32_t i = (int32_t)x;
    float fi = (float)i;
    return fi > x ? fi - 1.0f : fi;
}
F_AIX float f_frac(float x) { return x - f_floor(x); }
F_AIX float f_lerp(float a, float b, float t) { return a + (b - a) * t; }

/* sin(2*pi*t): t in turns, any value. Odd polynomial on the quarter wave; |err| < 2e-6 */
F_AIX float f_sin_turn(float t)
{
    float x = t - f_floor(t), y, y2;   /* [0,1) */
    if (x >= 0.75f)
        x -= 1.0f;                     /* [-0.25, 0.75) */
    else if (x >= 0.25f)
        x = 0.5f - x;                  /* fold to [-0.25, 0.25] */
    y = x * F_TWO_PI;
    y2 = y * y;
    return y * (1.0f + y2 * (-1.6666667e-1f + y2 * (8.3333331e-3f + y2 * (-1.9840874e-4f + y2 * 2.7525562e-6f))));
}
F_AIX float f_cos_turn(float t) { return f_sin_turn(t + 0.25f); }
/* the same from a Q32 phase (a full period is 2^32) */
F_AIX float f_sin_q32(uint32_t ph) { return f_sin_turn((float)(ph >> 8) * (1.0f / 16777216.0f)); }
F_AIX float f_cos_q32(uint32_t ph) { return f_sin_q32(ph + 0x40000000u); }

/* 2^x, |rel err| < 1e-5 for x in [-126, 127] */
F_AIX float f_exp2(float x)
{
    f_bits_t b;
    float fl, p;
    int32_t i;
    if (x < -126.0f)
        return 0.0f;
    if (x > 127.0f)
        x = 127.0f;
    fl = f_floor(x + 0.5f);
    i = (int32_t)fl;
    x -= fl;                           /* [-0.5, 0.5): Taylor error < 3e-6 */
    p = 1.0f + x * (0.69314718f + x * (0.24022652f + x * (0.05550411f + x * (0.00961813f + x * 0.00133336f))));
    b.f = p;
    b.i += (int32_t)((uint32_t)i << 23);   /* (unsigned: a negative exponent shifted without UB) */
    return b.f;
}

/* log2(x), x > 0; |err| < 1e-4 */
F_AIX float f_log2(float x)
{
    f_bits_t b;
    float m, e;
    if (x <= 0.0f)
        return -126.0f;
    b.f = x;
    e = (float)((int32_t)((b.u >> 23) & 0xFFu) - 127);
    b.u = (b.u & 0x007FFFFFu) | 0x3F800000u;   /* mantissa in [1,2) */
    m = b.f;
    if (m > 1.41421356f) {                     /* centre on 1 for accuracy */
        m *= 0.5f;
        e += 1.0f;
    }
    m = (m - 1.0f) / (m + 1.0f);               /* atanh series: log2(x) = 2/ln2 * (s + s^3/3 + ...) */
    {
        float s2 = m * m;
        return e + m * (2.8853900f + s2 * (0.9617967f + s2 * (0.5770780f + s2 * 0.4121985f)));
    }
}
F_AIX float f_pow(float x, float y) { return x <= 0.0f ? 0.0f : f_exp2(y * f_log2(x)); }

F_AIX float f_rsqrt(float x)
{
    f_bits_t b;
    float y;
    b.f = x;
    b.u = 0x5F3759DFu - (b.u >> 1);
    y = b.f;
    y = y * (1.5f - 0.5f * x * y * y);
    y = y * (1.5f - 0.5f * x * y * y);
    return y;
}
F_AIX float f_sqrt(float x) { return x <= 0.0f ? 0.0f : x * f_rsqrt(x); }

/* tan(pi * x) for x in [0, 0.49]: the filter's prewarp */
F_AIX float f_tan_pi(float x) { return f_sin_turn(0.5f * x) / f_cos_turn(0.5f * x); }

/* atan(x), radians: an odd polynomial on [-1, 1], the rest through atan(x) = +-pi/2 - atan(1/x); |err| < 2e-5 */
F_AIX float f_atan(float x)
{
    float a = f_abs(x), y, y2, r;
    int inv = a > 1.0f;
    y = inv ? 1.0f / a : a;
    y2 = y * y;
    r = y * (0.99997726f + y2 * (-0.33262347f + y2 * (0.19354346f + y2 * (-0.11643287f + y2 * (0.05265332f +
                                                                                            y2 * -0.01172120f)))));
    if (inv)
        r = 1.57079633f - r;
    return x < 0.0f ? -r : r;
}

/* a smooth saturator, tanh-like, exact at 0, bounded to +-1 */
F_AIX float f_soft(float x)
{
    if (x > 3.0f)
        return 1.0f;
    if (x < -3.0f)
        return -1.0f;
    {
        float x2 = x * x;
        return x * (27.0f + x2) / (27.0f + 9.0f * x2);
    }
}

/* a cheaper saturator for the audio path (no division): x - 4/27 x^3, slope 1 at 0, flat at +-1.5 (= +-1) */
F_AIX float f_soft3(float x)
{
    x = x > 1.5f ? 1.5f : x < -1.5f ? -1.5f : x;
    return x * (1.0f - 0.14814815f * x * x);
}

/* a 32-bit integer hash (lowbias32), for deterministic fractal noise */
F_AIX uint32_t f_hash(uint32_t x)
{
    x ^= x >> 16;
    x *= 0x7FEB352Du;
    x ^= x >> 15;
    x *= 0x846CA68Bu;
    x ^= x >> 16;
    return x;
}
