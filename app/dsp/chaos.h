/* SPDX-License-Identifier: MPL-2.0 */
/* CHAOS's strange attractors (docs/PLAN-V2.md section 8.5): four flows in 3-D, each with a bifurcation parameter
 * (CHAOS, 0 = a clean period-1 orbit .. 1 = full chaos) and a second one (SHAPE). Header only: the render's voices
 * (synth.c) and the screen's bifurcation picture (app.c) integrate the same systems. Float only.
 *
 * The ranges were measured with RK4 (host tests; docs/PLAN-V2.md section 8.5 as built):
 *   ROSSLER   c 2.2 .. 6.5 (period 1, 2 at 3.5, 4 at 4.0, chaos past 4.3), a = SHAPE 0.12 .. 0.28; a turn ~5.8
 *   LORENZ    rho 350 .. 28 (log: the period-1 orbit at 350, doublings and windows, chaos), sigma 6 .. 14; 0.19 .. 0.74
 *   THOMAS    b 0.30 .. 0.19 (a limit cycle that slows, then chaos below 0.21), z's damping 0.75 .. 1.25 b; 12 .. 38
 *   HALVORSEN a 3.0 .. 1.3 (period 1, 2 from 2.5, chaos below 1.8), z's damping 0.8 .. 1.2 a; 2.6 .. 1.4 */
#pragma once
#include "fmath.h"

#define CH_STABLE 1.2f                   /* a midpoint step's longest time x stiff (its limit: 2) */

enum { CS_ROSSLER, CS_LORENZ, CS_THOMAS, CS_HALVORSEN, CS_N };

typedef struct { float x, y, z; } ch_v3;

typedef struct {
    int sys;                             /* CS_* */
    float p, q;                          /* the bifurcation parameter (from CHAOS) and the second (from SHAPE) */
    float lim;                           /* |x| + |y| + |z| past this: diverged (restart) */
    float t0;                            /* a turn's length in the system's own time, about (the tuning starts here) */
    float stiff;                         /* the fastest rate in it (1/time): a midpoint step stays stable below
                                          * CH_STABLE / stiff (ROSSLER's z, as x passes far below c, is the stiffest) */
    float k1, k2, k3, c1;                /* the projections' scales and centre (ch_proj) */
} ch_sys_t;

static inline void ch_setup(ch_sys_t *c, int sys, float chaos, float shape)
{
    chaos = f_clamp(chaos, 0.0f, 1.0f);
    shape = f_clamp(shape, 0.0f, 1.0f);
    c->sys = sys;
    switch (sys) {
    case CS_LORENZ: {
        float r;
        c->p = 350.0f * f_exp2(-3.6439f * chaos);   /* (28 / 350 = 2^-3.64) */
        c->q = 6.0f + 8.0f * shape;
        c->lim = 4000.0f;
        c->t0 = 0.194f * f_exp2(1.92f * chaos);
        r = f_sqrt(c->p);
        c->c1 = c->p;
        c->k1 = 1.0f / (0.45f * c->p);
        c->k2 = 1.0f / (3.4f * r);
        c->k3 = 1.0f / (6.0f * r);
        c->stiff = f_sqrt(c->q * c->p) + c->q;
        break;
    }
    case CS_THOMAS:
        c->p = 0.30f - 0.11f * chaos;
        c->q = 0.75f + 0.5f * shape;
        c->lim = 80.0f;
        c->t0 = 12.6f * f_exp2(0.9f * chaos);
        c->c1 = 0.0f;
        c->k1 = 1.0f / 3.0f;
        c->k2 = 1.0f / 3.0f;
        c->k3 = 1.0f / 5.0f;
        c->stiff = 1.0f + c->p;
        break;
    case CS_HALVORSEN:
        c->p = 3.0f - 1.7f * chaos;
        c->q = 0.8f + 0.4f * shape;
        c->lim = 400.0f;
        c->t0 = 2.64f - 1.0f * chaos;
        c->c1 = 0.0f;
        c->k1 = 1.0f / 8.0f;
        c->k2 = 1.0f / 8.0f;
        c->k3 = 1.0f / 10.0f;
        c->stiff = c->p + 20.0f;
        break;
    default:                             /* ROSSLER */
        c->sys = CS_ROSSLER;
        c->p = 2.2f + 4.3f * chaos;
        c->q = 0.12f + 0.16f * shape;
        c->lim = 600.0f;
        c->t0 = 5.8f;
        c->c1 = 0.0f;
        c->k1 = 1.0f / (1.6f * c->p);
        c->k2 = 1.0f / (0.35f * c->p * c->p);
        c->k3 = c->k1;
        c->stiff = c->p + 12.0f;
        break;
    }
}

static inline ch_v3 ch_deriv(const ch_sys_t *c, ch_v3 s)
{
    ch_v3 d;
    switch (c->sys) {
    case CS_LORENZ:
        d.x = c->q * (s.y - s.x);
        d.y = s.x * (c->p - s.z) - s.y;
        d.z = s.x * s.y - 2.6666667f * s.z;
        break;
    case CS_THOMAS:                      /* (sin of radians) */
        d.x = f_sin_turn(s.y * 0.15915494f) - c->p * s.x;
        d.y = f_sin_turn(s.z * 0.15915494f) - c->p * s.y;
        d.z = f_sin_turn(s.x * 0.15915494f) - c->p * c->q * s.z;
        break;
    case CS_HALVORSEN:
        d.x = -c->p * s.x - 4.0f * s.y - 4.0f * s.z - s.y * s.y;
        d.y = -c->p * s.y - 4.0f * s.z - 4.0f * s.x - s.z * s.z;
        d.z = -c->p * c->q * s.z - 4.0f * s.x - 4.0f * s.y - s.x * s.x;
        break;
    default:
        d.x = -s.y - s.z;
        d.y = s.x + c->q * s.y;
        d.z = 0.2f + s.z * (s.x - c->p);
        break;
    }
    return d;
}

static inline void ch_rk2(const ch_sys_t *c, ch_v3 *s, float dt)   /* one midpoint step */
{
    ch_v3 k = ch_deriv(c, *s), m;
    float h = 0.5f * dt;
    m.x = s->x + h * k.x;
    m.y = s->y + h * k.y;
    m.z = s->z + h * k.z;
    k = ch_deriv(c, m);
    s->x += dt * k.x;
    s->y += dt * k.y;
    s->z += dt * k.z;
}

static inline float ch_u(const ch_sys_t *c, ch_v3 s)   /* the turn's section: it rises through its mean once a turn */
{
    switch (c->sys) {
    case CS_LORENZ: return s.z;
    case CS_THOMAS:
    case CS_HALVORSEN: return s.x - s.y;
    default: return s.x;
    }
}

/* the orbit seen two ways (each about -1..1): p1, p2 mixed by VIEW for the sound and the picture's x; p3 the picture's
 * y. ROSSLER x | z (the spike) | y; LORENZ z | x (the lobes: an octave down) | y; THOMAS and HALVORSEN across their
 * diagonal */
static inline void ch_proj(const ch_sys_t *c, ch_v3 s, float *p1, float *p2, float *p3)
{
    switch (c->sys) {
    case CS_LORENZ:
        *p1 = (s.z - c->c1) * c->k1;
        *p2 = s.x * c->k2;
        *p3 = s.y * c->k3;
        break;
    case CS_THOMAS:
    case CS_HALVORSEN:
        *p1 = (s.x - s.y) * c->k1;
        *p2 = s.z * c->k2;
        *p3 = (s.x + s.y - 2.0f * s.z) * c->k3;
        break;
    default:
        *p1 = s.x * c->k1;
        *p2 = s.z * c->k2;
        *p3 = s.y * c->k3;
        break;
    }
}

static inline ch_v3 ch_start(int sys)    /* where an orbit starts (in the attractor's basin) */
{
    ch_v3 s;
    switch (sys) {
    case CS_LORENZ: s.x = 1.0f, s.y = 1.0f, s.z = 20.0f; break;
    case CS_THOMAS: s.x = 0.1f, s.y = 0.0f, s.z = 0.2f; break;
    case CS_HALVORSEN: s.x = -5.0f, s.y = 0.0f, s.z = 0.0f; break;
    default: s.x = 0.0f, s.y = -5.0f, s.z = 0.05f; break;
    }
    return s;
}

/* steps of at most dt (stable: shortened to CH_STABLE / stiff, more of them) covering n x dt; returns the count */
static inline int ch_steps(const ch_sys_t *c, float dt, float *h)
{
    int k = 1 + (int)(dt * c->stiff * (1.0f / CH_STABLE));
    *h = dt / (float)k;
    return k;
}

static inline int ch_bad(const ch_sys_t *c, ch_v3 s)   /* diverged, or not a number */
{
    float a = f_abs(s.x) + f_abs(s.y) + f_abs(s.z);
    return !(a < c->lim);
}
